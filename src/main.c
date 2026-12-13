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
 * Alarms go to the console, to a tamper-proof ledger and to a separate
 * alarm service process (cg-alarmd) that is restarted if it dies.
 * With --http PORT a tiny status server shows it all to a browser
 * dashboard; --record saves a run for the dashboard's replay mode.
 *
 * SPDX-License-Identifier: MIT
 */
#include "cg_alarm.h"
#include "cg_brain.h"
#include "cg_clock.h"
#include "cg_ipc.h"
#include "cg_http.h"
#include "cg_ledger.h"
#include "cg_devkey.h"
#include "cg_hw.h"
#include "cg_meds.h"
#include "cg_sim.h"
#include "cg_status.h"
#include "cg_sup.h"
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

#define CG_VERSION "0.2.0"
#define ACK_QUEUE  16
#define MAX_KEYS   CG_MAX_ALARMS

typedef struct {
    const char *scenario;
    const char *ledger_path;
    const char *key_file;
    const char *device_key;       /* the device's own Ed25519 key file     */
    int         demo_key;         /* --demo-key: the published HMAC key    */
    const char *med_list;         /* --medicine-list: local verifier list  */
    const char *regulator;        /* --regulator NAME: the API slot        */
    const char *state_file;
    unsigned    tick_ms;
    unsigned    seed;
    int         color;
    int         quiet;
    int         http_port;        /* -1 = no server                        */
    const char *http_bind;
    const char *www_dir;
    const char *latency_path;
    const char *clinic_id;
    const char *clinic_name;
    const char *alarmd_path;      /* NULL = next to this program           */
    const char *alarm_feed;
    int         no_alarmd;
    const char *record_path;
    unsigned    record_every;
    const char *start_date;
    int         exit_when_done;
    const char *sensor_spec[CG_NUM_DEVICES]; /* --sensor DEVICE=SPEC      */
    const char *relay_spec;                  /* --relay SPEC              */
} options;

typedef struct {
    char source[32], code[32];
} ack_req;

