/* SPDX-License-Identifier: MIT */
#include "cg_status.h"
#include "cg_power.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEG "\xc2\xb0" "C"   /* degree sign + C, UTF-8 */

/* ------------------------------------------------------------------ */
/* string buffer                                                        */

void cg_sb_init(cg_sb *sb) { memset(sb, 0, sizeof *sb); }

void cg_sb_free(cg_sb *sb)
{
    free(sb->buf);
    memset(sb, 0, sizeof *sb);
}

void cg_sb_reset(cg_sb *sb)
{
    sb->len = 0;
    if (sb->buf)
        sb->buf[0] = '\0';
}

static int grow(cg_sb *sb, size_t extra)
{
    size_t need = sb->len + extra + 1;
    char *nb;
    if (sb->oom)
        return -1;
    if (need <= sb->cap)
        return 0;
    {
        size_t cap = sb->cap ? sb->cap : 1024;
        while (cap < need)
            cap *= 2;
        nb = realloc(sb->buf, cap);
        if (!nb) {
            sb->oom = 1;
            return -1;
        }
        sb->buf = nb;
        sb->cap = cap;
    }
    return 0;
}

void cg_sb_add(cg_sb *sb, const char *s)
{
    size_t n = strlen(s);
    if (grow(sb, n) != 0)
        return;
    memcpy(sb->buf + sb->len, s, n + 1);
    sb->len += n;
}

