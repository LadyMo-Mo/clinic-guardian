/* SPDX-License-Identifier: MIT */
#include "cg_brain.h"
#include "cg_clock.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

void cg_brain_init(cg_brain *b, cg_alarms *alarms)
{
    memset(b, 0, sizeof *b);
    b->alarms = alarms;
    cg_power_policy_default(&b->policy);
    cg_power_state_init(&b->power);
    b->lat_min_ns = UINT64_MAX;

    /* WHO: vaccines 2-8 C; freezing (below about -0.5 C) destroys many of them. */
    b->rule[DEV_VACCINE_FRIDGE] = (cg_temp_rule){ 2.0f, 8.0f, -0.5f, 12.0f, 60, 3, 45, 5.5f, 2.8f, 0.3f };
    /* Whole blood is stored at 2-6 C. */
    b->rule[DEV_BLOOD_FRIDGE]   = (cg_temp_rule){ 2.0f, 6.0f, 1.0f, 10.0f, 30, 3, 30, 4.8f, 2.8f, 0.3f };
    /* Incubator air temperature for a newborn. */
    b->rule[DEV_INCUBATOR]      = (cg_temp_rule){ 36.0f, 37.5f, 35.5f, 38.0f, 15, 0, 10, 37.0f, 36.2f, 0.2f };
}

static void track_push(cg_dev_track *t, float v)
{
    t->hist[t->hpos] = v;
    t->hpos = (t->hpos + 1) % CG_TREND_WINDOW;
    if (t->nhist < CG_TREND_WINDOW)
        t->nhist++;
}

float cg_brain_trend(const cg_dev_track *t)
{
    /* least-squares slope over the samples we have, one per minute */
    float sx = 0, sy = 0, sxx = 0, sxy = 0, n = (float)t->nhist;
    int i;
    if (t->nhist < 5)
        return 0.0f;
    for (i = 0; i < t->nhist; i++) {
        int idx = (t->hpos - t->nhist + i + CG_TREND_WINDOW) % CG_TREND_WINDOW;
        float x = (float)i, y = t->hist[idx];
        sx += x; sy += y; sxx += x * x; sxy += x * y;
    }
    return (n * sxy - sx * sy) / (n * sxx - sx * sx);
}

static void since(uint32_t *mark, int cond, uint32_t minute)
{
    if (cond) {
        if (!*mark)
            *mark = minute + 1;
    } else {
        *mark = 0;
    }
}

static uint32_t elapsed(uint32_t mark, uint32_t minute)
{
    return mark ? minute + 1 - mark : 0;
}