typedef struct {
    options         opt;
    cg_ledger      *ledger;
    char            key_fp[17];       /* device key fingerprint, "" = shared key */
    int             key_created;
    cg_sim         *sim;
    cg_alarms      *alarms;
    cg_brain       *brain;
    pthread_mutex_t out_lock;
    uint32_t        start_of_day;
    int             rt;
    uint64_t        t_boot;
    volatile uint32_t cur_minute;
    int             finished;
    cg_meds         meds;
    cg_evlog        evlog;
    cg_sup         *sup;
    cg_http        *http;
    /* latest status document, shared with the server thread */
    pthread_mutex_t snap_lock;
    cg_sb           snap;
    char            keys[MAX_KEYS][64];   /* active alarms: "source/code" */
    int             nkeys;
    ack_req         acks[ACK_QUEUE];
    int             nacks;
    cg_frame        last_frame;
    /* real hardware (docs/HARDWARE.md); simulated when not given */
    cg_sensor       sensor[CG_NUM_DEVICES];
    int             has_sensor[CG_NUM_DEVICES];
    int             sensor_bad[CG_NUM_DEVICES];
    cg_relay        relay;
    cg_relay_map    relay_map;
    int             has_relay, relay_bad, relay_sent, relay_wait;
    uint8_t         relay_last[CG_NUM_LOADS];
    /* recording */
    FILE           *rec;
    int             rec_frames;
    uint32_t        rec_last_event;
    uint32_t        rec_last_minute;
    /* vaccine fridge low/high since the last hourly reading */
    float           vf_min, vf_max;
    int             vf_have;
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
    cg_evlog_add(&ap->evlog, sim_minute, "story", "INFO", text);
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

/* the night's story for the dashboard */
static void evlog_sink(void *ctx, const cg_alarm_event *ev)
{
    app *ap = ctx;
    char text[200];
    const char *kind;
    switch (ev->kind) {
    case EV_RAISE:      kind = "alarm"; break;
    case EV_ESCALATE:   kind = "escalate"; break;
    case EV_DEESCALATE: kind = "eased"; break;
    case EV_CLEAR:      kind = "clear"; break;
    default:            kind = "power"; break;
    }
    if (ev->kind == EV_CLEAR)
        snprintf(text, sizeof text, "%s/%s cleared after %u min", ev->source, ev->code, ev->duration_min);
    else if (ev->kind == EV_NOTICE)
        snprintf(text, sizeof text, "%s", ev->text);
    else
        cg_plain_message(ev->source, ev->code, ev->sev, ev->text, text, sizeof text);
    cg_evlog_add(&ap->evlog, ev->sim_minute, kind,
                 ev->kind == EV_CLEAR ? "INFO" : cg_severity_name(ev->sev), text);
}

/* hand warnings and critical alarms to the separate alarm service */
static void service_sink(void *ctx, const cg_alarm_event *ev)
{
    app *ap = ctx;
    char text[240];
    if (!ap->sup || (ev->kind != EV_RAISE && ev->kind != EV_ESCALATE) || ev->sev < SEV_WARNING)
        return;
    snprintf(text, sizeof text, "%s/%s %s", ev->source, ev->code, ev->text);
    cg_sup_send(ap->sup, ev->sim_minute, cg_severity_name(ev->sev), text);
}

/* supervisor news: console, ledger, dashboard */
static void service_log(void *ctx, const char *kind, const char *text)
{
    app *ap = ctx;
    char clk[8];
    uint32_t m = ap->cur_minute;
    clock_str(ap, m, clk, sizeof clk);
    pthread_mutex_lock(&ap->out_lock);
    printf("%s[%s] SERVICE   %s%s\n", col(ap, strcmp(kind, "DIED") ? C_GREEN : C_RED), clk, text,
           col(ap, C_RESET));
    fflush(stdout);
    pthread_mutex_unlock(&ap->out_lock);
    {
        char k[24];
        snprintf(k, sizeof k, "SERVICE_%s", kind);
        cg_ledger_append(ap->ledger, m, k, "alarm-service", text);
    }
    cg_evlog_add(&ap->evlog, m, "service", strcmp(kind, "DIED") ? "INFO" : "CRITICAL", text);
}

/* every stock movement goes to the ledger and the event list */
static void on_stock_move(void *ctx, uint32_t minute, const char *kind, const char *item,
                          const char *text)
{
    app *ap = ctx;
    char k[24], clk[8];
    int bad = !strcmp(kind, "SET_ASIDE") || !strcmp(kind, "NOTE_REJECTED");
    int warn = !strcmp(kind, "EXPIRED");
    snprintf(k, sizeof k, "STOCK_%s", kind);
    cg_ledger_append(ap->ledger, minute, k, item && *item ? item : "medicine-store", text);
    cg_evlog_add(&ap->evlog, minute, "stock", bad ? "CRITICAL" : warn ? "WARNING" : "INFO", text);
    if (!ap->opt.quiet) {
        clock_str(ap, minute, clk, sizeof clk);
        pthread_mutex_lock(&ap->out_lock);
        printf("%s[%s] STOCK     %s%s\n", col(ap, bad ? C_RED : warn ? C_YELLOW : C_CYAN), clk, text,
               col(ap, C_RESET));
        fflush(stdout);
        pthread_mutex_unlock(&ap->out_lock);
    }
}

/* scenario actions outside the plant */
static void on_action(void *ctx, uint32_t minute, cg_sim_action action, const char *item, int qty)
{
    app *ap = ctx;
    switch (action) {
    case CG_ACT_USE_STOCK:
        cg_meds_use_at(&ap->meds, item, qty, minute);
        break;
    case CG_ACT_MEDS_CHECKED:
        cg_meds_checked(&ap->meds, qty);
        break;
    case CG_ACT_DELIVERY:
        cg_meds_sim_delivery(&ap->meds, item, qty, 1, minute);
        break;
    case CG_ACT_TRADER_PACKS:
        cg_meds_sim_delivery(&ap->meds, item, qty, 0, minute);
        break;
    case CG_ACT_FAILED_HANDED_OVER:
        cg_meds_failed_handed_over(&ap->meds, minute);
        break;
    case CG_ACT_EXPIRED_REMOVED:
        cg_meds_expired_removed(&ap->meds, minute);
        break;
    case CG_ACT_KILL_ALARM_SERVICE:
        if (ap->sup) {
            long pid;
            ap->cur_minute = minute;
            pid = cg_sup_kill(ap->sup);
            char msg[120];
            if (pid > 0) {
                snprintf(msg, sizeof msg, "SIGKILL sent to the alarm service (process %ld)", pid);
                cg_ledger_append(ap->ledger, minute, "FAULT", "simulator", msg);
                /* let the supervisor do its job before the night goes on, so
                 * the story is told in order (the brain keeps running anyway) */
                cg_sup_wait_idle(ap->sup, 3000);
            }
        }
        break;
    }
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

static void fill_status_in(app *ap, cg_status_in *in, const cg_frame *f, cg_service_status *svc,
                           uint32_t events_after)
{
    memset(in, 0, sizeof *in);
    in->clinic_id = ap->opt.clinic_id;
    in->clinic_name = ap->opt.clinic_name;
    in->scenario = ap->opt.scenario;
    in->version = CG_VERSION;
    in->ipc = cg_ipc_backend();
    in->rt_brain = ap->rt;
    in->start_of_day = ap->start_of_day;
    in->duration_min = cg_sim_duration(ap->sim);
    in->uptime_s = (double)(cg_now_ns() - ap->t_boot) / 1e9;
    in->finished = ap->finished;
    in->battery_capacity_wh = cg_sim_battery_capacity_wh();
    in->frame = f;
    in->brain = ap->brain;
    in->meds = &ap->meds;
    if (ap->sup) {
        cg_sup_status(ap->sup, svc);
        in->svc = svc;
    }
    in->ledger_entries = cg_ledger_count(ap->ledger);
    in->ledger_head = cg_ledger_head(ap->ledger);
    in->ledger_path = ap->opt.ledger_path;
    in->log = &ap->evlog;
    in->events_after = events_after;
}

/* apply acknowledgements queued by the server (on the thread that owns the alarms) */
static void apply_acks(app *ap, uint32_t minute)
{
    ack_req q[ACK_QUEUE];
    int i, n;
    pthread_mutex_lock(&ap->snap_lock);
    n = ap->nacks;
    memcpy(q, ap->acks, sizeof(ack_req) * (size_t)n);
    ap->nacks = 0;
    pthread_mutex_unlock(&ap->snap_lock);
    for (i = 0; i < n; i++) {
        char msg[160];
        if (cg_alarm_ack(ap->alarms, q[i].source, q[i].code) != 0)
            continue;
        snprintf(msg, sizeof msg, "%.31s/%.31s acknowledged on the dashboard", q[i].source, q[i].code);
        cg_ledger_append(ap->ledger, minute, "ACK", q[i].source, msg);
        cg_evlog_add(&ap->evlog, minute, "ack", "INFO", msg);
    }
}

/* rebuild the live status document (and the state file) */
static void publish(app *ap, const cg_frame *f)
{
    cg_status_in in;
    cg_service_status svc;
    cg_sb sb;
    int i, n = 0;

    fill_status_in(ap, &in, f, &svc, 0);
    cg_sb_init(&sb);
    cg_status_json(&sb, &in);
    if (ap->opt.state_file && sb.buf) {
        char tmp[512];
        FILE *fp;
        snprintf(tmp, sizeof tmp, "%s.tmp", ap->opt.state_file);
        fp = fopen(tmp, "w");
        if (fp) {
            fwrite(sb.buf, 1, sb.len, fp);
            fputc('\n', fp);
            fclose(fp);
            rename(tmp, ap->opt.state_file);
        }
    }
    pthread_mutex_lock(&ap->snap_lock);
    cg_sb_free(&ap->snap);
    ap->snap = sb;
    for (i = 0; i < CG_MAX_ALARMS && n < MAX_KEYS; i++) {
        const cg_alarm *al = &ap->alarms->alarms[i];
        if (al->active)
            snprintf(ap->keys[n++], sizeof ap->keys[0], "%s/%s", al->source, al->code);
    }
    ap->nkeys = n;
    ap->last_frame = *f;
    pthread_mutex_unlock(&ap->snap_lock);
}

/* --record: save frames for the dashboard's replay mode */
static void record_frame(app *ap, const cg_frame *f, int force)
{
    cg_status_in in;
    cg_service_status svc;
    cg_sb sb;
    uint32_t last_ev = cg_evlog_last_id(&ap->evlog);

    if (!ap->rec)
        return;
    if (!force && f->sim_minute % ap->opt.record_every != 0 && last_ev == ap->rec_last_event)
        return;
    if (!force && f->sim_minute == ap->rec_last_minute && ap->rec_frames > 0 && last_ev == ap->rec_last_event)
        return;
    fill_status_in(ap, &in, f, &svc, ap->rec_last_event);
    in.uptime_s = 0;         /* wall-clock times mean nothing in a replay */
    cg_sb_init(&sb);
    cg_status_json(&sb, &in);
    if (sb.buf)
        fprintf(ap->rec, "%s%s", ap->rec_frames ? ",\n" : "", sb.buf);
    cg_sb_free(&sb);
    ap->rec_frames++;
    ap->rec_last_event = last_ev;
    ap->rec_last_minute = f->sim_minute;
}

static int record_open(app *ap)
{
    char utc[32];
    ap->rec = fopen(ap->opt.record_path, "w");
    if (!ap->rec)
        return -1;
    cg_utc_iso(utc, sizeof utc);
    fprintf(ap->rec, "/* Clinic Guardian replay - recorded by clinic-guardian %s with --record.\n"
                     " * SIMULATED data: a recorded run of the real guardian, played back by the\n"
                     " * dashboard without the C backend. Do not edit by hand. */\n", CG_VERSION);
    fprintf(ap->rec, "window.CG_REPLAYS = window.CG_REPLAYS || {};\nwindow.CG_REPLAYS[\"%s\"] = {\"meta\":{"
                     "\"clinic_id\":\"%s\",\"scenario\":\"%s\",\"recorded_utc\":\"%s\",\"version\":\"%s\","
                     "\"seed\":%u,\"simulated\":true},\n\"frames\":[\n",
            ap->opt.clinic_id, ap->opt.clinic_id, ap->opt.scenario, utc, CG_VERSION, ap->opt.seed);
    return 0;
}

static void record_close(app *ap)
{
    if (!ap->rec)
        return;
    fprintf(ap->rec, "\n]};\n");
    fclose(ap->rec);
    ap->rec = NULL;
}

/* server callbacks (server thread) */
static void http_status(void *ctx, cg_sb *out)
{
    app *ap = ctx;
    pthread_mutex_lock(&ap->snap_lock);
    if (ap->snap.buf)
        cg_sb_add(out, ap->snap.buf);
    else
        cg_sb_add(out, "{\"schema\":\"clinic-guardian.status.v1\",\"simulated\":true,\"starting\":true}");
    pthread_mutex_unlock(&ap->snap_lock);
}

static int http_ack(void *ctx, const char *source, const char *code)
{
    app *ap = ctx;
    char key[64];
    int i, ok = 0;
    snprintf(key, sizeof key, "%s/%s", source, code);
    pthread_mutex_lock(&ap->snap_lock);
    for (i = 0; i < ap->nkeys; i++)
        if (!strcmp(ap->keys[i], key))
            ok = 1;
    if (ok && ap->nacks < ACK_QUEUE) {
        snprintf(ap->acks[ap->nacks].source, sizeof ap->acks[0].source, "%s", source);
        snprintf(ap->acks[ap->nacks].code, sizeof ap->acks[0].code, "%s", code);
        ap->nacks++;
    } else {
        ok = 0;
    }
    pthread_mutex_unlock(&ap->snap_lock);
    return ok;
}

static void on_frame(void *ctx, const cg_brain *b, const cg_frame *f, const cg_command *cmd)
{
    app *ap = ctx;
    (void)cmd;
    (void)b;

    ap->cur_minute = f->sim_minute;
    apply_acks(ap, f->sim_minute);
    if (ap->opt.state_file || ap->http)
        publish(ap, f);
    else
        ap->last_frame = *f;
    record_frame(ap, f, 0);

    {
        float t = f->dev[DEV_VACCINE_FRIDGE].temp_c;
        if (!isnan(t)) {
            if (!ap->vf_have || t < ap->vf_min) ap->vf_min = t;
            if (!ap->vf_have || t > ap->vf_max) ap->vf_max = t;
            ap->vf_have = 1;
        }
    }

    if (f->sim_minute % 60u == 0) {
        char clk[8], vt[16], bt[16], it[16], lo[16], hi[16], shed[160] = "";
        char rec[200];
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
        /* hourly cold-chain record: the basis of a verified storage proof.
         * vaccine_low/high: coldest and warmest minute since the last one */
        fmt_temp(lo, sizeof lo, ap->vf_have ? ap->vf_min : NAN);
        fmt_temp(hi, sizeof hi, ap->vf_have ? ap->vf_max : NAN);
        ap->vf_have = 0;
        snprintf(rec, sizeof rec, "vaccine_fridge=%s vaccine_low=%s vaccine_high=%s blood_fridge=%s incubator=%s o2=%.0f%% grid=%s battery=%.0f%%",
                 vt, lo, hi, bt, it, f->dev[DEV_OXYGEN].o2_purity, f->power.grid_ok ? "on" : "off",
                 f->power.battery_soc * 100.0f);
        cg_ledger_append(ap->ledger, f->sim_minute, "READING", "guardian", rec);
    }
}

/* ------------------------------------------------------------------ */
/* real hardware: probes replace simulated readings, relays follow the
 * power command. Every change of state goes to the console and ledger. */

static void hw_note(app *ap, uint32_t minute, const char *source, const char *text)
{
    if (!ap->opt.quiet) {
        pthread_mutex_lock(&ap->out_lock);
        printf("[hardware] %s: %s\n", source, text);
        pthread_mutex_unlock(&ap->out_lock);
    }
    cg_ledger_append(ap->ledger, minute, "HARDWARE", source, text);
}

static void hw_announce(app *ap)
{
    char buf[300];
    int d;
    for (d = 0; d < CG_NUM_DEVICES; d++)
        if (ap->has_sensor[d]) {
            snprintf(buf, sizeof buf, "real probe %s replaces the simulated reading", ap->sensor[d].label);
            hw_note(ap, 0, cg_device_name((cg_device_id)d), buf);
        }
    if (ap->has_relay) {
        snprintf(buf, sizeof buf, "relay %s switches shed loads (normally-closed); life support has no relay",
                 ap->relay.label);
        hw_note(ap, 0, "relay", buf);
    }
}

static void hw_read_sensors(app *ap, cg_frame *f)
{
    int d;
    for (d = 0; d < CG_NUM_DEVICES; d++) {
        char err[200], buf[240];
        float c;
        if (!ap->has_sensor[d])
            continue;
        if (cg_sensor_read(&ap->sensor[d], &c, err, sizeof err) == 0) {
            f->dev[d].temp_c = c;
            f->dev[d].sensor_ok = 1;
            if (ap->sensor_bad[d]) {
                snprintf(buf, sizeof buf, "probe reading again: %.2f C", c);
                hw_note(ap, f->sim_minute, cg_device_name((cg_device_id)d), buf);
            }
            ap->sensor_bad[d] = 0;
        } else {
            /* A probe that cannot be read is a probe failure: the brain's
             * own rule raises the alarm. Never keep the old value. */
            f->dev[d].temp_c = NAN;
            f->dev[d].sensor_ok = 0;
            if (!ap->sensor_bad[d]) {
                snprintf(buf, sizeof buf, "probe cannot be read: %s", err);
                hw_note(ap, f->sim_minute, cg_device_name((cg_device_id)d), buf);
            }
            ap->sensor_bad[d] = 1;
        }
    }
}

static void hw_apply_relays(app *ap, const cg_command *cmd, uint32_t minute)
{
    char err[200], buf[320];
    int failed;
    if (!ap->has_relay)
        return;
    /* Write on every change, and every 5 minutes again while the last
     * write failed, so a relay that comes back gets the current state. */
    if (ap->relay_sent && !memcmp(ap->relay_last, cmd->load_on, sizeof ap->relay_last)) {
        if (!ap->relay_bad || ++ap->relay_wait < 5)
            return;
    }
    ap->relay_wait = 0;
    failed = cg_relay_apply(&ap->relay, &ap->relay_map, cmd->load_on, err, sizeof err);
    memcpy(ap->relay_last, cmd->load_on, sizeof ap->relay_last);
    ap->relay_sent = 1;
    if (failed && !ap->relay_bad) {
        snprintf(buf, sizeof buf, "%d load(s) not switched: %s (normally-closed wiring keeps them powered)",
                 failed, err);
        hw_note(ap, minute, "relay", buf);
    } else if (!failed && ap->relay_bad)
        hw_note(ap, minute, "relay", "relay answering again, loads match the power command");
    ap->relay_bad = failed != 0;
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
    printf("Clinic Guardian - a Zeesoo system, %s - real-time safety brain for clinic equipment\n\n"
           "Usage: %s [options]\n\n"
           "  -s, --scenario NAME   scenario to run (default: demo)\n"
           "  -t, --tick-ms N       real milliseconds per simulated minute (default 50, 0 = flat out)\n"
           "  -l, --ledger PATH     tamper-proof ledger file (default guardian-ledger.log)\n"
           "      --device-key PATH this device's own Ed25519 key, made here on first run\n"
           "                        (default guardian-device.key; public key in guardian-device.pub)\n"
           "  -k, --key-file PATH   use a shared secret HMAC key instead (or $CG_LEDGER_KEY)\n"
           "      --demo-key        use the published demo key (public replays only)\n"
           "      --medicine-list F check scanned packs against this local list too\n"
           "                        (e.g. dashboard/data/medicine-list.txt: products, recalled batches)\n"
           "      --regulator NAME  ask the regulator API slot first (not connected: says so)\n"
           "      --sensor DEV=SPEC read DEV's temperature from a real probe instead of\n"
           "                        the simulation. DEV: vaccine_fridge, blood_fridge, incubator.\n"
           "                        SPEC: file:PATH (e.g. a QNX resource manager), w1:PATH\n"
           "                        (DS18B20 w1_slave), milli:PATH (hwmon), mcp9808:/dev/i2c-1\n"
           "      --relay SPEC      switch shed loads on a real relay: modbus:HOST[:PORT[:UNIT]]\n"
           "                        or sim. Life support is never switched (docs/HARDWARE.md)\n"
           "  -j, --state-file PATH write the live status JSON every tick\n"
           "      --http PORT       serve live JSON and the dashboard on this port (e.g. 8080)\n"
           "      --bind ADDR       address to listen on (default 0.0.0.0)\n"
           "      --www DIR         dashboard folder to serve (default: dashboard)\n"
           "      --latency PATH    latency results to serve (default results/latency.json)\n"
           "      --clinic-id ID    clinic id in the JSON (default clinic-1)\n"
           "      --clinic-name N   clinic name in the JSON\n"
           "      --alarmd PATH     alarm service program (default: cg-alarmd next to this one)\n"
           "      --alarm-feed PATH where the alarm service writes alarms (default alarm-feed.log)\n"
           "      --no-alarm-service  run without the separate alarm service\n"
           "      --record PATH     record the run for the dashboard's replay mode (.js)\n"
           "      --record-every N  record a frame at least every N sim minutes (default 5)\n"
           "      --exit-when-done  with --http: stop when the scenario ends (default: keep serving)\n"
           "      --seed N          random seed for sensor noise (default 7)\n"
           "      --start-date D    calendar date of day 1, YYYY-MM-DD (default 2026-12-14)\n"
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
    o->device_key = CG_DEVKEY_DEFAULT;
    o->tick_ms = 50;
    o->seed = 7;
    o->color = 1;
    o->http_port = -1;
    o->http_bind = "0.0.0.0";
    o->www_dir = "dashboard";
    o->latency_path = "results/latency.json";
    o->clinic_id = "clinic-1";
    o->clinic_name = "Demo Clinic";
    o->alarm_feed = "alarm-feed.log";
    o->record_every = 5;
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
        } else if (!strcmp(a, "--device-key")) {
            if (!need_arg(i, argc, a)) return -1;
            o->device_key = argv[++i];
        } else if (!strcmp(a, "--demo-key")) {
            o->demo_key = 1;
        } else if (!strcmp(a, "--medicine-list")) {
            if (!need_arg(i, argc, a)) return -1;
            o->med_list = argv[++i];
        } else if (!strcmp(a, "--sensor")) {
            const char *v, *eq;
            int d, found = -1;
            if (!need_arg(i, argc, a)) return -1;
            v = argv[++i];
            eq = strchr(v, '=');
            for (d = 0; eq && d < CG_NUM_DEVICES; d++)
                if (d != DEV_OXYGEN && strlen(cg_device_name((cg_device_id)d)) == (size_t)(eq - v) &&
                    !strncmp(v, cg_device_name((cg_device_id)d), (size_t)(eq - v)))
                    found = d;
            if (found < 0) {
                fprintf(stderr, "--sensor wants DEVICE=SPEC, DEVICE one of vaccine_fridge, blood_fridge, incubator\n");
                return -1;
            }
            o->sensor_spec[found] = eq + 1;
        } else if (!strcmp(a, "--relay")) {
            if (!need_arg(i, argc, a)) return -1;
            o->relay_spec = argv[++i];
        } else if (!strcmp(a, "--regulator")) {
            if (!need_arg(i, argc, a)) return -1;
            o->regulator = argv[++i];
        } else if (!strcmp(a, "-j") || !strcmp(a, "--state-file")) {
            if (!need_arg(i, argc, a)) return -1;
            o->state_file = argv[++i];
        } else if (!strcmp(a, "--seed")) {
            if (!need_arg(i, argc, a)) return -1;
            o->seed = (unsigned)strtoul(argv[++i], NULL, 10);
        } else if (!strcmp(a, "--http")) {
            if (!need_arg(i, argc, a)) return -1;
            o->http_port = atoi(argv[++i]);
        } else if (!strcmp(a, "--bind")) {
            if (!need_arg(i, argc, a)) return -1;
            o->http_bind = argv[++i];
        } else if (!strcmp(a, "--www")) {
            if (!need_arg(i, argc, a)) return -1;
            o->www_dir = argv[++i];
        } else if (!strcmp(a, "--latency")) {
            if (!need_arg(i, argc, a)) return -1;
            o->latency_path = argv[++i];
        } else if (!strcmp(a, "--clinic-id")) {
            if (!need_arg(i, argc, a)) return -1;
            o->clinic_id = argv[++i];
        } else if (!strcmp(a, "--clinic-name")) {
            if (!need_arg(i, argc, a)) return -1;
            o->clinic_name = argv[++i];
        } else if (!strcmp(a, "--alarmd")) {
            if (!need_arg(i, argc, a)) return -1;
            o->alarmd_path = argv[++i];
        } else if (!strcmp(a, "--alarm-feed")) {
            if (!need_arg(i, argc, a)) return -1;
            o->alarm_feed = argv[++i];
        } else if (!strcmp(a, "--no-alarm-service")) {
            o->no_alarmd = 1;
        } else if (!strcmp(a, "--record")) {
            if (!need_arg(i, argc, a)) return -1;
            o->record_path = argv[++i];
        } else if (!strcmp(a, "--record-every")) {
            if (!need_arg(i, argc, a)) return -1;
            o->record_every = (unsigned)strtoul(argv[++i], NULL, 10);
            if (o->record_every == 0)
                o->record_every = 1;
        } else if (!strcmp(a, "--start-date")) {
            int y, mo, d;
            if (!need_arg(i, argc, a)) return -1;
            o->start_date = argv[++i];
            if (sscanf(o->start_date, "%d-%d-%d", &y, &mo, &d) != 3 || y < 2000 || mo < 1 || mo > 12 || d < 1 || d > 31) {
                fprintf(stderr, "--start-date wants YYYY-MM-DD\n");
                return -1;
            }
        } else if (!strcmp(a, "--exit-when-done")) {
            o->exit_when_done = 1;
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

    {
        const char *env = getenv("CG_LEDGER_KEY");
        if (ap.opt.key_file || ap.opt.demo_key || (env && *env)) {
            /* shared secret (HMAC only), or the published demo key */
            if (cg_ledger_load_key(ap.opt.demo_key ? NULL : ap.opt.key_file, key, &key_len, &demo_key) != 0) {
                fprintf(stderr, "cannot read key file %s\n", ap.opt.key_file);
                return 2;
            }
            if (ap.opt.demo_key && !demo_key) {
                key_len = strlen(CG_LEDGER_DEMO_KEY);
                memcpy(key, CG_LEDGER_DEMO_KEY, key_len);
                demo_key = 1;
            }
            ap.ledger = cg_ledger_open(ap.opt.ledger_path, key, key_len, err, sizeof err);
            memset(key, 0, sizeof key);
        } else {
            /* the default: this device's own Ed25519 key pair, made on first run */
            cg_devkey dk;
            int created = 0;
            if (cg_devkey_load_or_create(ap.opt.device_key, &dk, &created, err, sizeof err) != 0) {
                fprintf(stderr, "DEVICE KEY: %s\n", err);
                return 3;
            }
            cg_devkey_fingerprint(dk.pub, ap.key_fp);
            ap.key_created = created;
            ap.ledger = cg_ledger_open_device(ap.opt.ledger_path, &dk, err, sizeof err);
            cg_devkey_wipe(&dk);
        }
    }
    if (!ap.ledger) {
        fprintf(stderr, "LEDGER: %s\nRefusing to start: the existing evidence must be kept as it is.\n"
                        "Move the file aside (and investigate) or use --ledger to start a new one.\n"
                        "(A ledger written with the published demo key needs --demo-key.)\n", err);
        return 3;
    }

    ap.sim = cg_sim_create(ap.opt.scenario, ap.opt.seed, narrate, &ap);
    if (!ap.sim) {
        fprintf(stderr, "cannot create simulator\n");
        return 1;
    }
    ap.start_of_day = cg_sim_start_of_day(ap.sim);
    ap.t_boot = cg_now_ns();
    cg_sim_set_action_hook(ap.sim, on_action, &ap);
    cg_meds_init_demo(&ap.meds);
    if (ap.opt.start_date) {
        int y, mo, d;
        sscanf(ap.opt.start_date, "%d-%d-%d", &y, &mo, &d);
        cg_meds_set_base_date(&ap.meds, y, mo, d);
    }
    cg_meds_set_calendar(&ap.meds, ap.start_of_day);
    if (ap.opt.regulator) {
        static cg_verifier reg;
        cg_regulator_verifier(ap.opt.regulator, &reg);
        cg_meds_add_verifier(&ap.meds, &reg);
    }
    if (ap.opt.med_list) {
        static cg_local_list list;
        static cg_verifier local;
        char lerr[160];
        if (cg_local_list_load(ap.opt.med_list, &list, lerr, sizeof lerr)) {
            fprintf(stderr, "clinic-guardian: %s\n", lerr);
            return 2;
        }
        cg_local_list_verifier(&list, &local);
        cg_meds_add_verifier(&ap.meds, &local);
        if (!ap.opt.quiet)
            printf("Medicine list %s: %d products, %d recalled batches - every scanned pack is checked against it\n",
                   list.version, list.nproduct, list.nrecall);
    }
    {
        int d;
        char herr[200];
        for (d = 0; d < CG_NUM_DEVICES; d++) {
            if (!ap.opt.sensor_spec[d])
                continue;
            if (cg_sensor_open(&ap.sensor[d], ap.opt.sensor_spec[d], herr, sizeof herr)) {
                fprintf(stderr, "clinic-guardian: %s\n", herr);
                return 2;
            }
            ap.has_sensor[d] = 1;
        }
        if (ap.opt.relay_spec) {
            if (cg_relay_open(&ap.relay, ap.opt.relay_spec, herr, sizeof herr)) {
                fprintf(stderr, "clinic-guardian: %s\n", herr);
                return 2;
            }
            cg_relay_map_default(&ap.relay_map);
            ap.has_relay = 1;
        }
    }
    cg_evlog_init(&ap.evlog);
    pthread_mutex_init(&ap.snap_lock, NULL);
    cg_sb_init(&ap.snap);

    cg_alarms_init(&alarms);
    cg_alarms_add_sink(&alarms, console_sink, &ap);
    cg_alarms_add_sink(&alarms, ledger_sink, &ap);
    cg_alarms_add_sink(&alarms, evlog_sink, &ap);
    cg_alarms_add_sink(&alarms, service_sink, &ap);
    cg_brain_init(&brain, &alarms);
    brain.hook = on_frame;
    brain.hook_ctx = &ap;
    brain.meds = &ap.meds;
    ap.alarms = &alarms;
    ap.brain = &brain;

    if (!ap.opt.no_alarmd) {
        char path[1024];
        if (ap.opt.alarmd_path) {
            snprintf(path, sizeof path, "%s", ap.opt.alarmd_path);
        } else {
            const char *slash = strrchr(argv[0], '/');
            if (slash)
                snprintf(path, sizeof path, "%.*s/cg-alarmd", (int)(slash - argv[0]), argv[0]);
            else
                snprintf(path, sizeof path, "./cg-alarmd");
        }
        ap.sup = cg_sup_start(path, ap.opt.alarm_feed, service_log, &ap, err, sizeof err);
        if (!ap.sup)
            fprintf(stderr, "WARNING: %s - running without the separate alarm service\n", err);
        else
            cg_sup_wait_idle(ap.sup, 2000);
    }
    if (ap.opt.record_path && record_open(&ap) != 0) {
        fprintf(stderr, "cannot write %s: %s\n", ap.opt.record_path, strerror(errno));
        return 1;
    }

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
    ap.rt = rt;
    conn = cg_conn_open(chan);
    if (!conn) {
        fprintf(stderr, "cannot connect to channel: %s\n", strerror(errno));
        return 1;
    }
    if (ap.opt.http_port >= 0) {
        cg_http_cfg hc;
        memset(&hc, 0, sizeof hc);
        hc.port = ap.opt.http_port;
        hc.bind_addr = ap.opt.http_bind;
        hc.www_dir = ap.opt.www_dir;
        hc.latency_path = ap.opt.latency_path;
        hc.status = http_status;
        hc.ack = http_ack;
        hc.ctx = &ap;
        ap.http = cg_http_start(&hc, err, sizeof err);
        if (!ap.http) {
            fprintf(stderr, "STATUS SERVER: %s\n", err);
            return 1;
        }
    }

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    printf("%sClinic Guardian - a Zeesoo system %s%s - scenario '%s'\n", col(&ap, C_BOLD), CG_VERSION,
           col(&ap, C_RESET), ap.opt.scenario);
    printf("  IPC:      %s\n", cg_ipc_backend());
    printf("  Brain:    %s\n", rt ? "real-time FIFO thread (priority 20)" : "normal-priority thread (no real-time privileges here)");
    if (ap.key_fp[0]) {
        char pubp[1024];
        cg_devkey_pub_path(ap.opt.device_key, pubp, sizeof pubp);
        printf("  Ledger:   %s (%" PRIu64 " existing entries), signed with this device's own Ed25519 key %s\n"
               "            %s - private key in %s (never leaves this device), public key in %s\n",
               ap.opt.ledger_path, cg_ledger_count(ap.ledger), ap.key_fp,
               ap.key_created ? "made now, on first run" : "made on this device's first run", ap.opt.device_key, pubp);
    } else
        printf("  Ledger:   %s (%" PRIu64 " existing entries%s)\n", ap.opt.ledger_path,
               cg_ledger_count(ap.ledger), demo_key ? ", PUBLISHED DEMO KEY - for public replays only" : ", shared HMAC key");
    printf("  Alarms:   %s\n", ap.sup ? "separate alarm service process, supervised and restarted if it dies"
                                       : "no separate alarm service");
    if (ap.http)
        printf("  Status:   http://<this machine>:%d/  (live JSON at /api/status, SIMULATED data)\n",
               cg_http_port(ap.http));
    if (ap.rec)
        printf("  Record:   %s\n", ap.opt.record_path);
    printf("  Sim time: 1 minute every %u ms, %u minutes total\n\n", ap.opt.tick_ms,
           cg_sim_duration(ap.sim));
    fflush(stdout);

    snprintf(buf, sizeof buf, "Clinic Guardian %s started, scenario %s, ipc=%s, key=%s", CG_VERSION,
             ap.opt.scenario, cg_ipc_backend(), ap.key_fp[0] ? ap.key_fp : demo_key ? "demo" : "shared");
    cg_ledger_append(ap.ledger, 0, "START", "guardian", buf);
    hw_announce(&ap);
    cg_meds_set_hook(&ap.meds, on_stock_move, &ap);

    t_start = cg_now_ns();
    for (;;) {
        int done;
        memset(&msg, 0, sizeof msg);
        msg.type = CG_MSG_FRAME;
        cg_sim_sample(ap.sim, &msg.frame);
        hw_read_sensors(&ap, &msg.frame);
        if (cg_send(conn, &msg, sizeof msg, &cmd, sizeof cmd) != 0) {
            fprintf(stderr, "send failed: %s\n", strerror(errno));
            break;
        }
        hw_apply_relays(&ap, &cmd, msg.frame.sim_minute);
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

    /* the brain thread has stopped: this thread now owns the alarms */
    ap.finished = 1;
    if (ap.sup)
        cg_sup_wait_idle(ap.sup, 2000);
    record_frame(&ap, &ap.last_frame, 1);
    record_close(&ap);
    publish(&ap, &ap.last_frame);
    if (ap.http && !ap.opt.exit_when_done && !g_stop) {
        printf("\nScenario finished. Still serving the dashboard on port %d - press Ctrl-C to stop.\n",
               cg_http_port(ap.http));
        fflush(stdout);
        while (!g_stop) {
            cg_frame lf = ap.last_frame;
            apply_acks(&ap, ap.cur_minute);
            publish(&ap, &lf);
            cg_sleep_ms(250);
        }
    }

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
        if (ap.sup) {
            cg_service_status ss;
            cg_sup_status(ap.sup, &ss);
            printf("  Alarm service:      %u alarms delivered, %u restart(s)", ss.delivered, ss.restarts);
            if (ss.restarts)
                printf(", last restart %.1f ms, %u re-sent", ss.last_restart_ms, ss.resent);
            printf(", %u waiting\n", ss.pending);
        }
        cg_ledger_sync(ap.ledger);   /* device mode: signs the last entries first */
        printf("  Ledger entries:     %" PRIu64 " in %s\n", cg_ledger_count(ap.ledger), ap.opt.ledger_path);
        printf("  Ledger head (anchor): %s\n", cg_ledger_head(ap.ledger));
        if (ap.key_fp[0]) {
            char pubp[1024];
            cg_devkey_pub_path(ap.opt.device_key, pubp, sizeof pubp);
            printf("  Check it with:      cg-verify %s --pub %s   (public key only)\n", ap.opt.ledger_path, pubp);
        } else
            printf("  Check it with:      cg-verify %s%s\n", ap.opt.ledger_path,
                   ap.opt.key_file ? " --key-file <same key>" : demo_key ? " --demo-key" : "");
    }

    cg_http_stop(ap.http);
    cg_sup_stop(ap.sup);
    cg_conn_close(conn);
    cg_chan_destroy(chan);
    cg_ledger_close(ap.ledger);
    cg_sim_destroy(ap.sim);
    return ba.rc == 0 ? 0 : 1;
}
