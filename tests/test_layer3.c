/*
 * Clinic Guardian - unit tests for layer 3 (host build):
 * dates, GS1 pack codes, signed delivery notes, the smart medicine store
 * (batches, earliest-expiry-first, midnight expiry, authenticity scans,
 * movement records) and the district network (at-risk stock, outbreak
 * rule, transfer planner, with/without comparison).
 *
 * SPDX-License-Identifier: MIT
 */
#include "cg_auth.h"
#include "cg_district.h"
#include "cg_meds.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures, checks;

#define CHECK(cond, msg) do { \
    checks++; \
    if (!(cond)) { failures++; printf("  FAIL %s:%d %s\n", __FILE__, __LINE__, msg); } \
} while (0)

static const uint8_t KEY[] = "district-medical-stores-demo-key";
#define KEYLEN (sizeof KEY - 1)

/* ---------------------------------------------------------------- */

static void test_dates(void)
{
    int y, m, d, day;
    char s[16];
    CHECK(cg_day_from_date(1970, 1, 1) == 0, "day 0 is 1970-01-01");
    day = cg_day_from_date(2026, 12, 14);
    cg_date_from_day(day, &y, &m, &d);
    CHECK(y == 2026 && m == 12 && d == 14, "date round trip");
    CHECK(cg_day_from_date(2027, 1, 1) - cg_day_from_date(2026, 12, 31) == 1, "year end");
    CHECK(cg_day_from_date(2028, 3, 1) - cg_day_from_date(2028, 2, 28) == 2, "leap year");
    cg_day_str(day, s, sizeof s);
    CHECK(!strcmp(s, "2026-12-14"), "date string");
}

static void test_gtin(void)
{
    /* published GS1 examples */
    CHECK(cg_gtin_check_digit("0400638133393") == 1, "GTIN check digit 04006381333931");
    CHECK(cg_gtin_valid("04006381333931"), "valid GTIN");
    CHECK(!cg_gtin_valid("04006381333932"), "wrong check digit rejected");
    CHECK(!cg_gtin_valid("0400638133393"), "13 digits rejected");
    CHECK(!cg_gtin_valid("0400638133393A"), "letter rejected");
    CHECK(cg_gtin_check_digit("0290000100059") == 8, "demo Amoxicillin GTIN");
}

static void test_pack_code(void)
{
    cg_pack p, q;
    char code[96];
    CHECK(cg_pack_parse("(01)04006381333931(17)270630(10)AMX2611(21)1000237", &p) == 0, "parse pack");
    CHECK(!strcmp(p.gtin, "04006381333931") && !strcmp(p.lot, "AMX2611") && !strcmp(p.serial, "1000237"),
          "pack fields");
    CHECK(p.expiry_day == cg_day_from_date(2027, 6, 30), "pack expiry");
    CHECK(cg_pack_parse("(01)04006381333931(17)270200(10)X(21)1", &p) == 0 &&
          p.expiry_day == cg_day_from_date(2027, 2, 28), "day 00 = last day of the month");
    CHECK(cg_pack_parse("(01)04006381333931(10)AMX(21)1", &p) != 0, "missing expiry rejected");
    CHECK(cg_pack_parse("hello", &p) != 0, "garbage rejected");
    cg_pack_parse("(01)04006381333931(17)270630(10)AMX2611(21)1000237", &p);
    cg_pack_format(&p, code, sizeof code);
    CHECK(cg_pack_parse(code, &q) == 0 && !memcmp(&p, &q, sizeof p), "format/parse round trip");
}

static void make_note(char *line, size_t len, const char *lot, int expiry)
{
    const char *serials[3] = { "S1", "S2", "S3" };
    cg_notice_make("District Medical Stores", "DMS-1", "04006381333931", lot, expiry, serials, 3,
                   KEY, KEYLEN, line, len);
}

