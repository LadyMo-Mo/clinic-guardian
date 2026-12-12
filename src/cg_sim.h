/*
 * Clinic Guardian - simulated clinic.
 *
 * Stands in for real sensors and relays until hardware is wired up. It
 * models the physics well enough to be honest about timing: fridges warm up
 * through their walls (and much faster with the door open), the incubator
 * loses heat in minutes without power, the oxygen concentrator's purity
 * falls when its sieve beds fail, and the battery drains and charges with
 * the load and the sun. One step = one simulated minute.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_SIM_H
#define CG_SIM_H
#include "cg_types.h"

typedef struct cg_sim cg_sim;

/* Called for every scripted scenario event, for narration. */
typedef void (*cg_sim_narrate)(void *ctx, uint32_t sim_minute, const char *text);

/* Scenario events that act outside the plant (medicine store, services). */
typedef enum {
    CG_ACT_KILL_ALARM_SERVICE = 1, /* fault injection: SIGKILL the alarm service */
    CG_ACT_USE_STOCK,              /* item, qty: medicine used                   */
    CG_ACT_MEDS_CHECKED,           /* qty = fridge (cg_device_id): shake test ok */
    CG_ACT_DELIVERY,               /* item, qty packs on a signed delivery note  */
    CG_ACT_TRADER_PACKS,           /* item, qty packs from an unlicensed seller  */
    CG_ACT_FAILED_HANDED_OVER,     /* suspect packs bagged for the pharmacist    */
    CG_ACT_EXPIRED_REMOVED         /* expired batches taken off the shelf        */
} cg_sim_action;

typedef void (*cg_sim_action_fn)(void *ctx, uint32_t sim_minute, cg_sim_action action,
                                 const char *item, int qty);

cg_sim *cg_sim_create(const char *scenario, unsigned seed,
                      cg_sim_narrate narrate, void *ctx);
void    cg_sim_destroy(cg_sim *s);
void    cg_sim_set_action_hook(cg_sim *s, cg_sim_action_fn fn, void *ctx);

/* Fire due scenario events and take a sensor frame for this minute. */
void cg_sim_sample(cg_sim *s, cg_frame *out);
/* Apply the brain's command and advance the physics by one minute.
 * Returns 1 when the scenario has finished. */
int  cg_sim_advance(cg_sim *s, const cg_command *cmd);

uint32_t cg_sim_minute(const cg_sim *s);
uint32_t cg_sim_duration(const cg_sim *s);
/* Minute of the day at which the scenario starts (e.g. 360 = 06:00). */
uint32_t cg_sim_start_of_day(const cg_sim *s);
/* Battery capacity of the simulated clinic, in Wh. */
float    cg_sim_battery_capacity_wh(void);

/* Scenario catalogue */
int         cg_sim_scenario_count(void);
const char *cg_sim_scenario_name(int i);
const char *cg_sim_scenario_about(int i);
int         cg_sim_scenario_exists(const char *name);

#endif
