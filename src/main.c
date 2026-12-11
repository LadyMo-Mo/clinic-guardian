/*
 * Clinic Guardian - core layer.
 *
 * One real-time safety brain for a clinic's life-critical equipment:
 * vaccine and blood fridges, a newborn incubator and an oxygen concentrator,
 * plus the clinic's battery, solar and grid supply.
 *
 *   simulator (main thread) --MsgSend(frame)--> brain thread
 *                           <--MsgReply(power command)--
 *
 * Alarms go to the console and to a tamper-proof ledger.
 *
 * SPDX-License-Identifier: MIT
 */
#include "cg_alarm.h"
#include "cg_brain.h"
#include "cg_clock.h"
#include "cg_ipc.h"
#include "cg_ledger.h"
#include "cg_sim.h"
#include "cg_types.h"

#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CG_VERSION "0.1.0-core"

typedef struct {
    const char *scenario;
    const char *ledger_path;
    const char *key_file;
    const char *state_file;
    unsigned    tick_ms;
    unsigned    seed;
    int         color;
    int         quiet;
} options;

typedef struct {
    options         opt;
    cg_ledger      *ledger;
    cg_sim         *sim;
    pthread_mutex_t out_lock;
    uint32_t        start_of_day;
} app;

static volatile sig_atomic_t g_stop;

static void on_signal(int sig) { (void)sig; g_stop = 1; }

/* ------------------------------------------------------------------ */
/* console output                                                       */

#define C_RESET  "\033[0m"
#define C_DIM    "\033[2m"
#define C_BOLD   "\033[1m"
#define C_RED    "\033[1;31m"
#define C_YELLOW "\033[33m"
#define C_GREEN  "\033[32m"
#define C_CYAN   "\033[36m"

static const char *col(const app *ap, const char *c) { return ap->opt.color ? c : ""; }

static void clock_str(const app *ap, uint32_t sim_minute, char *buf, size_t len)
{
    uint32_t m = (ap->start_of_day + sim_minute) % 1440u;
    snprintf(buf, len, "%02u:%02u", m / 60u, m % 60u);
}

static void narrate(void *ctx, uint32_t sim_minute, const char *text)
{
    app *ap = ctx;
    char clk[8];
    clock_str(ap, sim_minute, clk, sizeof clk);
    pthread_mutex_lock(&ap->out_lock);
    printf("%s[%s] SCENARIO  %s%s\n", col(ap, C_CYAN), clk, text, col(ap, C_RESET));
    fflush(stdout);
    pthread_mutex_unlock(&ap->out_lock);
    cg_ledger_append(ap->ledger, sim_minute, "SCENARIO", "simulator", text);
}

static void console_sink(void *ctx, const cg_alarm_event *ev)
{
    app *ap = ctx;
    char clk[8];
    const char *c, *what;

    if (ap->opt.quiet && ev->kind == EV_NOTICE && ev->sev == SEV_INFO)
        return;
    clock_str(ap, ev->sim_minute, clk, sizeof clk);
    switch (ev->kind) {
    case EV_RAISE:      what = "ALARM    "; break;
    case EV_ESCALATE:   what = "ESCALATE "; break;
    case EV_DEESCALATE: what = "EASED    "; break;
    case EV_CLEAR:      what = "CLEARED  "; break;
    default:            what = "POWER    "; break;
    }
    if (ev->kind == EV_CLEAR)
        c = col(ap, C_GREEN);
    else if (ev->sev == SEV_CRITICAL)
        c = col(ap, C_RED);
    else if (ev->sev == SEV_WARNING)
        c = col(ap, C_YELLOW);
    else
        c = col(ap, C_DIM);

    pthread_mutex_lock(&ap->out_lock);
    if (ev->kind == EV_CLEAR)
        printf("%s[%s] %s%-8s %s/%s cleared after %u min%s\n", c, clk, what,
               cg_severity_name(ev->sev), ev->source, ev->code, ev->duration_min,
               col(ap, C_RESET));
    else if (ev->kind == EV_NOTICE)
        printf("%s[%s] %s%s%s\n", c, clk, what, ev->text, col(ap, C_RESET));
    else
        printf("%s[%s] %s%-8s %s  %s(%.0f us)%s\n", c, clk, what,
               cg_severity_name(ev->sev), ev->text, col(ap, C_DIM),
               (double)ev->latency_ns / 1000.0, col(ap, C_RESET));
    fflush(stdout);
    pthread_mutex_unlock(&ap->out_lock);
}