static void test_notes(void)
{
    char line[512], bad[512];
    cg_notice n[1];
    cg_pack p;
    int exp = cg_day_from_date(2027, 6, 30), today = cg_day_from_date(2026, 12, 14), ni, si;
    char *x;

    make_note(line, sizeof line, "AMX2611", exp);
    CHECK(cg_notice_verify(line, KEY, KEYLEN, &n[0]) == 0, "intact note accepted");
    CHECK(n[0].nserial == 3 && !strcmp(n[0].lot, "AMX2611"), "note fields");
    CHECK(cg_notice_verify(line, (const uint8_t *)"wrong", 5, n) == 1, "wrong key -> seal broken");
    strcpy(bad, line);
    x = strstr(bad, "S3");
    x[1] = '9';   /* add a serial after signing */
    CHECK(cg_notice_verify(bad, KEY, KEYLEN, n) == 1, "edited note -> seal broken");
    CHECK(cg_notice_verify("NOTE|x", KEY, KEYLEN, n) == -1, "malformed note");

    cg_notice_verify(line, KEY, KEYLEN, &n[0]);
    cg_pack_parse("(01)04006381333931(17)270630(10)AMX2611(21)S2", &p);
    CHECK(cg_pack_check(&p, n, 1, today, &ni, &si) == CG_PACK_GENUINE && ni == 0 && si == 1, "genuine pack");
    n[0].scanned[1] = 1;
    CHECK(cg_pack_check(&p, n, 1, today, &ni, &si) == CG_PACK_DUPLICATE, "same serial twice -> copied code");
    cg_pack_parse("(01)04006381333931(17)270630(10)AMX2611(21)S7", &p);
    CHECK(cg_pack_check(&p, n, 1, today, &ni, &si) == CG_PACK_NOT_ON_NOTE, "serial on no note");
    cg_pack_parse("(01)04006381333931(17)270630(10)FAKE01(21)S3", &p);
    CHECK(cg_pack_check(&p, n, 1, today, &ni, &si) == CG_PACK_MISMATCH, "lot differs from note");
    cg_pack_parse("(01)04006381333932(17)270630(10)AMX2611(21)S3", &p);
    CHECK(cg_pack_check(&p, n, 1, today, &ni, &si) == CG_PACK_BAD_CHECK_DIGIT, "bad check digit");
    cg_pack_parse("(01)04006381333931(17)270630(10)AMX2611(21)S3", &p);
    CHECK(cg_pack_check(&p, n, 1, exp + 1, &ni, &si) == CG_PACK_EXPIRED, "expired pack");
}

/* ---------------------------------------------------------------- */

static char moves[32][24];
static int nmoves;

static void on_move(void *ctx, uint32_t minute, const char *kind, const char *item, const char *text)
{
    (void)ctx;
    (void)minute;
    (void)item;
    (void)text;
    if (nmoves < 32)
        snprintf(moves[nmoves++], sizeof moves[0], "%s", kind);
}

static int count_moves(const char *kind)
{
    int i, n = 0;
    for (i = 0; i < nmoves; i++)
        if (!strcmp(moves[i], kind))
            n++;
    return n;
}

static const cg_med *med(const cg_med *items, int n, const char *name)
{
    int i;
    for (i = 0; i < n; i++)
        if (!strcmp(items[i].name, name))
            return &items[i];
    return NULL;
}

