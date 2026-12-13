/*
 * Clinic Guardian - is this pack genuine? A pluggable verifier.
 *
 * Reading the code (cg_gs1.c) says what the pack claims to be. A verifier
 * says whether that claim holds up against a trusted list:
 *
 *  - the LOCAL LIST (works today, offline): the products the clinic may
 *    stock, lots that are recalled, and optionally the serials that were
 *    issued. It is a plain text file the district can update.
 *  - a REGULATOR API (later): the same question asked of the national
 *    medicines regulator - in Zimbabwe that is MCAZ, the Medicines Control
 *    Authority of Zimbabwe. No regulator API is called by this code: the
 *    slot is there and reports "not connected" until one is wired up.
 *
 * Verifiers are asked in order (cg_verify_chain): the first one that can
 * give an answer decides, and the ones that could not are named in the
 * result. So a clinic with no signal still gets the local answer.
 *
 * All products, lots and serials in data/medicine-list.txt are SIMULATED.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_VERIFIER_H
#define CG_VERIFIER_H
#include "cg_auth.h"

typedef enum {
    CG_AUTH_OK = 0,          /* the list knows it and has nothing against it  */
    CG_AUTH_BAD_CHECK_DIGIT, /* product number fails the GS1 check digit      */
    CG_AUTH_UNKNOWN_PRODUCT, /* not on the list of registered products        */
    CG_AUTH_EXPIRED,         /* past its expiry date                          */
    CG_AUTH_RECALLED,        /* this lot has been recalled                    */
    CG_AUTH_SERIAL_UNKNOWN,  /* the list holds issued serials; this is not one */
    CG_AUTH_SERIAL_USED,     /* this serial was already dispensed: copied code */
    CG_AUTH_UNAVAILABLE      /* this verifier could not answer (offline ...)  */
} cg_auth_verdict;

typedef struct {
    cg_auth_verdict verdict;
    char product[48];   /* product name, if known                    */
    char source[48];    /* which verifier answered                   */
    char detail[120];   /* plain words: why                          */
    char skipped[96];   /* verifiers that could not answer, if any   */
} cg_auth_result;

typedef struct cg_verifier cg_verifier;
struct cg_verifier {
    const char *name;
    /* Fill r and return 0, or set r->verdict = CG_AUTH_UNAVAILABLE. */
    int (*check)(cg_verifier *v, const cg_pack *p, int today, cg_auth_result *r);
    /* Record that the pack was dispensed (optional, may be NULL). */
    void (*dispensed)(cg_verifier *v, const cg_pack *p);
    void *ctx;
};

const char *cg_auth_code(cg_auth_verdict v);  /* "OK", "RECALLED", ... */
const char *cg_auth_text(cg_auth_verdict v);  /* plain words           */

/* Ask each verifier in order; the first answer that is not UNAVAILABLE
 * wins. If none can answer, the verdict is UNAVAILABLE. */
void cg_verify_chain(cg_verifier *const *v, int n, const cg_pack *p, int today, cg_auth_result *r);

/* ---------- the local list ------------------------------------------- */

#define CG_LIST_MAX_PRODUCTS 32
#define CG_LIST_MAX_RECALLS  32
#define CG_LIST_MAX_SERIALS  128
#define CG_LIST_MAX_USED     256

typedef struct {
    struct { char gtin[15]; char name[48]; char reg[24]; } product[CG_LIST_MAX_PRODUCTS];
    int nproduct;
    struct { char gtin[15]; char lot[21]; char reason[64]; } recall[CG_LIST_MAX_RECALLS];
    int nrecall;
    struct { char gtin[15]; char serial[21]; } issued[CG_LIST_MAX_SERIALS];
    int nissued;              /* 0: the list does not track serials   */
    struct { char gtin[15]; char serial[21]; } used[CG_LIST_MAX_USED];
    int nused;
    char version[32];
} cg_local_list;

/* Lines of the list file ('#' starts a comment):
 *   VERSION|2026-12-13
 *   PRODUCT|gtin14|name|registration number
 *   RECALL|gtin14|lot|reason
 *   SERIAL|gtin14|serial            (optional: issued serials)
 * Returns 0, or -1 with the line number in err. */
int  cg_local_list_load(const char *path, cg_local_list *l, char *err, size_t errlen);
int  cg_local_list_add_line(cg_local_list *l, const char *line);
void cg_local_list_verifier(cg_local_list *l, cg_verifier *v);

/* ---------- the regulator slot --------------------------------------- */

/* A verifier for a regulator API that is not connected: it always answers
 * UNAVAILABLE with "not connected". Swap check() for a real client when
 * an API is available; nothing else changes. */
void cg_regulator_verifier(const char *name, cg_verifier *v);

#endif
