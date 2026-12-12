/*
 * Clinic Guardian - district medicine network (Layer 3).
 *
 * Every Clinic Guardian knows its own stock, batches and daily use. Put five
 * of them on one network and the district can do two things no single
 * clinic can:
 *
 *  1. Move medicine before anyone runs out. Each night the planner
 *     forecasts each clinic's use, works out how many days of stock it has
 *     left, and suggests transfers from clinics with spare stock (or stock
 *     that would expire on their shelf before they could use it) to clinics
 *     about to run out - nearest donor first.
 *  2. See an outbreak early. A clinic's use of a medicine jumping well above
 *     its own normal level, two days running, is often the first sign of an
 *     outbreak (ORS for diarrhoea, antimalarials for malaria). The district
 *     gets an early warning.
 *
 * The forecast is a simple, explainable rule (an exponentially weighted
 * average of recent use) - not machine learning. It is the place a learned
 * model would plug in later.
 *
 * Everything here is SIMULATED: clinics, distances, demand, stock and the
 * outbreak are made up for the demo, and the same seed always gives the
 * same month. Plain C99, no allocation, builds on QNX unchanged.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef CG_DISTRICT_H
#define CG_DISTRICT_H
#include <stddef.h>

#define CG_D_CLINICS 5
#define CG_D_ITEMS   3
#define CG_D_LOTS    6
#define CG_D_DAYS    42
#define CG_D_MAX_TRANSFERS 160
#define CG_D_MAX_ALERTS    64

/* planner settings (days of stock) */
#define CG_D_SHORT_DAYS   6   /* below this a clinic needs help            */
#define CG_D_TARGET_DAYS 14   /* a transfer tops the clinic up to this     */
#define CG_D_KEEP_EXTRA   5   /* a donor keeps enough to reach its next
                                 delivery plus this many days              */
#define CG_D_RESCUE_DAYS  7   /* move stock that would expire once its
                                 batch is this close to its date           */
#define CG_D_PLAN_DAYS   21   /* district deliveries top up to this many
                                 days of normal use, every 14 days         */

typedef struct {
    int qty;
    int expiry;   /* day index: usable through this day */
} cg_d_lot;

typedef struct {
    cg_d_lot lot[CG_D_LOTS];
    int      nlots;
    int      in_transit;   /* units on the way to this clinic         */
    double   forecast;     /* units per day (EWMA of demand)          */
    double   baseline;     /* slow EWMA: this clinic's normal level   */
    int      high_days;    /* days running well above normal          */
    int      alerted;      /* outbreak alert raised                   */
} cg_d_stock;

typedef struct {
    int  day, item, from, to, qty, expiry;
    int  km;
    int  rescue;          /* stock that would have expired at `from`  */
    char reason[280];
} cg_d_transfer;

typedef struct {
    int  day, clinic, item;
    char kind[16];        /* OUTBREAK, RUNNING_OUT                      */
    char text[200];
} cg_d_alert;

typedef struct {
    int    turned_away;    /* units of demand that could not be met    */
    int    stockout_days;  /* clinic-item-days that ended with no stock */
    int    expired;        /* units that expired on a shelf            */
    int    dispensed;
    int    transfers;
    int    transfer_units;
    int    km;
    int    rescued;        /* near-expiry units moved and used in time */
    int    emergencies;    /* emergency deliveries from the district    */
    int    outbreak_day;   /* first OUTBREAK alert day, -1 if none     */
} cg_d_summary;

typedef struct {
    int network;                       /* 1 = planner on               */
    int days;
    /* inputs (same for both runs) */
    int demand[CG_D_DAYS][CG_D_CLINICS][CG_D_ITEMS];
    /* state */
    cg_d_stock st[CG_D_CLINICS][CG_D_ITEMS];
    /* results, per day (end of day) */
    int stock[CG_D_DAYS][CG_D_CLINICS][CG_D_ITEMS];
    int served[CG_D_DAYS][CG_D_CLINICS][CG_D_ITEMS];
    int cover10[CG_D_DAYS][CG_D_CLINICS][CG_D_ITEMS]; /* days of cover x10 */
    cg_d_transfer tr[CG_D_MAX_TRANSFERS];
    int           ntr;
    cg_d_alert    al[CG_D_MAX_ALERTS];
    int           nal;
    cg_d_summary  sum;
    int           emerg_due[CG_D_CLINICS][CG_D_ITEMS]; /* day, or -1 */
} cg_district;

/* Fixed demo data */
const char *cg_d_clinic_name(int c);
const char *cg_d_clinic_short(int c);
const char *cg_d_clinic_id(int c);
const char *cg_d_item_name(int i);
const char *cg_d_item_unit(int i);
const char *cg_d_item_signal(int i);  /* what a spike in its use may mean */
int         cg_d_km(int a, int b);
double      cg_d_mean_demand(int clinic, int item);

/* Base date of day 0 (2026-12-14). */
void cg_d_date(int day, char *out, size_t len);   /* "2026-12-14" */
void cg_d_date_short(int day, char *out, size_t len); /* "14 Dec"  */

/* Draw the month's demand (deterministic for a seed). The outbreak:
 * diarrhoea at Kingfisher from day `outbreak_start` for 10 days (ORS x3.5),
 * -1 for none. */
void cg_d_make_demand(int demand[CG_D_DAYS][CG_D_CLINICS][CG_D_ITEMS], int days,
                      unsigned seed, int outbreak_start);

/* Run the month with the network on (network=1) or off.
 *
 * Both runs see the same patients, the same district deliveries (every 14
 * days, topped up to CG_D_PLAN_DAYS of normal use) and the same flooded
 * road (Hornbill's day-18 delivery arrives on day 29).
 *  - Alone: a clinic that runs out phones the district, which sends an
 *    emergency delivery 4 days later.
 *  - Network: each night the planner suggests transfers between clinics;
 *    an outbreak warning, or a shortage no clinic can cover, sends an
 *    emergency delivery that arrives 2 days later. */
void cg_d_run(cg_district *d, const int demand[CG_D_DAYS][CG_D_CLINICS][CG_D_ITEMS],
              int days, int network);

/* ---- pieces, exposed for the tests ---- */

/* usable units on hand */
int  cg_d_on_hand(const cg_d_stock *s);
/* units that will still be on the shelf when their batch expires, if the
 * clinic keeps using `rate` units a day earliest-expiry first */
int  cg_d_at_risk(const cg_d_stock *s, double rate, int today);
/* one step of the outbreak rule; returns 1 the day an alert should be
 * raised. demand is today's, the stock's baseline is updated. */
int  cg_d_outbreak_step(cg_d_stock *s, int demand);
/* take n units earliest expiry first; returns units taken */
int  cg_d_take(cg_d_stock *s, int n, cg_d_lot *moved, int *nmoved);

/* JSON of both runs for the dashboard. Returns bytes written (truncated at
 * len), like snprintf. */
size_t cg_d_json(const cg_district *with, const cg_district *without, unsigned seed,
                 int outbreak_start, char *out, size_t len);

#endif
