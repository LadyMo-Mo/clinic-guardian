/*
 * cg-audit - the Night Audit: Clinic Guardian attacks itself, with no human
 * needed, and writes down the result where nobody can change it.
 *
 * Every night (cg-audit --at 06:00) or on demand (cg-audit), it:
 *
 *   1-5  kills the alarm service in five ways (SIGKILL, a crash with
 *        SIGSEGV, SIGABRT, SIGTERM, and two kills back to back) while alarms
 *        are on their way, and checks the supervisor starts a new one and
 *        that every alarm still reaches the alarm feed
 *   6    freezes the vaccine fridge's thermometer on one value and checks the
 *        brain says "thermometer not working - check by hand"
 *   7    unplugs the blood fridge's thermometer and checks the same
 *   8    sends a 290 V surge and checks the clinic is cut off the grid on
 *        that very reading, timing the decision
 *   9-11 edits an old ledger line, deletes one, and cuts lines off the end
 *        of a scratch ledger, and checks the verifier catches all three
 *   12   floods every CPU and checks the worst alarm time at real-time
 *        priority stays under its limit (runs the real cg-latency tool)
 *
 * Everything is measured on the machine it runs on and labelled with where.
 * The fridge readings and the grid are SIMULATED (cg_sim); the processes,
 * signals, timings, brain, supervisor and ledger are the real code. The
 * clinic's own ledger is never tampered with: the tamper tests use a
 * scratch copy. The results are sealed into the ledger given with --ledger
 * and written to results/audit.json (and a .js file for the dashboard).
 *
 * Plain C99 + POSIX (posix_spawn, signals, pthreads): builds for QNX 8.0
 * with `make qnx` like the rest of the guardian.
 *
 * Usage: cg-audit [--at HH:MM] [--ledger PATH] [--key-file PATH]
 *                 [--alarmd PATH] [--latency-tool PATH] [--work DIR]
 *                 [--label TEXT] [--json PATH] [--js PATH] [--limit-us N]
 *                 [--quick]
 *
 * SPDX-License-Identifier: MIT
 */
#include "cg_alarm.h"
#include "cg_brain.h"
#include "cg_clock.h"
#include "cg_ledger.h"
#include "cg_sim.h"
#include "cg_sup.h"
#include "cg_types.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

extern char **environ;

#define VERSION   "0.1.0"
#define MAX_TESTS 16
#define MAX_SEALED 64

typedef struct {
    char id[24];
    char name[80];
    char group[24];         /* service, sensor, power, ledger, latency     */
    int  passed;            /* 1 pass, 0 fail, -1 not run (skipped)        */
    char result[240];       /* one plain sentence                          */
    char measured[600];     /* JSON object body with the numbers           */
    double ms;              /* how long the test took                      */
} test_t;

typedef struct {
    const char *ledger, *key_file, *alarmd, *latency_tool, *work, *label;
    const char *json, *js, *at;
    double limit_us;
    int quick;
} options;

static test_t T[MAX_TESTS];
static int NT;
static unsigned alarms_sent_total, alarms_lost_total;
static int key_is_demo;

/* ------------------------------------------------------------------ */

static void json_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\') fputc('\\', f);
        if ((unsigned char)*s >= 0x20) fputc(*s, f);
    }
    fputc('"', f);
}

static test_t *new_test(const char *id, const char *group, const char *name)
{
    test_t *t = &T[NT++];
    memset(t, 0, sizeof *t);
    snprintf(t->id, sizeof t->id, "%s", id);
    snprintf(t->group, sizeof t->group, "%s", group);
    snprintf(t->name, sizeof t->name, "%s", name);
    return t;
}

static void say(test_t *t, int passed, const char *fmt, ...)
{
    va_list ap;
    t->passed = passed;
    va_start(ap, fmt);
    vsnprintf(t->result, sizeof t->result, fmt, ap);
    va_end(ap);
}

static void measured(test_t *t, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(t->measured, sizeof t->measured, fmt, ap);
    va_end(ap);
}

static void path_in(char *out, size_t len, const char *dir, const char *name)
{
    snprintf(out, len, "%s/%s", dir, name);
}

/* sibling program: same folder as this one */
static void sibling(char *out, size_t len, const char *argv0, const char *name)
{
    const char *slash = strrchr(argv0, '/');
    if (slash)
        snprintf(out, len, "%.*s/%s", (int)(slash - argv0), argv0, name);
    else
        snprintf(out, len, "./%s", name);
}

/* ---------------- 1-5: the alarm service ------------------------------ */

static void quiet_log(void *ctx, const char *kind, const char *text) { (void)ctx; (void)kind; (void)text; }

typedef struct {
    test_t  *t;
    uint32_t first, last;   /* alarm numbers this test sent */
    unsigned restarts;
    double   restart_ms[2];
    long     pids[3];
    int      sig;
    const char *how;
} svc_case;