static void test_store(void)
{
    cg_meds m;
    cg_med items[CG_MAX_MEDS];
    cg_scan sc[CG_MAX_SCANS];
    const cg_med *ors, *amx;
    int n, ns, notes;
    unsigned total, failed;
    char code[96], line[512];
    const char *serials[1] = { "Z1" };
    cg_pack p;

    cg_meds_init_demo(&m);
    cg_meds_set_calendar(&m, 1080);   /* scenario starts 18:00 */
    nmoves = 0;
    cg_meds_set_hook(&m, on_move, NULL);
    cg_meds_snapshot(&m, items, &n);
    ors = med(items, n, "ORS + zinc");
    CHECK(ors && ors->nlots == 2 && ors->stock == 80, "ORS has two batches, 80 sachets");
    CHECK(ors && cg_gtin_valid(ors->gtin), "demo GTINs are valid");

    /* earliest expiry first: the ORS batch expiring today goes first */
    CHECK(cg_meds_use_at(&m, "ORS + zinc", 5, 10) == 75, "use 5 ORS");
    cg_meds_snapshot(&m, items, &n);
    ors = med(items, n, "ORS + zinc");
    CHECK(ors->lots[0].qty == 15 && !strcmp(ors->lots[0].lot, "ORS2612"), "taken from the older batch");
    CHECK(count_moves("DISPENSE") == 1, "dispense recorded");

    /* midnight: 18:00 + 359 min is still the 14th, +360 is the 15th */
    CHECK(cg_meds_tick(&m, 359) == 0, "nothing expires before midnight");
    CHECK(cg_meds_tick(&m, 360) == 15, "the old ORS batch expires at midnight");
    cg_meds_snapshot(&m, items, &n);
    ors = med(items, n, "ORS + zinc");
    CHECK(ors->stock == 60 && ors->nlots == 1 && ors->expired_units == 15, "expired stock out of use");
    CHECK(count_moves("EXPIRED") == 1, "expiry recorded");
    CHECK(cg_meds_tick(&m, 400) == 0, "expiry counted once");
    cg_meds_expired_removed(&m, 410);
    cg_meds_snapshot(&m, items, &n);
    CHECK(med(items, n, "ORS + zinc")->expired_units == 0 && count_moves("REMOVED") == 1, "expired removed");

    /* a signed delivery: every pack genuine */
    CHECK(cg_meds_sim_delivery(&m, "Amoxicillin", 4, 1, 60) == 4, "4 genuine packs");
    cg_meds_snapshot(&m, items, &n);
    amx = med(items, n, "Amoxicillin");
    CHECK(amx->stock == 120 + 4 * 20 && amx->nlots == 2, "packs added as a new batch");
    CHECK(count_moves("NOTE_OK") == 1 && count_moves("RECEIVE") == 4, "note and receipts recorded");

    /* a trader's pack: not on any note */
    CHECK(cg_meds_sim_delivery(&m, "Amoxicillin", 1, 0, 70) == 0, "trader pack fails");
    cg_meds_snapshot(&m, items, &n);
    amx = med(items, n, "Amoxicillin");
    CHECK(amx->stock == 200 && amx->failed_packs == 1, "failed pack never reaches stock");
    CHECK(strstr(amx->failed_reason, "not on any") != NULL, "reason kept");
    CHECK(count_moves("SET_ASIDE") == 1, "set aside recorded");

    /* the same genuine code scanned again: copied */
    cg_meds_scans(&m, sc, &ns, &total, &failed, &notes);
    memset(&p, 0, sizeof p);
    snprintf(p.gtin, sizeof p.gtin, "%s", amx->gtin);
    snprintf(p.lot, sizeof p.lot, "%s", sc[0].lot);
    snprintf(p.serial, sizeof p.serial, "%s", sc[0].serial);
    p.expiry_day = m.note[0].expiry_day;
    cg_pack_format(&p, code, sizeof code);
    CHECK(cg_meds_scan(&m, code, 80) == CG_PACK_DUPLICATE, "copied code caught");
    CHECK(cg_meds_scan(&m, "not a code", 81) == CG_PACK_BAD_CODE, "unreadable code");
    cg_meds_snapshot(&m, items, &n);
    CHECK(med(items, n, "Amoxicillin")->stock == 200, "stock unchanged by bad scans");
    cg_meds_failed_handed_over(&m, 85);
    cg_meds_snapshot(&m, items, &n);
    CHECK(med(items, n, "Amoxicillin")->failed_packs == 0 && count_moves("HANDED_OVER") >= 1, "handed over");
    cg_meds_scans(&m, sc, &ns, &total, &failed, &notes);
    CHECK(total == 7 && failed == 3 && notes == 1, "scan counters");

    /* a forged note is refused */
    cg_notice_make("District Medical Stores", "DMS-X", amx->gtin, "AMX9999", m.today + 100, serials, 1,
                   (const uint8_t *)"forger", 6, line, sizeof line);
    CHECK(cg_meds_accept_note(&m, line, (const uint8_t *)CG_SUPPLIER_DEMO_KEY,
                              strlen(CG_SUPPLIER_DEMO_KEY), 90) == 1, "forged note rejected");
    CHECK(count_moves("NOTE_REJECTED") == 1, "rejection recorded");
    cg_meds_scans(&m, sc, &ns, &total, &failed, &notes);
    CHECK(notes == 1, "forged note not kept");

    /* the old API still works */
    CHECK(cg_meds_use(&m, "Unobtainium", 1) == -1, "unknown item");
}

/* ---------------------------------------------------------------- */

