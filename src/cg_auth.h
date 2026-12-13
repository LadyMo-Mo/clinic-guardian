/*
 * Clinic Guardian - medicine authenticity checks.
 *
 * WHO estimates that about 1 in 10 medical products in low- and
 * middle-income countries is substandard or falsified (WHO, 2017). A
 * clinic usually has no way to tell. This module gives the guardian two
 * checks it can run offline, on the device, every time a pack is scanned:
 *
 *  1. The pack code. Packs carry a GS1 code (the 2D barcode on the box):
 *
 *        (01)GTIN-14 (17)expiry YYMMDD (10)lot (21)serial
 *
 *     The GTIN's last digit is a check digit (GS1 modulo-10). A mistyped or
 *     made-up product number usually fails it.
 *
 *  2. The signed delivery note. The supplier sends, with each delivery, a
 *     note listing the serial number of every pack in it, sealed with
 *     HMAC-SHA256 under a key shared with the district (SIMULATED: a real
 *     roll-out would use public-key signatures so a clinic cannot forge a
 *     note). A pack whose serial is not on any accepted note, or whose
 *     serial was already scanned once (a copied code), is set aside.
 *
 * Dates are kept as day numbers (days since 1970-01-01) so that expiry is a
 * simple comparison.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_AUTH_H
#define CG_AUTH_H
#include <stddef.h>
#include <stdint.h>

#define CG_NOTICE_MAX_SERIALS 16

/* ---------- dates ---------------------------------------------------- */

/* Day number of a calendar date (proleptic Gregorian). */
int  cg_day_from_date(int y, int m, int d);
/* Calendar date of a day number. */
void cg_date_from_day(int day, int *y, int *m, int *d);
/* "2026-12-14" */
void cg_day_str(int day, char *out, size_t len);

/* ---------- GS1 pack codes ------------------------------------------- */

/* GS1 modulo-10 check digit for the first 13 digits of a GTIN-14.
 * Returns 0..9, or -1 if digits13 is not 13 digits. */
int cg_gtin_check_digit(const char *digits13);
/* 1 if gtin14 is 14 digits with a correct check digit. */
int cg_gtin_valid(const char *gtin14);

typedef struct {
    char gtin[15];
    int  expiry_day;   /* day number of the expiry date (use until then) */
    char lot[21];
    char serial[21];
} cg_pack;

/* Parse "(01)06009876543217(17)270630(10)AMX2611(21)1000237".
 * Returns 0, or -1 if a field is missing or malformed (the GTIN check digit
 * is NOT checked here, see cg_gtin_valid). */
int cg_pack_parse(const char *code, cg_pack *out);
/* Build a pack code (for the simulator and the tests). */
void cg_pack_format(const cg_pack *p, char *out, size_t len);

/* ---------- signed delivery notes ------------------------------------ */

/* One line:
 *   NOTE|supplier|shipment|gtin|lot|expiry YYYY-MM-DD|serial,serial,...|SEAL
 * SEAL = hex HMAC-SHA256(key, everything before "|SEAL"). */
typedef struct {
    char    supplier[32];
    char    shipment[24];
    char    gtin[15];
    char    lot[21];
    int     expiry_day;
    int     nserial;
    char    serial[CG_NOTICE_MAX_SERIALS][21];
    uint8_t scanned[CG_NOTICE_MAX_SERIALS]; /* serial already received */
} cg_notice;

/* Write a sealed note line for n serials. Returns 0 or -1 (too long). */
int cg_notice_make(const char *supplier, const char *shipment, const char *gtin,
                   const char *lot, int expiry_day, const char *const *serials, int n,
                   const uint8_t *key, size_t key_len, char *out, size_t len);

/* Parse and check the seal. Returns 0 if intact, 1 if the seal does not
 * match (the note was changed), -1 if the line is malformed. */
int cg_notice_verify(const char *line, const uint8_t *key, size_t key_len, cg_notice *out);

/* ---------- the scan verdict ----------------------------------------- */

typedef enum {
    CG_PACK_GENUINE = 0,
    CG_PACK_BAD_CODE,        /* the code cannot be read                 */
    CG_PACK_BAD_CHECK_DIGIT, /* product number fails the GS1 check      */
    CG_PACK_UNKNOWN_PRODUCT, /* not a product this clinic stocks        */
    CG_PACK_EXPIRED,         /* past its expiry date                    */
    CG_PACK_NOT_ON_NOTE,     /* serial on no signed delivery note       */
    CG_PACK_MISMATCH,        /* serial on a note, but lot/expiry differ */
    CG_PACK_DUPLICATE,       /* serial already scanned: copied code     */
    CG_PACK_RECALLED         /* the verifier's list says: lot recalled  */
} cg_pack_result;

const char *cg_pack_result_code(cg_pack_result r);  /* "GENUINE", "NOT_ON_NOTE", ... */
const char *cg_pack_result_text(cg_pack_result r);  /* plain words                    */

/* Check a parsed pack against the accepted notes (does not change them).
 * *note_i / *serial_i say where the serial was found (-1 if nowhere). */
cg_pack_result cg_pack_check(const cg_pack *p, const cg_notice *notes, int nnotes,
                             int today, int *note_i, int *serial_i);

#endif