static unsigned char *read_feed(const char *feed, uint32_t max_seq, unsigned *dupes)
{
    FILE *f = fopen(feed, "r");
    char line[600];
    unsigned char *seen = calloc(max_seq + 2, 1);
    *dupes = 0;
    if (!f || !seen) {
        if (f) fclose(f);
        return seen;
    }
    while (fgets(line, sizeof line, f)) {
        unsigned long q;
        if (line[0] != '#') continue;
        q = strtoul(line + 1, NULL, 10);
        if (q == 0 || q > max_seq) continue;
        if (seen[q]) (*dupes)++;
        seen[q] = 1;
    }
    fclose(f);
    return seen;
}

static int run_service_tests(const options *o)
{
    static const struct { const char *id, *name, *how; int sig; int twice; } C[5] = {
        { "svc-kill",   "Alarm service killed (SIGKILL)",          "killed with SIGKILL", SIGKILL, 0 },
        { "svc-crash",  "Alarm service crashes (SIGSEGV)",         "crashed with SIGSEGV", SIGSEGV, 0 },
        { "svc-abort",  "Alarm service aborts (SIGABRT)",          "aborted with SIGABRT", SIGABRT, 0 },
        { "svc-term",   "Alarm service told to stop (SIGTERM)",    "stopped with SIGTERM", SIGTERM, 0 },
        { "svc-double", "Alarm service killed twice in a row",     "killed, then killed again the moment it was back", SIGKILL, 1 },
    };
    svc_case sc[5];
    char feed[512], err[200];
    cg_sup *s;
    cg_service_status st;
    uint32_t seq = 0;
    unsigned dupes = 0;
    unsigned char *seen;
    int i;

    path_in(feed, sizeof feed, o->work, "audit-feed.log");
    remove(feed);
    memset(sc, 0, sizeof sc);
    for (i = 0; i < 5; i++) {
        sc[i].t = new_test(C[i].id, "service", C[i].name);
        sc[i].how = C[i].how;
        sc[i].sig = C[i].sig;
    }
    s = cg_sup_start(o->alarmd, feed, quiet_log, NULL, err, sizeof err);
    if (!s || !cg_sup_wait_idle(s, 3000)) {
        for (i = 0; i < 5; i++)
            say(sc[i].t, 0, "The alarm service could not be started: %s", s ? "it never said READY" : err);
        if (s) cg_sup_stop(s);
        return -1;
    }

    for (i = 0; i < 5; i++) {
        uint64_t t0 = cg_now_ns();
        int k, rounds = C[i].twice ? 2 : 1, r, ok = 1;
        sc[i].first = 0;
        for (k = 0; k < 3; k++) {
            seq = cg_sup_send(s, 0, "WARNING", "night audit: alarm before the service goes down");
            if (!sc[i].first) sc[i].first = seq;
        }
        cg_sup_wait_idle(s, 3000);
        cg_sup_status(s, &st);
        sc[i].pids[0] = st.pid;
        for (r = 0; r < rounds; r++) {
            /* one alarm in the pipe as it dies, two more while it is down */
            seq = cg_sup_send(s, 0, "CRITICAL", "night audit: alarm in flight as the service goes down");
            cg_sup_signal(s, C[i].sig);
            for (k = 0; k < 2; k++)
                seq = cg_sup_send(s, 0, "CRITICAL", "night audit: alarm sent while the service is down");
            if (r + 1 < rounds) {
                /* wait only until the new process is up, then hit it again */
                uint64_t end = cg_now_ns() + 3000000000ull;
                do {
                    cg_sleep_ms(1);
                    cg_sup_status(s, &st);
                } while ((!st.alive || st.pid == sc[i].pids[r]) && cg_now_ns() < end);
            } else if (!cg_sup_wait_idle(s, 5000)) {
                ok = 0;
            }
            cg_sup_status(s, &st);
            sc[i].pids[r + 1] = st.pid;
            sc[i].restart_ms[r] = st.last_restart_ms;
        }
        sc[i].last = seq;
        sc[i].restarts = (unsigned)rounds;
        sc[i].t->ms = (double)(cg_now_ns() - t0) / 1e6;
        if (!ok)
            sc[i].t->passed = 0, snprintf(sc[i].t->result, sizeof sc[i].t->result,
                                          "The alarm service did not come back within 5 s");
        else
            sc[i].t->passed = 2;  /* decided after the feed is read */
    }
    cg_sup_status(s, &st);
    cg_sup_stop(s);

    seen = read_feed(feed, seq, &dupes);
    for (i = 0; i < 5; i++) {
        unsigned sent = sc[i].last - sc[i].first + 1, got = 0;
        uint32_t q;
        test_t *t = sc[i].t;
        for (q = sc[i].first; q <= sc[i].last; q++)
            if (seen && seen[q]) got++;
        alarms_sent_total += sent;
        alarms_lost_total += sent - got;
        if (C[i].twice)
            measured(t, "\"signal\":\"SIGKILL\",\"kills\":2,\"restart_ms\":[%.3f,%.3f],\"pids\":[%ld,%ld,%ld],"
                        "\"alarms_sent\":%u,\"alarms_delivered\":%u,\"alarms_lost\":%u",
                     sc[i].restart_ms[0], sc[i].restart_ms[1], sc[i].pids[0], sc[i].pids[1], sc[i].pids[2],
                     sent, got, sent - got);
        else
            measured(t, "\"signal\":\"%s\",\"restart_ms\":%.3f,\"old_pid\":%ld,\"new_pid\":%ld,"
                        "\"alarms_sent\":%u,\"alarms_delivered\":%u,\"alarms_lost\":%u",
                     C[i].sig == SIGKILL ? "SIGKILL" : C[i].sig == SIGSEGV ? "SIGSEGV" :
                     C[i].sig == SIGABRT ? "SIGABRT" : "SIGTERM",
                     sc[i].restart_ms[0], sc[i].pids[0], sc[i].pids[1], sent, got, sent - got);
        if (t->passed == 2) {
            int pass = got == sent && sc[i].pids[1] != sc[i].pids[0] && sc[i].pids[1] > 0 &&
                       (!C[i].twice || (sc[i].pids[2] != sc[i].pids[1] && sc[i].pids[2] > 0));
            if (C[i].twice)
                say(t, pass, "%s: back in %.2f ms and %.2f ms. %u of %u alarms delivered, %u lost.",
                    "Killed twice", sc[i].restart_ms[0], sc[i].restart_ms[1], got, sent, sent - got);
            else
                say(t, pass, "%c%s: a new process was ready %.2f ms later. %u of %u alarms delivered, %u lost.",
                    sc[i].how[0] - 32, sc[i].how + 1, sc[i].restart_ms[0], got, sent, sent - got);
        }
    }
    (void)dupes;
    free(seen);
    return 0;
}

