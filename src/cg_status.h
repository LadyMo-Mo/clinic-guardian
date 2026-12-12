/*
 * Clinic Guardian - live status as JSON.
 *
 * One function turns the brain's view of the clinic into the JSON document
 * that the status server serves at /api/status, that --state-file writes and
 * that --record saves for the dashboard's replay mode. Everything in it is
 * SIMULATED data and says so ("simulated": true).
 *
 * It also works out the four "lifelines" the nurse view shows - power,
 * oxygen & newborn, cold chain, medicine - each green / amber / red with one
 * plain-language sentence ("Vaccine fridge too cold - check the thermostat
 * now"), so the live dashboard and the replay show exactly the same words.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_STATUS_H
#define CG_STATUS_H
#include "cg_brain.h"
#include "cg_meds.h"
#include "cg_types.h"
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

/* ---------- growable string buffer + JSON helpers ------------------- */

typedef struct {
    char  *buf;
    size_t len, cap;
    int    oom;
} cg_sb;

void cg_sb_init(cg_sb *sb);
void cg_sb_free(cg_sb *sb);
void cg_sb_reset(cg_sb *sb);
void cg_sb_add(cg_sb *sb, const char *s);
void cg_sb_printf(cg_sb *sb, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;
/* Append s as a quoted, escaped JSON string ("null" for NULL). */
void cg_sb_json_str(cg_sb *sb, const char *s);
/* Append a float, or null if it is NaN / infinite. */
void cg_sb_json_num(cg_sb *sb, double v, int decimals);

/* ---------- event log: the story of the night, for the dashboard ---- */

#define CG_EVLOG_SIZE 64

typedef struct {
    uint32_t id;           /* increasing, never 0                       */
    uint32_t sim_minute;
    char     kind[12];     /* story, alarm, escalate, eased, clear, power, service, ack */
    char     severity[10]; /* INFO, WARNING, CRITICAL                   */
    char     text[200];
} cg_event;

typedef struct {
    pthread_mutex_t lock;
    cg_event        ev[CG_EVLOG_SIZE];
    uint32_t        next_id;
} cg_evlog;

void     cg_evlog_init(cg_evlog *l);
uint32_t cg_evlog_add(cg_evlog *l, uint32_t sim_minute, const char *kind,
                      const char *severity, const char *text);
uint32_t cg_evlog_last_id(cg_evlog *l);

/* ---------- lifelines ------------------------------------------------ */

typedef enum { CG_LIFE_POWER = 0, CG_LIFE_OXYGEN, CG_LIFE_COLD_CHAIN, CG_LIFE_MEDICINE,
               CG_NUM_LIFELINES } cg_lifeline_id;

typedef enum { CG_GREEN = 0, CG_AMBER = 1, CG_RED = 2 } cg_level;

typedef struct {
    cg_level level;
    char     message[160];   /* plain words for the nurse                */
    char     detail[200];    /* the brain's own technical text, or ""    */
    char     source[32];     /* top alarm, or "" when green              */
    char     code[32];
    int      acked;          /* the top alarm has been acknowledged      */
    int      alarms;         /* how many active alarms in this lifeline  */
} cg_lifeline;

const char *cg_lifeline_key(cg_lifeline_id id);
const char *cg_lifeline_label(cg_lifeline_id id);
const char *cg_level_name(cg_level l);   /* "green" / "amber" / "red" */

/* Which lifeline an alarm source belongs to (-1 for none). */
int cg_lifeline_of_source(const char *source);

/* Plain-language sentence for an active alarm. */
void cg_plain_message(const char *source, const char *code, cg_severity sev,
                      const char *text, char *out, size_t len);

void cg_lifelines_eval(const cg_brain *b, const cg_frame *f, cg_lifeline out[CG_NUM_LIFELINES]);

/* ---------- the status document -------------------------------------- */

typedef struct {
    int      present;        /* an alarm service is configured           */
    int      alive;
    long     pid;
    unsigned restarts;
    double   last_restart_ms;/* kill/death -> new process ready          */
    unsigned resent;         /* alarms re-sent to the new process        */
    unsigned delivered;      /* alarms acknowledged by the service       */
    unsigned pending;        /* sent, not acknowledged yet               */
    char     note[96];
} cg_service_status;

typedef struct {
    const char *clinic_id;
    const char *clinic_name;
    const char *scenario;
    const char *version;
    const char *ipc;
    int         rt_brain;
    uint32_t    start_of_day;     /* minutes after midnight at sim minute 0 */
    uint32_t    duration_min;
    double      uptime_s;
    int         finished;         /* the scenario has ended                 */
    float       battery_capacity_wh;
    const cg_frame *frame;
    const cg_brain *brain;
    cg_meds    *meds;             /* may be NULL                            */
    const cg_service_status *svc; /* may be NULL                            */
    uint64_t    ledger_entries;
    const char *ledger_head;
    const char *ledger_path;
    cg_evlog   *log;              /* may be NULL                            */
    uint32_t    events_after;     /* only events with id > this             */
} cg_status_in;

/* Build the JSON document into sb (sb is reset first). */
void cg_status_json(cg_sb *sb, const cg_status_in *in);

#endif
