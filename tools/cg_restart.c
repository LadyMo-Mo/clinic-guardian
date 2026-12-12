/*
 * cg-restart - measures how the guardian survives its alarm service dying.
 *
 * Starts the real alarm service (cg-alarmd) under the real supervisor, then
 * for each round: hands it a few alarms, kills it with SIGKILL while more
 * alarms are being sent, and waits until the new process has confirmed
 * every alarm. It records how long the service was down (kill -> the new
 * process says READY, as measured by the supervisor) and, at the end, reads
 * the alarm feed back to count how many alarms were actually written down.
 *
 * Nothing here is simulated except the "siren" (alarms go to a file): the
 * processes, the kill and the timing are real.
 *
 * Usage: cg-restart [--rounds N] [--alarmd PATH] [--feed PATH]
 *                   [--label TEXT] [--json PATH] [--js PATH]
 *
 * SPDX-License-Identifier: MIT
 */
#include "cg_sup.h"
#include "cg_clock.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/utsname.h>

#define MAX_ROUNDS 1000
#define PER_ROUND_BEFORE 3
#define PER_ROUND_DURING 2

typedef struct {
    double restart_ms;
    long   old_pid, new_pid;
    char   killed_utc[64], back_utc[64];
} round_t;

static void quiet_log(void *ctx, const char *kind, const char *text) { (void)ctx; (void)kind; (void)text; }

static void utc_ms(const struct timespec *ts, char *buf, size_t len)
{
    struct tm tm;
    time_t s = ts->tv_sec;
    gmtime_r(&s, &tm);
    snprintf(buf, len, "%04d-%02d-%02dT%02d:%02d:%02d.%03ldZ", tm.tm_year + 1900, tm.tm_mon + 1,
             tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, ts->tv_nsec / 1000000L);
}

static int cmp_d(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return x < y ? -1 : x > y;
}

static void json_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') fputc('\\', f);
        if ((unsigned char)*s >= 0x20) fputc(*s, f);
    }
    fputc('"', f);
}

/* how many different alarm numbers the feed holds (lines "#<seq> ...") */
static unsigned count_delivered(const char *feed, unsigned max_seq, unsigned *dupes)
{
    FILE *f = fopen(feed, "r");
    char line[600];
    unsigned char *seen = calloc(max_seq + 2, 1);
    unsigned n = 0;
    *dupes = 0;
    if (!f || !seen) { if (f) fclose(f); free(seen); return 0; }
    while (fgets(line, sizeof line, f)) {
        unsigned long q;
        if (line[0] != '#') continue;
        q = strtoul(line + 1, NULL, 10);
        if (q == 0 || q > max_seq) continue;
        if (seen[q]) (*dupes)++;
        else { seen[q] = 1; n++; }
    }
    fclose(f);
    free(seen);
    return n;
}

static void write_json(FILE *f, const char *label, int label_auto, const struct utsname *u,
                       const round_t *r, int rounds, unsigned sent, unsigned delivered,
                       unsigned dupes, unsigned resent, const char *when)
{
    double v[MAX_ROUNDS], sum = 0;
    int i;
    for (i = 0; i < rounds; i++) { v[i] = r[i].restart_ms; sum += v[i]; }
    qsort(v, (size_t)rounds, sizeof v[0], cmp_d);
    fprintf(f, "{\"schema\":\"clinic-guardian.restart.v1\",\"tool\":\"cg-restart 0.1.0\",\n \"measured_on\":");
    json_str(f, label);
    fprintf(f, ",\"label_source\":\"%s\",\n \"host\":{\"sysname\":", label_auto ? "auto" : "user");
    json_str(f, u->sysname);
    fprintf(f, ",\"release\":");
    json_str(f, u->release);
    fprintf(f, ",\"machine\":");
    json_str(f, u->machine);
    fprintf(f, "},\n \"timestamp_utc\":\"%s\",\n", when);
    fprintf(f, " \"what\":\"The alarm service (a separate process) is killed with SIGKILL while alarms are being sent. "
               "Down time is measured by the supervisor from the kill to the new process saying READY. "
               "Alarms delivered are counted by reading the alarm feed back. The processes, the kill and the timing are real; "
               "the siren is simulated (alarms are written to a file).\",\n");
    fprintf(f, " \"rounds\":%d,\"alarms_per_round\":%d,\"alarms_sent_while_down_per_round\":%d,\n",
            rounds, PER_ROUND_BEFORE + PER_ROUND_DURING, PER_ROUND_DURING);
    fprintf(f, " \"alarms_sent\":%u,\"alarms_delivered\":%u,\"alarms_lost\":%u,\"alarms_written_twice\":%u,\"alarms_resent\":%u,\n",
            sent, delivered, sent > delivered ? sent - delivered : 0, dupes, resent);
    fprintf(f, " \"restart_ms\":{\"min\":%.3f,\"avg\":%.3f,\"p50\":%.3f,\"p99\":%.3f,\"max\":%.3f},\n",
            v[0], sum / rounds, v[rounds / 2], v[(rounds * 99) / 100 >= rounds ? rounds - 1 : (rounds * 99) / 100],
            v[rounds - 1]);
    fprintf(f, " \"samples\":[");
    for (i = 0; i < rounds; i++)
        fprintf(f, "%s\n  {\"round\":%d,\"killed_pid\":%ld,\"new_pid\":%ld,\"killed_utc\":\"%s\",\"ready_utc\":\"%s\",\"restart_ms\":%.3f}",
                i ? "," : "", i + 1, r[i].old_pid, r[i].new_pid, r[i].killed_utc, r[i].back_utc, r[i].restart_ms);
    fprintf(f, "\n ]}\n");
}

