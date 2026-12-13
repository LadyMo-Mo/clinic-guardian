/*
 * Fix 2 tests: reading real GS1 DataMatrix data and the pluggable verifier.
 * All products, batches and serials are SIMULATED.
 * SPDX-License-Identifier: MIT
 */
#include "cg_gs1.h"
#include "cg_meds.h"
#include "cg_verifier.h"

#include <stdio.h>
#include <string.h>

static int checks, fails;
#define CHECK(cond, what) do { checks++; if (!(cond)) { fails++; printf("FAIL: %s\n", what); } } while (0)

static int parse(const char *s, cg_pack *p, char *err)
{
    return cg_gs1_parse(s, strlen(s), p, err, 96);
}

static void reading(void)
{
    cg_pack p;
    char err[96], raw[96], shown[160];
    int y, m, d;

    /* raw DataMatrix: symbology id, fixed AIs need no separator, GS after the lot */
    CHECK(parse("]d2010290000100059817270430" "\x1d" "10AMX2704\x1d" "21SN0001", &p, err) == 0, "raw DataMatrix with ]d2 and 0x1D");
    CHECK(!strcmp(p.gtin, "02900001000598") && !strcmp(p.lot, "AMX2704") && !strcmp(p.serial, "SN0001"), "GTIN, batch and serial read");
    cg_date_from_day(p.expiry_day, &y, &m, &d);
    CHECK(y == 2027 && m == 4 && d == 30, "expiry 2027-04-30");
    /* fixed-length AI followed directly by the next AI, lot last (no GS needed at the end) */
    CHECK(parse("0102900001000598172704302112345\x1d" "10L1", &p, err) == 0 && !strcmp(p.serial, "12345") && !strcmp(p.lot, "L1"),
          "any order: serial before batch, no ]d2");
    CHECK(parse("\x1d" "0102900001000598172704301" "0AB\x1d" "21C", &p, err) == 0 && !strcmp(p.lot, "AB"), "a leading FNC1 is skipped");
    CHECK(parse("]d20102900001000598172704301" "0AB<GS>21C", &p, err) == 0 && !strcmp(p.serial, "C"), "<GS> typed in place of 0x1D");
    CHECK(parse("0102900001000598172704301" "0AB{GS}21C\r\n", &p, err) == 0 && !strcmp(p.serial, "C"), "{GS} and a trailing newline");
    CHECK(parse("(01)02900001000598(17)270430(10)AMX2704(21)SN0001", &p, err) == 0 && !strcmp(p.lot, "AMX2704"),
          "the bracketed human-readable form");
    CHECK(parse("]d201029000010005981127010115270415172704301" "0B\x1d" "21S\x1d" "30" "20\x1d" "71012345", &p, err) == 0 &&
          !strcmp(p.lot, "B"), "other pharma AIs (11, 15, 30, 710) are read and skipped");
    /* day 00 = last day of the month (GS1) */
    CHECK(parse("01029000010005981728020010X\x1d" "21Y", &p, err) == 0, "expiry day 00 accepted");
    cg_date_from_day(p.expiry_day, &y, &m, &d);
    CHECK(y == 2028 && m == 2 && d == 29, "day 00 in Feb 2028 is the 29th (leap year)");

    CHECK(parse("01029000010005981727023110X\x1d" "21Y", &p, err) && strstr(err, "no such day"), "31 February refused");
    CHECK(parse("01029000010005981727133110X\x1d" "21Y", &p, err) && strstr(err, "no such month"), "month 13 refused");
    CHECK(parse("010290000100059817270430" "21Y", &p, err) && strstr(err, "AI 10"), "no batch: says which field is missing");
    CHECK(parse("0102900001000598" "10X\x1d" "21Y", &p, err) && strstr(err, "AI 17"), "no expiry: says so");
    CHECK(parse("01029000010005" , &p, err) && strstr(err, "cut short"), "a GTIN cut short");
    CHECK(parse("0102900001000598172704309" "9X", &p, err) && strstr(err, "does not know"), "an unknown AI is refused, not guessed");
    CHECK(parse("01029000010005981727043010A B\x1d" "21Y", &p, err) && strstr(err, "character set"), "a space is outside the GS1 character set");
    CHECK(parse("01029000010005981727043010A\x1d" "21Y\x1d" "10B", &p, err) && strstr(err, "twice"), "an AI twice is refused");
    CHECK(parse("010290000100059817270430101234567890123456789012\x1d" "21Y", &p, err) && strstr(err, "length"),
          "a batch longer than 20 is refused");
    CHECK(parse("]E0123456789012", &p, err) && strstr(err, "another barcode"), "a non-GS1 barcode is refused");
    CHECK(parse("", &p, err) && strstr(err, "empty"), "an empty scan is refused");
    CHECK(parse("01ABCDEFGHIJKLMN17270430" "10X\x1d" "21Y", &p, err) && strstr(err, "digits"), "a GTIN with letters is refused");

    /* round trip: what the simulator prints is what the reader reads */
    memset(&p, 0, sizeof p);
    strcpy(p.gtin, "02900001000116");
    strcpy(p.lot, "OXY2603");
    strcpy(p.serial, "MB9612206");
    p.expiry_day = cg_day_from_date(2027, 3, 31);
    CHECK(cg_gs1_raw(&p, raw, sizeof raw) > 0, "raw element string written");
    {
        cg_pack q;
        CHECK(cg_gs1_parse(raw, strlen(raw), &q, err, sizeof err) == 0 && !strcmp(q.serial, p.serial) &&
              q.expiry_day == p.expiry_day && !strcmp(q.lot, p.lot), "raw string reads back the same");
    }
    cg_gs1_printable(raw, strlen(raw), shown, sizeof shown);
    CHECK(!strcmp(shown, "010290000100011617270331" "10OXY2603<GS>21MB9612206"), "printed with <GS>");
    /* cg_pack_parse (used by the store) now takes raw data too */
    CHECK(cg_pack_parse("]d2010290000100011617270331" "10OXY2603\x1d" "21A", &p) == 0, "the store's pack reader takes raw data");
}

