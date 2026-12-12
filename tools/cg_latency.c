/*
 * cg-latency - the live latency proof ("why QNX").
 *
 * Measures how long Clinic Guardian takes from a sensor event to the alarm
 * being raised, while a low-priority "noise" task floods every CPU:
 *
 *   sensor thread  wakes at the exact moment a reading is due (absolute
 *                  CLOCK_MONOTONIC timer), takes the reading and sends it
 *                  over the guardian channel (MsgSend on QNX)
 *   brain thread   runs the real safety rules and the real alarm manager
 *   measured       raise time - the moment the reading was due
 *
 * So the number includes everything that can make an alarm late: waking
 * up, message passing, the safety rules and the alarm manager. Every second
 * reading has the oxygen purity below the WHO alarm point (82%), so every
 * second frame raises a CRITICAL alarm and the frame after it clears it.
 *
 * The same test runs twice with the same CPU flood:
 *   normal    - the alarm path at the normal priority, sharing the CPU
 *   realtime  - the alarm path at a real-time SCHED_FIFO priority
 *
 * Results are printed with a text histogram and saved as JSON. The label
 * says where they were measured; nothing is estimated or made up. If the
 * system refuses real-time priority, the run says so ("rt_granted": false).
 *
 * SPDX-License-Identifier: MIT
 */
#include "cg_alarm.h"
#include "cg_brain.h"
#include "cg_clock.h"
#include "cg_ipc.h"
#include "cg_stats.h"
#include "cg_types.h"

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#define VERSION "0.2.0"

typedef struct {
    int         samples;
    unsigned    period_us;
    int         noise_threads;
    int         noise;
    int         rt_priority;
    const char *label;
    const char *out_json;
    const char *out_js;
    int         quiet;
} options;

/* ------------------------------------------------------------------ */
/* noise: low-priority tasks that keep every CPU busy                   */

static volatile int g_noise_stop;

static void *noise_main(void *arg)
{
    volatile double x = 1.0 + (double)(long)arg;
    volatile unsigned char buf[64 * 1024];
    unsigned i = 0;
    while (!g_noise_stop) {
        x = x * 1.0000001 + 0.5;
        if (x > 1e9)
            x = 1.0;
        i += 4099;
        buf[i % sizeof buf] = (unsigned char)i;   /* touch memory too */
    }
    return NULL;
}

/* ------------------------------------------------------------------ */
/* one measured run                                                     */

typedef struct {
    const options *opt;
    cg_chan       *chan;
    cg_brain       brain;
    cg_alarms      alarms;
    uint64_t      *lat;       /* sensor event -> alarm raised      */
    uint64_t      *wake;      /* sensor event -> sensor thread awake */
    size_t         nlat, nwake;
    int            want_rt;
    int            policy;    /* what the sensor thread really got */
    int            priority;
    int            brain_rc;
} run_ctx;

static void lat_sink(void *ctx, const cg_alarm_event *ev)
{
    run_ctx *r = ctx;
    if (ev->kind == EV_RAISE && !strcmp(ev->code, "PURITY") &&
        r->nlat < (size_t)r->opt->samples)
        r->lat[r->nlat++] = ev->latency_ns;
}

static void *brain_main(void *arg)
{
    run_ctx *r = arg;
    r->brain_rc = cg_brain_serve(&r->brain, r->chan);
    return NULL;
}

static void healthy_frame(cg_frame *f)
{
    int i;
    memset(f, 0, sizeof *f);
    f->power.grid_ok = 1;
    f->power.grid_connected = 1;
    f->power.grid_v = 230.0f;
    f->power.battery_soc = 1.0f;
    f->power.battery_wh = 12000.0f;
    f->power.load_w = 1100.0f;
    for (i = 0; i < CG_NUM_DEVICES; i++) {
        f->dev[i].powered = 1;
        f->dev[i].sensor_ok = 1;
        f->dev[i].temp_c = 4.0f;
    }
    f->dev[DEV_INCUBATOR].temp_c = 36.6f;
    f->dev[DEV_OXYGEN].o2_purity = 93.0f;
    f->dev[DEV_OXYGEN].o2_flow_lpm = 5.0f;
}

