/*
 * Clinic Guardian - the safety brain.
 *
 * Receives one sensor frame per tick over the guardian channel, checks every
 * piece of equipment against its safety rules, runs power triage, raises or
 * clears alarms, and replies with the power command for the next tick.
 *
 * cg_brain_process() is the pure decision step (used by the tests);
 * cg_brain_serve() is the server loop that sits on the channel.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_BRAIN_H
#define CG_BRAIN_H
#include "cg_alarm.h"
#include "cg_ipc.h"
#include "cg_meds.h"
#include "cg_power.h"
#include "cg_types.h"

#define CG_TREND_WINDOW 15
/* readings that move less than this over a whole trend window = stuck probe */
#define CG_STUCK_SPAN_C 0.001f

typedef struct {
    float lo_c, hi_c;          /* safe band                                */
    float crit_lo_c, crit_hi_c;/* immediately critical beyond these        */
    uint32_t crit_after_min;   /* excursion becomes critical after this    */
    uint32_t door_warn_min;    /* door open longer than this -> warning    */
    uint32_t predict_min;      /* warn when a breach is predicted this soon*/
    float hi_watch_c;          /* only predict upward breaches above this  */
    float lo_watch_c;          /* ...and downward ones below this, so the  */
                               /* fridge's own thermostat cycling is quiet */
    float clear_margin_c;      /* hysteresis before clearing an excursion  */
} cg_temp_rule;

typedef struct {
    float    hist[CG_TREND_WINDOW];
    int      nhist, hpos;
    uint32_t excursion_start;  /* 0 = none (minute + 1 otherwise)          */
    uint32_t door_since;       /* 0 = closed (minute + 1 otherwise)        */
    uint32_t running_since;    /* 0 = not running (minute + 1 otherwise)   */
    float    last_temp;
} cg_dev_track;

struct cg_brain;
typedef void (*cg_frame_hook)(void *ctx, const struct cg_brain *b,
                              const cg_frame *f, const cg_command *cmd);

typedef struct cg_brain {
    cg_alarms       *alarms;
    cg_power_policy  policy;
    cg_power_state   power;
    cg_temp_rule     rule[CG_NUM_DEVICES];
    cg_dev_track     track[CG_NUM_DEVICES];
    cg_frame         last;
    cg_meds         *meds;      /* medicine store, or NULL                */
    cg_frame_hook    hook;      /* called after each reply (UI, logging)  */
    void            *hook_ctx;
    /* decision latency: frame sampled -> command ready */
    uint64_t         frames;
    uint64_t         lat_min_ns, lat_max_ns, lat_sum_ns;
} cg_brain;

void cg_brain_init(cg_brain *b, cg_alarms *alarms);

/* Evaluate one frame and produce the command. */
void cg_brain_process(cg_brain *b, const cg_frame *f, cg_command *cmd);

/* Slope of the recent temperature history in degC per minute (0 if short). */
float cg_brain_trend(const cg_dev_track *t);

/* Serve frames on ch until a CG_MSG_QUIT arrives. Returns 0 or -1. */
int cg_brain_serve(cg_brain *b, cg_chan *ch);

#endif
