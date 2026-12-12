/* SPDX-License-Identifier: MIT */
#include "cg_sim.h"
#include "cg_clock.h"
#include "cg_power.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ---------------- scenario scripts ---------------------------------- */

typedef enum {
    SE_GRID_DOWN, SE_GRID_UP,
    SE_DOOR_OPEN, SE_DOOR_CLOSE,
    SE_COOLING_FAIL, SE_COOLING_FIX,
    SE_SIEVE_FAIL, SE_SIEVE_FIX,
    SE_PROBE_FAIL, SE_PROBE_FIX,
    SE_THERMO_STUCK, SE_THERMO_FIX,   /* fridge thermostat stuck on: freezes */
    SE_SURGE_START, SE_SURGE_END,     /* grid over-voltage                   */
    SE_ACTION,                        /* dev = cg_sim_action                 */
    SE_END
} sim_event_kind;

typedef struct {
    uint32_t       minute;
    sim_event_kind kind;
    int            dev;
    const char    *text;
    const char    *item;    /* SE_ACTION: medicine name           */
    int            qty;     /* SE_ACTION: quantity / fridge id     */
} sim_event;

typedef struct {
    const char      *name;
    const char      *about;
    uint32_t         start_of_day;   /* minutes after midnight */
    float            start_soc;
    const sim_event *events;         /* ends with SE_END       */
} sim_scenario;

static const sim_event demo_events[] = {
    {  60, SE_GRID_DOWN, -1, "The grid goes down (load-shedding). Clinic switches to battery + solar." },
    { 150, SE_DOOR_OPEN, DEV_VACCINE_FRIDGE, "A nurse leaves the vaccine fridge door open during a busy clinic." },
    { 172, SE_DOOR_CLOSE, DEV_VACCINE_FRIDGE, "The vaccine fridge door is closed." },
    { 240, SE_SIEVE_FAIL, DEV_OXYGEN, "The oxygen concentrator's sieve beds start to fail." },
    { 285, SE_SIEVE_FIX, DEV_OXYGEN, "A technician swaps the concentrator for the backup unit." },
    { 330, SE_PROBE_FAIL, DEV_BLOOD_FRIDGE, "The blood fridge temperature probe comes loose." },
    { 345, SE_PROBE_FIX, DEV_BLOOD_FRIDGE, "The blood fridge probe is reconnected." },
    { 360, SE_COOLING_FAIL, DEV_VACCINE_FRIDGE, "The vaccine fridge compressor keeps running but stops cooling (gas leak)." },
    { 690, SE_COOLING_FIX, DEV_VACCINE_FRIDGE, "A fridge technician repairs the vaccine fridge." },
    { 780, SE_GRID_UP, -1, "Grid power returns." },
    { 840, SE_END, -1, "End of the demo day." },
};

static const sim_event outage_events[] = {
    {  30, SE_GRID_DOWN, -1, "The grid goes down for a long load-shedding block." },
    { 1110, SE_GRID_UP, -1, "Grid power returns after 18 hours." },
    { 1170, SE_END, -1, "End of scenario." },
};

static const sim_event normal_events[] = {
    { 360, SE_END, -1, "Six quiet hours on grid power." },
};

static const sim_event fridge_events[] = {
    {  30, SE_COOLING_FAIL, DEV_VACCINE_FRIDGE, "The vaccine fridge compressor stops cooling." },
    { 420, SE_END, -1, "End of scenario (no repair arrived)." },
};