/* ---------------- 6-8: sensors and power (real brain, simulated plant) - */

typedef struct {
    cg_sim   *sim;
    cg_alarms al;
    cg_brain  b;
} plant;

static int plant_start(plant *p, uint32_t warm_minutes)
{
    cg_frame f;
    cg_command c;
    uint32_t i;
    memset(p, 0, sizeof *p);
    p->sim = cg_sim_create("normal", 3, NULL, NULL);
    if (!p->sim) return -1;
    cg_alarms_init(&p->al);
    cg_brain_init(&p->b, &p->al);
    for (i = 0; i < warm_minutes; i++) {
        cg_sim_sample(p->sim, &f);
        cg_brain_process(&p->b, &f, &c);
        cg_sim_advance(p->sim, &c);
    }
    return 0;
}

static void run_stuck_test(void)
{
    test_t *t = new_test("sensor-stuck", "sensor", "Vaccine fridge thermometer stuck on one value");
    plant p;
    cg_frame f;
    cg_command c;
    float frozen = 0;
    int i, false_alarm = 0, found = -1, judged_after = 0;
    uint64_t t0 = cg_now_ns();

    if (plant_start(&p, 30) != 0) { say(t, 0, "Could not start the simulated clinic"); return; }
    false_alarm = cg_alarm_is_active(&p.al, "vaccine_fridge", "SENSOR_STUCK");
    for (i = 0; i < 60; i++) {
        cg_sim_sample(p.sim, &f);
        if (i == 0) frozen = f.dev[DEV_VACCINE_FRIDGE].temp_c;
        f.dev[DEV_VACCINE_FRIDGE].temp_c = frozen;       /* the fault */
        cg_brain_process(&p.b, &f, &c);
        cg_sim_advance(p.sim, &c);
        if (found < 0 && cg_alarm_is_active(&p.al, "vaccine_fridge", "SENSOR_STUCK"))
            found = i + 1;
    }
    /* once stuck, the brain must not judge the frozen value as a real one */
    judged_after = cg_alarm_is_active(&p.al, "vaccine_fridge", "TEMP_HIGH") ||
                   cg_alarm_is_active(&p.al, "vaccine_fridge", "TEMP_LOW");
    cg_sim_destroy(p.sim);
    t->ms = (double)(cg_now_ns() - t0) / 1e6;
    measured(t, "\"frozen_value_c\":%.2f,\"detected_after_sim_min\":%d,\"window_min\":%d,\"false_alarm_before\":%s",
             frozen, found, CG_TREND_WINDOW, false_alarm ? "true" : "false");
    if (found > 0 && !false_alarm && !judged_after)
        say(t, 1, "Thermometer frozen at %.2f C: \"thermometer not working - check by hand\" raised after %d simulated minutes, no false alarm before.",
            frozen, found);
    else if (found < 0)
        say(t, 0, "Thermometer frozen at %.2f C for 60 simulated minutes and no alarm was raised.", frozen);
    else
        say(t, 0, "Stuck thermometer found after %d min, but %s.", found,
            false_alarm ? "it alarmed before the fault" : "a reading from the stuck probe was still judged");
}