static void check_temperature(cg_brain *b, int dev, const cg_frame *f, int expect_power)
{
    cg_alarms *a = b->alarms;
    const cg_temp_rule *ru = &b->rule[dev];
    cg_dev_track *tr = &b->track[dev];
    const cg_reading *r = &f->dev[dev];
    const char *src = cg_device_name((cg_device_id)dev);
    const char *label = cg_device_label((cg_device_id)dev);
    const uint32_t m = f->sim_minute;
    const uint64_t ts = f->t_sampled_ns;
    float t, slope;
    int out_hi, out_lo;

    /* --- probe health --- */
    if (!r->sensor_ok || isnan(r->temp_c)) {
        cg_alarm_set(a, m, ts, src, "SENSOR_FAULT", SEV_CRITICAL,
                     "%s temperature probe not responding - check it by hand now", label);
        return;    /* keep the last excursion state; nothing new to judge */
    }
    cg_alarm_clear(a, m, src, "SENSOR_FAULT");

    t = r->temp_c;
    tr->last_temp = t;
    track_push(tr, t);

    /* --- stuck probe: a real thermometer always moves a little (the
     * thermostat cycles, the air stirs). The exact same reading for a whole
     * trend window means the probe has frozen on one value, so the guardian
     * can no longer see the real temperature. */
    if (tr->nhist >= CG_TREND_WINDOW) {
        float lo = tr->hist[0], hi = tr->hist[0];
        int i;
        for (i = 1; i < tr->nhist; i++) {
            if (tr->hist[i] < lo) lo = tr->hist[i];
            if (tr->hist[i] > hi) hi = tr->hist[i];
        }
        if (hi - lo < CG_STUCK_SPAN_C) {
            cg_alarm_set(a, m, ts, src, "SENSOR_STUCK", SEV_CRITICAL,
                         "%s thermometer not working - it has shown exactly %.2f C for %d min. "
                         "Check the temperature by hand now", label, t, CG_TREND_WINDOW);
            return;    /* the reading cannot be trusted; judge nothing on it */
        }
    }
    cg_alarm_clear(a, m, src, "SENSOR_STUCK");
    slope = cg_brain_trend(tr);

    /* --- power --- */
    if (expect_power && !r->powered) {
        cg_alarm_set(a, m, ts, src, "NO_POWER", SEV_CRITICAL,
                     "%s has lost power", label);
    } else {
        cg_alarm_clear(a, m, src, "NO_POWER");
    }

    /* --- excursion outside the safe band --- */
    /* Once out of band, stay "out" until clearly back in (no flapping). */
    if (tr->excursion_start) {
        out_hi = cg_alarm_is_active(a, src, "TEMP_HIGH") ? t > ru->hi_c - ru->clear_margin_c : t > ru->hi_c;
        out_lo = cg_alarm_is_active(a, src, "TEMP_LOW") ? t < ru->lo_c + ru->clear_margin_c : t < ru->lo_c;
    } else {
        out_hi = t > ru->hi_c;
        out_lo = t < ru->lo_c;
    }
    since(&tr->excursion_start, out_hi || out_lo, m);
    if (out_hi || out_lo) {
        uint32_t mins = elapsed(tr->excursion_start, m);
        int crit = mins >= ru->crit_after_min || t >= ru->crit_hi_c || t <= ru->crit_lo_c;
        /* A too-warm vaccine fridge is always critical, from its first
         * minute out of range: heat damage to vaccines and oxytocin cannot be
         * undone, so every screen shows it red with the same words. */
        if (out_hi && dev == DEV_VACCINE_FRIDGE)
            crit = 1;
        if (mins == 0)
            cg_alarm_set(a, m, ts, src, out_hi ? "TEMP_HIGH" : "TEMP_LOW",
                         crit ? SEV_CRITICAL : SEV_WARNING,
                         "%s at %.1f C, has just left the safe %.0f-%.0f C range",
                         label, t, ru->lo_c, ru->hi_c);
        else
            cg_alarm_set(a, m, ts, src, out_hi ? "TEMP_HIGH" : "TEMP_LOW",
                         crit ? SEV_CRITICAL : SEV_WARNING,
                         "%s at %.1f C, outside safe %.0f-%.0f C for %u min%s",
                         label, t, ru->lo_c, ru->hi_c, mins,
                         crit ? " - contents may be damaged" : "");
        cg_alarm_clear(a, m, src, out_hi ? "TEMP_LOW" : "TEMP_HIGH");
        cg_alarm_clear(a, m, src, "TREND");
    } else {
        cg_alarm_clear(a, m, src, "TEMP_HIGH");
        cg_alarm_clear(a, m, src, "TEMP_LOW");

        /* --- early warning: where is the temperature heading? --- */
        if (slope > 0.005f && t >= ru->hi_watch_c) {
            float eta = (ru->hi_c - t) / slope;
            if (eta <= (float)ru->predict_min)
                cg_alarm_set(a, m, ts, src, "TREND", SEV_WARNING,
                             "%s warming %.2f C/min, will pass %.0f C in about %.0f min",
                             label, slope, ru->hi_c, eta);
            else if (eta > (float)ru->predict_min * 1.5f)
                cg_alarm_clear(a, m, src, "TREND");
        } else if (slope < -0.005f && t <= ru->lo_watch_c) {
            float eta = (t - ru->lo_c) / -slope;
            if (eta <= (float)ru->predict_min)
                cg_alarm_set(a, m, ts, src, "TREND", SEV_WARNING,
                             "%s cooling %.2f C/min, will drop below %.0f C in about %.0f min",
                             label, -slope, ru->lo_c, eta);
            else if (eta > (float)ru->predict_min * 1.5f)
                cg_alarm_clear(a, m, src, "TREND");
        } else {
            cg_alarm_clear(a, m, src, "TREND");
        }
    }

    /* --- fridges only: door and cooling failure --- */
    if (dev == DEV_VACCINE_FRIDGE || dev == DEV_BLOOD_FRIDGE) {
        since(&tr->door_since, r->door_open, m);
        if (r->door_open && elapsed(tr->door_since, m) > ru->door_warn_min)
            cg_alarm_set(a, m, ts, src, "DOOR_OPEN", SEV_WARNING,
                         "%s door open for %u min - please close it",
                         label, elapsed(tr->door_since, m));
        else if (!r->door_open)
            cg_alarm_clear(a, m, src, "DOOR_OPEN");

        /* Compressor has been running a while, door shut, yet still warming:
         * the fridge is broken, long before the vaccines are at risk. */
        since(&tr->running_since, r->powered && r->running && !r->door_open, m);
        if (r->running && !r->door_open && elapsed(tr->running_since, m) >= 15 &&
            slope > 0.008f)
            cg_alarm_set(a, m, ts, src, "COOLING_FAULT", SEV_WARNING,
                         "%s compressor running %u min but still warming - call the fridge technician",
                         label, elapsed(tr->running_since, m));
        else if (!r->running || slope < 0.0f)
            cg_alarm_clear(a, m, src, "COOLING_FAULT");
    }
}