/* The video scenario: one night, everything that can go wrong. */
static const sim_event night_events[] = {
    {  60, SE_ACTION, CG_ACT_DELIVERY, "The district courier delivers 4 packs of Amoxicillin with a signed delivery note. The nurse scans each pack.", "Amoxicillin", 4 },
    {  70, SE_ACTION, CG_ACT_TRADER_PACKS, "A trader at the gate offers a cheap pack of Amoxicillin. The nurse scans it before it goes on the shelf.", "Amoxicillin", 1 },
    {  85, SE_ACTION, CG_ACT_FAILED_HANDED_OVER, "The nurse seals the suspect pack in a bag for the district pharmacist." },
    {  95, SE_ACTION, CG_ACT_USE_STOCK, "A baby is born. The midwife gives oxytocin to stop the bleeding (2 doses used).", "Oxytocin", 2 },
    { 150, SE_THERMO_STUCK, DEV_VACCINE_FRIDGE, "The vaccine fridge thermostat sticks: the compressor runs non-stop and the fridge starts to freeze." },
    { 205, SE_THERMO_FIX, DEV_VACCINE_FRIDGE, "The nurse resets the vaccine fridge thermostat. The fridge slowly warms back up." },
    { 250, SE_ACTION, CG_ACT_MEDS_CHECKED, "The nurse does the shake test on the Penta and HepB vials: they passed and are safe to use.", NULL, DEV_VACCINE_FRIDGE },
    { 281, SE_GRID_DOWN, -1, "22:41 - load-shedding: the grid goes off. The clinic runs on its battery." },
    { 360, SE_GRID_UP, -1, "Midnight: the grid comes back..." },
    { 360, SE_SURGE_START, -1, "...with a surge: 290 V hits the clinic's power intake." },
    { 367, SE_SURGE_END, -1, "The grid settles back to a normal 230 V." },
    { 400, SE_ACTION, CG_ACT_EXPIRED_REMOVED, "The nurse takes the expired ORS sachets off the shelf and puts them in the returns box." },
    { 418, SE_DOOR_OPEN, DEV_BLOOD_FRIDGE, "A cleaner leaves the blood fridge door open." },
    { 420, SE_ACTION, CG_ACT_KILL_ALARM_SERVICE, "Fault injection: the alarm service process is killed (SIGKILL), as if it had crashed." },
    { 430, SE_DOOR_CLOSE, DEV_BLOOD_FRIDGE, "The blood fridge door is closed." },
    { 720, SE_END, -1, "06:00 - morning. The day staff arrive to a full record of the night." },
};

/* Thirty days of one vaccine fridge (make proof dates them as the 30 days
 * before the day it is sealed): load-shedding,
 * an open door and one stuck thermostat. Source of the Cold Chain Proof. */
static const sim_event month_events[] = {
    { 2520, SE_GRID_DOWN, -1, "Day 2: load-shedding, the grid goes off at 18:00." },
    { 2760, SE_GRID_UP, -1, "Day 2: grid power returns at 22:00." },
    { 4620, SE_GRID_DOWN, -1, "Day 4: load-shedding, the grid goes off at 05:00." },
    { 4860, SE_GRID_UP, -1, "Day 4: grid power returns at 09:00." },
    { 9720, SE_GRID_DOWN, -1, "Day 7: load-shedding, the grid goes off at 18:00." },
    { 10020, SE_GRID_UP, -1, "Day 7: grid power returns at 23:00." },
    { 12125, SE_DOOR_OPEN, DEV_VACCINE_FRIDGE, "Day 9: the vaccine fridge door is left open during a busy immunisation clinic." },
    { 12137, SE_DOOR_CLOSE, DEV_VACCINE_FRIDGE, "Day 9: the vaccine fridge door is closed." },
    { 15420, SE_GRID_DOWN, -1, "Day 11: load-shedding, the grid goes off at 17:00." },
    { 15660, SE_GRID_UP, -1, "Day 11: grid power returns at 21:00." },
    { 19800, SE_GRID_DOWN, -1, "Day 14: load-shedding, the grid goes off at 18:00." },
    { 20040, SE_GRID_UP, -1, "Day 14: grid power returns at 22:00." },
    { 23170, SE_THERMO_STUCK, DEV_VACCINE_FRIDGE, "Day 17: the vaccine fridge thermostat sticks on and the fridge starts to get too cold." },
    { 23198, SE_THERMO_FIX, DEV_VACCINE_FRIDGE, "Day 17: the night nurse, called by the guardian, resets the vaccine fridge thermostat." },
    { 26220, SE_GRID_DOWN, -1, "Day 19: load-shedding, the grid goes off at 05:00." },
    { 26520, SE_GRID_UP, -1, "Day 19: grid power returns at 10:00." },
    { 32760, SE_GRID_DOWN, -1, "Day 23: load-shedding, the grid goes off at 18:00." },
    { 33000, SE_GRID_UP, -1, "Day 23: grid power returns at 22:00." },
    { 38460, SE_GRID_DOWN, -1, "Day 27: load-shedding, the grid goes off at 17:00." },
    { 38820, SE_GRID_UP, -1, "Day 27: grid power returns at 23:00." },
    { 43200, SE_END, -1, "End of the 30-day cold chain record." },
};