static void ts_add_ns(struct timespec *t, uint64_t ns)
{
    t->tv_nsec += (long)(ns % 1000000000ull);
    t->tv_sec += (time_t)(ns / 1000000000ull);
    if (t->tv_nsec >= 1000000000L) {
        t->tv_nsec -= 1000000000L;
        t->tv_sec++;
    }
}

static uint64_t ts_ns(const struct timespec *t)
{
    return (uint64_t)t->tv_sec * 1000000000ull + (uint64_t)t->tv_nsec;
}

static void *sensor_main(void *arg)
{
    run_ctx *r = arg;
    cg_conn *conn = cg_conn_open(r->chan);
    struct sched_param sp;
    struct timespec next;
    cg_msg msg;
    cg_command cmd;
    int i, frames = r->opt->samples * 2;

    pthread_getschedparam(pthread_self(), &r->policy, &sp);
    r->priority = sp.sched_priority;
    if (!conn)
        return NULL;

    clock_gettime(CLOCK_MONOTONIC, &next);
    ts_add_ns(&next, 20ull * 1000000ull);          /* start in 20 ms */
    for (i = 0; i < frames; i++) {
        uint64_t due, awake;
        ts_add_ns(&next, (uint64_t)r->opt->period_us * 1000ull);
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL) == EINTR)
            ;
        awake = cg_now_ns();
        due = ts_ns(&next);

        healthy_frame(&msg.frame);
        msg.type = CG_MSG_FRAME;
        msg.frame.seq = (uint32_t)i + 1;
        msg.frame.sim_minute = (uint32_t)i;
        msg.frame.t_sampled_ns = due;            /* the moment the event happened */
        if (i % 2 == 0) {
            msg.frame.dev[DEV_OXYGEN].o2_purity = 70.0f;   /* below 82%: CRITICAL */
            if (r->nwake < (size_t)r->opt->samples)
                r->wake[r->nwake++] = awake > due ? awake - due : 0;
        }
        if (cg_send(conn, &msg, sizeof msg, &cmd, sizeof cmd) != 0)
            break;
    }
    memset(&msg, 0, sizeof msg);
    msg.type = CG_MSG_QUIT;
    cg_send(conn, &msg, sizeof msg, &cmd, sizeof cmd);
    cg_conn_close(conn);
    return NULL;
}

static int make_thread(pthread_t *t, void *(*fn)(void *), void *arg, int rt, int prio)
{
    pthread_attr_t attr;
    struct sched_param sp;
    int rc;
    if (!rt)
        return pthread_create(t, NULL, fn, arg);
    pthread_attr_init(&attr);
    pthread_attr_setinheritsched(&attr, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&attr, SCHED_FIFO);
    memset(&sp, 0, sizeof sp);
    sp.sched_priority = prio;
    pthread_attr_setschedparam(&attr, &sp);
    rc = pthread_create(t, &attr, fn, arg);
    pthread_attr_destroy(&attr);
    return rc;
}

static const char *policy_name(int p)
{
    switch (p) {
    case SCHED_FIFO:  return "SCHED_FIFO";
    case SCHED_RR:    return "SCHED_RR";
    case SCHED_OTHER: return "SCHED_OTHER";
    default:          return "other";
    }
}

typedef struct {
    const char *name, *title;
    int         rt_requested, rt_granted;
    int         policy, priority;
    cg_stats    lat, wake;
    int         ok;
} run_result;

