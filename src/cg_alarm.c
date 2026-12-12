/* SPDX-License-Identifier: MIT */
#include "cg_alarm.h"
#include "cg_clock.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

void cg_alarms_init(cg_alarms *a)
{
    memset(a, 0, sizeof *a);
    a->lat_min_ns = UINT64_MAX;
}

int cg_alarms_add_sink(cg_alarms *a, cg_alarm_sink fn, void *ctx)
{
    if (a->nsinks >= CG_MAX_SINKS)
        return -1;
    a->sinks[a->nsinks].fn = fn;
    a->sinks[a->nsinks].ctx = ctx;
    a->nsinks++;
    return 0;
}

const char *cg_severity_name(cg_severity s)
{
    switch (s) {
    case SEV_INFO:     return "INFO";
    case SEV_WARNING:  return "WARNING";
    case SEV_CRITICAL: return "CRITICAL";
    }
    return "?";
}

static uint64_t latency_since(cg_alarms *a, uint64_t t_sample_ns, int record)
{
    uint64_t lat;
    if (!t_sample_ns)
        return 0;
    lat = cg_now_ns() - t_sample_ns;
    if (record) {
        if (lat < a->lat_min_ns) a->lat_min_ns = lat;
        if (lat > a->lat_max_ns) a->lat_max_ns = lat;
        a->lat_sum_ns += lat;
        a->lat_count++;
    }
    return lat;
}

static void emit(cg_alarms *a, const cg_alarm_event *ev)
{
    int i;
    a->events_total++;
    for (i = 0; i < a->nsinks; i++)
        a->sinks[i].fn(a->sinks[i].ctx, ev);
}

static cg_alarm *find(cg_alarms *a, const char *source, const char *code)
{
    int i;
    for (i = 0; i < CG_MAX_ALARMS; i++)
        if (a->alarms[i].active && strcmp(a->alarms[i].source, source) == 0 &&
            strcmp(a->alarms[i].code, code) == 0)
            return &a->alarms[i];
    return NULL;
}

static cg_alarm *free_slot(cg_alarms *a)
{
    int i;
    for (i = 0; i < CG_MAX_ALARMS; i++)
        if (!a->alarms[i].active)
            return &a->alarms[i];
    return NULL;
}

void cg_alarm_set(cg_alarms *a, uint32_t sim_minute, uint64_t t_sample_ns,
                  const char *source, const char *code, cg_severity sev,
                  const char *fmt, ...)
{
    cg_alarm *al = find(a, source, code);
    cg_alarm_event ev;
    va_list ap;

    memset(&ev, 0, sizeof ev);
    if (!al) {
        al = free_slot(a);
        if (!al)
            return;            /* table full: keep the ones we have */
        memset(al, 0, sizeof *al);
        al->active = 1;
        snprintf(al->source, sizeof al->source, "%s", source);
        snprintf(al->code, sizeof al->code, "%s", code);
        al->raised_minute = sim_minute;
        al->sev = sev;
        ev.kind = EV_RAISE;
        a->raised_total++;
        if (sev == SEV_CRITICAL)
            a->critical_total++;
    } else if (sev > al->sev) {
        al->sev = sev;
        al->acked = 0;
        ev.kind = EV_ESCALATE;
        if (sev == SEV_CRITICAL)
            a->critical_total++;
    } else if (sev < al->sev) {
        al->sev = sev;
        ev.kind = EV_DEESCALATE;
    } else {
        /* same condition, same severity: refresh text quietly */
        va_start(ap, fmt);
        vsnprintf(al->text, sizeof al->text, fmt, ap);
        va_end(ap);
        return;
    }
    va_start(ap, fmt);
    vsnprintf(al->text, sizeof al->text, fmt, ap);
    va_end(ap);

    ev.sev = al->sev;
    ev.source = al->source;
    ev.code = al->code;
    ev.text = al->text;
    ev.sim_minute = sim_minute;
    ev.latency_ns = latency_since(a, t_sample_ns, ev.kind != EV_DEESCALATE);
    emit(a, &ev);
}

void cg_alarm_clear(cg_alarms *a, uint32_t sim_minute,
                    const char *source, const char *code)
{
    cg_alarm *al = find(a, source, code);
    cg_alarm_event ev;
    if (!al)
        return;
    memset(&ev, 0, sizeof ev);
    ev.kind = EV_CLEAR;
    ev.sev = al->sev;
    ev.source = al->source;
    ev.code = al->code;
    ev.text = al->text;
    ev.sim_minute = sim_minute;
    ev.duration_min = sim_minute - al->raised_minute;
    emit(a, &ev);
    al->active = 0;
}

void cg_alarm_notice(cg_alarms *a, uint32_t sim_minute, uint64_t t_sample_ns,
                     const char *source, const char *code, cg_severity sev,
                     const char *fmt, ...)
{
    char text[200];
    cg_alarm_event ev;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    memset(&ev, 0, sizeof ev);
    ev.kind = EV_NOTICE;
    ev.sev = sev;
    ev.source = source;
    ev.code = code;
    ev.text = text;
    ev.sim_minute = sim_minute;
    ev.latency_ns = latency_since(a, t_sample_ns, 0);
    emit(a, &ev);
}

int cg_alarm_ack(cg_alarms *a, const char *source, const char *code)
{
    cg_alarm *al = find(a, source, code);
    if (!al)
        return -1;
    al->acked = 1;
    return 0;
}

int cg_alarm_is_active(const cg_alarms *a, const char *source, const char *code)
{
    return find((cg_alarms *)a, source, code) != NULL;
}

int cg_alarms_active_count(const cg_alarms *a, cg_severity min_sev)
{
    int i, n = 0;
    for (i = 0; i < CG_MAX_ALARMS; i++)
        if (a->alarms[i].active && a->alarms[i].sev >= min_sev)
            n++;
    return n;
}