static void run_unplugged_test(void)
{
    test_t *t = new_test("sensor-unplugged", "sensor", "Blood fridge thermometer unplugged");
    plant p;
    cg_frame f;
    cg_command c;
    int found = -1, i;
    uint64_t t0 = cg_now_ns();

    if (plant_start(&p, 30) != 0) { say(t, 0, "Could not start the simulated clinic"); return; }
    for (i = 0; i < 5; i++) {
        cg_sim_sample(p.sim, &f);
        f.dev[DEV_BLOOD_FRIDGE].sensor_ok = 0;            /* the fault */
        cg_brain_process(&p.b, &f, &c);
        cg_sim_advance(p.sim, &c);
        if (found < 0 && cg_alarm_is_active(&p.al, "blood_fridge", "SENSOR_FAULT"))
            found = i;
    }
    cg_sim_destroy(p.sim);
    t->ms = (double)(cg_now_ns() - t0) / 1e6;
    measured(t, "\"detected_after_sim_min\":%d", found);
    if (found == 0)
        say(t, 1, "Probe unplugged: \"thermometer not working - check by hand\" raised on the first reading without it.");
    else
        say(t, 0, "Probe unplugged and the alarm %s.", found < 0 ? "never came" : "came late");
}

static int cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

static void run_surge_test(int trials)
{
    test_t *t = new_test("power-surge", "power", "Voltage surge on the grid");
    plant p;
    cg_frame f;
    cg_command c;
    uint64_t *ns = calloc((size_t)trials, sizeof *ns), sum = 0;
    int i, cut = 0, alarm = 0;
    uint64_t t0 = cg_now_ns();

    if (!ns || plant_start(&p, 30) != 0) { say(t, 0, "Could not start the simulated clinic"); free(ns); return; }
    cg_sim_sample(p.sim, &f);
    f.power.grid_ok = 1;
    f.power.grid_v = 290.0f;                              /* the fault */
    for (i = 0; i < trials; i++) {
        cg_alarms al = p.al;
        cg_brain b = p.b;
        uint64_t a, z;
        b.alarms = &al;
        a = cg_now_ns();
        f.t_sampled_ns = a;
        cg_brain_process(&b, &f, &c);
        z = cg_now_ns();
        ns[i] = z - a;
        sum += ns[i];
        if (c.grid_connect == 0) cut++;
        if (cg_alarm_is_active(&al, "power", "SURGE")) alarm++;
    }
    cg_sim_destroy(p.sim);
    qsort(ns, (size_t)trials, sizeof *ns, cmp_u64);
    t->ms = (double)(cg_now_ns() - t0) / 1e6;
    measured(t, "\"surge_v\":290,\"limit_v\":270,\"trials\":%d,\"cut_off_on_first_reading\":%d,"
                "\"decision_us\":{\"min\":%.2f,\"avg\":%.2f,\"max\":%.2f},"
                "\"note\":\"Time for the brain to decide to cut the clinic off the grid, from the surge reading to the command. "
                "There is no real relay here, so the relay's own switching time is not included.\"",
             trials, cut, ns[0] / 1e3, (double)sum / trials / 1e3, ns[trials - 1] / 1e3);
    if (cut == trials && alarm == trials)
        say(t, 1, "290 V surge: the clinic was cut off the grid on that same reading in all %d tries. "
                  "Decision took %.1f us on average, %.1f us at worst.", trials, (double)sum / trials / 1e3, ns[trials - 1] / 1e3);
    else
        say(t, 0, "290 V surge: cut off in only %d of %d tries.", cut, trials);
    free(ns);
}

/* ---------------- 9-11: the ledger ------------------------------------ */

static int copy_lines(const char *from, const char *to, int skip_line, int edit_line, int keep_first)
{
    FILE *in = fopen(from, "r"), *out = fopen(to, "w");
    char line[2048];
    int n = 0;
    if (!in || !out) {
        if (in) fclose(in);
        if (out) fclose(out);
        return -1;
    }
    while (fgets(line, sizeof line, in)) {
        n++;
        if (n == skip_line) continue;
        if (keep_first && n > keep_first) break;
        if (n == edit_line) {
            /* change one reading: the first digit after "temp=" or the
             * first digit in the message field, as a person editing it would */
            char *p = strstr(line, "temp=");
            if (!p) {
                int bars = 0;
                for (p = line; *p && bars < 5; p++)
                    if (*p == '|') bars++;
            }
            for (; p && *p && *p != '|'; p++)
                if (*p >= '0' && *p <= '9') { *p = *p == '9' ? '1' : (char)(*p + 1); break; }
        }
        fputs(line, out);
    }
    fclose(in);
    fclose(out);
    return n;
}

