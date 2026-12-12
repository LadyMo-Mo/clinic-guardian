/*
 * Clinic Guardian - unit tests for layer 2 (host build):
 * latency statistics, surge guard, alarm acknowledgement, medicine store,
 * status JSON, the "full night" scenario and the alarm-service supervisor.
 *
 *   test_layer2 [path/to/cg-alarmd]
 *
 * SPDX-License-Identifier: MIT
 */
#include "cg_alarm.h"
#include "cg_brain.h"
#include "cg_meds.h"
#include "cg_power.h"
#include "cg_sim.h"
#include "cg_stats.h"
#include "cg_status.h"
#include "cg_sup.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures, checks;

#define CHECK(cond, msg) do { \
    checks++; \
    if (!(cond)) { failures++; printf("  FAIL %s:%d %s\n", __FILE__, __LINE__, msg); } \
} while (0)

static void base_frame(cg_frame *f, int grid, float soc)
{
    int i;
    memset(f, 0, sizeof *f);
    f->seq = 2;
    f->power.grid_ok = (uint8_t)grid;
    f->power.grid_v = grid ? 230.0f : 0.0f;
    f->power.battery_soc = soc;
    f->power.battery_wh = soc * 12000.0f;
    for (i = 0; i < CG_NUM_DEVICES; i++) {
        f->dev[i].sensor_ok = 1;
        f->dev[i].powered = 1;
        f->dev[i].temp_c = 4.0f;
    }
    f->dev[DEV_INCUBATOR].temp_c = 36.5f;
    f->dev[DEV_OXYGEN].temp_c = NAN;
    f->dev[DEV_OXYGEN].o2_purity = 93.0f;
    f->dev[DEV_OXYGEN].o2_flow_lpm = 5.0f;
    f->dev[DEV_OXYGEN].running = 1;
}

/* ---------------------------------------------------------------- */
static void test_stats(void)
{
    uint64_t s[1000];
    cg_stats st;
    size_t i, total = 0;
    char label[32];

    for (i = 0; i < 1000; i++)
        s[i] = (uint64_t)(999 - i) * 1000u + 1000u; /* 1..1000 us, reversed */
    cg_stats_compute(s, 1000, &st);
    CHECK(st.count == 1000, "stats: count");
    CHECK(fabs(st.min_us - 1.0) < 1e-6, "stats: min 1 us");
    CHECK(fabs(st.max_us - 1000.0) < 1e-6, "stats: max 1000 us");
    CHECK(fabs(st.avg_us - 500.5) < 1e-6, "stats: average 500.5 us");
    CHECK(st.p50_us >= 499.0 && st.p50_us <= 502.0, "stats: median near 500 us");
    CHECK(st.p99_us >= 989.0 && st.p99_us <= 1000.0, "stats: p99 near 990 us");
    CHECK(s[0] <= s[1] && s[998] <= s[999], "stats: samples sorted");
    for (i = 0; i < CG_HIST_BUCKETS; i++)
        total += st.hist[i];
    CHECK(total == 1000, "stats: histogram holds every sample");
    cg_stats_bucket_label(CG_HIST_BUCKETS - 1, label, sizeof label);
    CHECK(label[0] == '>', "stats: last bucket is an open-ended '>' bucket");

    cg_stats_compute(s, 0, &st);
    CHECK(st.count == 0, "stats: zero samples handled");
}

/* ---------------------------------------------------------------- */
static void test_surge(void)
{
    cg_power_policy p;
    cg_power_state st;
    cg_frame f;
    uint32_t m;

    cg_power_policy_default(&p);
    cg_power_state_init(&st);
    base_frame(&f, 1, 0.9f);
    f.sim_minute = 10;
    cg_power_decide(&p, &st, &f);
    CHECK(!st.grid_isolated, "surge: normal grid stays connected");

    f.sim_minute = 11;
    f.power.grid_v = p.surge_v + 20.0f;
    cg_power_decide(&p, &st, &f);
    CHECK(st.grid_isolated, "surge: high voltage isolates the clinic");
    CHECK(st.surge_peak_v >= p.surge_v + 19.0f, "surge: peak voltage remembered");
    CHECK(st.on[LOAD_OXYGEN] && st.on[LOAD_INCUBATOR], "surge: life support stays on (battery)");

    /* back to normal: must stay isolated until calm for reconnect_min */
    f.power.grid_v = 230.0f;
    for (m = 12; m < 12 + p.reconnect_min - 1; m++) {
        f.sim_minute = m;
        cg_power_decide(&p, &st, &f);
    }
    CHECK(st.grid_isolated, "surge: no reconnect before the grid has been calm long enough");
    for (; m < 12 + p.reconnect_min + 2; m++) {
        f.sim_minute = m;
        cg_power_decide(&p, &st, &f);
    }
    CHECK(!st.grid_isolated, "surge: reconnects after the calm period");
}

