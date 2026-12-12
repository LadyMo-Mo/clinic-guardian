/*
 * Clinic Guardian - a tiny status server (POSIX sockets, works on QNX).
 *
 *   GET  /api/status            live JSON: sensors, alarms, power, uptime, ledger
 *   GET  /api/health            {"ok":true}
 *   GET  /api/latency           the saved latency results (results/latency.json)
 *   POST /api/ack?source=S&code=C   acknowledge an alarm (one tap on the dashboard)
 *   GET  /anything-else         static files from the dashboard folder
 *
 * One small thread, one request per connection. It is a demo server for a
 * private network: there is no login, so do not expose it to the internet.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_HTTP_H
#define CG_HTTP_H
#include "cg_status.h"
#include <stddef.h>

typedef struct cg_http cg_http;

typedef struct {
    int         port;
    const char *bind_addr;      /* default "0.0.0.0" */
    const char *www_dir;        /* static files, may be NULL */
    const char *latency_path;   /* may be NULL */
    /* fill out with the current status JSON */
    void (*status)(void *ctx, cg_sb *out);
    /* queue an acknowledgement; 1 = accepted, 0 = no such active alarm */
    int  (*ack)(void *ctx, const char *source, const char *code);
    void *ctx;
} cg_http_cfg;

cg_http *cg_http_start(const cg_http_cfg *cfg, char *err, size_t errlen);
int      cg_http_port(const cg_http *h);   /* the port actually bound */
void     cg_http_stop(cg_http *h);

#endif