static void test_district_pieces(void)
{
    cg_d_stock s;
    cg_d_lot moved[CG_D_LOTS];
    int nm, i, alerts = 0;

    memset(&s, 0, sizeof s);
    s.lot[0].qty = 100;
    s.lot[0].expiry = 10;
    s.lot[1].qty = 50;
    s.lot[1].expiry = 100;
    s.nlots = 2;
    CHECK(cg_d_on_hand(&s) == 150, "on hand");
    /* 5 a day from tomorrow: 50 of the first batch used by day 10 */
    CHECK(cg_d_at_risk(&s, 5.0, 0) == 50, "50 at risk");
    CHECK(cg_d_at_risk(&s, 20.0, 0) == 0, "none at risk at 20 a day");
    CHECK(cg_d_take(&s, 120, moved, &nm) == 120 && nm == 2 && moved[0].qty == 100 && moved[0].expiry == 10,
          "take earliest expiry first");
    CHECK(cg_d_on_hand(&s) == 30 && s.nlots == 1, "left in the later batch");

    memset(&s, 0, sizeof s);
    s.baseline = 5.0;
    for (i = 0; i < 20; i++)
        alerts += cg_d_outbreak_step(&s, 5 + (i % 3) - 1);
    CHECK(alerts == 0, "normal use: no alert");
    CHECK(cg_d_outbreak_step(&s, 16) == 0, "one high day is not enough");
    CHECK(cg_d_outbreak_step(&s, 17) == 1, "two high days: alert");
    CHECK(cg_d_outbreak_step(&s, 18) == 0, "alert once");
    CHECK(s.baseline < 5.5, "outbreak days don't become the new normal");
}

static cg_district with_net, without_net, again;
static int demand[CG_D_DAYS][CG_D_CLINICS][CG_D_ITEMS];
static int demand2[CG_D_DAYS][CG_D_CLINICS][CG_D_ITEMS];
static char json[1 << 20];

static void test_district_month(void)
{
    int k, found_rescue = 0, ok_targets = 1;
    size_t n;

    cg_d_make_demand(demand, 30, 11, 9);
    cg_d_make_demand(demand2, 30, 11, 9);
    CHECK(!memcmp(demand, demand2, sizeof demand), "same seed, same month");
    cg_d_run(&with_net, demand, 30, 1);
    cg_d_run(&without_net, demand, 30, 0);
    cg_d_run(&again, demand, 30, 1);
    CHECK(!memcmp(&with_net.sum, &again.sum, sizeof again.sum) && with_net.ntr == again.ntr, "deterministic");

    CHECK(without_net.ntr == 0, "alone: no transfers");
    CHECK(with_net.sum.turned_away < without_net.sum.turned_away, "network: fewer patients without medicine");
    CHECK(with_net.sum.stockout_days < without_net.sum.stockout_days, "network: fewer stock-out days");
    CHECK(with_net.sum.expired < without_net.sum.expired, "network: less expired stock");
    CHECK(with_net.sum.outbreak_day >= 9 && with_net.sum.outbreak_day <= 14, "outbreak seen within days");
    CHECK(without_net.sum.outbreak_day == -1, "alone: nobody sees the spike");
    /* every patient either served or turned away, in both runs */
    CHECK(with_net.sum.dispensed + with_net.sum.turned_away ==
          without_net.sum.dispensed + without_net.sum.turned_away, "same patients both runs");

    for (k = 0; k < with_net.ntr; k++) {
        const cg_d_transfer *t = &with_net.tr[k];
        if (t->from == t->to || t->qty <= 0 || t->km != cg_d_km(t->from, t->to))
            ok_targets = 0;
        if (t->rescue > 0)
            found_rescue = 1;
    }
    CHECK(ok_targets, "transfers are sane");
    CHECK(found_rescue, "expiring stock moved to a clinic that uses it");

    /* no outbreak: no outbreak alert */
    cg_d_make_demand(demand2, 30, 11, -1);
    cg_d_run(&again, demand2, 30, 1);
    CHECK(again.sum.outbreak_day == -1, "no outbreak, no alert");

    n = cg_d_json(&with_net, &without_net, 11, 9, json, sizeof json);
    CHECK(n > 1000 && n < sizeof json, "JSON written");
    CHECK(strstr(json, "\"simulated\":true") && strstr(json, "\"with_network\"") &&
          strstr(json, "\"without_network\""), "JSON has both runs");
}

int main(void)
{
    printf("Clinic Guardian layer 3 tests\n");
    test_dates();
    test_gtin();
    test_pack_code();
    test_notes();
    test_store();
    test_district_pieces();
    test_district_month();
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