static void do_run(const options *opt, const char *name, const char *title, int want_rt,
                   int nnoise, run_result *res)
{
    run_ctx r;
    pthread_t noise[256], tb, ts;
    int i, started = 0, prio = opt->rt_priority, rc;

    memset(res, 0, sizeof *res);
    res->name = name;
    res->title = title;
    res->rt_requested = want_rt;

    memset(&r, 0, sizeof r);
    r.opt = opt;
    r.want_rt = want_rt;
    r.lat = calloc((size_t)opt->samples, sizeof *r.lat);
    r.wake = calloc((size_t)opt->samples, sizeof *r.wake);
    r.chan = cg_chan_create();
    if (!r.lat || !r.wake || !r.chan) {
        fprintf(stderr, "out of memory / cannot create channel\n");
        exit(1);
    }
    cg_alarms_init(&r.alarms);
    cg_alarms_add_sink(&r.alarms, lat_sink, &r);
    cg_brain_init(&r.brain, &r.alarms);

    if (want_rt) {
        int maxp = sched_get_priority_max(SCHED_FIFO);
        if (prio > maxp)
            prio = maxp;
    }

    g_noise_stop = 0;
    if (opt->noise) {
        for (i = 0; i < nnoise && i < 256; i++)
            if (pthread_create(&noise[i], NULL, noise_main, (void *)(long)i) == 0)
                started++;
        cg_sleep_ms(200);                    /* let the flood build up */
    }

    rc = make_thread(&tb, brain_main, &r, want_rt, prio);
    res->rt_granted = want_rt && rc == 0;
    if (rc != 0)
        rc = make_thread(&tb, brain_main, &r, 0, 0);
    if (rc != 0) {
        fprintf(stderr, "cannot start brain thread\n");
        exit(1);
    }
    rc = make_thread(&ts, sensor_main, &r, res->rt_granted, prio);
    if (rc != 0)
        rc = make_thread(&ts, sensor_main, &r, 0, 0);
    if (rc != 0) {
        fprintf(stderr, "cannot start sensor thread\n");
        exit(1);
    }
    pthread_join(ts, NULL);
    pthread_join(tb, NULL);

    g_noise_stop = 1;
    for (i = 0; i < started; i++)
        pthread_join(noise[i], NULL);

    res->policy = r.policy;
    res->priority = r.priority;
    if (want_rt && r.policy != SCHED_FIFO)
        res->rt_granted = 0;
    cg_stats_compute(r.lat, r.nlat, &res->lat);
    cg_stats_compute(r.wake, r.nwake, &res->wake);
    res->ok = r.nlat > 0;
    cg_chan_destroy(r.chan);
    free(r.lat);
    free(r.wake);
}

/* ------------------------------------------------------------------ */

static int is_virtual_machine(void)
{
#if defined(__linux__)
    char line[4096];
    int vm = 0;
    FILE *f = fopen("/proc/cpuinfo", "r");
    if (!f)
        return -1;
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, "flags", 5) && strstr(line, " hypervisor")) {
            vm = 1;
            break;
        }
    fclose(f);
    return vm;
#else
    return -1;   /* unknown: give --label */
#endif
}

static int cpu_count(void)
{
#ifdef _SC_NPROCESSORS_ONLN
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    if (n > 0 && n < 256)
        return (int)n;
#endif
    return 1;
}

static void json_str(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"' || *s == '\\')
            fputc('\\', f);
        if ((unsigned char)*s >= 0x20)
            fputc(*s, f);
    }
    fputc('"', f);
}

static void write_stats(FILE *f, const char *key, const cg_stats *s, int with_hist)
{
    int i;
    fprintf(f, "\"%s\":{\"count\":%zu,\"min_us\":%.2f,\"avg_us\":%.2f,\"p50_us\":%.2f,"
               "\"p99_us\":%.2f,\"p999_us\":%.2f,\"max_us\":%.2f",
            key, s->count, s->min_us, s->avg_us, s->p50_us, s->p99_us, s->p999_us, s->max_us);
    if (with_hist) {
        fprintf(f, ",\"histogram\":[");
        for (i = 0; i < CG_HIST_BUCKETS; i++) {
            char label[32];
            cg_stats_bucket_label(i, label, sizeof label);
            fprintf(f, "%s{\"label\":\"%s\",\"le_us\":", i ? "," : "", label);
            if (i < CG_HIST_BUCKETS - 1)
                fprintf(f, "%g", cg_hist_edges_us[i]);
            else
                fprintf(f, "null");
            fprintf(f, ",\"count\":%zu}", s->hist[i]);
        }
        fprintf(f, "]");
    }
    fprintf(f, "}");
}