/* ---------------------------------------------------------------- */
static void test_ack(void)
{
    cg_alarms al;
    cg_alarms_init(&al);
    cg_alarm_set(&al, 1, 0, "vaccine_fridge", "TEMP_LOW", SEV_WARNING, "too cold");
    CHECK(cg_alarm_ack(&al, "vaccine_fridge", "TEMP_LOW") == 0, "ack: active alarm can be acknowledged");
    CHECK(cg_alarm_is_active(&al, "vaccine_fridge", "TEMP_LOW"), "ack: alarm stays active after ack");
    CHECK(cg_alarm_ack(&al, "oxygen", "PURITY") == -1, "ack: unknown alarm is refused");
    cg_alarm_set(&al, 2, 0, "vaccine_fridge", "TEMP_LOW", SEV_CRITICAL, "freezing");
    {
        int i, acked = -1;
        for (i = 0; i < CG_MAX_ALARMS; i++)
            if (al.alarms[i].active && !strcmp(al.alarms[i].code, "TEMP_LOW"))
                acked = al.alarms[i].acked;
        CHECK(acked == 0, "ack: escalation needs a new acknowledgement");
    }
}

/* ---------------------------------------------------------------- */
static void test_meds(void)
{
    cg_meds m;
    cg_med items[CG_MAX_MEDS];
    int n, i, exposed = 0, before = -1, after = -1;

    cg_meds_init_demo(&m);
    cg_meds_snapshot(&m, items, &n);
    CHECK(n > 0, "meds: demo store has items");
    for (i = 0; i < n; i++)
        if (!strcmp(items[i].name, "Oxytocin"))
            before = items[i].stock;
    after = cg_meds_use(&m, "Oxytocin", 2);
    CHECK(before >= 2 && after == before - 2, "meds: using stock lowers it");
    CHECK(cg_meds_use(&m, "Unobtainium", 1) == -1, "meds: unknown item refused");

    cg_meds_observe(&m, DEV_VACCINE_FRIDGE, -1.0f, 1.0f, 10.0f);
    cg_meds_snapshot(&m, items, &n);
    for (i = 0; i < n; i++)
        if (items[i].store == DEV_VACCINE_FRIDGE && items[i].freeze_sensitive && items[i].freeze_exposed)
            exposed++;
    CHECK(exposed > 0, "meds: freezing marks freeze-sensitive vaccines as exposed");
    cg_meds_checked(&m, DEV_VACCINE_FRIDGE);
    cg_meds_snapshot(&m, items, &n);
    exposed = 0;
    for (i = 0; i < n; i++)
        if (items[i].freeze_exposed)
            exposed++;
    CHECK(exposed == 0, "meds: shake test clears the exposure");
}