static const sim_scenario scenarios[] = {
    { "demo", "A day at a rural clinic: outage, open door, oxygen fault, loose probe, fridge failure",
      360, 0.90f, demo_events },
    { "outage", "An 18-hour grid outage through the night: power triage only",
      720, 0.90f, outage_events },
    { "normal", "Six quiet hours on grid power: nothing should alarm",
      480, 1.00f, normal_events },
    { "fridge-failure", "Vaccine fridge stops cooling and nobody comes: early warning to critical",
      480, 1.00f, fridge_events },
    { "full-night", "One night, 18:00-06:00: power cut, triage, fridge freezing, surge, alarm service killed",
      1080, 0.75f, night_events },
    { "cold-chain-month", "Thirty days of a vaccine fridge: load-shedding, an open door, a stuck thermostat",
      0, 0.90f, month_events },
};
#define NUM_SCENARIOS ((int)(sizeof scenarios / sizeof scenarios[0]))

int cg_sim_scenario_count(void) { return NUM_SCENARIOS; }
const char *cg_sim_scenario_name(int i) { return scenarios[i].name; }
const char *cg_sim_scenario_about(int i) { return scenarios[i].about; }

static const sim_scenario *find_scenario(const char *name)
{
    int i;
    for (i = 0; i < NUM_SCENARIOS; i++)
        if (strcmp(scenarios[i].name, name) == 0)
            return &scenarios[i];
    return NULL;
}

int cg_sim_scenario_exists(const char *name) { return find_scenario(name) != NULL; }

/* ---------------- plant model ---------------------------------------- */

#define AMBIENT_C          28.0f
#define BATTERY_CAP_WH     12000.0f
#define SOLAR_PEAK_W       1400.0f
#define GRID_CHARGE_W      1500.0f

typedef struct {
    float temp;
    int   door_open;
    int   cooling_failed;
    int   probe_failed;
    int   running;
    float o2_purity;
    float o2_flow;
    int   sieve_failed;
    int   thermo_stuck;
    int   powered;
} dev_state;

struct cg_sim {
    const sim_scenario *sc;
    int                 next_event;
    uint32_t            minute;
    uint32_t            end_minute;
    uint32_t            seq;
    int                 grid_ok;
    int                 grid_connect;   /* last command: use the grid      */
    int                 surge;
    float               grid_v;
    float               battery_wh;
    float               solar_w;
    float               load_w;
    int                 blackout;
    uint8_t             load_on[CG_NUM_LOADS];
    dev_state           dev[CG_NUM_DEVICES];
    unsigned            rng;
    float               cloud;
    cg_sim_narrate      narrate;
    void               *ctx;
    cg_sim_action_fn    action;
    void               *action_ctx;
};

static float frand(cg_sim *s)          /* 0..1, deterministic per seed */
{
    s->rng = s->rng * 1103515245u + 12345u;
    return (float)((s->rng >> 8) & 0xFFFF) / 65535.0f;
}

static float noise(cg_sim *s, float amp) { return (frand(s) * 2.0f - 1.0f) * amp; }

cg_sim *cg_sim_create(const char *scenario, unsigned seed,
                      cg_sim_narrate narrate, void *ctx)
{
    const sim_scenario *sc = find_scenario(scenario ? scenario : "demo");
    cg_sim *s;
    const sim_event *e;
    int i;

    if (!sc)
        return NULL;
    s = calloc(1, sizeof *s);
    if (!s)
        return NULL;
    s->sc = sc;
    s->rng = seed ? seed : 1u;
    s->narrate = narrate;
    s->ctx = ctx;
    s->grid_ok = 1;
    s->grid_connect = 1;
    s->battery_wh = BATTERY_CAP_WH * sc->start_soc;
    s->cloud = 1.0f;
    for (e = sc->events; e->kind != SE_END; e++)
        ;
    s->end_minute = e->minute;
    for (i = 0; i < CG_NUM_LOADS; i++) {
        s->load_on[i] = 1;
        s->load_w += cg_load_specs[i].avg_w;   /* first estimate */
    }

    s->dev[DEV_VACCINE_FRIDGE].temp = 4.0f;
    s->dev[DEV_BLOOD_FRIDGE].temp = 4.0f;
    s->dev[DEV_INCUBATOR].temp = 36.5f;
    s->dev[DEV_OXYGEN].o2_purity = 93.0f;
    s->dev[DEV_OXYGEN].o2_flow = 5.0f;
    for (i = 0; i < CG_NUM_DEVICES; i++)
        s->dev[i].powered = 1;
    return s;
}