static void check_oxygen(cg_brain *b, const cg_frame *f)
{
    cg_alarms *a = b->alarms;
    const cg_reading *r = &f->dev[DEV_OXYGEN];
    const char *src = cg_device_name(DEV_OXYGEN);
    const uint32_t m = f->sim_minute;
    const uint64_t ts = f->t_sampled_ns;

    if (!r->powered) {
        cg_alarm_set(a, m, ts, src, "NO_POWER", SEV_CRITICAL,
                     "Oxygen concentrator has no power - switch patients to cylinder oxygen");
        cg_alarm_clear(a, m, src, "PURITY");
        return;
    }
    cg_alarm_clear(a, m, src, "NO_POWER");

    /* WHO concentrator specifications use 82% as the low-purity alarm point. */
    if (r->o2_purity < 82.0f)
        cg_alarm_set(a, m, ts, src, "PURITY", SEV_CRITICAL,
                     "Oxygen purity %.0f%% (minimum 82%%) - switch patients to cylinder oxygen",
                     r->o2_purity);
    else if (r->o2_purity < 87.0f)
        cg_alarm_set(a, m, ts, src, "PURITY", SEV_WARNING,
                     "Oxygen purity falling: %.0f%% - sieve beds may be failing", r->o2_purity);
    else if (r->o2_purity >= 88.0f)
        cg_alarm_clear(a, m, src, "PURITY");

    if (r->o2_flow_lpm < 0.5f)
        cg_alarm_set(a, m, ts, src, "NO_FLOW", SEV_CRITICAL, "Oxygen concentrator not delivering flow");
    else
        cg_alarm_clear(a, m, src, "NO_FLOW");
}