/* ---------------------------------------------------------------- */
static void test_status_json(void)
{
    cg_alarms al;
    cg_brain b;
    cg_meds m;
    cg_evlog log;
    cg_frame f;
    cg_command cmd;
    cg_sb sb;
    cg_status_in in;
    cg_lifeline life[CG_NUM_LIFELINES];
    char msg[160];

    cg_alarms_init(&al);
    cg_brain_init(&b, &al);
    cg_meds_init_demo(&m);
    b.meds = &m;
    cg_evlog_init(&log);
    base_frame(&f, 1, 0.9f);
    cg_brain_process(&b, &f, &cmd);
    cg_lifelines_eval(&b, &f, life);
    CHECK(life[CG_LIFE_POWER].level == CG_GREEN && life[CG_LIFE_OXYGEN].level == CG_GREEN,
          "status: calm clinic is green");

    /* fridge freezing -> cold chain red, with the plain message */
    f.sim_minute = 5;
    f.dev[DEV_VACCINE_FRIDGE].temp_c = -1.5f;
    cg_brain_process(&b, &f, &cmd);
    cg_lifelines_eval(&b, &f, life);
    CHECK(life[CG_LIFE_COLD_CHAIN].level == CG_RED, "status: freezing fridge turns cold chain red");
    CHECK(strstr(life[CG_LIFE_COLD_CHAIN].message, "too cold") != NULL ||
          strstr(life[CG_LIFE_COLD_CHAIN].message, "freez") != NULL,
          "status: cold chain message says too cold / freezing");

    cg_plain_message("vaccine_fridge", "TEMP_LOW", SEV_CRITICAL, "", msg, sizeof msg);
    CHECK(strstr(msg, "Vaccine fridge") != NULL, "status: plain message names the fridge");
    CHECK(cg_lifeline_of_source("oxygen") == CG_LIFE_OXYGEN, "status: oxygen maps to its lifeline");

    cg_evlog_add(&log, 5, "story", "INFO", "Quote \" and back\\slash and\nnewline");
    memset(&in, 0, sizeof in);
    in.clinic_id = "test-1";
    in.clinic_name = "Test \"Clinic\"";
    in.scenario = "unit";
    in.version = "test";
    in.ipc = "test";
    in.frame = &f;
    in.brain = &b;
    in.meds = &m;
    in.log = &log;
    in.ledger_head = "abc";
    in.ledger_path = "x.log";
    cg_sb_init(&sb);
    cg_status_json(&sb, &in);
    CHECK(!sb.oom && sb.len > 100, "status: JSON built");
    CHECK(strstr(sb.buf, "\"schema\":\"clinic-guardian.status.v1\"") != NULL, "status: schema tag");
    CHECK(strstr(sb.buf, "\"simulated\":true") != NULL, "status: marked simulated");
    CHECK(strstr(sb.buf, "\"lifelines\"") != NULL, "status: has lifelines");
    CHECK(strstr(sb.buf, "Test \\\"Clinic\\\"") != NULL, "status: quotes escaped");
    CHECK(strstr(sb.buf, "back\\\\slash and\\nnewline") != NULL, "status: backslash and newline escaped");
    CHECK(strchr(sb.buf, '\n') == NULL, "status: no raw newline inside the JSON");
    {
        int depth = 0, ok = 1;
        int in_str = 0;
        size_t i;
        for (i = 0; i < sb.len; i++) {
            char c = sb.buf[i];
            if (in_str) {
                if (c == '\\') i++;
                else if (c == '"') in_str = 0;
            } else if (c == '"') in_str = 1;
            else if (c == '{' || c == '[') depth++;
            else if (c == '}' || c == ']') { if (--depth < 0) ok = 0; }
        }
        CHECK(ok && depth == 0 && !in_str, "status: brackets and strings balance");
    }
    cg_sb_reset(&sb);
    cg_sb_json_num(&sb, NAN, 1);
    CHECK(!strcmp(sb.buf, "null"), "status: NaN becomes null");
    cg_sb_free(&sb);
}

/* ---------------------------------------------------------------- */
typedef struct { int seen[24]; int kills; cg_meds *meds; } night_seen;
static const char *night_codes[] = {
    "GRID_LOST", "TEMP_LOW", "FREEZE_EXPOSED", "SURGE", "LOW_STOCK", NULL
};

static void night_sink(void *ctx, const cg_alarm_event *ev)
{
    night_seen *s = ctx;
    int i;
    if (ev->kind != EV_RAISE && ev->kind != EV_ESCALATE)
        return;
    for (i = 0; night_codes[i]; i++)
        if (!strcmp(ev->code, night_codes[i]))
            s->seen[i] = 1;
}

static void night_action(void *ctx, uint32_t minute, cg_sim_action a, const char *item, int qty)
{
    night_seen *s = ctx;
    (void)minute;
    if (a == CG_ACT_KILL_ALARM_SERVICE)
        s->kills++;
    else if (a == CG_ACT_USE_STOCK)
        cg_meds_use(s->meds, item, qty);
    else if (a == CG_ACT_MEDS_CHECKED)
        cg_meds_checked(s->meds, qty);
}