static void run_ledger_tests(const options *o, const uint8_t *key, size_t klen)
{
    test_t *te = new_test("ledger-edit", "ledger", "Someone edits an old record");
    test_t *td = new_test("ledger-delete", "ledger", "Someone deletes a record");
    test_t *tc = new_test("ledger-cut", "ledger", "Someone cuts the newest records off");
    char clean[512], bad[512], err[200], anchor[65];
    cg_ledger *lg;
    cg_ledger_report rep;
    int i, rc;
    uint64_t t0 = cg_now_ns();

    path_in(clean, sizeof clean, o->work, "audit-scratch-ledger.log");
    path_in(bad, sizeof bad, o->work, "audit-scratch-tampered.log");
    remove(clean);
    lg = cg_ledger_open(clean, key, klen, err, sizeof err);
    if (!lg) {
        say(te, 0, "Could not make the scratch ledger: %s", err);
        say(td, 0, "Could not make the scratch ledger: %s", err);
        say(tc, 0, "Could not make the scratch ledger: %s", err);
        return;
    }
    for (i = 0; i < 24; i++) {
        char msg[120];
        snprintf(msg, sizeof msg, "temp=%.2f low=%.2f high=%.2f (scratch record for the night audit)",
                 4.0 + (i % 7) * 0.3, 3.6 + (i % 5) * 0.2, 5.1 + (i % 3) * 0.4);
        cg_ledger_append(lg, (uint32_t)(i * 60), "TEMP_HOURLY", "vaccine_fridge", msg);
    }
    snprintf(anchor, sizeof anchor, "%s", cg_ledger_head(lg));
    cg_ledger_close(lg);

    rc = cg_ledger_verify(clean, key, klen, &rep);
    if (rc != 0) {
        say(te, 0, "The untouched scratch ledger did not verify: %s", rep.reason);
        say(td, 0, "The untouched scratch ledger did not verify: %s", rep.reason);
        say(tc, 0, "The untouched scratch ledger did not verify: %s", rep.reason);
        return;
    }

    /* edit line 5 */
    copy_lines(clean, bad, 0, 5, 0);
    rc = cg_ledger_verify(bad, key, klen, &rep);
    te->ms = (double)(cg_now_ns() - t0) / 1e6;
    measured(te, "\"lines\":24,\"edited_line\":5,\"verifier_result\":%d,\"caught_at_line\":%llu,\"reason\":",
             rc, (unsigned long long)rep.bad_line);
    {
        size_t L = strlen(te->measured);
        snprintf(te->measured + L, sizeof te->measured - L, "\"%.150s\"", rep.reason);
    }
    if (rc == 1 && rep.bad_line == 5)
        say(te, 1, "One digit changed in record 5 of 24: the verifier caught it at line 5.");
    else
        say(te, 0, "One digit changed in record 5 of 24 and the verifier %s.", rc == 1 ? "flagged the wrong line" : "did not notice");

    /* delete line 9 */
    t0 = cg_now_ns();
    copy_lines(clean, bad, 9, 0, 0);
    rc = cg_ledger_verify(bad, key, klen, &rep);
    td->ms = (double)(cg_now_ns() - t0) / 1e6;
    measured(td, "\"lines\":24,\"deleted_line\":9,\"verifier_result\":%d,\"caught_at_line\":%llu",
             rc, (unsigned long long)rep.bad_line);
    if (rc == 1 && rep.bad_line == 9)
        say(td, 1, "Record 9 of 24 deleted: the verifier caught the gap at line 9.");
    else
        say(td, 0, "Record 9 of 24 deleted and the verifier %s.", rc == 1 ? "flagged the wrong line" : "did not notice");

    /* cut the last 3 lines: the chain alone still checks, the anchor must catch it */
    t0 = cg_now_ns();
    copy_lines(clean, bad, 0, 0, 21);
    rc = cg_ledger_verify(bad, key, klen, &rep);
    tc->ms = (double)(cg_now_ns() - t0) / 1e6;
    {
        int caught = rc == 0 && strcmp(rep.head, anchor) != 0;
        measured(tc, "\"lines\":24,\"kept\":21,\"chain_alone_checks\":%s,\"head_matches_anchor\":%s",
                 rc == 0 ? "true" : "false", strcmp(rep.head, anchor) == 0 ? "true" : "false");
        if (caught)
            say(tc, 1, "Last 3 of 24 records cut off: the chain still looks whole, but its newest seal no longer matches "
                       "the anchor kept off the record, so the cut is caught.");
        else
            say(tc, 0, "Last 3 of 24 records cut off and the anchor check did not catch it.");
    }
    remove(bad);
    remove(clean);
}

/* ---------------- 12: latency under a CPU flood ------------------------ */

static const char *after(const char *s, const char *key)
{
    const char *p = strstr(s, key);
    return p ? p + strlen(key) : NULL;
}

