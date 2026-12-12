/* SPDX-License-Identifier: MIT */
#include "cg_power.h"
#include <stdio.h>
#include <string.h>

const cg_load_spec cg_load_specs[CG_NUM_LOADS] = {
    /* LOAD_GUARDIAN        */ { TIER_LIFE_SUPPORT,   15.0f,  15.0f, -1 },
    /* LOAD_OXYGEN          */ { TIER_LIFE_SUPPORT,  320.0f, 320.0f, DEV_OXYGEN },
    /* LOAD_INCUBATOR       */ { TIER_LIFE_SUPPORT,  300.0f, 150.0f, DEV_INCUBATOR },
    /* LOAD_VACCINE_FRIDGE  */ { TIER_COLD_CHAIN,    100.0f,  45.0f, DEV_VACCINE_FRIDGE },
    /* LOAD_BLOOD_FRIDGE    */ { TIER_COLD_CHAIN,    150.0f,  70.0f, DEV_BLOOD_FRIDGE },
    /* LOAD_DELIVERY_LIGHTS */ { TIER_CLINICAL,       80.0f,  80.0f, -1 },
    /* LOAD_STERILIZER      */ { TIER_SUPPORT,      1500.0f, 250.0f, -1 },
    /* LOAD_OFFICE          */ { TIER_SUPPORT,       120.0f, 120.0f, -1 },
    /* LOAD_COOLING         */ { TIER_COMFORT,       400.0f, 300.0f, -1 },
};

void cg_power_policy_default(cg_power_policy *p)
{
    memset(p, 0, sizeof *p);
    p->autonomy_target_h = 12.0f;
    p->inverter_max_w = 2000.0f;
    p->reserve_soc = 0.20f;
    p->readd_margin = 1.25f;
    /* Vaccine fridge: safe 2-8 C. Coast only while at or below 5.5 C,
     * power again at 6.5 C, well before the 8 C limit. */
    p->coast_below_c[DEV_VACCINE_FRIDGE] = 5.5f;
    p->resume_at_c[DEV_VACCINE_FRIDGE] = 6.5f;
    /* Blood fridge: safe 2-6 C. */
    p->coast_below_c[DEV_BLOOD_FRIDGE] = 4.0f;
    p->resume_at_c[DEV_BLOOD_FRIDGE] = 4.8f;
    /* 230 V supply: +10% (253 V) is the usual upper limit; well above that
     * is a surge that can destroy a compressor or a concentrator. */
    p->surge_v = 270.0f;
    p->high_v = 253.0f;
    p->reconnect_min = 5;
}

int cg_power_grid_usable(const cg_power_state *st, const cg_frame *f)
{
    return f->power.grid_ok && !st->grid_isolated;
}

/* Surge protection. grid_v == 0 with the grid present means "not measured"
 * (older frames, tests) and is treated as normal. */
static void surge_guard(const cg_power_policy *p, cg_power_state *st,
                        const cg_frame *f)
{
    const float v = f->power.grid_v;
    const uint32_t m = f->sim_minute;
    if (!f->power.grid_ok) {
        st->grid_calm_since = 0;
        return;            /* nothing to isolate from; stay as we were */
    }
    if (v > p->surge_v) {
        if (!st->grid_isolated)
            st->surge_peak_v = 0.0f;
        st->grid_isolated = 1;
        st->grid_calm_since = 0;
        if (v > st->surge_peak_v)
            st->surge_peak_v = v;
        return;
    }
    if (v > p->high_v) {
        st->grid_calm_since = 0;
        return;
    }
    if (!st->grid_calm_since)
        st->grid_calm_since = m + 1;
    if (st->grid_isolated && m + 1 - st->grid_calm_since >= p->reconnect_min)
        st->grid_isolated = 0;
}

void cg_power_state_init(cg_power_state *s)
{
    int i;
    memset(s, 0, sizeof *s);
    for (i = 0; i < CG_NUM_LOADS; i++)
        s->on[i] = 1;
}

float cg_power_runtime_h(float battery_wh, float avg_load_w, float solar_w)
{
    float net = avg_load_w - solar_w;
    if (net <= 1.0f)
        return 9999.0f;
    return battery_wh / net;
}

static void set(cg_power_state *st, uint8_t *next, int i, int on,
                const char *why)
{
    next[i] = (uint8_t)on;
    if (st->on[i] != on || !st->initialised)
        snprintf(st->why[i], sizeof st->why[i], "%s", why);
}

uint32_t cg_power_decide(const cg_power_policy *p, cg_power_state *st,
                         const cg_frame *f)
{
    uint8_t next[CG_NUM_LOADS];
    float sum_run = 0.0f, sum_avg = 0.0f;
    const float solar = f->power.solar_w;
    const float batt = f->power.battery_wh;
    const int at_reserve = f->power.battery_soc <= p->reserve_soc;
    uint32_t changed = 0;
    int tier, i;

    surge_guard(p, st, f);

    if (cg_power_grid_usable(st, f)) {
        for (i = 0; i < CG_NUM_LOADS; i++) {
            set(st, next, i, 1, "grid power available");
            st->coasting[i] = 0;
        }
        st->runtime_h = 9999.0f;
        goto done;
    }

    for (tier = TIER_LIFE_SUPPORT; tier <= TIER_COMFORT; tier++) {
        for (i = 0; i < CG_NUM_LOADS; i++) {
            const cg_load_spec *ls = &cg_load_specs[i];
            if ((int)ls->tier != tier)
                continue;

            if (tier == TIER_LIFE_SUPPORT) {
                set(st, next, i, 1, "life support: always powered");
            } else if (tier == TIER_COLD_CHAIN) {
                int dev = ls->device;
                const cg_reading *r = &f->dev[dev];
                int can_coast = at_reserve && r->sensor_ok && !r->door_open &&
                                r->temp_c <= p->coast_below_c[dev];
                if (st->coasting[i]) {
                    /* keep coasting until it warms to the resume point */
                    if (!at_reserve || !r->sensor_ok || r->door_open ||
                        r->temp_c >= p->resume_at_c[dev]) {
                        st->coasting[i] = 0;
                        set(st, next, i, 1, "cold chain: back on before the safe limit");
                    } else {
                        set(st, next, i, 0, "cold chain: coasting on its own cold");
                    }
                } else if (can_coast) {
                    st->coasting[i] = 1;
                    set(st, next, i, 0, "battery at reserve: coasting on its own cold");
                } else {
                    set(st, next, i, 1, "cold chain: powered");
                }
            } else {
                float need = 1.0f;
                float rt;
                if (!st->on[i])
                    need = p->readd_margin;   /* hysteresis on re-adding */
                rt = cg_power_runtime_h(batt, sum_avg + ls->avg_w, solar);
                if (at_reserve)
                    set(st, next, i, 0, "battery at reserve");
                else if (sum_run + ls->run_w > p->inverter_max_w)
                    set(st, next, i, 0, "inverter would overload");
                else if (rt < p->autonomy_target_h * need)
                    set(st, next, i, 0, "battery would not last the night");
                else
                    set(st, next, i, 1, "enough battery and solar");
            }
            if (next[i]) {
                sum_run += ls->run_w;
                sum_avg += ls->avg_w;
            }
        }
    }
    st->runtime_h = cg_power_runtime_h(batt, sum_avg, solar);

done:
    for (i = 0; i < CG_NUM_LOADS; i++) {
        if (st->initialised && st->on[i] != next[i])
            changed |= 1u << i;
        st->on[i] = next[i];
    }
    st->initialised = 1;
    return changed;
}
