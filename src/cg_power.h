/*
 * Clinic Guardian - power triage.
 *
 * When the grid is up, everything runs. When it fails, the guardian decides
 * every simulated minute which loads the battery + solar should carry:
 *
 *  1. Life support (oxygen, incubator, the guardian itself) always runs.
 *  2. Cold chain (vaccine and blood fridges) runs. Only when the battery is
 *     down to its reserve may a fridge "coast" on its own cold mass, and only
 *     while it is well inside its safe band; it is powered again before it
 *     gets close to the limit.
 *  3. Everything else is added back, most important first, only while the
 *     inverter can carry it AND the battery would still last the autonomy
 *     target (default 12 h) at the current load minus solar.
 *
 * Surge protection: when the grid voltage jumps above surge_v, the clinic is
 * isolated from the grid and runs on battery + solar (with the same triage)
 * until the grid has been back below high_v for reconnect_min minutes.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_POWER_H
#define CG_POWER_H
#include "cg_types.h"

typedef struct {
    cg_tier tier;
    float   run_w;     /* draw while actively running (worst case)  */
    float   avg_w;     /* average draw incl. duty cycle             */
    int     device;    /* cg_device_id it powers, or -1             */
} cg_load_spec;

extern const cg_load_spec cg_load_specs[CG_NUM_LOADS];

typedef struct {
    float autonomy_target_h;  /* keep life support + cold chain this long */
    float inverter_max_w;     /* what the inverter can deliver            */
    float reserve_soc;        /* below this, only tiers 0-1 run           */
    float readd_margin;       /* hysteresis when switching a load back on */
    float coast_below_c[CG_NUM_DEVICES];  /* fridge may coast below this  */
    float resume_at_c[CG_NUM_DEVICES];    /* ...and must be powered here  */
    float surge_v;            /* grid above this: isolate the clinic      */
    float high_v;             /* grid must be back below this...          */
    uint32_t reconnect_min;   /* ...for this many minutes to reconnect    */
} cg_power_policy;

typedef struct {
    uint8_t on[CG_NUM_LOADS];         /* current decision                  */
    uint8_t coasting[CG_NUM_LOADS];   /* fridge coasting on thermal mass   */
    char    why[CG_NUM_LOADS][96];    /* reason for the latest change      */
    float   runtime_h;                /* projected battery runtime         */
    int     initialised;
    uint8_t grid_isolated;            /* surge protection: off the grid    */
    uint32_t grid_calm_since;         /* minute+1 the grid was last calm   */
    float   surge_peak_v;             /* highest voltage of the last surge */
} cg_power_state;

void cg_power_policy_default(cg_power_policy *p);
void cg_power_state_init(cg_power_state *s);

/*
 * Decide which loads to power for this frame. Fills st->on and returns a
 * bitmask of loads whose state changed (bit i = load i).
 */
uint32_t cg_power_decide(const cg_power_policy *p, cg_power_state *st,
                         const cg_frame *f);

/* 1 if the grid is present and the clinic may use it (not isolated). */
int cg_power_grid_usable(const cg_power_state *st, const cg_frame *f);

/* Hours the battery lasts at avg_load_w with solar_w available. */
float cg_power_runtime_h(float battery_wh, float avg_load_w, float solar_w);

#endif
