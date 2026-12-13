/*
 * Clinic Guardian - Smart Medicine Store.
 *
 * Keeps the clinic's stock of critical medicines and vaccines batch by
 * batch, and answers the questions a nurse actually has:
 *
 *  - Can I still use these vaccines?  A freeze-sensitive vaccine (Penta,
 *    HepB) in a fridge that reached freezing is flagged until the shake
 *    test; a heat-sensitive item in a fridge that got too warm is flagged
 *    until checked.
 *  - Do we have enough?  Stock at or below its reorder level -> warning,
 *    out of stock -> critical.
 *  - Is it in date?  Every batch (lot) has an expiry date. Medicine is
 *    handed out earliest-expiry first, and a batch that passes its date is
 *    taken out of usable stock at midnight and flagged for removal.
 *  - Is it real?  Every pack received is scanned: GS1 check digit, then its
 *    serial number against the supplier's signed delivery note
 *    (see cg_auth.h). A pack that fails is set aside, never added to stock.
 *  - Where did it go?  Every movement (received, dispensed, expired, set
 *    aside, handed over) is reported through a hook, which the guardian
 *    writes to the tamper-proof ledger.
 *
 * Stock numbers, product numbers, batches and suppliers are SIMULATED.
 * Thread-safe: scenario events change the store from the simulator thread
 * while the brain and the status server read it.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_MEDS_H
#define CG_MEDS_H
#include "cg_auth.h"
#include "cg_verifier.h"
#include "cg_types.h"
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#define CG_MAX_MEDS   8
#define CG_MAX_LOTS   4
#define CG_MAX_NOTES  6
#define CG_MAX_SCANS  8

/* The simulated calendar: scenario minute 0 falls on this date. */
#define CG_MEDS_BASE_Y 2026
#define CG_MEDS_BASE_M 12
#define CG_MEDS_BASE_D 14

/* Key the demo supplier seals its delivery notes with. SIMULATED - a real
 * deployment uses the district's key (or public-key signatures). */
#define CG_SUPPLIER_DEMO_KEY "district-medical-stores-demo-key"

typedef struct {
    char lot[21];
    int  qty;          /* usable units left in this batch */
    int  expiry_day;   /* usable until the end of this day */
} cg_lot;

typedef struct {
    char   name[40];         /* "Oxytocin"                               */
    char   use[48];          /* what it is for, in plain words           */
    char   unit[16];         /* "doses", "tablets", "sachets"            */
    char   gtin[15];         /* GS1 product number (SIMULATED)           */
    int    pack_size;        /* units in one scanned pack                */
    int    stock;            /* usable units on hand (sum of the lots)   */
    int    reorder_at;       /* warn at or below this                    */
    int    full_at;          /* the clinic's full (maximum) stock level  */
    int    store;            /* cg_device_id of its fridge, or -1        */
    int    freeze_sensitive; /* destroyed by freezing                    */
    int    heat_sensitive;   /* damaged by heat                          */
    int    freeze_exposed;   /* its fridge reached freezing, not checked */
    int    heat_exposed;     /* its fridge got too warm, not checked     */
    cg_lot lots[CG_MAX_LOTS];
    int    nlots;
    int    expired_units;    /* expired, still on the shelf to remove    */
    char   expired_lot[21];
    int    failed_packs;     /* failed the authenticity check, set aside */
    char   failed_reason[80];
    int    used_total;       /* dispensed since start                    */
} cg_med;

typedef struct {
    uint32_t       sim_minute;
    char           item[40];   /* "" if the product is unknown          */
    char           lot[21];
    char           serial[21];
    cg_pack_result result;
} cg_scan;

/* Movement hook: kind is RECEIVE, DISPENSE, EXPIRED, SET_ASIDE,
 * HANDED_OVER, REMOVED, NOTE_OK, NOTE_REJECTED or CHECKED. Called without
 * the store's lock held. */
typedef void (*cg_meds_move_fn)(void *ctx, uint32_t sim_minute, const char *kind,
                                const char *item, const char *text);

