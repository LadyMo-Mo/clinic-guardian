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

cg_sim *cg_sim_create(const char *scenario, unsigned seed,
                      cg_sim_narrate narrate, void *ctx);
void    cg_sim_destroy(cg_sim *s);

/* Fire due scenario events and take a sensor frame for this minute. */
void cg_sim_sample(cg_sim *s, cg_frame *out);
/* Apply the brain's command and advance the physics by one minute.
 * Returns 1 when the scenario has finished. */
int  cg_sim_advance(cg_sim *s, const cg_command *cmd);

uint32_t cg_sim_minute(const cg_sim *s);
uint32_t cg_sim_duration(const cg_sim *s);
/* Minute of the day at which the scenario starts (e.g. 360 = 06:00). */
uint32_t cg_sim_start_of_day(const cg_sim *s);

/* Scenario catalogue */
int         cg_sim_scenario_count(void);
const char *cg_sim_scenario_name(int i);
const char *cg_sim_scenario_about(int i);
int         cg_sim_scenario_exists(const char *name);

#endif