static void ledger_sink(void *ctx, const cg_alarm_event *ev)
{
    app *ap = ctx;
    char kind[32], msg[320];
    switch (ev->kind) {
    case EV_RAISE:      snprintf(kind, sizeof kind, "RAISE_%s", cg_severity_name(ev->sev)); break;
    case EV_ESCALATE:   snprintf(kind, sizeof kind, "ESCALATE_%s", cg_severity_name(ev->sev)); break;
    case EV_DEESCALATE: snprintf(kind, sizeof kind, "EASE_%s", cg_severity_name(ev->sev)); break;
    case EV_CLEAR:      snprintf(kind, sizeof kind, "CLEAR"); break;
    default:            snprintf(kind, sizeof kind, "POWER"); break;
    }
    if (ev->kind == EV_CLEAR)
        snprintf(msg, sizeof msg, "%s cleared after %u min", ev->code, ev->duration_min);
    else
        snprintf(msg, sizeof msg, "%s: %s", ev->code, ev->text);
    cg_ledger_append(ap->ledger, ev->sim_minute, kind, ev->source, msg);
    if (ev->sev == SEV_CRITICAL)
        cg_ledger_sync(ap->ledger);   /* critical evidence hits the disk now */
}

/* ------------------------------------------------------------------ */
/* per-frame hook: hourly status, temperature record, state file        */

static void fmt_temp(char *buf, size_t len, float t)
{
    if (isnan(t))
        snprintf(buf, len, "--");
    else
        snprintf(buf, len, "%.1fC", t);
}

static void write_state(app *ap, const cg_brain *b, const cg_frame *f)
{
    char tmp[512];
    FILE *fp;
    int i, first = 1;

    snprintf(tmp, sizeof tmp, "%s.tmp", ap->opt.state_file);
    fp = fopen(tmp, "w");
    if (!fp)
        return;
    fprintf(fp, "{\n  \"version\": \"%s\",\n  \"sim_minute\": %u,\n", CG_VERSION, f->sim_minute);
    fprintf(fp, "  \"power\": {\"grid_ok\": %s, \"battery_soc\": %.3f, \"solar_w\": %.0f, "
                "\"load_w\": %.0f, \"runtime_h\": %.1f},\n",
            f->power.grid_ok ? "true" : "false", f->power.battery_soc,
            f->power.solar_w, f->power.load_w, b->power.runtime_h);
    fprintf(fp, "  \"loads\": {");
    for (i = 0; i < CG_NUM_LOADS; i++)
        fprintf(fp, "%s\"%s\": {\"on\": %s, \"tier\": \"%s\"}", i ? ", " : "",
                cg_load_name((cg_load_id)i), b->power.on[i] ? "true" : "false",
                cg_tier_name(cg_load_specs[i].tier));
    fprintf(fp, "},\n  \"devices\": {");
    for (i = 0; i < CG_NUM_DEVICES; i++) {
        const cg_reading *r = &f->dev[i];
        fprintf(fp, "%s\"%s\": {", i ? ", " : "", cg_device_name((cg_device_id)i));
        if (i == DEV_OXYGEN)
            fprintf(fp, "\"o2_purity\": %.1f, \"flow_lpm\": %.1f", r->o2_purity, r->o2_flow_lpm);
        else if (isnan(r->temp_c))
            fprintf(fp, "\"temp_c\": null");
        else
            fprintf(fp, "\"temp_c\": %.2f", r->temp_c);
        fprintf(fp, ", \"powered\": %s, \"sensor_ok\": %s}", r->powered ? "true" : "false",
                r->sensor_ok ? "true" : "false");
    }
    fprintf(fp, "},\n  \"active_alarms\": [");
    for (i = 0; i < CG_MAX_ALARMS; i++) {
        const cg_alarm *al = &b->alarms->alarms[i];
        if (!al->active)
            continue;
        fprintf(fp, "%s\n    {\"source\": \"%s\", \"code\": \"%s\", \"severity\": \"%s\", \"since_minute\": %u}",
                first ? "" : ",", al->source, al->code, cg_severity_name(al->sev), al->raised_minute);
        first = 0;
    }
    fprintf(fp, "%s]\n}\n", first ? "" : "\n  ");
    fclose(fp);
    rename(tmp, ap->opt.state_file);
}

