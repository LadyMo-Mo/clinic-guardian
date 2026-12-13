/*
 * Clinic Guardian - reading the GS1 DataMatrix on a medicine pack.
 *
 * The 2D code on a medicine box holds a GS1 element string: application
 * identifiers (AIs) each followed by their data. What a scanner hands over
 * is the raw form, not the bracketed text printed under the code:
 *
 *   ]d2 01 09501101530003 17 270630 10 AMX2611 <GS> 21 1000237
 *   (spaces added here; <GS> is the byte 0x1D, the FNC1 separator)
 *
 * Rules followed (GS1 General Specifications):
 *  - "]d2" (DataMatrix), "]C1" (GS1-128) or "]Q3" (QR) may come first;
 *    a leading FNC1 (0x1D) is skipped.
 *  - AIs with a predefined fixed length (01 GTIN = 14 digits, 17 expiry =
 *    6 digits, 11/15 dates, ...) need no separator after them.
 *  - Variable-length AIs (10 lot, 21 serial, up to 20 characters) end at a
 *    GS or at the end of the data.
 *  - Expiry YYMMDD with day 00 means the last day of that month.
 *  - Data may only use the GS1 character set (printable ASCII except space
 *    and a few symbols).
 *
 * Also accepted, because keyboards and test sheets use them: the bracketed
 * human-readable form "(01)...(17)...(10)...(21)...", and "<GS>" or "{GS}"
 * typed in place of the 0x1D byte.
 *
 * For a medicine pack, 01, 17, 10 and 21 are required (the WHO/GS1 pharma
 * set); others that may appear (11 production date, 15 best before, 30
 * count, 710-714 national healthcare numbers, 240/241, 22) are read and
 * skipped. An AI this reader does not know is an error, not a guess.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_GS1_H
#define CG_GS1_H
#include "cg_auth.h"
#include <stddef.h>

#define CG_GS1_GS 0x1D

/* Parse a scan (raw DataMatrix data of len bytes, or the bracketed form)
 * into *out. Returns 0, or -1 with a plain-words reason in err (may be
 * NULL). The GTIN check digit is NOT checked here (see cg_gtin_valid). */
int cg_gs1_parse(const char *data, size_t len, cg_pack *out, char *err, size_t errlen);

/* Write the raw element string a DataMatrix would hold for p, with the
 * 0x1D separator after the lot (for the simulator, the tests and the
 * demo). Returns the length written, or -1 if it does not fit. */
int cg_gs1_raw(const cg_pack *p, char *out, size_t len);

/* Replace each 0x1D in s with "<GS>" so a scan can be printed. */
void cg_gs1_printable(const char *s, size_t len, char *out, size_t outlen);

#endif