static void write_json(FILE *f, const options *opt, const char *label, int label_auto,
                       const struct utsname *u, int cpus, int vm, long res_ns,
                       int mlocked, int nnoise, const run_result *runs, int nruns)
{
    char utc[32];
    int i;
    cg_utc_iso(utc, sizeof utc);
    fprintf(f, "{\"schema\":\"clinic-guardian.latency.v1\",\"tool\":\"cg-latency %s\",\n", VERSION);
    fprintf(f, " \"measured_on\":");
    json_str(f, label);
    fprintf(f, ",\"label_source\":\"%s\",\n \"host\":{\"sysname\":", label_auto ? "auto" : "user");
    json_str(f, u->sysname);
    fprintf(f, ",\"release\":");
    json_str(f, u->release);
    fprintf(f, ",\"machine\":");
    json_str(f, u->machine);
    fprintf(f, ",\"cpus\":%d,\"virtual_machine\":%s},\n", cpus,
            vm < 0 ? "null" : vm ? "true" : "false");
    fprintf(f, " \"timestamp_utc\":\"%s\",\"ipc\":", utc);
    json_str(f, cg_ipc_backend());
    fprintf(f, ",\"clock\":\"CLOCK_MONOTONIC\",\"clock_resolution_ns\":%ld,\"memory_locked\":%s,\n",
            res_ns, mlocked ? "true" : "false");
    fprintf(f, " \"what\":\"Sensor event (the moment a reading is due) to alarm raised by the safety brain: "
               "wake-up + message passing + safety rules + alarm manager. Sensors are simulated; the "
               "timing is real.\",\n");
    fprintf(f, " \"samples_per_run\":%d,\"period_us\":%u,\"noise\":%s,\"noise_threads\":%d,"
               "\"noise_priority\":\"normal (inherited)\",\n",
            opt->samples, opt->period_us, opt->noise ? "true" : "false", opt->noise ? nnoise : 0);
    fprintf(f, " \"runs\":[\n");
    for (i = 0; i < nruns; i++) {
        const run_result *r = &runs[i];
        fprintf(f, "  {\"name\":\"%s\",\"title\":", r->name);
        json_str(f, r->title);
        fprintf(f, ",\"rt_requested\":%s,\"rt_granted\":%s,\"policy\":\"%s\",\"priority\":%d,\n   ",
                r->rt_requested ? "true" : "false", r->rt_granted ? "true" : "false",
                policy_name(r->policy), r->priority);
        write_stats(f, "latency", &r->lat, 1);
        fprintf(f, ",\n   ");
        write_stats(f, "wakeup", &r->wake, 0);
        fprintf(f, "}%s\n", i + 1 < nruns ? "," : "");
    }
    fprintf(f, " ]}\n");
}

static void usage(void)
{
    printf("cg-latency %s - Clinic Guardian live latency proof\n\n"
           "  -n, --samples N        alarms to measure per run (default 3000)\n"
           "  -p, --period-us N      time between sensor readings (default 1000)\n"
           "  -T, --noise-threads N  CPU-flood tasks (default: one per CPU)\n"
           "      --no-noise         measure without the CPU flood\n"
           "  -P, --rt-priority N    SCHED_FIFO priority for the real-time run (default 50)\n"
           "  -L, --label TEXT       where this was measured, e.g. \"QNX 8.0 on QEMU\"\n"
           "  -o, --out PATH         JSON results (default results/latency.json)\n"
           "      --js PATH          also write the results for the dashboard (JavaScript)\n"
           "  -q, --quiet            no histograms\n", VERSION);
}