static void on_frame(void *ctx, const cg_brain *b, const cg_frame *f, const cg_command *cmd)
{
    app *ap = ctx;
    (void)cmd;

    if (ap->opt.state_file)
        write_state(ap, b, f);

    if (f->sim_minute % 60u == 0) {
        char clk[8], vt[16], bt[16], it[16], shed[160] = "";
        char rec[160];
        int i, n = 0;
        clock_str(ap, f->sim_minute, clk, sizeof clk);
        fmt_temp(vt, sizeof vt, f->dev[DEV_VACCINE_FRIDGE].temp_c);
        fmt_temp(bt, sizeof bt, f->dev[DEV_BLOOD_FRIDGE].temp_c);
        fmt_temp(it, sizeof it, f->dev[DEV_INCUBATOR].temp_c);
        for (i = 0; i < CG_NUM_LOADS; i++) {
            if (b->power.on[i])
                continue;
            n += snprintf(shed + n, sizeof shed - (size_t)n, "%s%s%s", n ? ", " : "",
                          cg_load_name((cg_load_id)i), b->power.coasting[i] ? " (coasting)" : "");
            if ((size_t)n >= sizeof shed)
                break;
        }
        if (!ap->opt.quiet) {
            pthread_mutex_lock(&ap->out_lock);
            printf("%s[%s] STATUS    grid %s | battery %3.0f%% | solar %4.0f W | load %4.0f W",
                   col(ap, C_BOLD), clk, f->power.grid_ok ? "ON " : "OFF",
                   f->power.battery_soc * 100.0f, f->power.solar_w, f->power.load_w);
            if (!f->power.grid_ok)
                printf(" | lasts %.1f h", b->power.runtime_h > 99 ? 99.0f : b->power.runtime_h);
            printf("%s\n%s           vaccine %s | blood %s | incubator %s | O2 %.0f%%%s%s%s\n",
                   col(ap, C_RESET), col(ap, C_DIM), vt, bt, it, f->dev[DEV_OXYGEN].o2_purity,
                   shed[0] ? " | off: " : "", shed, col(ap, C_RESET));
            fflush(stdout);
            pthread_mutex_unlock(&ap->out_lock);
        }
        /* hourly cold-chain record: the basis of a verified storage proof */
        snprintf(rec, sizeof rec, "vaccine_fridge=%s blood_fridge=%s incubator=%s o2=%.0f%% grid=%s battery=%.0f%%",
                 vt, bt, it, f->dev[DEV_OXYGEN].o2_purity, f->power.grid_ok ? "on" : "off",
                 f->power.battery_soc * 100.0f);
        cg_ledger_append(ap->ledger, f->sim_minute, "READING", "guardian", rec);
    }
}

/* ------------------------------------------------------------------ */
/* brain thread                                                         */

typedef struct {
    cg_brain *brain;
    cg_chan  *chan;
    int       rc;
} brain_args;

static void *brain_main(void *arg)
{
    brain_args *ba = arg;
    ba->rc = cg_brain_serve(ba->brain, ba->chan);
    return NULL;
}

static int start_brain_thread(pthread_t *tid, brain_args *ba, int *rt)
{
    pthread_attr_t attr;
    struct sched_param sp;
    int rc;

    /* Ask for a real-time FIFO priority above normal work. On QNX this
     * normally succeeds; on a development PC it needs privileges, so we fall
     * back to the default policy. */
    pthread_attr_init(&attr);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = 20;
    if (sp.sched_priority > sched_get_priority_max(SCHED_FIFO))
        sp.sched_priority = sched_get_priority_max(SCHED_FIFO);
    pthread_attr_setschedparam(&attr, &sp);
    rc = pthread_create(tid, &attr, brain_main, ba);
    pthread_attr_destroy(&attr);
    *rt = (rc == 0);
    if (rc != 0)
        rc = pthread_create(tid, NULL, brain_main, ba);
    return rc;
}

/* ------------------------------------------------------------------ */

static void usage(const char *argv0)
{
    int i;
    printf("Clinic Guardian %s - real-time safety brain for clinic equipment\n\n"
           "Usage: %s [options]\n\n"
           "  -s, --scenario NAME   scenario to run (default: demo)\n"
           "  -t, --tick-ms N       real milliseconds per simulated minute (default 50, 0 = flat out)\n"
           "  -l, --ledger PATH     tamper-proof ledger file (default guardian-ledger.log)\n"
           "  -k, --key-file PATH   ledger key file (else $CG_LEDGER_KEY, else a demo key)\n"
           "  -j, --state-file PATH write live JSON state every tick (for dashboards)\n"
           "      --seed N          random seed for sensor noise (default 7)\n"
           "      --no-color        plain output\n"
           "  -q, --quiet           alarms only, no hourly status or info notices\n"
           "      --list            list scenarios\n"
           "  -h, --help            this help\n\nScenarios:\n", CG_VERSION, argv0);
    for (i = 0; i < cg_sim_scenario_count(); i++)
        printf("  %-15s %s\n", cg_sim_scenario_name(i), cg_sim_scenario_about(i));
}