void cg_sim_destroy(cg_sim *s) { free(s); }

void cg_sim_set_action_hook(cg_sim *s, cg_sim_action_fn fn, void *ctx)
{
    s->action = fn;
    s->action_ctx = ctx;
}

float cg_sim_battery_capacity_wh(void) { return BATTERY_CAP_WH; }

uint32_t cg_sim_minute(const cg_sim *s) { return s->minute; }
uint32_t cg_sim_duration(const cg_sim *s) { return s->end_minute; }
uint32_t cg_sim_start_of_day(const cg_sim *s) { return s->sc->start_of_day; }

static void fire_events(cg_sim *s)
{
    for (;;) {
        const sim_event *e = &s->sc->events[s->next_event];
        if (e->kind == SE_END || e->minute > s->minute)
            break;
        switch (e->kind) {
        case SE_GRID_DOWN:    s->grid_ok = 0; break;
        case SE_GRID_UP:      s->grid_ok = 1; break;
        case SE_DOOR_OPEN:    s->dev[e->dev].door_open = 1; break;
        case SE_DOOR_CLOSE:   s->dev[e->dev].door_open = 0; break;
        case SE_COOLING_FAIL: s->dev[e->dev].cooling_failed = 1; break;
        case SE_COOLING_FIX:  s->dev[e->dev].cooling_failed = 0; break;
        case SE_SIEVE_FAIL:   s->dev[e->dev].sieve_failed = 1; break;
        case SE_SIEVE_FIX:    s->dev[e->dev].sieve_failed = 0; break;
        case SE_PROBE_FAIL:   s->dev[e->dev].probe_failed = 1; break;
        case SE_PROBE_FIX:    s->dev[e->dev].probe_failed = 0; break;
        case SE_THERMO_STUCK: s->dev[e->dev].thermo_stuck = 1; break;
        case SE_THERMO_FIX:   s->dev[e->dev].thermo_stuck = 0; break;
        case SE_SURGE_START:  s->surge = 1; break;
        case SE_SURGE_END:    s->surge = 0; break;
        case SE_ACTION:       break;
        case SE_END:          break;
        }
        /* narrate first, so the story line comes before its consequences */
        if (s->narrate)
            s->narrate(s->ctx, s->minute, e->text);
        if (e->kind == SE_ACTION && s->action)
            s->action(s->action_ctx, s->minute, (cg_sim_action)e->dev, e->item, e->qty);
        s->next_event++;
    }
}

static float solar_now(cg_sim *s)
{
    float hour = (float)((s->sc->start_of_day + s->minute) % 1440u) / 60.0f;
    float sun;
    if (hour <= 6.0f || hour >= 18.0f)
        return 0.0f;
    sun = sinf((float)M_PI * (hour - 6.0f) / 12.0f);
    /* slow-moving cloud cover */
    s->cloud += noise(s, 0.04f);
    if (s->cloud < 0.55f) s->cloud = 0.55f;
    if (s->cloud > 1.0f) s->cloud = 1.0f;
    return SOLAR_PEAK_W * sun * s->cloud;
}

void cg_sim_sample(cg_sim *s, cg_frame *f)
{
    int i;
    fire_events(s);
    s->solar_w = solar_now(s);

    memset(f, 0, sizeof *f);
    f->seq = ++s->seq;
    f->sim_minute = s->minute;
    f->power.grid_ok = (uint8_t)s->grid_ok;
    f->power.battery_wh = s->battery_wh;
    f->power.battery_soc = s->battery_wh / BATTERY_CAP_WH;
    f->power.solar_w = s->solar_w;
    f->power.load_w = s->load_w;
    if (s->grid_ok)
        s->grid_v = (s->surge ? 290.0f : 230.0f) + noise(s, s->surge ? 4.0f : 2.0f);
    else
        s->grid_v = 0.0f;
    f->power.grid_v = s->grid_v;
    f->power.grid_connected = (uint8_t)(s->grid_ok && s->grid_connect);

    for (i = 0; i < CG_NUM_DEVICES; i++) {
        dev_state *d = &s->dev[i];
        cg_reading *r = &f->dev[i];
        r->powered = (uint8_t)d->powered;
        r->running = (uint8_t)d->running;
        r->door_open = (uint8_t)d->door_open;
        r->sensor_ok = (uint8_t)!d->probe_failed;
        r->temp_c = d->probe_failed ? NAN : d->temp + noise(s, 0.05f);
        if (i == DEV_OXYGEN) {
            r->temp_c = NAN;
            r->o2_purity = d->o2_purity + (d->powered ? noise(s, 0.3f) : 0.0f);
            r->o2_flow_lpm = d->o2_flow;
        }
    }
    f->t_sampled_ns = cg_now_ns();
}