static void run_latency_test(const options *o)
{
    test_t *t = new_test("latency-flood", "latency", "Alarm speed with every CPU flooded");
    char out[512], samples[16], *buf = NULL;
    char *argv[12];
    pid_t pid;
    int status = 0, rc, a = 0;
    long size;
    FILE *f;
    const char *rt, *p;
    double worst = -1, avg = -1, nworst = -1;
    int granted = 0;
    uint64_t t0 = cg_now_ns();
    posix_spawn_file_actions_t fa;

    path_in(out, sizeof out, o->work, "audit-latency.json");
    remove(out);
    snprintf(samples, sizeof samples, "%d", o->quick ? 500 : 2000);
    argv[a++] = (char *)o->latency_tool;
    argv[a++] = "-n"; argv[a++] = samples;
    argv[a++] = "-q";
    argv[a++] = "-o"; argv[a++] = out;
    argv[a++] = "-L"; argv[a++] = (char *)o->label;
    argv[a] = NULL;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    rc = posix_spawn(&pid, o->latency_tool, &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    if (rc != 0) {
        say(t, -1, "Not run: the latency tool could not be started (%s).", strerror(rc));
        return;
    }
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
        ;
    t->ms = (double)(cg_now_ns() - t0) / 1e6;
    f = fopen(out, "r");
    if (f) {
        fseek(f, 0, SEEK_END);
        size = ftell(f);
        fseek(f, 0, SEEK_SET);
        buf = calloc((size_t)size + 1, 1);
        if (buf && fread(buf, 1, (size_t)size, f) != (size_t)size) { free(buf); buf = NULL; }
        fclose(f);
    }
    if (!buf) {
        say(t, -1, "Not run: the latency tool wrote no results.");
        return;
    }
    p = after(buf, "\"name\":\"normal\"");
    if (p && (p = after(p, "\"max_us\":"))) nworst = atof(p);
    rt = after(buf, "\"name\":\"realtime\"");
    if (rt) {
        granted = (p = after(rt, "\"rt_granted\":")) && !strncmp(p, "true", 4);
        if ((p = after(rt, "\"avg_us\":"))) avg = atof(p);
        if ((p = after(rt, "\"max_us\":"))) worst = atof(p);
    }
    free(buf);
    remove(out);
    measured(t, "\"samples\":%s,\"limit_us\":%.0f,\"rt_granted\":%s,\"realtime_avg_us\":%.2f,\"realtime_worst_us\":%.2f,"
                "\"normal_worst_us\":%.2f,\"tool\":\"cg-latency\"",
             samples, o->limit_us, granted ? "true" : "false", avg, worst, nworst);
    if (!granted) {
        say(t, -1, "Not run: this system did not grant real-time priority, so the limit cannot be checked fairly here "
                   "(normal priority worst %.0f us).", nworst);
        return;
    }
    if (worst > 0 && worst <= o->limit_us)
        say(t, 1, "%s alarms with every CPU flooded: worst %.1f us at real-time priority, under the %.0f us limit "
                  "(normal priority worst %.0f us).", samples, worst, o->limit_us, nworst);
    else
        say(t, 0, "%s alarms with every CPU flooded: worst %.1f us at real-time priority, over the %.0f us limit.",
            samples, worst, o->limit_us);
}

/* ---------------- report, seal, write --------------------------------- */

static void write_json(FILE *f, const options *o, const struct utsname *u, const char *when,
                       const char *trigger, char sealed[][1024], int nsealed, const char *head,
                       int ledger_ok, double total_ms)
{
    int i, passed = 0, failed = 0, skipped = 0;
    for (i = 0; i < NT; i++) {
        if (T[i].passed == 1) passed++;
        else if (T[i].passed == 0) failed++;
        else skipped++;
    }
    fprintf(f, "{\"schema\":\"clinic-guardian.audit.v1\",\"tool\":\"cg-audit " VERSION "\",\n \"measured_on\":");
    json_str(f, o->label);
    fprintf(f, ",\n \"host\":{\"sysname\":");
    json_str(f, u->sysname);
    fprintf(f, ",\"release\":");
    json_str(f, u->release);
    fprintf(f, ",\"machine\":");
    json_str(f, u->machine);
    fprintf(f, "},\n \"timestamp_utc\":\"%s\",\"trigger\":\"%s\",\"schedule\":\"%s\",\"duration_ms\":%.1f,\n",
            when, trigger, o->at ? o->at : "06:00", total_ms);
    fprintf(f, " \"what\":\"Clinic Guardian attacks itself: kills the alarm service, freezes and unplugs thermometers, "
               "sends a voltage surge, tampers with a scratch ledger and floods the CPU, then checks every safeguard caught it. "
               "Fridges and the grid are SIMULATED; the processes, signals, timings and checks are real.\",\n");
    fprintf(f, " \"passed\":%d,\"failed\":%d,\"skipped\":%d,\"total\":%d,\"alarms_sent\":%u,\"alarms_lost\":%u,\n",
            passed, failed, skipped, NT, alarms_sent_total, alarms_lost_total);
    fprintf(f, " \"tests\":[");
    for (i = 0; i < NT; i++) {
        fprintf(f, "%s\n  {\"id\":\"%s\",\"group\":\"%s\",\"name\":", i ? "," : "", T[i].id, T[i].group);
        json_str(f, T[i].name);
        fprintf(f, ",\"status\":\"%s\",\"result\":", T[i].passed == 1 ? "pass" : T[i].passed == 0 ? "fail" : "not run");
        json_str(f, T[i].result);
        fprintf(f, ",\"took_ms\":%.1f,\"measured\":{%s}}", T[i].ms, T[i].measured);
    }
    fprintf(f, "\n ],\n \"sealed\":{\"ledger\":");
    json_str(f, o->ledger);
    fprintf(f, ",\"ok\":%s,\"head\":\"%s\",", ledger_ok ? "true" : "false", head);
    /* the demo key is public anyway; publishing it lets any browser re-check
     * the seals. A clinic's own key is never written out. */
    if (key_is_demo)
        fprintf(f, "\"demo_key\":\"%s\",", CG_LEDGER_DEMO_KEY);
    fprintf(f, "\"lines\":[");
    for (i = 0; i < nsealed; i++) {
        fprintf(f, "%s\n  ", i ? "," : "");
        json_str(f, sealed[i]);
    }
    fprintf(f, "\n ]}}\n");
}

/* collect the ledger lines with seq >= from_seq (the ones this run wrote) */
static int read_sealed(const char *path, uint64_t from_seq, char out[][1024], int max)
{
    FILE *f = fopen(path, "r");
    char line[1024];
    int n = 0;
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        size_t L = strlen(line);
        if (L && line[L - 1] == '\n') line[--L] = 0;
        if ((uint64_t)strtoull(line, NULL, 10) >= from_seq && n < max)
            snprintf(out[n++], 1024, "%s", line);
    }
    fclose(f);
    return n;
}

