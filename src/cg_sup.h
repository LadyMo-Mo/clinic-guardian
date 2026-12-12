/*
 * Clinic Guardian - the alarm service and its supervisor.
 *
 * The alarm service (cg-alarmd) is a separate process: in a real clinic it
 * would drive the siren and send the alarm to the nurse's phone. Here it
 * writes each alarm to a feed file (SIMULATED delivery).
 *
 * The supervisor starts it, watches it, and if it dies - crash, bug, or
 * someone kills it - starts a new one at once and re-sends every alarm the
 * old one had not confirmed. On QNX this is the normal way to build a system
 * that keeps working when one part fails: separate processes, restarted.
 *
 *   guardian --"seq|minute|severity|text"--> cg-alarmd (stdin)
 *   guardian <--------- "READY pid" / "ACK seq" ------ cg-alarmd (stdout)
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_SUP_H
#define CG_SUP_H
#include "cg_status.h"
#include <stdint.h>

typedef struct cg_sup cg_sup;

/* Called (from the supervisor thread) for each thing worth telling the
 * nurse or writing to the ledger: started, died, restarted. */
typedef void (*cg_sup_log_fn)(void *ctx, const char *kind, const char *text);

/* Start the service: `path` is the cg-alarmd program, `feed` its output
 * file. Returns NULL (and fills err) if it cannot be started. */
cg_sup *cg_sup_start(const char *path, const char *feed, cg_sup_log_fn log, void *ctx,
                     char *err, size_t errlen);

/* Hand an alarm to the service. Never blocks; if the service is down the
 * alarm waits and is re-sent to the new process. Returns the sequence no. */
uint32_t cg_sup_send(cg_sup *s, uint32_t sim_minute, const char *severity, const char *text);

/* Kill the running service with SIGKILL (the demo's "kill the alarm
 * service" moment). Returns the pid killed, or -1. */
long cg_sup_kill(cg_sup *s);

/* Send any signal to the running service (the night audit crashes it with
 * SIGSEGV, SIGABRT and SIGTERM as well as SIGKILL). The down time is counted
 * from this call. Returns the pid signalled, or -1. */
long cg_sup_signal(cg_sup *s, int sig);

/* Wait up to timeout_ms until the service is running and has confirmed
 * every alarm. 1 = yes, 0 = timed out. */
int cg_sup_wait_idle(cg_sup *s, unsigned timeout_ms);

void cg_sup_status(cg_sup *s, cg_service_status *out);

/* Stop supervising and end the service. */
void cg_sup_stop(cg_sup *s);

#endif
