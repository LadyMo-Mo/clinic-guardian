/*
 * Clinic Guardian - alarm manager.
 *
 * Alarms are keyed by (source, code). The safety brain calls cg_alarm_set()
 * while a condition holds and cg_alarm_clear() when it stops holding; the
 * manager turns that into RAISE / ESCALATE / CLEAR events and fans them out
 * to every registered sink (console, tamper-proof ledger, and later SMS,
 * spoken alerts, the nurse view...). One-off events use cg_alarm_notice().
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_ALARM_H
#define CG_ALARM_H
#include <stdint.h>

#define CG_MAX_ALARMS 64
#define CG_MAX_SINKS  8

typedef enum { SEV_INFO = 0, SEV_WARNING = 1, SEV_CRITICAL = 2 } cg_severity;
typedef enum { EV_RAISE, EV_ESCALATE, EV_DEESCALATE, EV_CLEAR, EV_NOTICE } cg_alarm_event_kind;

typedef struct {
    int         active;
    cg_severity sev;
    char        source[32];
    char        code[32];
    char        text[200];
    uint32_t    raised_minute;
    int         acked;          /* a nurse acknowledged it (cleared on escalation) */
} cg_alarm;

typedef struct {
    cg_alarm_event_kind kind;
    cg_severity         sev;
    const char         *source;
    const char         *code;
    const char         *text;
    uint32_t            sim_minute;
    uint32_t            duration_min;   /* for CLEAR: how long it was active */
    uint64_t            latency_ns;     /* sensor sample -> event            */
} cg_alarm_event;

typedef void (*cg_alarm_sink)(void *ctx, const cg_alarm_event *ev);

typedef struct {
    cg_alarm  alarms[CG_MAX_ALARMS];
    struct { cg_alarm_sink fn; void *ctx; } sinks[CG_MAX_SINKS];
    int       nsinks;
    /* statistics */
    uint32_t  raised_total;
    uint32_t  critical_total;
    uint32_t  events_total;     /* every event emitted, for change detection */
    uint64_t  lat_min_ns, lat_max_ns, lat_sum_ns, lat_count;
} cg_alarms;

void cg_alarms_init(cg_alarms *a);
int  cg_alarms_add_sink(cg_alarms *a, cg_alarm_sink fn, void *ctx);

/* Condition holds: raise, escalate or update the alarm. t_sample_ns is the
 * monotonic time the triggering sensor frame was taken (0 if unknown). */
void cg_alarm_set(cg_alarms *a, uint32_t sim_minute, uint64_t t_sample_ns,
                  const char *source, const char *code, cg_severity sev,
                  const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 7, 8)))
#endif
    ;

/* Condition no longer holds: clear the alarm if it was active. */
void cg_alarm_clear(cg_alarms *a, uint32_t sim_minute,
                    const char *source, const char *code);

/* One-off event (e.g. a load was shed). */
void cg_alarm_notice(cg_alarms *a, uint32_t sim_minute, uint64_t t_sample_ns,
                     const char *source, const char *code, cg_severity sev,
                     const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 7, 8)))
#endif
    ;

/* A nurse acknowledged the alarm: it stays active (the condition still
 * holds) but is marked as seen. Returns 0 if found, -1 if not active.
 * An escalation to a higher severity needs a new acknowledgement. */
int  cg_alarm_ack(cg_alarms *a, const char *source, const char *code);

int  cg_alarm_is_active(const cg_alarms *a, const char *source, const char *code);
int  cg_alarms_active_count(const cg_alarms *a, cg_severity min_sev);
const char *cg_severity_name(cg_severity s);

#endif