typedef struct cg_meds {
    pthread_mutex_t lock;
    cg_med          item[CG_MAX_MEDS];
    int             n;
    int             base_day;       /* day number of scenario minute 0's date */
    uint32_t        start_of_day;   /* minutes after midnight at minute 0     */
    int             today;          /* day number the store last saw          */
    cg_notice       note[CG_MAX_NOTES];
    int             nnotes;
    cg_scan         scan[CG_MAX_SCANS]; /* newest last                       */
    int             nscans;
    unsigned        scans_total, scans_failed;
    int             failed_unknown; /* failed packs of no known product      */
    cg_meds_move_fn hook;
    void           *hook_ctx;
    cg_verifier    *verifier[4];    /* asked after the delivery note check */
    int             nverifier;
    char            last_check[200];/* what the verifiers said, last scan  */
} cg_meds;

/* The demo clinic's store (SIMULATED quantities and batches). The calendar
 * starts at CG_MEDS_BASE_* 00:00; set the scenario start with
 * cg_meds_set_calendar. */
void cg_meds_init_demo(cg_meds *m);
void cg_meds_set_calendar(cg_meds *m, uint32_t start_of_day);
/* Move day 1 of the calendar (default CG_MEDS_BASE_*). Call before set_calendar. */
void cg_meds_set_base_date(cg_meds *m, int y, int mo, int d);
void cg_meds_set_hook(cg_meds *m, cg_meds_move_fn fn, void *ctx);

/* Day number for a scenario minute. */
int  cg_meds_day_at(const cg_meds *m, uint32_t sim_minute);

/* Advance the store's calendar: batches past their expiry date leave usable
 * stock. Returns the number of units that expired. Called by the brain. */
int  cg_meds_tick(cg_meds *m, uint32_t sim_minute);

/* Use n units of the named item, earliest expiry first. Returns stock left,
 * -1 if unknown. */
int  cg_meds_use(cg_meds *m, const char *name, int n);
int  cg_meds_use_at(cg_meds *m, const char *name, int n, uint32_t sim_minute);

/* Accept a supplier's signed delivery note. 0 accepted, 1 seal broken
 * (rejected), -1 malformed, -2 no room. */
int  cg_meds_accept_note(cg_meds *m, const char *line, const uint8_t *key, size_t key_len,
                         uint32_t sim_minute);

/* Scan one pack code. A genuine pack goes into stock; anything else that is
 * a readable code is set aside. */
cg_pack_result cg_meds_scan(cg_meds *m, const char *code, uint32_t sim_minute);
/* Add a verifier (local list, regulator ...) asked, in the order added,
 * after a pack passes the delivery note check. A recalled lot, an unknown
 * product, a past expiry or a serial already dispensed sets the pack aside;
 * if no verifier can answer, the note check stands and the scan says so.
 * Returns 0, or -1 if four are already set. */
int cg_meds_add_verifier(cg_meds *m, cg_verifier *v);

/* The packs that failed have been handed to the district pharmacist. */
void cg_meds_failed_handed_over(cg_meds *m, uint32_t sim_minute);
/* Expired batches have been taken off the shelf. */
void cg_meds_expired_removed(cg_meds *m, uint32_t sim_minute);

/* The shake test (or a heat check) was done on the items in this fridge:
 * they are fine, clear the exposure flags. */
void cg_meds_checked(cg_meds *m, int store);

/* Mark exposure from a fridge's current temperature: called by the brain
 * every frame. crit_lo / crit_hi are the fridge's critical limits. */
void cg_meds_observe(cg_meds *m, int store, float temp_c, float crit_lo, float crit_hi);

/* Copies for reports (under the lock). */
void cg_meds_snapshot(cg_meds *m, cg_med *out, int *n);
void cg_meds_scans(cg_meds *m, cg_scan *out, int *n, unsigned *total, unsigned *failed,
                   int *notes);

/* Simulator helper: a delivery of `packs` packs of `item`. With on_note the
 * demo supplier sends a signed note listing them; without, the packs come
 * from an unlicensed seller (their serials are on no note). Every pack is
 * scanned. Returns the number of packs that passed. */
int  cg_meds_sim_delivery(cg_meds *m, const char *item, int packs, int on_note,
                          uint32_t sim_minute);

#endif