static void check_power(cg_brain *b, const cg_frame *f, uint32_t changed)
{
    cg_alarms *a = b->alarms;
    const uint32_t m = f->sim_minute;
    const uint64_t ts = f->t_sampled_ns;
    const float soc = f->power.battery_soc * 100.0f;
    int i;

    const int usable = cg_power_grid_usable(&b->power, f);

    if (!f->power.grid_ok)
        cg_alarm_set(a, m, ts, "power", "GRID_LOST", SEV_WARNING,
                     "Grid power lost - running on battery (%.0f%%) and solar (%.0f W)",
                     soc, f->power.solar_w);
    else
        cg_alarm_clear(a, m, "power", "GRID_LOST");

    /* surge protection (the decision itself is in cg_power_decide) */
    if (f->power.grid_ok && b->power.grid_isolated)
        cg_alarm_set(a, m, ts, "power", "SURGE", SEV_CRITICAL,
                     "Power surge on the grid (%.0f V, peak %.0f V) - clinic switched to battery to protect the equipment",
                     f->power.grid_v, b->power.surge_peak_v);
    else
        cg_alarm_clear(a, m, "power", "SURGE");
    if (f->power.grid_ok && !b->power.grid_isolated && f->power.grid_v > b->policy.high_v)
        cg_alarm_set(a, m, ts, "power", "VOLTAGE_HIGH", SEV_WARNING,
                     "Grid voltage high: %.0f V", f->power.grid_v);
    else if (!f->power.grid_ok || f->power.grid_v < b->policy.high_v - 3.0f)
        cg_alarm_clear(a, m, "power", "VOLTAGE_HIGH");

    if (!usable && f->power.battery_soc < 0.15f)
        cg_alarm_set(a, m, ts, "power", "BATTERY_LOW", SEV_CRITICAL,
                     "Battery at %.0f%% - life support and cold chain only", soc);
    else if (!usable && f->power.battery_soc < 0.30f)
        cg_alarm_set(a, m, ts, "power", "BATTERY_LOW", SEV_WARNING,
                     "Battery at %.0f%%", soc);
    else if (usable || f->power.battery_soc > 0.33f)
        cg_alarm_clear(a, m, "power", "BATTERY_LOW");

    for (i = 0; i < CG_NUM_LOADS; i++) {
        if (!(changed & (1u << i)))
            continue;
        cg_alarm_notice(a, m, ts, cg_load_name((cg_load_id)i),
                        b->power.on[i] ? "POWER_ON" : "POWER_OFF",
                        cg_load_specs[i].tier <= TIER_COLD_CHAIN ? SEV_WARNING : SEV_INFO,
                        "%s %s (%s tier): %s",
                        cg_load_label((cg_load_id)i),
                        b->power.on[i] ? "powered" : "switched off",
                        cg_tier_name(cg_load_specs[i].tier), b->power.why[i]);
    }
}

/* Append "name" or "name (N left)" to a comma-separated list. */
static void list_add(char *buf, size_t cap, const char *name, int stock)
{
    size_t len = strlen(buf);
    char item[64];
    if (stock >= 0)
        snprintf(item, sizeof item, "%.40s (%d left)", name, stock);
    else
        snprintf(item, sizeof item, "%.40s", name);
    if (len + strlen(item) + 3 >= cap)
        return;
    if (len)
        strcat(buf, ", ");
    strcat(buf, item);
}

static void check_medicine(cg_brain *b, const cg_frame *f)
{
    cg_alarms *a = b->alarms;
    const uint32_t m = f->sim_minute;
    const uint64_t ts = f->t_sampled_ns;
    cg_med items[CG_MAX_MEDS];
    char frozen[160] = "", heated[160] = "", low[160] = "", out[160] = "";
    char fake[160] = "", expired[160] = "", why[80] = "";
    int i, n, dev;

    if (!b->meds)
        return;
    cg_meds_tick(b->meds, m);
    for (dev = 0; dev < CG_NUM_DEVICES; dev++) {
        const cg_reading *r = &f->dev[dev];
        if (dev == DEV_OXYGEN || dev == DEV_INCUBATOR || !r->sensor_ok)
            continue;
        cg_meds_observe(b->meds, dev, r->temp_c, b->rule[dev].crit_lo_c, b->rule[dev].crit_hi_c);
    }
    cg_meds_snapshot(b->meds, items, &n);
    for (i = 0; i < n; i++) {
        const cg_med *x = &items[i];
        if (x->freeze_exposed)
            list_add(frozen, sizeof frozen, x->name, -1);
        else if (x->heat_exposed)
            list_add(heated, sizeof heated, x->name, -1);
        if (x->stock == 0)
            list_add(out, sizeof out, x->name, -1);
        else if (x->stock <= x->reorder_at)
            list_add(low, sizeof low, x->name, x->stock);
        if (x->failed_packs) {
            list_add(fake, sizeof fake, x->name, -1);
            snprintf(why, sizeof why, "%s", x->failed_reason);
        }
        if (x->expired_units)
            list_add(expired, sizeof expired, x->name, -1);
    }
    if (fake[0])
        cg_alarm_set(a, m, ts, "medicine", "SUSPECT_PACK", SEV_CRITICAL,
                     "Suspect pack set aside: %s (%s) - do not use, keep it for the pharmacist",
                     fake, why);
    else
        cg_alarm_clear(a, m, "medicine", "SUSPECT_PACK");
    if (expired[0])
        cg_alarm_set(a, m, ts, "medicine", "EXPIRED", SEV_WARNING,
                     "Out of date: %s - take them off the shelf", expired);
    else
        cg_alarm_clear(a, m, "medicine", "EXPIRED");
    if (frozen[0])
        cg_alarm_set(a, m, ts, "medicine", "FREEZE_EXPOSED", SEV_CRITICAL,
                     "May have frozen: %s - do the shake test before using them", frozen);
    else
        cg_alarm_clear(a, m, "medicine", "FREEZE_EXPOSED");
    if (heated[0])
        cg_alarm_set(a, m, ts, "medicine", "HEAT_EXPOSED", SEV_CRITICAL,
                     "Got too warm: %s - check them before use", heated);
    else
        cg_alarm_clear(a, m, "medicine", "HEAT_EXPOSED");
    if (out[0])
        cg_alarm_set(a, m, ts, "medicine", "OUT_OF_STOCK", SEV_CRITICAL, "Out of stock: %s", out);
    else
        cg_alarm_clear(a, m, "medicine", "OUT_OF_STOCK");
    if (low[0])
        cg_alarm_set(a, m, ts, "medicine", "LOW_STOCK", SEV_WARNING, "Running low: %s - order more", low);
    else
        cg_alarm_clear(a, m, "medicine", "LOW_STOCK");
}