int main(int argc, char **argv)
{
    options opt;
    struct utsname u;
    struct timespec res;
    char autolabel[400];
    const char *label;
    int cpus, vm, nnoise, i, mlocked;
    run_result runs[2];
    FILE *f;

    memset(&opt, 0, sizeof opt);
    opt.samples = 3000;
    opt.period_us = 1000;
    opt.noise = 1;
    opt.noise_threads = -1;
    opt.rt_priority = 50;
    opt.out_json = "results/latency.json";
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        int more = i + 1 < argc;
        if ((!strcmp(a, "-n") || !strcmp(a, "--samples")) && more)
            opt.samples = atoi(argv[++i]);
        else if ((!strcmp(a, "-p") || !strcmp(a, "--period-us")) && more)
            opt.period_us = (unsigned)atoi(argv[++i]);
        else if ((!strcmp(a, "-T") || !strcmp(a, "--noise-threads")) && more)
            opt.noise_threads = atoi(argv[++i]);
        else if (!strcmp(a, "--no-noise"))
            opt.noise = 0;
        else if ((!strcmp(a, "-P") || !strcmp(a, "--rt-priority")) && more)
            opt.rt_priority = atoi(argv[++i]);
        else if ((!strcmp(a, "-L") || !strcmp(a, "--label")) && more)
            opt.label = argv[++i];
        else if ((!strcmp(a, "-o") || !strcmp(a, "--out")) && more)
            opt.out_json = argv[++i];
        else if (!strcmp(a, "--js") && more)
            opt.out_js = argv[++i];
        else if (!strcmp(a, "-q") || !strcmp(a, "--quiet"))
            opt.quiet = 1;
        else if (!strcmp(a, "-h") || !strcmp(a, "--help")) {
            usage();
            return 0;
        } else {
            fprintf(stderr, "unknown or incomplete option: %s (try --help)\n", a);
            return 2;
        }
    }
    if (opt.samples < 10)
        opt.samples = 10;
    if (opt.period_us < 100)
        opt.period_us = 100;

    uname(&u);
    cpus = cpu_count();
    vm = is_virtual_machine();
    nnoise = opt.noise_threads > 0 ? opt.noise_threads : cpus;
    clock_getres(CLOCK_MONOTONIC, &res);
    mlocked = mlockall(MCL_CURRENT | MCL_FUTURE) == 0;

    snprintf(autolabel, sizeof autolabel, "%s %s (%s, %d CPU%s%s)", u.sysname, u.release,
             u.machine, cpus, cpus == 1 ? "" : "s", vm == 1 ? ", virtual machine" : "");
    label = opt.label ? opt.label : autolabel;

    printf("Clinic Guardian latency proof (cg-latency %s)\n", VERSION);
    printf("  Measured on: %s\n", label);
    printf("  IPC:         %s\n", cg_ipc_backend());
    printf("  What:        sensor event -> alarm raised, %d alarms per run, one reading every %u us\n",
           opt.samples, opt.period_us);
    printf("  CPU flood:   %s\n\n", opt.noise ? "yes - low-priority tasks keep every CPU busy" : "no");

    do_run(&opt, "normal", "Normal priority (shares the CPU with the flood)", 0, nnoise, &runs[0]);
    do_run(&opt, "realtime", "Real-time priority (SCHED_FIFO)", 1, nnoise, &runs[1]);

    for (i = 0; i < 2; i++) {
        const run_result *r = &runs[i];
        printf("%s\n", r->title);
        if (r->rt_requested && !r->rt_granted)
            printf("  NOTE: real-time priority was REFUSED here - this run is at normal priority.\n");
        printf("  policy %s, priority %d, %zu alarms\n", policy_name(r->policy), r->priority, r->lat.count);
        printf("  min %.1f us | avg %.1f us | p99 %.1f us | worst %.1f us\n",
               r->lat.min_us, r->lat.avg_us, r->lat.p99_us, r->lat.max_us);
        if (!opt.quiet)
            cg_stats_print_hist(stdout, &r->lat, 40);
        printf("\n");
    }
    if (runs[0].ok && runs[1].ok && runs[1].rt_granted && runs[1].lat.max_us > 0.0)
        printf("Worst case: %.1f us at normal priority vs %.1f us at real-time priority (%.0fx).\n",
               runs[0].lat.max_us, runs[1].lat.max_us, runs[0].lat.max_us / runs[1].lat.max_us);

    f = fopen(opt.out_json, "w");
    if (!f) {
        fprintf(stderr, "cannot write %s: %s\n", opt.out_json, strerror(errno));
        return 1;
    }
    write_json(f, &opt, label, opt.label == NULL, &u, cpus, vm, (long)res.tv_nsec, mlocked,
               nnoise, runs, 2);
    fclose(f);
    printf("Saved %s\n", opt.out_json);
    if (opt.out_js) {
        f = fopen(opt.out_js, "w");
        if (!f) {
            fprintf(stderr, "cannot write %s: %s\n", opt.out_js, strerror(errno));
            return 1;
        }
        fprintf(f, "/* Generated by cg-latency - measured results, do not edit. */\nwindow.CG_LATENCY = ");
        write_json(f, &opt, label, opt.label == NULL, &u, cpus, vm, (long)res.tv_nsec, mlocked,
                   nnoise, runs, 2);
        fprintf(f, ";\n");
        fclose(f);
        printf("Saved %s\n", opt.out_js);
    }
    return 0;
}