int main(int argc, char **argv)
{
    const char *alarmd = "build/host/cg-alarmd", *feed = "build/host/restart-feed.log";
    const char *label = NULL, *json = NULL, *js = NULL;
    static round_t r[MAX_ROUNDS];
    int rounds = 50, i;
    char err[200], autolabel[300], when[64];
    struct utsname u;
    struct timespec now;
    cg_sup *s;
    cg_service_status st;
    unsigned sent = 0, delivered, dupes;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        int more = i + 1 < argc;
        if (!strcmp(a, "--rounds") && more) rounds = atoi(argv[++i]);
        else if (!strcmp(a, "--alarmd") && more) alarmd = argv[++i];
        else if (!strcmp(a, "--feed") && more) feed = argv[++i];
        else if ((!strcmp(a, "--label") || !strcmp(a, "-L")) && more) label = argv[++i];
        else if (!strcmp(a, "--json") && more) json = argv[++i];
        else if (!strcmp(a, "--js") && more) js = argv[++i];
        else {
            fprintf(stderr, "usage: %s [--rounds N] [--alarmd PATH] [--feed PATH] [--label TEXT] [--json PATH] [--js PATH]\n", argv[0]);
            return 2;
        }
    }
    if (rounds < 1) rounds = 1;
    if (rounds > MAX_ROUNDS) rounds = MAX_ROUNDS;

    uname(&u);
    snprintf(autolabel, sizeof autolabel, "%s %s (%s)", u.sysname, u.release, u.machine);
    if (!label) label = autolabel;
    clock_gettime(CLOCK_REALTIME, &now);
    utc_ms(&now, when, sizeof when);
    when[19] = 'Z'; when[20] = 0;   /* whole seconds for the run's time stamp */

    remove(feed);
    s = cg_sup_start(alarmd, feed, quiet_log, NULL, err, sizeof err);
    if (!s) {
        fprintf(stderr, "cannot start the alarm service: %s\n", err);
        return 1;
    }
    if (!cg_sup_wait_idle(s, 3000)) {
        fprintf(stderr, "alarm service did not start\n");
        return 1;
    }

    printf("Clinic Guardian - alarm service kill test (%d rounds)\n  Measured on: %s\n", rounds, label);
    for (i = 0; i < rounds; i++) {
        int k;
        struct timespec tk;
        for (k = 0; k < PER_ROUND_BEFORE; k++, sent++)
            cg_sup_send(s, (uint32_t)i, "WARNING", "kill test: alarm before the kill");
        cg_sup_wait_idle(s, 3000);
        cg_sup_status(s, &st);
        r[i].old_pid = st.pid;
        clock_gettime(CLOCK_REALTIME, &tk);
        cg_sup_kill(s);
        for (k = 0; k < PER_ROUND_DURING; k++, sent++)
            cg_sup_send(s, (uint32_t)i, "CRITICAL", "kill test: alarm sent while the service is down");
        if (!cg_sup_wait_idle(s, 5000)) {
            fprintf(stderr, "round %d: service did not come back within 5 s\n", i + 1);
            cg_sup_stop(s);
            return 1;
        }
        cg_sup_status(s, &st);
        r[i].new_pid = st.pid;
        r[i].restart_ms = st.last_restart_ms;
        utc_ms(&tk, r[i].killed_utc, sizeof r[i].killed_utc);
        {
            struct timespec tb = tk;
            long add_ns = (long)(st.last_restart_ms * 1e6);
            tb.tv_sec += add_ns / 1000000000L;
            tb.tv_nsec += add_ns % 1000000000L;
            if (tb.tv_nsec >= 1000000000L) { tb.tv_sec++; tb.tv_nsec -= 1000000000L; }
            utc_ms(&tb, r[i].back_utc, sizeof r[i].back_utc);
        }
    }
    cg_sup_status(s, &st);
    cg_sup_stop(s);

    delivered = count_delivered(feed, sent, &dupes);
    {
        double mx = 0, sum = 0;
        for (i = 0; i < rounds; i++) { sum += r[i].restart_ms; if (r[i].restart_ms > mx) mx = r[i].restart_ms; }
        printf("  Kills: %d   back in: %.3f ms average, %.3f ms worst\n", rounds, sum / rounds, mx);
        printf("  Alarms sent: %u   written down: %u   lost: %u\n", sent, delivered, sent > delivered ? sent - delivered : 0);
    }

    if (json) {
        FILE *f = fopen(json, "w");
        if (!f) { perror(json); return 1; }
        write_json(f, label, label == autolabel, &u, r, rounds, sent, delivered, dupes, st.resent, when);
        fclose(f);
    }
    if (js) {
        FILE *f = fopen(js, "w");
        if (!f) { perror(js); return 1; }
        fprintf(f, "/* Clinic Guardian alarm-service kill test, written by cg-restart. Real measurement. */\nwindow.CG_RESTART = ");
        write_json(f, label, label == autolabel, &u, r, rounds, sent, delivered, dupes, st.resent, when);
        fprintf(f, ";\n");
        fclose(f);
    }
    return delivered == sent ? 0 : 3;
}