void cg_sb_printf(cg_sb *sb, const char *fmt, ...)
{
    va_list ap;
    int n;
    char small[256];
    va_start(ap, fmt);
    n = vsnprintf(small, sizeof small, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    if ((size_t)n < sizeof small) {
        cg_sb_add(sb, small);
        return;
    }
    if (grow(sb, (size_t)n) != 0)
        return;
    va_start(ap, fmt);
    vsnprintf(sb->buf + sb->len, (size_t)n + 1, fmt, ap);
    va_end(ap);
    sb->len += (size_t)n;
}

void cg_sb_json_str(cg_sb *sb, const char *s)
{
    const unsigned char *p;
    if (!s) {
        cg_sb_add(sb, "null");
        return;
    }
    cg_sb_add(sb, "\"");
    for (p = (const unsigned char *)s; *p; p++) {
        char tmp[8];
        switch (*p) {
        case '"':  cg_sb_add(sb, "\\\""); break;
        case '\\': cg_sb_add(sb, "\\\\"); break;
        case '\n': cg_sb_add(sb, "\\n"); break;
        case '\r': cg_sb_add(sb, "\\r"); break;
        case '\t': cg_sb_add(sb, "\\t"); break;
        default:
            if (*p < 0x20) {
                snprintf(tmp, sizeof tmp, "\\u%04x", *p);
                cg_sb_add(sb, tmp);
            } else {
                tmp[0] = (char)*p;
                tmp[1] = '\0';
                cg_sb_add(sb, tmp);
            }
        }
    }
    cg_sb_add(sb, "\"");
}

void cg_sb_json_num(cg_sb *sb, double v, int decimals)
{
    if (isnan(v) || isinf(v))
        cg_sb_add(sb, "null");
    else
        cg_sb_printf(sb, "%.*f", decimals, v);
}

static void json_bool(cg_sb *sb, int v) { cg_sb_add(sb, v ? "true" : "false"); }

/* ------------------------------------------------------------------ */
/* event log                                                            */

void cg_evlog_init(cg_evlog *l)
{
    memset(l, 0, sizeof *l);
    pthread_mutex_init(&l->lock, NULL);
    l->next_id = 1;
}

uint32_t cg_evlog_add(cg_evlog *l, uint32_t sim_minute, const char *kind,
                      const char *severity, const char *text)
{
    cg_event *e;
    uint32_t id;
    pthread_mutex_lock(&l->lock);
    id = l->next_id++;
    e = &l->ev[id % CG_EVLOG_SIZE];
    e->id = id;
    e->sim_minute = sim_minute;
    snprintf(e->kind, sizeof e->kind, "%s", kind);
    snprintf(e->severity, sizeof e->severity, "%s", severity ? severity : "INFO");
    snprintf(e->text, sizeof e->text, "%s", text);
    pthread_mutex_unlock(&l->lock);
    return id;
}

uint32_t cg_evlog_last_id(cg_evlog *l)
{
    uint32_t id;
    pthread_mutex_lock(&l->lock);
    id = l->next_id - 1;
    pthread_mutex_unlock(&l->lock);
    return id;
}

/* ------------------------------------------------------------------ */
/* lifelines and plain words                                            */

static const char *const life_keys[CG_NUM_LIFELINES] = {
    "power", "oxygen", "cold_chain", "medicine"
};
static const char *const life_labels[CG_NUM_LIFELINES] = {
    "Power", "Oxygen & newborn", "Cold chain", "Medicine"
};

const char *cg_lifeline_key(cg_lifeline_id id)
{ return (unsigned)id < CG_NUM_LIFELINES ? life_keys[id] : "?"; }
const char *cg_lifeline_label(cg_lifeline_id id)
{ return (unsigned)id < CG_NUM_LIFELINES ? life_labels[id] : "?"; }

const char *cg_level_name(cg_level l)
{
    switch (l) {
    case CG_GREEN: return "green";
    case CG_AMBER: return "amber";
    case CG_RED:   return "red";
    }
    return "?";
}

int cg_lifeline_of_source(const char *src)
{
    if (!strcmp(src, "power"))
        return CG_LIFE_POWER;
    if (!strcmp(src, "oxygen") || !strcmp(src, "incubator"))
        return CG_LIFE_OXYGEN;
    if (!strcmp(src, "vaccine_fridge") || !strcmp(src, "blood_fridge"))
        return CG_LIFE_COLD_CHAIN;
    if (!strcmp(src, "medicine"))
        return CG_LIFE_MEDICINE;
    return -1;
}

static const char *fridge_name(const char *src)
{
    return !strcmp(src, "blood_fridge") ? "Blood fridge" : "Vaccine fridge";
}

void cg_plain_message(const char *src, const char *code, cg_severity sev,
                      const char *text, char *out, size_t len)
{
    int fridge = !strcmp(src, "vaccine_fridge") || !strcmp(src, "blood_fridge");
    int incub = !strcmp(src, "incubator");
    int crit = sev == SEV_CRITICAL;

    if (fridge) {
        const char *f = fridge_name(src);
        if (!strcmp(code, "TEMP_LOW"))
            snprintf(out, len, "%s too cold - check the thermostat now", f);
        else if (!strcmp(code, "TEMP_HIGH"))
            snprintf(out, len, "%s too warm - keep the door shut and check its power", f);
        else if (!strcmp(code, "TREND") && strstr(text, "cooling"))
            snprintf(out, len, "%s getting too cold - check the thermostat", f);
        else if (!strcmp(code, "TREND"))
            snprintf(out, len, "%s warming up - check the door and the power", f);
        else if (!strcmp(code, "DOOR_OPEN"))
            snprintf(out, len, "%s door is open - please close it", f);
        else if (!strcmp(code, "COOLING_FAULT"))
            snprintf(out, len, "%s is not cooling - call the fridge technician", f);
        else if (!strcmp(code, "SENSOR_FAULT") || !strcmp(code, "SENSOR_STUCK"))
            snprintf(out, len, "%s thermometer not working - check the temperature by hand", f);
        else if (!strcmp(code, "NO_POWER"))
            snprintf(out, len, "%s has no power - check the plug and the switch", f);
        else
            snprintf(out, len, "%s", text);
        return;
    }
    if (incub) {
        if (!strcmp(code, "TEMP_LOW") || (!strcmp(code, "TREND") && strstr(text, "cooling")))
            snprintf(out, len, "Incubator too cold - keep the baby warm and check the incubator now");
        else if (!strcmp(code, "TEMP_HIGH") || !strcmp(code, "TREND"))
            snprintf(out, len, "Incubator too hot - check the baby and the setting now");
        else if (!strcmp(code, "SENSOR_FAULT") || !strcmp(code, "SENSOR_STUCK"))
            snprintf(out, len, "Incubator thermometer not working - check the baby by hand");
        else if (!strcmp(code, "NO_POWER"))
            snprintf(out, len, "Incubator has no power - keep the baby warm, skin to skin");
        else
            snprintf(out, len, "%s", text);
        return;
    }
    if (!strcmp(src, "oxygen")) {
        if (!strcmp(code, "PURITY") && crit)
            snprintf(out, len, "Oxygen too weak - switch patients to cylinder oxygen now");
        else if (!strcmp(code, "PURITY"))
            snprintf(out, len, "Oxygen getting weak - call the technician");
        else
            snprintf(out, len, "Oxygen machine stopped - switch patients to cylinder oxygen now");
        return;
    }
    if (!strcmp(src, "power")) {
        if (!strcmp(code, "GRID_LOST"))
            snprintf(out, len, "Mains power is off - running on battery");
        else if (!strcmp(code, "SURGE"))
            snprintf(out, len, "Power surge on the mains - running on battery to protect the machines");
        else if (!strcmp(code, "VOLTAGE_HIGH"))
            snprintf(out, len, "Mains voltage is high - being watched");
        else if (!strcmp(code, "BATTERY_LOW") && crit)
            snprintf(out, len, "Battery very low - only oxygen, incubator and fridges are on");
        else if (!strcmp(code, "BATTERY_LOW"))
            snprintf(out, len, "Battery getting low - some lights and machines are off");
        else
            snprintf(out, len, "%s", text);
        return;
    }
    if (!strcmp(src, "medicine")) {
        if (!strcmp(code, "FREEZE_EXPOSED"))
            snprintf(out, len, "Vaccines may have frozen - do the shake test before using them");
        else if (!strcmp(code, "HEAT_EXPOSED"))
            snprintf(out, len, "Medicines got too warm - check them before use");
        else if (!strcmp(code, "SUSPECT_PACK"))
            snprintf(out, len, "A medicine pack failed the authenticity check - keep it aside, don't use it");
        else if (!strcmp(code, "EXPIRED"))
            snprintf(out, len, "Some medicine is out of date - take it off the shelf");
        else
            snprintf(out, len, "%s", text);   /* stock text is already plain */
        return;
    }
    snprintf(out, len, "%s", text);
}

static void green_message(cg_lifeline_id id, const cg_brain *b, const cg_frame *f,
                          char *out, size_t len)
{
    switch (id) {
    case CG_LIFE_POWER:
        if (cg_power_grid_usable(&b->power, f))
            snprintf(out, len, "Mains power on - battery %.0f%%", f->power.battery_soc * 100.0f);
        else
            snprintf(out, len, "On battery %.0f%% - lasts about %.0f hours",
                     f->power.battery_soc * 100.0f,
                     b->power.runtime_h > 99.0f ? 99.0f : b->power.runtime_h);
        break;
    case CG_LIFE_OXYGEN:
        snprintf(out, len, "Oxygen %.0f%% - incubator %.1f " DEG, f->dev[DEV_OXYGEN].o2_purity,
                 f->dev[DEV_INCUBATOR].temp_c);
        break;
    case CG_LIFE_COLD_CHAIN:
        snprintf(out, len, "Vaccines %.1f " DEG ", blood %.1f " DEG " - safe",
                 f->dev[DEV_VACCINE_FRIDGE].temp_c, f->dev[DEV_BLOOD_FRIDGE].temp_c);
        break;
    default:
        snprintf(out, len, "Medicines stored safely - stock is fine");
        break;
    }
}

void cg_lifelines_eval(const cg_brain *b, const cg_frame *f, cg_lifeline out[CG_NUM_LIFELINES])
{
    const cg_alarm *top[CG_NUM_LIFELINES] = { 0 };
    int i;

    memset(out, 0, sizeof(cg_lifeline) * CG_NUM_LIFELINES);
    for (i = 0; i < CG_MAX_ALARMS; i++) {
        const cg_alarm *al = &b->alarms->alarms[i];
        int li;
        if (!al->active || al->sev == SEV_INFO)
            continue;
        li = cg_lifeline_of_source(al->source);
        if (li < 0)
            continue;
        out[li].alarms++;
        /* most severe first; among equals the unacknowledged, then the newest */
        if (!top[li] || al->sev > top[li]->sev ||
            (al->sev == top[li]->sev && top[li]->acked && !al->acked) ||
            (al->sev == top[li]->sev && top[li]->acked == al->acked &&
             al->raised_minute > top[li]->raised_minute))
            top[li] = al;
    }
    for (i = 0; i < CG_NUM_LIFELINES; i++) {
        cg_lifeline *l = &out[i];
        if (!top[i]) {
            l->level = CG_GREEN;
            green_message((cg_lifeline_id)i, b, f, l->message, sizeof l->message);
            continue;
        }
        l->level = top[i]->sev == SEV_CRITICAL ? CG_RED : CG_AMBER;
        cg_plain_message(top[i]->source, top[i]->code, top[i]->sev, top[i]->text,
                         l->message, sizeof l->message);
        snprintf(l->detail, sizeof l->detail, "%s", top[i]->text);
        snprintf(l->source, sizeof l->source, "%s", top[i]->source);
        snprintf(l->code, sizeof l->code, "%s", top[i]->code);
        l->acked = top[i]->acked;
    }

    /* A fridge that is too warm puts the medicines inside it at risk, so the
     * medicine lifeline takes the same level and says why: one severity on
     * every screen. */
    if (b->meds) {
        static cg_med items[CG_MAX_MEDS];
        static pthread_mutex_t snap_lock = PTHREAD_MUTEX_INITIALIZER;
        int n = 0, k, dev;
        pthread_mutex_lock(&snap_lock);
        cg_meds_snapshot(b->meds, items, &n);
        for (dev = 0; dev < 2; dev++) {
            const char *src = dev ? "blood_fridge" : "vaccine_fridge";
            int devid = dev ? DEV_BLOOD_FRIDGE : DEV_VACCINE_FRIDGE, held = 0;
            const cg_alarm *hot = NULL;
            cg_level lv;
            for (k = 0; k < n; k++)
                if (items[k].store == devid && items[k].stock > 0) held = 1;
            for (k = 0; held && k < CG_MAX_ALARMS; k++) {
                const cg_alarm *al = &b->alarms->alarms[k];
                if (al->active && al->sev != SEV_INFO && !strcmp(al->source, src) && !strcmp(al->code, "TEMP_HIGH") &&
                    (!hot || al->sev > hot->sev))
                    hot = al;
            }
            if (!hot)
                continue;
            lv = hot->sev == SEV_CRITICAL ? CG_RED : CG_AMBER;
            if (lv <= out[CG_LIFE_MEDICINE].level)
                continue;
            out[CG_LIFE_MEDICINE].level = lv;
            snprintf(out[CG_LIFE_MEDICINE].message, sizeof out[CG_LIFE_MEDICINE].message,
                     "Medicines at risk - %s too warm", dev ? "blood fridge" : "vaccine fridge");
            snprintf(out[CG_LIFE_MEDICINE].detail, sizeof out[CG_LIFE_MEDICINE].detail, "%s", hot->text);
            snprintf(out[CG_LIFE_MEDICINE].source, sizeof out[CG_LIFE_MEDICINE].source, "%s", src);
            snprintf(out[CG_LIFE_MEDICINE].code, sizeof out[CG_LIFE_MEDICINE].code, "TEMP_HIGH");
            out[CG_LIFE_MEDICINE].acked = hot->acked;
        }
        pthread_mutex_unlock(&snap_lock);
    }
}

/* ------------------------------------------------------------------ */
/* the document                                                         */

static void clock_of(uint32_t start, uint32_t minute, char *buf, size_t len)
{
    uint32_t m = (start + minute) % 1440u;
    snprintf(buf, len, "%02u:%02u", m / 60u, m % 60u);
}

static void load_watts(const cg_frame *f, int i, float *w)
{
    const cg_load_spec *ls = &cg_load_specs[i];
    if (ls->device >= 0 && ls->device != DEV_OXYGEN)
        *w = f->dev[ls->device].running ? ls->run_w : ls->avg_w * 0.2f;
    else
        *w = ls->avg_w;
}

void cg_status_json(cg_sb *sb, const cg_status_in *in)
{
    static const float safe[CG_NUM_DEVICES][2] = {
        { 2.0f, 8.0f }, { 2.0f, 6.0f }, { 36.0f, 37.5f }, { 87.0f, 100.0f }
    };
    const cg_frame *f = in->frame;
    const cg_brain *b = in->brain;
    const cg_power_state *ps = &b->power;
    cg_lifeline life[CG_NUM_LIFELINES];
    char clk[8];
    int i, first;
    int usable = cg_power_grid_usable(ps, f);

    cg_sb_reset(sb);
    clock_of(in->start_of_day, f->sim_minute, clk, sizeof clk);

    cg_sb_add(sb, "{\"schema\":\"clinic-guardian.status.v1\",\"simulated\":true");
    cg_sb_add(sb, ",\"clinic\":{\"id\":");
    cg_sb_json_str(sb, in->clinic_id);
    cg_sb_add(sb, ",\"name\":");
    cg_sb_json_str(sb, in->clinic_name);
    cg_sb_add(sb, "},\"scenario\":");
    cg_sb_json_str(sb, in->scenario);
    cg_sb_add(sb, ",\"version\":");
    cg_sb_json_str(sb, in->version);
    cg_sb_add(sb, ",\"ipc\":");
    cg_sb_json_str(sb, in->ipc);
    cg_sb_add(sb, ",\"rt_brain\":");
    json_bool(sb, in->rt_brain);
    cg_sb_printf(sb, ",\"sim_minute\":%u,\"clock\":\"%s\",\"start_of_day\":%u,\"duration_min\":%u,"
                 "\"finished\":%s,\"uptime_s\":%.1f",
                 f->sim_minute, clk, in->start_of_day, in->duration_min,
                 in->finished ? "true" : "false", in->uptime_s);

    /* power */
    cg_sb_add(sb, ",\"power\":{\"grid_ok\":");
    json_bool(sb, f->power.grid_ok);
    cg_sb_add(sb, ",\"grid_v\":");
    cg_sb_json_num(sb, f->power.grid_v, 0);
    cg_sb_add(sb, ",\"grid_connected\":");
    json_bool(sb, usable);
    cg_sb_add(sb, ",\"isolated\":");
    json_bool(sb, f->power.grid_ok && ps->grid_isolated);
    cg_sb_printf(sb, ",\"source\":\"%s\"", usable ? "grid" : f->power.battery_wh > 0.0f ? "battery" : "none");
    cg_sb_printf(sb, ",\"battery_soc\":%.3f,\"battery_wh\":%.0f,\"battery_capacity_wh\":%.0f,"
                 "\"solar_w\":%.0f,\"load_w\":%.0f,\"runtime_h\":",
                 f->power.battery_soc, f->power.battery_wh, in->battery_capacity_wh,
                 f->power.solar_w, f->power.load_w);
    if (usable || ps->runtime_h > 999.0f)
        cg_sb_add(sb, "null");
    else
        cg_sb_json_num(sb, ps->runtime_h, 1);
    cg_sb_add(sb, "}");

    /* loads */
    cg_sb_add(sb, ",\"loads\":[");
    for (i = 0; i < CG_NUM_LOADS; i++) {
        float w;
        load_watts(f, i, &w);
        cg_sb_printf(sb, "%s{\"id\":\"%s\",\"label\":", i ? "," : "", cg_load_name((cg_load_id)i));
        cg_sb_json_str(sb, cg_load_label((cg_load_id)i));
        cg_sb_printf(sb, ",\"tier\":\"%s\",\"tier_n\":%d,\"on\":%s,\"coasting\":%s,\"watts\":%.0f,\"why\":",
                     cg_tier_name(cg_load_specs[i].tier), (int)cg_load_specs[i].tier,
                     ps->on[i] ? "true" : "false", ps->coasting[i] ? "true" : "false",
                     ps->on[i] ? w : 0.0f);
        cg_sb_json_str(sb, ps->why[i]);
        cg_sb_add(sb, "}");
    }
    cg_sb_add(sb, "]");

    /* devices */
    cg_sb_add(sb, ",\"devices\":[");
    for (i = 0; i < CG_NUM_DEVICES; i++) {
        const cg_reading *r = &f->dev[i];
        cg_sb_printf(sb, "%s{\"id\":\"%s\",\"label\":", i ? "," : "", cg_device_name((cg_device_id)i));
        cg_sb_json_str(sb, cg_device_label((cg_device_id)i));
        cg_sb_add(sb, ",\"temp_c\":");
        cg_sb_json_num(sb, (i == DEV_OXYGEN || !r->sensor_ok) ? NAN : r->temp_c, 2);
        if (i == DEV_OXYGEN) {
            cg_sb_add(sb, ",\"o2_purity\":");
            cg_sb_json_num(sb, r->o2_purity, 1);
            cg_sb_add(sb, ",\"flow_lpm\":");
            cg_sb_json_num(sb, r->o2_flow_lpm, 1);
        }
        cg_sb_printf(sb, ",\"powered\":%s,\"running\":%s,\"door_open\":%s,\"sensor_ok\":%s,"
                     "\"safe_lo\":%.1f,\"safe_hi\":%.1f}",
                     r->powered ? "true" : "false", r->running ? "true" : "false",
                     r->door_open ? "true" : "false", r->sensor_ok ? "true" : "false",
                     safe[i][0], safe[i][1]);
    }
    cg_sb_add(sb, "]");

    /* lifelines */
    cg_lifelines_eval(b, f, life);
    cg_sb_add(sb, ",\"lifelines\":[");
    for (i = 0; i < CG_NUM_LIFELINES; i++) {
        cg_sb_printf(sb, "%s{\"key\":\"%s\",\"label\":", i ? "," : "", cg_lifeline_key((cg_lifeline_id)i));
        cg_sb_json_str(sb, cg_lifeline_label((cg_lifeline_id)i));
        cg_sb_printf(sb, ",\"level\":\"%s\",\"message\":", cg_level_name(life[i].level));
        cg_sb_json_str(sb, life[i].message);
        cg_sb_add(sb, ",\"detail\":");
        cg_sb_json_str(sb, life[i].detail);
        cg_sb_add(sb, ",\"source\":");
        cg_sb_json_str(sb, life[i].source);
        cg_sb_add(sb, ",\"code\":");
        cg_sb_json_str(sb, life[i].code);
        cg_sb_printf(sb, ",\"acked\":%s,\"alarms\":%d}", life[i].acked ? "true" : "false", life[i].alarms);
    }
    cg_sb_add(sb, "]");

    /* active alarms, most severe first */
    cg_sb_add(sb, ",\"alarms\":[");
    first = 1;
    {
        int sev;
        for (sev = SEV_CRITICAL; sev >= SEV_WARNING; sev--) {
            for (i = 0; i < CG_MAX_ALARMS; i++) {
                const cg_alarm *al = &b->alarms->alarms[i];
                char plain[160];
                if (!al->active || (int)al->sev != sev)
                    continue;
                cg_plain_message(al->source, al->code, al->sev, al->text, plain, sizeof plain);
                cg_sb_add(sb, first ? "{\"source\":" : ",{\"source\":");
                first = 0;
                cg_sb_json_str(sb, al->source);
                cg_sb_add(sb, ",\"code\":");
                cg_sb_json_str(sb, al->code);
                cg_sb_printf(sb, ",\"severity\":\"%s\",\"since_minute\":%u,\"lifeline\":\"%s\",\"acked\":%s,\"message\":",
                             cg_severity_name(al->sev), al->raised_minute,
                             cg_lifeline_of_source(al->source) >= 0
                                 ? cg_lifeline_key((cg_lifeline_id)cg_lifeline_of_source(al->source)) : "other",
                             al->acked ? "true" : "false");
                cg_sb_json_str(sb, plain);
                cg_sb_add(sb, ",\"text\":");
                cg_sb_json_str(sb, al->text);
                cg_sb_add(sb, "}");
            }
        }
    }
    cg_sb_add(sb, "]");

    /* medicine store */
    cg_sb_add(sb, ",\"medicine\":[");
    if (in->meds) {
        cg_med items[CG_MAX_MEDS];
        int n, j;
        cg_meds_snapshot(in->meds, items, &n);
        for (i = 0; i < n; i++) {
            const cg_med *x = &items[i];
            cg_sb_add(sb, i ? ",{\"name\":" : "{\"name\":");
            cg_sb_json_str(sb, x->name);
            cg_sb_add(sb, ",\"use\":");
            cg_sb_json_str(sb, x->use);
            cg_sb_add(sb, ",\"unit\":");
            cg_sb_json_str(sb, x->unit);
            cg_sb_printf(sb, ",\"gtin\":\"%s\",\"pack_size\":%d", x->gtin, x->pack_size);
            cg_sb_printf(sb, ",\"stock\":%d,\"reorder_at\":%d,\"full_at\":%d,\"store\":\"%s\",\"freeze_exposed\":%s,\"heat_exposed\":%s",
                         x->stock, x->reorder_at, x->full_at,
                         x->store >= 0 ? cg_device_name((cg_device_id)x->store) : "shelf",
                         x->freeze_exposed ? "true" : "false",
                         x->heat_exposed ? "true" : "false");
            cg_sb_add(sb, ",\"lots\":[");
            for (j = 0; j < x->nlots; j++) {
                char date[12];
                cg_day_str(x->lots[j].expiry_day, date, sizeof date);
                cg_sb_add(sb, j ? ",{\"lot\":" : "{\"lot\":");
                cg_sb_json_str(sb, x->lots[j].lot);
                cg_sb_printf(sb, ",\"qty\":%d,\"expires\":\"%s\",\"days_left\":%d}",
                             x->lots[j].qty, date, x->lots[j].expiry_day - in->meds->today);
            }
            cg_sb_printf(sb, "],\"used\":%d,\"expired_units\":%d,\"failed_packs\":%d,\"failed_reason\":",
                         x->used_total, x->expired_units, x->failed_packs);
            cg_sb_json_str(sb, x->failed_reason);
            cg_sb_add(sb, "}");
        }
    }
    cg_sb_add(sb, "]");
    if (in->meds) {
        cg_scan sc[CG_MAX_SCANS];
        unsigned total, failed;
        int ns, notes;
        char date[12];
        cg_meds_scans(in->meds, sc, &ns, &total, &failed, &notes);
        cg_day_str(in->meds->today, date, sizeof date);
        cg_sb_printf(sb, ",\"store\":{\"date\":\"%s\",\"scans\":%u,\"scans_failed\":%u,\"notes\":%d,\"recent_scans\":[",
                     date, total, failed, notes);
        for (i = 0; i < ns; i++) {
            cg_sb_printf(sb, "%s{\"minute\":%u,\"item\":", i ? "," : "", sc[i].sim_minute);
            cg_sb_json_str(sb, sc[i].item);
            cg_sb_add(sb, ",\"lot\":");
            cg_sb_json_str(sb, sc[i].lot);
            cg_sb_add(sb, ",\"serial\":");
            cg_sb_json_str(sb, sc[i].serial);
            cg_sb_printf(sb, ",\"result\":\"%s\",\"text\":", cg_pack_result_code(sc[i].result));
            cg_sb_json_str(sb, cg_pack_result_text(sc[i].result));
            cg_sb_add(sb, "}");
        }
        cg_sb_add(sb, "]}");
    }

    /* alarm service (separate process under a supervisor) */
    cg_sb_add(sb, ",\"alarm_service\":");
    if (in->svc && in->svc->present) {
        const cg_service_status *s = in->svc;
        cg_sb_printf(sb, "{\"present\":true,\"alive\":%s,\"pid\":%ld,\"restarts\":%u,\"last_restart_ms\":",
                     s->alive ? "true" : "false", s->pid, s->restarts);
        cg_sb_json_num(sb, s->restarts ? s->last_restart_ms : NAN, 3);
        cg_sb_printf(sb, ",\"resent\":%u,\"delivered\":%u,\"pending\":%u,\"note\":",
                     s->resent, s->delivered, s->pending);
        cg_sb_json_str(sb, s->note);
        cg_sb_add(sb, "}");
    } else {
        cg_sb_add(sb, "{\"present\":false,\"note\":");
        cg_sb_json_str(sb, in->svc ? in->svc->note : "not configured");
        cg_sb_add(sb, "}");
    }

    /* tamper-proof log */
    cg_sb_printf(sb, ",\"ledger\":{\"entries\":%llu,\"seal\":\"HMAC-SHA256 hash chain\",\"head\":",
                 (unsigned long long)in->ledger_entries);
    cg_sb_json_str(sb, in->ledger_head);
    cg_sb_add(sb, ",\"path\":");
    cg_sb_json_str(sb, in->ledger_path);
    cg_sb_add(sb, "}");

    /* alarm latency measured in this run */
    {
        const cg_alarms *a = b->alarms;
        cg_sb_printf(sb, ",\"alarm_latency_us\":{\"count\":%llu", (unsigned long long)a->lat_count);
        if (a->lat_count)
            cg_sb_printf(sb, ",\"min\":%.1f,\"avg\":%.1f,\"max\":%.1f",
                         (double)a->lat_min_ns / 1000.0,
                         (double)a->lat_sum_ns / (double)a->lat_count / 1000.0,
                         (double)a->lat_max_ns / 1000.0);
        cg_sb_add(sb, "}");
    }

    /* the story so far */
    cg_sb_add(sb, ",\"events\":[");
    if (in->log) {
        cg_evlog *l = in->log;
        uint32_t last, id, from;
        first = 1;
        pthread_mutex_lock(&l->lock);
        last = l->next_id - 1;
        from = last > CG_EVLOG_SIZE ? last - CG_EVLOG_SIZE + 1 : 1;
        if (from <= in->events_after)
            from = in->events_after + 1;
        for (id = from; id <= last; id++) {
            const cg_event *e = &l->ev[id % CG_EVLOG_SIZE];
            char eclk[8];
            if (e->id != id)
                continue;
            clock_of(in->start_of_day, e->sim_minute, eclk, sizeof eclk);
            cg_sb_printf(sb, "%s{\"id\":%u,\"minute\":%u,\"clock\":\"%s\",\"kind\":\"%s\",\"severity\":\"%s\",\"text\":",
                         first ? "" : ",", e->id, e->sim_minute, eclk, e->kind, e->severity);
            cg_sb_json_str(sb, e->text);
            cg_sb_add(sb, "}");
            first = 0;
        }
        pthread_mutex_unlock(&l->lock);
    }
    cg_sb_add(sb, "]}");
}