static void fridge_step(dev_state *d, float lo_on, float hi_off, float tau,
                        float tau_door, float cool_rate)
{
    float t = d->door_open ? tau_door : tau;
    d->temp += (AMBIENT_C - d->temp) / t;
    if (!d->powered) {
        d->running = 0;
        return;
    }
    /* the fridge's own thermostat (a stuck one keeps the compressor on) */
    if (d->thermo_stuck || d->temp > hi_off)
        d->running = 1;
    else if (d->temp < lo_on)
        d->running = 0;
    if (d->running && !d->cooling_failed)
        d->temp -= cool_rate;
}

int cg_sim_advance(cg_sim *s, const cg_command *cmd)
{
    float load = 0.0f, net;
    int i;

    if (cmd) {
        memcpy(s->load_on, cmd->load_on, sizeof s->load_on);
        s->grid_connect = cmd->grid_connect;
    }

    for (i = 0; i < CG_NUM_LOADS; i++) {
        int dev = cg_load_specs[i].device;
        int on = s->load_on[i] && !s->blackout;
        if (dev >= 0)
            s->dev[dev].powered = on;
    }

    /* --- device physics, one minute --- */
    fridge_step(&s->dev[DEV_VACCINE_FRIDGE], 3.0f, 5.0f, 1200.0f, 90.0f, 0.12f);
    fridge_step(&s->dev[DEV_BLOOD_FRIDGE], 3.5f, 4.5f, 800.0f, 60.0f, 0.10f);

    {
        dev_state *d = &s->dev[DEV_INCUBATOR];
        d->temp += (AMBIENT_C - d->temp) / 60.0f;
        if (d->powered) {
            if (d->temp < 36.4f) d->running = 1;
            else if (d->temp > 36.7f) d->running = 0;
            if (d->running) d->temp += 0.20f;
        } else {
            d->running = 0;
        }
    }
    {
        dev_state *d = &s->dev[DEV_OXYGEN];
        float target;
        if (!d->powered) {
            target = 21.0f;
            d->o2_flow = 0.0f;
            d->running = 0;
        } else {
            target = d->sieve_failed ? 74.0f : 93.0f;
            d->o2_flow = 5.0f;
            d->running = 1;
        }
        d->o2_purity += (target - d->o2_purity) / (d->sieve_failed ? 25.0f : 3.0f);
    }

    /* --- electrical load this minute --- */
    for (i = 0; i < CG_NUM_LOADS; i++) {
        int dev = cg_load_specs[i].device;
        if (!s->load_on[i] || s->blackout)
            continue;
        switch (i) {
        case LOAD_INCUBATOR:
            load += s->dev[DEV_INCUBATOR].running ? 300.0f : 40.0f; break;
        case LOAD_VACCINE_FRIDGE:
        case LOAD_BLOOD_FRIDGE:
            load += s->dev[dev].running ? cg_load_specs[i].run_w : 5.0f; break;
        case LOAD_STERILIZER:
            load += (s->minute % 120u) < 20u ? 1500.0f : 0.0f; break;
        default:
            load += cg_load_specs[i].avg_w; break;
        }
    }
    s->load_w = load;

    /* --- battery --- */
    if (s->grid_ok && s->grid_connect) {
        net = GRID_CHARGE_W + s->solar_w;           /* loads come from grid */
        s->blackout = 0;
    } else {
        net = s->solar_w - load;
    }
    s->battery_wh += net / 60.0f;
    if (s->battery_wh > BATTERY_CAP_WH)
        s->battery_wh = BATTERY_CAP_WH;
    if (s->battery_wh <= 0.0f) {
        s->battery_wh = 0.0f;
        s->blackout = !(s->grid_ok && s->grid_connect);
    } else if (s->blackout && s->battery_wh > 0.02f * BATTERY_CAP_WH) {
        s->blackout = 0;
    }

    s->minute++;
    return s->minute >= s->end_minute;
}