static int load_for_device(int dev)
{
    switch (dev) {
    case DEV_VACCINE_FRIDGE: return LOAD_VACCINE_FRIDGE;
    case DEV_BLOOD_FRIDGE:   return LOAD_BLOOD_FRIDGE;
    case DEV_INCUBATOR:      return LOAD_INCUBATOR;
    default:                 return LOAD_OXYGEN;
    }
}

void cg_brain_process(cg_brain *b, const cg_frame *f, cg_command *cmd)
{
    uint8_t was_on[CG_NUM_LOADS];
    uint32_t changed;
    int i;

    /* The power readings in this frame reflect LAST tick's command, so
     * that is what each device should currently have. */
    memcpy(was_on, b->power.on, sizeof was_on);

    changed = cg_power_decide(&b->policy, &b->power, f);
    check_power(b, f, changed);

    for (i = 0; i < CG_NUM_DEVICES; i++) {
        if (i == DEV_OXYGEN)
            continue;
        check_temperature(b, i, f, was_on[load_for_device(i)]);
    }
    check_oxygen(b, f);
    check_medicine(b, f);

    memset(cmd, 0, sizeof *cmd);
    cmd->seq = f->seq;
    memcpy(cmd->load_on, b->power.on, sizeof cmd->load_on);
    cmd->grid_connect = (uint8_t)!b->power.grid_isolated;
    b->last = *f;
}

int cg_brain_serve(cg_brain *b, cg_chan *ch)
{
    cg_msg msg;
    cg_command cmd;

    for (;;) {
        cg_rcvid rcvid = cg_receive(ch, &msg, sizeof msg);
        if (rcvid < 0)
            return -1;
        if (msg.type == CG_MSG_QUIT) {
            memset(&cmd, 0, sizeof cmd);
            cg_reply(ch, rcvid, &cmd, sizeof cmd);
            return 0;
        }
        if (msg.type != CG_MSG_FRAME) {
            memset(&cmd, 0, sizeof cmd);
            cg_reply(ch, rcvid, &cmd, sizeof cmd);
            continue;
        }

        cg_brain_process(b, &msg.frame, &cmd);
        {
            uint64_t lat = cg_now_ns() - msg.frame.t_sampled_ns;
            b->frames++;
            b->lat_sum_ns += lat;
            if (lat < b->lat_min_ns) b->lat_min_ns = lat;
            if (lat > b->lat_max_ns) b->lat_max_ns = lat;
        }
        cg_reply(ch, rcvid, &cmd, sizeof cmd);
        if (b->hook)
            b->hook(b->hook_ctx, b, &msg.frame, &cmd);
    }
}