static int run_once(const options *o, const char *trigger)
{
    static char sealed[MAX_SEALED][1024];
    uint8_t key[CG_LEDGER_MAX_KEY];
    size_t klen = 0;
    int demo = 0, i, nsealed = 0, passed = 0, failed = 0, skipped = 0, ledger_ok = 0;
    char err[200], when[32], head[65] = "";
    struct utsname u;
    cg_ledger *lg;
    uint64_t first_seq = 0, t0 = cg_now_ns();

    NT = 0;
    alarms_sent_total = alarms_lost_total = 0;
    uname(&u);
    cg_utc_iso(when, sizeof when);
    mkdir(o->work, 0755);
    if (cg_ledger_load_key(o->key_file, key, &klen, &demo) != 0) {
        key_is_demo = 0;
        fprintf(stderr, "cannot read the ledger key\n");
        return 1;
    }
    key_is_demo = demo;

    printf("Clinic Guardian - Night Audit (%s, %s)\n  Measured on: %s\n", trigger, when, o->label);
    run_service_tests(o);
    run_stuck_test();
    run_unplugged_test();
    run_surge_test(o->quick ? 200 : 1000);
    run_ledger_tests(o, key, klen);
    run_latency_test(o);

    for (i = 0; i < NT; i++) {
        if (T[i].passed == 1) passed++;
        else if (T[i].passed == 0) failed++;
        else skipped++;
        printf("  %-5s %-48s %s\n", T[i].passed == 1 ? "PASS" : T[i].passed == 0 ? "FAIL" : "SKIP", T[i].name, T[i].result);
    }
    printf("  %d of %d self-tests passed, %d failed, %d not run. Alarms: %u sent, %u lost.\n",
           passed, NT, failed, skipped, alarms_sent_total, alarms_lost_total);

    /* seal it into the guardian's tamper-proof ledger */
    lg = cg_ledger_open(o->ledger, key, klen, err, sizeof err);
    if (lg) {
        char msg[400];
        first_seq = cg_ledger_count(lg) + 1;
        snprintf(msg, sizeof msg, "Night Audit started (%s) on %s", trigger, o->label);
        cg_ledger_append(lg, 0, "AUDIT_START", "audit", msg);
        for (i = 0; i < NT; i++) {
            snprintf(msg, sizeof msg, "%s %.23s: %.240s", T[i].passed == 1 ? "PASS" : T[i].passed == 0 ? "FAIL" : "NOT RUN",
                     T[i].id, T[i].result);
            cg_ledger_append(lg, 0, "AUDIT_TEST", "audit", msg);
        }
        snprintf(msg, sizeof msg, "Night Audit done: %d of %d passed, %d failed, %d not run, %u alarms sent, %u lost",
                 passed, NT, failed, skipped, alarms_sent_total, alarms_lost_total);
        cg_ledger_append(lg, 0, "AUDIT_DONE", "audit", msg);
        cg_ledger_sync(lg);
        snprintf(head, sizeof head, "%s", cg_ledger_head(lg));
        cg_ledger_close(lg);
        {
            cg_ledger_report rep;
            ledger_ok = cg_ledger_verify(o->ledger, key, klen, &rep) == 0;
        }
        nsealed = read_sealed(o->ledger, first_seq, sealed, MAX_SEALED);
        printf("  Sealed into %s (newest seal %.16s...)%s\n", o->ledger, head, demo ? " with the demo key" : "");
    } else {
        fprintf(stderr, "  could not seal the results into %s: %s\n", o->ledger, err);
    }

    {
        double total = (double)(cg_now_ns() - t0) / 1e6;
        if (o->json) {
            FILE *f = fopen(o->json, "w");
            if (f) { write_json(f, o, &u, when, trigger, sealed, nsealed, head, ledger_ok, total); fclose(f); }
            else perror(o->json);
        }
        if (o->js) {
            FILE *f = fopen(o->js, "w");
            if (f) {
                fprintf(f, "/* Clinic Guardian Night Audit, written by cg-audit. Real measurements; fridges and grid SIMULATED. */\nwindow.CG_AUDIT = ");
                write_json(f, o, &u, when, trigger, sealed, nsealed, head, ledger_ok, total);
                fprintf(f, ";\n");
                fclose(f);
            } else perror(o->js);
        }
    }
    return failed ? 3 : 0;
}