static int need_arg(int i, int argc, const char *opt)
{
    if (i + 1 >= argc) {
        fprintf(stderr, "option %s needs a value\n", opt);
        return 0;
    }
    return 1;
}

static int parse(int argc, char **argv, options *o)
{
    int i;
    memset(o, 0, sizeof *o);
    o->scenario = "demo";
    o->ledger_path = "guardian-ledger.log";
    o->tick_ms = 50;
    o->seed = 7;
    o->color = 1;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-s") || !strcmp(a, "--scenario")) {
            if (!need_arg(i, argc, a)) return -1;
            o->scenario = argv[++i];
        } else if (!strcmp(a, "-t") || !strcmp(a, "--tick-ms")) {
            if (!need_arg(i, argc, a)) return -1;
            o->tick_ms = (unsigned)strtoul(argv[++i], NULL, 10);
        } else if (!strcmp(a, "-l") || !strcmp(a, "--ledger")) {
            if (!need_arg(i, argc, a)) return -1;
            o->ledger_path = argv[++i];
        } else if (!strcmp(a, "-k") || !strcmp(a, "--key-file")) {
            if (!need_arg(i, argc, a)) return -1;
            o->key_file = argv[++i];
        } else if (!strcmp(a, "-j") || !strcmp(a, "--state-file")) {
            if (!need_arg(i, argc, a)) return -1;
            o->state_file = argv[++i];
        } else if (!strcmp(a, "--seed")) {
            if (!need_arg(i, argc, a)) return -1;
            o->seed = (unsigned)strtoul(argv[++i], NULL, 10);
        } else if (!strcmp(a, "--no-color")) {
            o->color = 0;
        } else if (!strcmp(a, "-q") || !strcmp(a, "--quiet")) {
            o->quiet = 1;
        } else if (!strcmp(a, "--list")) {
            int k;
            for (k = 0; k < cg_sim_scenario_count(); k++)
                printf("%-15s %s\n", cg_sim_scenario_name(k), cg_sim_scenario_about(k));
            return 1;
        } else if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
            usage(argv[0]);
            return 1;
        } else {
            fprintf(stderr, "unknown option: %s (try --help)\n", a);
            return -1;
        }
    }
    if (!isatty(STDOUT_FILENO))
        o->color = 0;     /* no escape codes in files and pipes */
    if (!cg_sim_scenario_exists(o->scenario)) {
        fprintf(stderr, "unknown scenario '%s' (try --list)\n", o->scenario);
        return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    static app ap;
    static cg_alarms alarms;
    static cg_brain brain;
    uint8_t key[CG_LEDGER_MAX_KEY];
    size_t key_len = 0;
    int demo_key = 0, rt = 0, rc;
    char err[256], buf[256];
    cg_chan *chan;
    cg_conn *conn;
    brain_args ba;
    pthread_t tid;
    cg_command cmd;
    cg_msg msg;
    uint64_t t_start;
    struct sigaction sa;

    rc = parse(argc, argv, &ap.opt);
    if (rc != 0)
        return rc > 0 ? 0 : 2;
    pthread_mutex_init(&ap.out_lock, NULL);

    if (cg_ledger_load_key(ap.opt.key_file, key, &key_len, &demo_key) != 0) {
        fprintf(stderr, "cannot read key file %s\n", ap.opt.key_file);
        return 2;
    }
    ap.ledger = cg_ledger_open(ap.opt.ledger_path, key, key_len, err, sizeof err);
    memset(key, 0, sizeof key);
    if (!ap.ledger) {
        fprintf(stderr, "LEDGER: %s\nRefusing to start: the existing evidence must be kept as it is.\n"
                        "Move the file aside (and investigate) or use --ledger to start a new one.\n", err);
        return 3;
    }

    ap.sim = cg_sim_create(ap.opt.scenario, ap.opt.seed, narrate, &ap);
    if (!ap.sim) {
        fprintf(stderr, "cannot create simulator\n");
        return 1;
    }
    ap.start_of_day = cg_sim_start_of_day(ap.sim);

    cg_alarms_init(&alarms);
    cg_alarms_add_sink(&alarms, console_sink, &ap);
    cg_alarms_add_sink(&alarms, ledger_sink, &ap);
    cg_brain_init(&brain, &alarms);
    brain.hook = on_frame;
    brain.hook_ctx = &ap;

    chan = cg_chan_create();
    if (!chan) {
        fprintf(stderr, "cannot create channel: %s\n", strerror(errno));
        return 1;
    }
    ba.brain = &brain;
    ba.chan = chan;
    ba.rc = 0;
    if (start_brain_thread(&tid, &ba, &rt) != 0) {
        fprintf(stderr, "cannot start brain thread\n");
        return 1;
    }
    conn = cg_conn_open(chan);
    if (!conn) {
        fprintf(stderr, "cannot connect to channel: %s\n", strerror(errno));
        return 1;
    }

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    printf("%sClinic Guardian %s%s - scenario '%s'\n", col(&ap, C_BOLD), CG_VERSION,
           col(&ap, C_RESET), ap.opt.scenario);
    printf("  IPC:      %s\n", cg_ipc_backend());
    printf("  Brain:    %s\n", rt ? "real-time FIFO thread (priority 20)" : "normal-priority thread (no real-time privileges here)");
    printf("  Ledger:   %s (%" PRIu64 " existing entries%s)\n", ap.opt.ledger_path,
           cg_ledger_count(ap.ledger), demo_key ? ", DEMO KEY - set a real key for deployment" : "");
    printf("  Sim time: 1 minute every %u ms, %u minutes total\n\n", ap.opt.tick_ms,
           cg_sim_duration(ap.sim));
    fflush(stdout);

    snprintf(buf, sizeof buf, "Clinic Guardian %s started, scenario %s, ipc=%s", CG_VERSION,
             ap.opt.scenario, cg_ipc_backend());
    cg_ledger_append(ap.ledger, 0, "START", "guardian", buf);

    t_start = cg_now_ns();
    for (;;) {
        int done;
        memset(&msg, 0, sizeof msg);
        msg.type = CG_MSG_FRAME;
        cg_sim_sample(ap.sim, &msg.frame);
        if (cg_send(conn, &msg, sizeof msg, &cmd, sizeof cmd) != 0) {
            fprintf(stderr, "send failed: %s\n", strerror(errno));
            break;
        }
        done = cg_sim_advance(ap.sim, &cmd);
        if (done || g_stop)
            break;
        if (ap.opt.tick_ms)
            cg_sleep_ms(ap.opt.tick_ms);
    }

    memset(&msg, 0, sizeof msg);
    msg.type = CG_MSG_QUIT;
    cg_send(conn, &msg, sizeof msg, &cmd, sizeof cmd);
    pthread_join(tid, NULL);

    {
        double avg = brain.frames ? (double)brain.lat_sum_ns / (double)brain.frames / 1000.0 : 0.0;
        double aavg = alarms.lat_count ? (double)alarms.lat_sum_ns / (double)alarms.lat_count / 1000.0 : 0.0;
        printf("\n%sSummary%s\n", col(&ap, C_BOLD), col(&ap, C_RESET));
        printf("  Frames handled:     %" PRIu64 " (%.1f s wall clock)\n", brain.frames,
               (double)(cg_now_ns() - t_start) / 1e9);
        printf("  Decision latency:   min %.0f us, avg %.0f us, max %.0f us (sensor frame -> power command)\n",
               brain.frames ? (double)brain.lat_min_ns / 1000.0 : 0.0, avg,
               (double)brain.lat_max_ns / 1000.0);
        printf("  Alarm latency:      min %.0f us, avg %.0f us, max %.0f us (sensor frame -> alarm raised)\n",
               alarms.lat_count ? (double)alarms.lat_min_ns / 1000.0 : 0.0, aavg,
               (double)alarms.lat_max_ns / 1000.0);
        printf("  Alarms raised:      %u (%u critical), still active: %d\n", alarms.raised_total,
               alarms.critical_total, cg_alarms_active_count(&alarms, SEV_WARNING));
        snprintf(buf, sizeof buf,
                 "stopped: frames=%" PRIu64 " alarms=%u critical=%u decision_avg_us=%.0f decision_max_us=%.0f",
                 brain.frames, alarms.raised_total, alarms.critical_total, avg,
                 (double)brain.lat_max_ns / 1000.0);
        cg_ledger_append(ap.ledger, cg_sim_minute(ap.sim), "STOP", "guardian", buf);
        printf("  Ledger entries:     %" PRIu64 " in %s\n", cg_ledger_count(ap.ledger), ap.opt.ledger_path);
        printf("  Ledger head (anchor): %s\n", cg_ledger_head(ap.ledger));
        printf("  Check it with:      cg-verify %s%s\n", ap.opt.ledger_path,
               ap.opt.key_file ? " --key-file <same key>" : "");
    }

    cg_conn_close(conn);
    cg_chan_destroy(chan);
    cg_ledger_close(ap.ledger);
    cg_sim_destroy(ap.sim);
    return ba.rc == 0 ? 0 : 1;
}