static void test_full_night(void)
{
    cg_alarms al;
    cg_brain b;
    cg_meds m;
    night_seen s;
    cg_sim *sim = cg_sim_create("full-night", 7, NULL, NULL);
    cg_frame f;
    cg_command cmd;
    int life_ok = 1, cut = 0, isolated = 0, done = 0, i;

    CHECK(sim != NULL, "full night: scenario exists");
    if (!sim)
        return;
    memset(&s, 0, sizeof s);
    cg_alarms_init(&al);
    cg_alarms_add_sink(&al, night_sink, &s);
    cg_brain_init(&b, &al);
    cg_meds_init_demo(&m);
    b.meds = &m;
    s.meds = &m;
    cg_sim_set_action_hook(sim, night_action, &s);
    while (!done) {
        cg_sim_sample(sim, &f);
        cg_brain_process(&b, &f, &cmd);
        if (!cmd.load_on[LOAD_OXYGEN] || !cmd.load_on[LOAD_INCUBATOR])
            life_ok = 0;
        if (!cmd.load_on[LOAD_STERILIZER])
            cut = 1;
        if (b.power.grid_isolated)
            isolated = 1;
        done = cg_sim_advance(sim, &cmd);
    }
    CHECK(life_ok, "full night: oxygen and incubator powered all night");
    CHECK(cut, "full night: triage cuts a load");
    CHECK(isolated, "full night: surge isolates the clinic");
    CHECK(s.kills == 1, "full night: the alarm service is killed once");
    for (i = 0; night_codes[i]; i++) {
        char msg[64];
        snprintf(msg, sizeof msg, "full night: %s raised", night_codes[i]);
        CHECK(s.seen[i], msg);
    }
    cg_sim_destroy(sim);
}

/* ---------------------------------------------------------------- */
static void quiet_log(void *ctx, const char *kind, const char *text)
{
    (void)ctx; (void)kind; (void)text;
}

static void test_supervisor(const char *alarmd)
{
    char feed[] = "/tmp/cg-test-feedXXXXXX";
    char err[160] = "";
    cg_service_status st1, st2;
    cg_sup *s;
    int fd;

    if (!alarmd || access(alarmd, X_OK) != 0) {
        printf("  (supervisor test skipped: no cg-alarmd given)\n");
        return;
    }
    fd = mkstemp(feed);
    if (fd >= 0)
        close(fd);
    s = cg_sup_start(alarmd, feed, quiet_log, NULL, err, sizeof err);
    CHECK(s != NULL, "supervisor: alarm service starts");
    if (!s)
        return;
    cg_sup_send(s, 1, "WARNING", "first");
    cg_sup_send(s, 2, "CRITICAL", "second");
    CHECK(cg_sup_wait_idle(s, 3000), "supervisor: alarms confirmed");
    cg_sup_status(s, &st1);
    CHECK(st1.alive && st1.delivered == 2 && st1.pending == 0, "supervisor: two delivered, none waiting");

    CHECK(cg_sup_kill(s) == st1.pid, "supervisor: kill returns the old pid");
    cg_sup_send(s, 3, "CRITICAL", "sent while the service was down");
    CHECK(cg_sup_wait_idle(s, 3000), "supervisor: back and idle after the kill");
    cg_sup_status(s, &st2);
    CHECK(st2.alive && st2.pid != st1.pid, "supervisor: a new process took over");
    CHECK(st2.restarts == 1, "supervisor: one restart counted");
    CHECK(st2.delivered == 3 && st2.pending == 0, "supervisor: no alarm lost");
    CHECK(st2.last_restart_ms > 0.0 && st2.last_restart_ms < 2000.0, "supervisor: restart time measured");
    cg_sup_stop(s);
    {
        FILE *fp = fopen(feed, "r");
        char line[256];
        int lines = 0, third = 0;
        while (fp && fgets(line, sizeof line, fp)) {
            lines++;
            if (strstr(line, "sent while the service was down"))
                third = 1;
        }
        if (fp)
            fclose(fp);
        CHECK(lines >= 3 && third, "supervisor: feed file holds the alarm sent during the outage");
    }
    unlink(feed);
}

int main(int argc, char **argv)
{
    printf("Clinic Guardian layer 2 tests\n");
    test_stats();
    test_surge();
    test_ack();
    test_meds();
    test_status_json();
    test_full_night();
    test_supervisor(argc > 1 ? argv[1] : NULL);
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
