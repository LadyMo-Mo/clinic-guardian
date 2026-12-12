/*
 * Clinic Guardian - unit tests for the core layer (host build).
 * SPDX-License-Identifier: MIT
 */
#include "cg_alarm.h"
#include "cg_brain.h"
#include "cg_clock.h"
#include "cg_ipc.h"
#include "cg_ledger.h"
#include "cg_power.h"
#include "cg_sha256.h"
#include "cg_sim.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures, checks;

#define CHECK(cond, msg) do { \
    checks++; \
    if (!(cond)) { failures++; printf("  FAIL %s:%d %s\n", __FILE__, __LINE__, msg); } \
} while (0)

/* ---------------------------------------------------------------- */
static void test_sha256(void)
{
    uint8_t d[32];
    char hex[65];
    cg_sha256("abc", 3, d);
    cg_hex(d, 32, hex);
    CHECK(!strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"), "sha256(abc)");
    cg_sha256("", 0, d);
    cg_hex(d, 32, hex);
    CHECK(!strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"), "sha256(empty)");
    {
        const char *m = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
        cg_sha256(m, strlen(m), d);
        cg_hex(d, 32, hex);
        CHECK(!strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"), "sha256(448-bit)");
    }
    /* RFC 4231 test case 2 */
    cg_hmac_sha256("Jefe", 4, "what do ya want for nothing?", 28, d);
    cg_hex(d, 32, hex);
    CHECK(!strcmp(hex, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"), "hmac rfc4231 #2");
}

/* ---------------------------------------------------------------- */
static void rewrite_line(const char *path, int target, const char *from, const char *to, int drop)
{
    char lines[64][1100];
    int n = 0, i;
    FILE *f = fopen(path, "r");
    while (n < 64 && fgets(lines[n], sizeof lines[n], f))
        n++;
    fclose(f);
    f = fopen(path, "w");
    for (i = 0; i < n; i++) {
        if (i + 1 == target) {
            char *p;
            if (drop)
                continue;
            p = strstr(lines[i], from);
            if (p) {
                char buf[2300];
                size_t head = (size_t)(p - lines[i]);
                memcpy(buf, lines[i], head);
                buf[head] = '\0';
                strcat(buf, to);
                strcat(buf, p + strlen(from));
                buf[sizeof lines[i] - 1] = '\0';
                strcpy(lines[i], buf);
            }
        }
        fputs(lines[i], f);
    }
    fclose(f);
}

static void test_ledger(void)
{
    const char *path = "test-ledger.tmp";
    const uint8_t key[] = "unit-test-key";
    char err[200];
    cg_ledger_report rep;
    cg_ledger *lg;

    unlink(path);
    lg = cg_ledger_open(path, key, sizeof key - 1, err, sizeof err);
    CHECK(lg != NULL, "ledger open");
    if (!lg)
        return;
    cg_ledger_append(lg, 0, "START", "guardian", "hello | world\nsecond line");
    cg_ledger_append(lg, 5, "RAISE_WARNING", "vaccine_fridge", "TEMP_HIGH: Vaccine fridge at 8.4 C");
    cg_ledger_append(lg, 9, "CLEAR", "vaccine_fridge", "TEMP_HIGH cleared after 4 min");
    CHECK(cg_ledger_count(lg) == 3, "three entries");
    cg_ledger_close(lg);

    CHECK(cg_ledger_verify(path, key, sizeof key - 1, &rep) == 0 && rep.entries == 3, "fresh ledger verifies");
    CHECK(cg_ledger_verify(path, (const uint8_t *)"wrong", 5, &rep) == 1, "wrong key is rejected");

    /* re-open continues the chain */
    lg = cg_ledger_open(path, key, sizeof key - 1, err, sizeof err);
    CHECK(lg != NULL && cg_ledger_count(lg) == 3, "re-open continues");
    if (lg) {
        cg_ledger_append(lg, 12, "READING", "guardian", "vaccine_fridge=4.1C");
        cg_ledger_close(lg);
    }
    CHECK(cg_ledger_verify(path, key, sizeof key - 1, &rep) == 0 && rep.entries == 4, "continued ledger verifies");

    /* change a reading: 8.4 C -> 6.4 C */
    rewrite_line(path, 2, "8.4 C", "6.4 C", 0);
    CHECK(cg_ledger_verify(path, key, sizeof key - 1, &rep) == 1 && rep.bad_line == 2, "edited entry detected");
    lg = cg_ledger_open(path, key, sizeof key - 1, err, sizeof err);
    CHECK(lg == NULL, "guardian refuses to continue a tampered ledger");
    if (lg)
        cg_ledger_close(lg);

    /* rebuild, then delete an entry */
    unlink(path);
    lg = cg_ledger_open(path, key, sizeof key - 1, err, sizeof err);
    cg_ledger_append(lg, 0, "A", "x", "one");
    cg_ledger_append(lg, 1, "B", "x", "two");
    cg_ledger_append(lg, 2, "C", "x", "three");
    cg_ledger_close(lg);
    rewrite_line(path, 2, "", "", 1);
    CHECK(cg_ledger_verify(path, key, sizeof key - 1, &rep) == 1 && rep.bad_line == 2, "deleted entry detected");
    unlink(path);
}

/* ---------------------------------------------------------------- */
static void base_frame(cg_frame *f, int grid, float soc)
{
    int i;
    memset(f, 0, sizeof *f);
    f->seq = 2;
    f->power.grid_ok = (uint8_t)grid;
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

static void test_power(void)
{
    cg_power_policy p;
    cg_power_state st;
    cg_frame f;
    int i;

    cg_power_policy_default(&p);
    cg_power_state_init(&st);

    base_frame(&f, 1, 0.5f);
    cg_power_decide(&p, &st, &f);
    for (i = 0; i < CG_NUM_LOADS; i++)
        CHECK(st.on[i], "grid on: everything powered");

    /* night, grid down, battery full: keep critical, shed heavy optional loads */
    base_frame(&f, 0, 1.0f);
    cg_power_decide(&p, &st, &f);
    CHECK(st.on[LOAD_OXYGEN] && st.on[LOAD_INCUBATOR] && st.on[LOAD_GUARDIAN], "life support on");
    CHECK(st.on[LOAD_VACCINE_FRIDGE] && st.on[LOAD_BLOOD_FRIDGE], "cold chain on");
    CHECK(!st.on[LOAD_STERILIZER], "sterilizer shed (inverter limit)");
    CHECK(!st.on[LOAD_COOLING], "cooling shed (battery would not last)");
    CHECK(st.runtime_h >= p.autonomy_target_h, "kept loads meet the autonomy target");

    /* battery at reserve, fridge cold: coast; fridge warm: power */
    base_frame(&f, 0, 0.15f);
    f.dev[DEV_VACCINE_FRIDGE].temp_c = 4.0f;
    f.dev[DEV_BLOOD_FRIDGE].temp_c = 5.5f;
    cg_power_decide(&p, &st, &f);
    CHECK(!st.on[LOAD_VACCINE_FRIDGE] && st.coasting[LOAD_VACCINE_FRIDGE], "cold vaccine fridge coasts at reserve");
    CHECK(st.on[LOAD_BLOOD_FRIDGE], "warm blood fridge stays powered");
    CHECK(st.on[LOAD_OXYGEN] && st.on[LOAD_INCUBATOR], "life support never shed");
    for (i = LOAD_DELIVERY_LIGHTS; i < CG_NUM_LOADS; i++)
        CHECK(!st.on[i], "only tiers 0-1 at reserve");

    f.dev[DEV_VACCINE_FRIDGE].temp_c = 6.6f;
    cg_power_decide(&p, &st, &f);
    CHECK(st.on[LOAD_VACCINE_FRIDGE] && !st.coasting[LOAD_VACCINE_FRIDGE], "coasting fridge powered before the limit");
}

/* ---------------------------------------------------------------- */
typedef struct { int raised, critical, cleared; char last_code[32]; } sink_count;

static void count_sink(void *ctx, const cg_alarm_event *ev)
{
    sink_count *c = ctx;
    if (ev->kind == EV_RAISE || ev->kind == EV_ESCALATE) {
        c->raised++;
        if (ev->sev == SEV_CRITICAL)
            c->critical++;
        snprintf(c->last_code, sizeof c->last_code, "%s", ev->code);
    } else if (ev->kind == EV_CLEAR) {
        c->cleared++;
    }
}

static void test_brain(void)
{
    cg_alarms al;
    cg_brain b;
    cg_frame f;
    cg_command cmd;
    sink_count sc;
    uint32_t m;

    memset(&sc, 0, sizeof sc);
    cg_alarms_init(&al);
    cg_alarms_add_sink(&al, count_sink, &sc);
    cg_brain_init(&b, &al);

    for (m = 0; m < 10; m++) {
        base_frame(&f, 1, 1.0f);
        f.sim_minute = m;
        cg_brain_process(&b, &f, &cmd);
    }
    CHECK(sc.raised == 0, "normal frames raise nothing");

    /* vaccine fridge out of range: warning, then critical after 60 min */
    for (; m < 75; m++) {
        base_frame(&f, 1, 1.0f);
        f.sim_minute = m;
        f.dev[DEV_VACCINE_FRIDGE].temp_c = 9.0f;
        cg_brain_process(&b, &f, &cmd);
        if (m == 10)
            CHECK(cg_alarm_is_active(&al, "vaccine_fridge", "TEMP_HIGH"), "excursion raises TEMP_HIGH");
    }
    CHECK(sc.critical >= 1, "long excursion escalates to critical");
    base_frame(&f, 1, 1.0f);
    f.sim_minute = m++;
    cg_brain_process(&b, &f, &cmd);
    CHECK(!cg_alarm_is_active(&al, "vaccine_fridge", "TEMP_HIGH"), "back in range clears");

    /* probe failure */
    base_frame(&f, 1, 1.0f);
    f.sim_minute = m++;
    f.dev[DEV_BLOOD_FRIDGE].sensor_ok = 0;
    f.dev[DEV_BLOOD_FRIDGE].temp_c = NAN;
    cg_brain_process(&b, &f, &cmd);
    CHECK(cg_alarm_is_active(&al, "blood_fridge", "SENSOR_FAULT"), "probe failure is critical");

    /* oxygen purity */
    base_frame(&f, 1, 1.0f);
    f.sim_minute = m++;
    f.dev[DEV_OXYGEN].o2_purity = 79.0f;
    cg_brain_process(&b, &f, &cmd);
    CHECK(cg_alarm_is_active(&al, "oxygen", "PURITY"), "low oxygen purity alarms");

    /* door left open */
    {
        uint32_t start = m;
        for (; m < start + 5; m++) {
            base_frame(&f, 1, 1.0f);
            f.sim_minute = m;
            f.dev[DEV_VACCINE_FRIDGE].door_open = 1;
            cg_brain_process(&b, &f, &cmd);
        }
    }
    CHECK(cg_alarm_is_active(&al, "vaccine_fridge", "DOOR_OPEN"), "door open > 3 min warns");

    /* grid lost */
    base_frame(&f, 0, 0.9f);
    f.sim_minute = m++;
    cg_brain_process(&b, &f, &cmd);
    CHECK(cg_alarm_is_active(&al, "power", "GRID_LOST"), "grid loss alarms");
    CHECK(cmd.load_on[LOAD_OXYGEN] && cmd.load_on[LOAD_INCUBATOR], "command keeps life support");
}

static void test_stuck_probe(void)
{
    cg_alarms al;
    cg_brain b;
    cg_frame f;
    cg_command cmd;
    uint32_t m;
    int raised_early = 0;

    cg_alarms_init(&al);
    cg_brain_init(&b, &al);
    /* a working probe always wobbles a little */
    for (m = 0; m < 30; m++) {
        base_frame(&f, 1, 1.0f);
        f.sim_minute = m;
        f.dev[DEV_VACCINE_FRIDGE].temp_c = 4.6f + ((m % 3) == 0 ? 0.02f : -0.01f);
        cg_brain_process(&b, &f, &cmd);
        if (cg_alarm_is_active(&al, "vaccine_fridge", "SENSOR_STUCK"))
            raised_early = 1;
    }
    CHECK(!raised_early, "a probe that moves is not called stuck");
    /* frozen value: same reading every minute */
    for (; m < 30 + CG_TREND_WINDOW - 1; m++) {
        base_frame(&f, 1, 1.0f);
        f.sim_minute = m;
        f.dev[DEV_VACCINE_FRIDGE].temp_c = 4.64f;
        cg_brain_process(&b, &f, &cmd);
    }
    CHECK(!cg_alarm_is_active(&al, "vaccine_fridge", "SENSOR_STUCK"), "not stuck before the full window");
    base_frame(&f, 1, 1.0f);
    f.sim_minute = m++;
    f.dev[DEV_VACCINE_FRIDGE].temp_c = 4.64f;
    cg_brain_process(&b, &f, &cmd);
    CHECK(cg_alarm_is_active(&al, "vaccine_fridge", "SENSOR_STUCK"), "same reading for the whole window = stuck");
    base_frame(&f, 1, 1.0f);
    f.sim_minute = m++;
    f.dev[DEV_VACCINE_FRIDGE].temp_c = 4.80f;
    cg_brain_process(&b, &f, &cmd);
    CHECK(!cg_alarm_is_active(&al, "vaccine_fridge", "SENSOR_STUCK"), "probe moving again clears stuck");
}

static void test_trend(void)
{
    cg_dev_track t;
    int i;
    memset(&t, 0, sizeof t);
    for (i = 0; i < 10; i++) {
        t.hist[t.hpos] = 4.0f + 0.1f * (float)i;
        t.hpos = (t.hpos + 1) % CG_TREND_WINDOW;
        t.nhist++;
    }
    CHECK(fabsf(cg_brain_trend(&t) - 0.1f) < 1e-4f, "trend slope 0.1 C/min");
}

/* ---------------------------------------------------------------- */
typedef struct { cg_chan *ch; int served; } srv_arg;

static void *echo_server(void *arg)
{
    srv_arg *s = arg;
    for (;;) {
        int v;
        cg_rcvid rcvid = cg_receive(s->ch, &v, sizeof v);
        if (rcvid < 0)
            return NULL;
        v = v * 2;
        cg_reply(s->ch, rcvid, &v, sizeof v);
        s->served++;
        if (v < 0)
            return NULL;
    }
}

static void test_ipc(void)
{
    srv_arg s;
    pthread_t tid;
    cg_conn *c;
    int i, ok = 1, r;

    s.ch = cg_chan_create();
    s.served = 0;
    CHECK(s.ch != NULL, "channel create");
    pthread_create(&tid, NULL, echo_server, &s);
    c = cg_conn_open(s.ch);
    for (i = 1; i <= 1000; i++) {
        if (cg_send(c, &i, sizeof i, &r, sizeof r) != 0 || r != 2 * i)
            ok = 0;
    }
    i = -1;
    cg_send(c, &i, sizeof i, &r, sizeof r);
    pthread_join(tid, NULL);
    CHECK(ok && s.served == 1001, "1000 synchronous send/receive/reply round trips");
    cg_conn_close(c);
    cg_chan_destroy(s.ch);
}

/* the whole demo day, flat out, must behave */
static void test_demo_scenario(void)
{
    cg_alarms al;
    cg_brain b;
    sink_count sc;
    cg_sim *sim = cg_sim_create("demo", 7, NULL, NULL);
    cg_frame f;
    cg_command cmd;
    int oxygen_always = 1, incubator_ok = 1, done = 0;

    memset(&sc, 0, sizeof sc);
    cg_alarms_init(&al);
    cg_alarms_add_sink(&al, count_sink, &sc);
    cg_brain_init(&b, &al);
    while (!done) {
        cg_sim_sample(sim, &f);
        cg_brain_process(&b, &f, &cmd);
        if (!cmd.load_on[LOAD_OXYGEN] || !cmd.load_on[LOAD_INCUBATOR])
            oxygen_always = 0;
        if (f.dev[DEV_INCUBATOR].temp_c < 36.0f || f.dev[DEV_INCUBATOR].temp_c > 37.5f)
            incubator_ok = 0;
        done = cg_sim_advance(sim, &cmd);
    }
    CHECK(oxygen_always, "demo: life support powered all day");
    CHECK(incubator_ok, "demo: incubator stayed 36-37.5 C");
    CHECK(sc.critical >= 3, "demo: critical alarms for oxygen, probe and vaccine excursion");
    CHECK(cg_alarms_active_count(&al, SEV_WARNING) == 0, "demo: everything cleared by the end");
    cg_sim_destroy(sim);
}

int main(void)
{
    printf("Clinic Guardian core tests\n");
    test_sha256();
    test_ledger();
    test_power();
    test_trend();
    test_brain();
    test_stuck_probe();
    test_ipc();
    test_demo_scenario();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