/* seconds from now until the next local HH:MM */
static long seconds_until(const char *hhmm)
{
    int h = 6, m = 0;
    time_t now = time(NULL), then;
    struct tm tm;
    sscanf(hhmm, "%d:%d", &h, &m);
    localtime_r(&now, &tm);
    tm.tm_hour = h;
    tm.tm_min = m;
    tm.tm_sec = 0;
    then = mktime(&tm);
    if (then <= now) {
        tm.tm_mday += 1;
        then = mktime(&tm);
    }
    return (long)(then - now);
}

int main(int argc, char **argv)
{
    options o;
    static char alarmd[512], lat[512], autolabel[300];
    struct utsname u;
    int i;

    memset(&o, 0, sizeof o);
    o.ledger = "guardian-ledger.log";
    o.work = "/tmp/cg-audit";
    o.limit_us = 1000.0;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        int more = i + 1 < argc;
        if (!strcmp(a, "--at") && more) o.at = argv[++i];
        else if ((!strcmp(a, "--ledger") || !strcmp(a, "-l")) && more) o.ledger = argv[++i];
        else if ((!strcmp(a, "--key-file") || !strcmp(a, "-k")) && more) o.key_file = argv[++i];
        else if (!strcmp(a, "--alarmd") && more) o.alarmd = argv[++i];
        else if (!strcmp(a, "--latency-tool") && more) o.latency_tool = argv[++i];
        else if (!strcmp(a, "--work") && more) o.work = argv[++i];
        else if ((!strcmp(a, "--label") || !strcmp(a, "-L")) && more) o.label = argv[++i];
        else if (!strcmp(a, "--json") && more) o.json = argv[++i];
        else if (!strcmp(a, "--js") && more) o.js = argv[++i];
        else if (!strcmp(a, "--limit-us") && more) o.limit_us = atof(argv[++i]);
        else if (!strcmp(a, "--quick")) o.quick = 1;
        else {
            fprintf(stderr,
                    "usage: %s [--at HH:MM] [--ledger PATH] [--key-file PATH] [--alarmd PATH]\n"
                    "          [--latency-tool PATH] [--work DIR] [--label TEXT] [--json PATH] [--js PATH]\n"
                    "          [--limit-us N] [--quick]\n"
                    "  no --at: run the Night Audit once now (on demand)\n"
                    "  --at HH:MM: run it every night at that local time, forever\n", argv[0]);
            return 2;
        }
    }
    if (!o.alarmd) { sibling(alarmd, sizeof alarmd, argv[0], "cg-alarmd"); o.alarmd = alarmd; }
    if (!o.latency_tool) { sibling(lat, sizeof lat, argv[0], "cg-latency"); o.latency_tool = lat; }
    uname(&u);
    snprintf(autolabel, sizeof autolabel, "%s %s (%s)", u.sysname, u.release, u.machine);
    if (!o.label) o.label = autolabel;

    if (!o.at)
        return run_once(&o, "on demand");
    for (;;) {
        long s = seconds_until(o.at);
        printf("Night Audit: next run at %s (in %ld min)\n", o.at, s / 60);
        fflush(stdout);
        while (s > 0) {
            unsigned chunk = s > 600 ? 600 : (unsigned)s;
            sleep(chunk);
            s = seconds_until(o.at);
            if (s > 86000) break;      /* the time has just passed */
        }
        run_once(&o, "nightly");
        fflush(stdout);
        sleep(61);
    }
}