static void verifying(void)
{
    static cg_local_list l;
    cg_verifier local, reg, *v[2];
    cg_auth_result r;
    cg_pack p;
    char err[160];
    int today = cg_day_from_date(2026, 12, 15);

    CHECK(cg_local_list_load("dashboard/data/medicine-list.txt", &l, err, sizeof err) == 0, "the shipped list loads");
    CHECK(l.nproduct == 6 && l.nrecall == 2, "6 products and 2 recalled batches");
    cg_local_list_verifier(&l, &local);
    cg_regulator_verifier("MCAZ", &reg);
    v[0] = &reg;
    v[1] = &local;

#define SCAN(s) parse(s, &p, err)
    SCAN("010290000100059817270430" "10AMX2704\x1d" "21S1");
    cg_verify_chain(v, 2, &p, today, &r);
    CHECK(r.verdict == CG_AUTH_OK && !strcmp(r.product, "Amoxicillin"), "a registered product, batch not recalled: OK");
    CHECK(!strcmp(r.source, "local list") && strstr(r.skipped, "MCAZ"), "answered by the local list; the regulator slot named as not reachable");
    local.dispensed(&local, &p);
    cg_verify_chain(v, 2, &p, today, &r);
    CHECK(r.verdict == CG_AUTH_SERIAL_USED, "the same serial again: copied code");

    SCAN("010290000100059817251130" "10AMX2511\x1d" "21S2");
    cg_verify_chain(v, 2, &p, today, &r);
    CHECK(r.verdict == CG_AUTH_RECALLED && strstr(r.detail, "dissolution"), "a recalled batch is caught, with the reason");

    SCAN("010290000100066617261130" "10ORS2611\x1d" "21S3");
    cg_verify_chain(v, 2, &p, today, &r);
    CHECK(r.verdict == CG_AUTH_EXPIRED, "past expiry");

    SCAN("010290000100059917270430" "10X\x1d" "21S4");
    cg_verify_chain(v, 2, &p, today, &r);
    CHECK(r.verdict == CG_AUTH_BAD_CHECK_DIGIT, "a made-up product number fails the check digit");

    SCAN("010950110153000317270430" "10X\x1d" "21S5");
    cg_verify_chain(v, 2, &p, today, &r);
    CHECK(r.verdict == CG_AUTH_UNKNOWN_PRODUCT, "a valid GTIN not on the list: unknown product");

    /* optional issued-serial list */
    CHECK(cg_local_list_add_line(&l, "SERIAL|02900001000420|MR001") == 0, "a SERIAL line is accepted");
    SCAN("010290000100042017270630" "10MR2706\x1d" "21MR999");
    cg_verify_chain(v, 2, &p, today, &r);
    CHECK(r.verdict == CG_AUTH_SERIAL_UNKNOWN, "with issued serials listed, an unknown serial is stopped");
    SCAN("010290000100042017270630" "10MR2706\x1d" "21MR001");
    cg_verify_chain(v, 2, &p, today, &r);
    CHECK(r.verdict == CG_AUTH_OK, "an issued serial passes");

    /* nobody can answer: say so, never pretend */
    cg_verify_chain(v, 1, &p, today, &r);
    CHECK(r.verdict == CG_AUTH_UNAVAILABLE && strstr(r.skipped, "MCAZ"), "regulator alone (not connected): UNAVAILABLE, not OK");
    CHECK(cg_local_list_add_line(&l, "PRODUCT|123|short") != 0, "a broken list line is refused");
}

/* the store asks the verifiers after the delivery-note check */
static void store(void)
{
    static cg_meds m;
    static cg_local_list l;
    cg_verifier local;
    char err[160];
    int ok;
    cg_meds_init_demo(&m);
    cg_local_list_load("dashboard/data/medicine-list.txt", &l, err, sizeof err);
    cg_local_list_verifier(&l, &local);
    CHECK(cg_meds_add_verifier(&m, &local) == 0, "verifier added to the store");
    ok = cg_meds_sim_delivery(&m, "Amoxicillin", 2, 1, 60);
    CHECK(ok == 2, "a signed delivery on the list: both packs received");
    CHECK(strstr(m.last_check, "local list: registered"), "the scan says what the list said");
    /* recall the delivered batch, deliver again: set aside as RECALLED */
    {
        char line[96];
        cg_med *x = NULL;
        int i;
        for (i = 0; i < m.n; i++)
            if (!strcmp(m.item[i].name, "Amoxicillin"))
                x = &m.item[i];
        snprintf(line, sizeof line, "RECALL|%s|%s|test recall (SIMULATED)", x->gtin, x->lots[x->nlots - 1].lot);
        CHECK(x && cg_local_list_add_line(&l, line) == 0, "recall line added");
        ok = cg_meds_sim_delivery(&m, "Amoxicillin", 1, 1, 70);
        CHECK(ok == 0 && x->failed_packs == 1 && strstr(x->failed_reason, "recalled"), "a pack from a recalled batch is set aside");
        CHECK(!strcmp(cg_pack_result_code(CG_PACK_RECALLED), "RECALLED"), "result code RECALLED");
    }
}

int main(void)
{
    reading();
    verifying();
    store();
    printf("Clinic Guardian GS1 and verifier tests\n%d checks, %d failures\n", checks, fails);
    return fails ? 1 : 0;
}
