/* SPDX-License-Identifier: MIT */
#include "cg_district.h"
#include "cg_auth.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ---------------- the demo district (SIMULATED) ---------------------- */

static const char *const clinic_name[CG_D_CLINICS] = {
    "Hornbill Health Post", "Fish Eagle Clinic", "Kingfisher Maternity Unit",
    "Weaverbird Clinic", "Sunbird Health Centre"
};
static const char *const clinic_short[CG_D_CLINICS] = {
    "Hornbill", "Fish Eagle", "Kingfisher", "Weaverbird", "Sunbird"
};
static const char *const clinic_id[CG_D_CLINICS] = {
    "hornbill", "fish-eagle", "kingfisher", "weaverbird", "sunbird"
};
static const char *const item_name[CG_D_ITEMS] = { "Amoxicillin", "ORS + zinc", "Oxytocin" };
static const char *const item_unit[CG_D_ITEMS] = { "tablets", "sachets", "doses" };
static const char *const item_signal[CG_D_ITEMS] = {
    "possible pneumonia cluster", "possible diarrhoea outbreak", "more births or bleeding than usual"
};

/* Made-up map positions in Chiweshe, Mazowe District, Zimbabwe, chosen so
 * the straight-line distances fit the made-up road distances below
 * (road = about 1.3 x straight line). Fictional sites, not real clinics. */
/* Invented sites, placed around Nzvimbo, the growth point at the heart of
 * Chiweshe communal land (about 17.08 S, 31.05 E), all within 14 km of it,
 * spaced so the straight line x 1.3 matches the road km below. Not real
 * facilities, and none sits on Nzvimbo itself. */
static const double clinic_lat[CG_D_CLINICS] = { -17.0470, -17.0517, -17.1993, -17.1207, -16.9814 };
static const double clinic_lon[CG_D_CLINICS] = {  31.1540,  31.0351,  31.0818,  31.1392,  30.9724 };

/* road distance in km */
static const int km_tab[CG_D_CLINICS][CG_D_CLINICS] = {
    /*        Hor  Fsh  Kng  Wvr  Sun */
    /* Hor */ { 0,  18,  25,  12,  30 },
    /* Fsh */ { 18,  0,  22,  20,  15 },
    /* Kng */ { 25, 22,   0,  14,  35 },
    /* Wvr */ { 12, 20,  14,   0,  28 },
    /* Sun */ { 30, 15,  35,  28,   0 },
};

/* normal use per day */
static const double mean_tab[CG_D_CLINICS][CG_D_ITEMS] = {
    /*            Amox  ORS  Oxy */
    /* Hor */ { 40.0, 6.0, 1.2 },
    /* Fsh */ { 14.0, 3.0, 0.5 },
    /* Kng */ { 28.0, 5.0, 1.4 },
    /* Wvr */ { 36.0, 6.0, 1.0 },
    /* Sun */ { 22.0, 4.0, 0.7 },
};

/* stock on day 0: {qty, expiry day} per item (one batch each) */
static const int start_tab[CG_D_CLINICS][CG_D_ITEMS][2] = {
    /* Hornbill: normal                                                  */
    { { 520, 210 }, {  90, 190 }, { 14, 160 } },
    /* Fish Eagle: a big Amoxicillin batch that expires on day 25 - it cannot
     * use it all in time                                                   */
    { { 600,  25 }, {  70, 200 }, { 20, 150 } },
    /* Kingfisher: normal before the outbreak                                 */
    { { 420, 180 }, {  80, 170 }, { 22, 140 } },
    /* Weaverbird: low, delivery tomorrow                                 */
    { { 120, 200 }, {  40, 220 }, {  4, 170 } },
    /* Sunbird: almost out of oxytocin, delivery only on day 7               */
    { { 300, 190 }, {  60, 160 }, {  2, 150 } },
};

/* district deliveries: every 14 days from this first day */
static const int first_delivery[CG_D_CLINICS] = { 4, 10, 12, 1, 7 };

/* Hornbill's day-18 delivery is held up by a flooded road until day 29;
 * the district hears about it the day before. */
#define DELAY_CLINIC   0
#define DELAY_FROM     18
#define DELAY_TO       29
#define DELAY_KNOWN    17

#define OUTBREAK_CLINIC 2
#define OUTBREAK_ITEM   1
#define OUTBREAK_DAYS   10

/* "dose" / "doses" */
static const char *unit_n(int i, int n)
{
    static const char *const one[CG_D_ITEMS] = { "tablet", "sachet", "dose" };
    return n == 1 ? one[i] : item_unit[i];
}

static const char *days_n(double d)
{
    return lround(d) == 1 ? "day" : "days";
}

const char *cg_d_clinic_name(int c) { return (c >= 0 && c < CG_D_CLINICS) ? clinic_name[c] : "?"; }
const char *cg_d_clinic_short(int c) { return (c >= 0 && c < CG_D_CLINICS) ? clinic_short[c] : "?"; }
const char *cg_d_clinic_id(int c) { return (c >= 0 && c < CG_D_CLINICS) ? clinic_id[c] : "?"; }
const char *cg_d_item_name(int i) { return (i >= 0 && i < CG_D_ITEMS) ? item_name[i] : "?"; }
const char *cg_d_item_unit(int i) { return (i >= 0 && i < CG_D_ITEMS) ? item_unit[i] : "?"; }
const char *cg_d_item_signal(int i) { return (i >= 0 && i < CG_D_ITEMS) ? item_signal[i] : "?"; }
int cg_d_km(int a, int b) { return km_tab[a][b]; }
double cg_d_mean_demand(int c, int i) { return mean_tab[c][i]; }

static int base_day(void) { return cg_day_from_date(2026, 12, 14); }

void cg_d_date(int day, char *out, size_t len)
{
    cg_day_str(base_day() + day, out, len);
}

void cg_d_date_short(int day, char *out, size_t len)
{
    static const char *const mon[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                         "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    int y, m, d;
    cg_date_from_day(base_day() + day, &y, &m, &d);
    snprintf(out, len, "%d %s", d, mon[(m - 1) % 12]);
}

/* ---------------- random numbers (deterministic) --------------------- */

static unsigned rng_next(unsigned *s)
{
    unsigned x = *s ? *s : 0x9e3779b9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

static double rng_unit(unsigned *s)
{
    return (rng_next(s) >> 8) * (1.0 / 16777216.0);
}

static int poisson(unsigned *s, double mean)
{
    double l = exp(-mean), p = 1.0;
    int k = 0;
    if (mean <= 0)
        return 0;
    if (mean > 200) {   /* normal approximation: not needed for the demo */
        double u1 = rng_unit(s) + 1e-12, u2 = rng_unit(s);
        double z = sqrt(-2.0 * log(u1)) * cos(6.283185307179586 * u2);
        int v = (int)lround(mean + z * sqrt(mean));
        return v < 0 ? 0 : v;
    }
    do {
        k++;
        p *= rng_unit(s);
    } while (p > l);
    return k - 1;
}

void cg_d_make_demand(int demand[CG_D_DAYS][CG_D_CLINICS][CG_D_ITEMS], int days,
                      unsigned seed, int outbreak_start)
{
    unsigned s = seed * 2654435761u + 12345u;
    int d, c, i;
    if (days > CG_D_DAYS)
        days = CG_D_DAYS;
    memset(demand, 0, sizeof(int) * CG_D_DAYS * CG_D_CLINICS * CG_D_ITEMS);
    for (d = 0; d < days; d++) {
        for (c = 0; c < CG_D_CLINICS; c++) {
            for (i = 0; i < CG_D_ITEMS; i++) {
                double mean = mean_tab[c][i];
                if (outbreak_start >= 0 && c == OUTBREAK_CLINIC && i == OUTBREAK_ITEM &&
                    d >= outbreak_start && d < outbreak_start + OUTBREAK_DAYS) {
                    int k = d - outbreak_start;
                    /* builds up, peaks, tails off */
                    double f = k < 2 ? 2.5 : k < OUTBREAK_DAYS - 2 ? 3.5 : 2.0;
                    mean *= f;
                }
                demand[d][c][i] = poisson(&s, mean);
            }
        }
    }
}

/* ---------------- stock helpers --------------------------------------- */

int cg_d_on_hand(const cg_d_stock *s)
{
    int i, n = 0;
    for (i = 0; i < s->nlots; i++)
        n += s->lot[i].qty;
    return n;
}

static void sort_lots(cg_d_stock *s)
{
    int i, j;
    for (i = 1; i < s->nlots; i++) {
        cg_d_lot t = s->lot[i];
        for (j = i - 1; j >= 0 && s->lot[j].expiry > t.expiry; j--)
            s->lot[j + 1] = s->lot[j];
        s->lot[j + 1] = t;
    }
}

static void add_lot(cg_d_stock *s, int qty, int expiry)
{
    int i;
    if (qty <= 0)
        return;
    for (i = 0; i < s->nlots; i++) {
        if (s->lot[i].expiry == expiry) {
            s->lot[i].qty += qty;
            return;
        }
    }
    if (s->nlots == CG_D_LOTS) {
        /* merge into the latest-expiring batch (keeps the count right) */
        s->lot[s->nlots - 1].qty += qty;
        return;
    }
    s->lot[s->nlots].qty = qty;
    s->lot[s->nlots].expiry = expiry;
    s->nlots++;
    sort_lots(s);
}

static void compact(cg_d_stock *s)
{
    int i, j = 0;
    for (i = 0; i < s->nlots; i++)
        if (s->lot[i].qty > 0)
            s->lot[j++] = s->lot[i];
    s->nlots = j;
}

int cg_d_take(cg_d_stock *s, int n, cg_d_lot *moved, int *nmoved)
{
    int i, got = 0;
    if (nmoved)
        *nmoved = 0;
    for (i = 0; i < s->nlots && got < n; i++) {
        int t = s->lot[i].qty < n - got ? s->lot[i].qty : n - got;
        if (t <= 0)
            continue;
        s->lot[i].qty -= t;
        got += t;
        if (moved && nmoved && *nmoved < CG_D_LOTS) {
            moved[*nmoved].qty = t;
            moved[*nmoved].expiry = s->lot[i].expiry;
            (*nmoved)++;
        }
    }
    compact(s);
    return got;
}

int cg_d_at_risk(const cg_d_stock *s, double rate, int today)
{
    /* Use `rate` units a day from tomorrow, earliest batch first. A batch
     * can only be used up to its expiry day; whatever is left then is lost. */
    double used = 0;   /* units used before this batch is reached */
    int i, risk = 0;
    for (i = 0; i < s->nlots; i++) {
        double can = rate * (double)(s->lot[i].expiry - today) - used;
        double use = s->lot[i].qty;
        if (can < 0)
            can = 0;
        if (use > can)
            use = can;
        risk += s->lot[i].qty - (int)floor(use);
        used += floor(use);
    }
    return risk;
}

int cg_d_outbreak_step(cg_d_stock *s, int demand)
{
    double b = s->baseline;
    int high = demand >= 4 && demand >= 2.0 * b && demand >= b + 2.5 * sqrt(b);
    if (high) {
        s->high_days++;
    } else {
        s->high_days = 0;
        s->baseline = 0.9 * b + 0.1 * demand;  /* normal level learns slowly */
    }
    if (s->high_days >= 2 && !s->alerted) {
        s->alerted = 1;
        return 1;
    }
    return 0;
}

/* ---------------- the month -------------------------------------------- */

typedef struct {
    int      arrive, clinic, item, n;
    cg_d_lot lot[CG_D_LOTS];
} pending;

static int next_delivery(int c, int today, int delay_known)
{
    int d = first_delivery[c];
    if (c == DELAY_CLINIC && delay_known && today > DELAY_FROM - 1 && today <= DELAY_TO)
        return DELAY_TO;   /* the late delivery is the next one */
    while (d < today)
        d += 14;
    return d;
}

static int delivery_today(int c, int day)
{
    int d;
    if (c == DELAY_CLINIC && day == DELAY_TO)
        return 1;
    if (day < first_delivery[c] || (day - first_delivery[c]) % 14)
        return 0;
    d = day;
    if (c == DELAY_CLINIC && d == DELAY_FROM)
        return 0;
    return 1;
}

static void alert(cg_district *d, int day, int c, int i, const char *kind, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 6, 7)))
#endif
    ;

static void alert(cg_district *d, int day, int c, int i, const char *kind, const char *fmt, ...)
{
    va_list ap;
    cg_d_alert *a;
    if (d->nal >= CG_D_MAX_ALERTS)
        return;
    a = &d->al[d->nal++];
    a->day = day;
    a->clinic = c;
    a->item = i;
    snprintf(a->kind, sizeof a->kind, "%s", kind);
    va_start(ap, fmt);
    vsnprintf(a->text, sizeof a->text, fmt, ap);
    va_end(ap);
}

/* the planner plans with the higher of the recent forecast and the
 * clinic's normal level, so a few quiet days don't make it give stock away */
static double rate(const cg_d_stock *s)
{
    double r = s->forecast > s->baseline ? s->forecast : s->baseline;
    return r > 0.05 ? r : 0.05;
}

static double cover_days(const cg_d_stock *s)
{
    double f = rate(s);
    return (cg_d_on_hand(s) + s->in_transit) / f;
}

/* units a clinic can spare: keeps enough to reach its next delivery plus
 * CG_D_KEEP_EXTRA days. Stock that would expire on its shelf is always
 * spare. */
static int spare(const cg_d_stock *s, int days_to_next, int today)
{
    int have = cg_d_on_hand(s);
    int keep = (int)ceil(rate(s) * (double)(days_to_next + CG_D_KEEP_EXTRA));
    int risk = cg_d_at_risk(s, rate(s), today);
    int sp = have - keep;
    if (keep < 0)
        keep = 0;
    if (sp < risk)
        sp = risk;
    return sp > 0 ? sp : 0;
}

#define LEAD_ALONE   4
#define LEAD_NETWORK 2

/* the district sends an emergency delivery; returns units sent */
static int emergency(cg_district *d, pending *pq, int *npq, int day, int c, int i, int lead, int qty)
{
    pending *p;
    if (qty <= 0 || *npq >= CG_D_MAX_TRANSFERS || d->emerg_due[c][i] >= day)
        return 0;
    p = &pq[(*npq)++];
    memset(p, 0, sizeof *p);
    p->arrive = day + lead;
    p->clinic = c;
    p->item = i;
    p->n = 1;
    p->lot[0].qty = qty;
    p->lot[0].expiry = day + 300;
    d->st[c][i].in_transit += qty;
    d->emerg_due[c][i] = day + lead;
    d->sum.emergencies++;
    return qty;
}

static void plan(cg_district *d, int day, pending *pq, int *npq, int delay_known)
{
    int i, c, k;
    for (i = 0; i < CG_D_ITEMS; i++) {
        int order[CG_D_CLINICS];
        double cov[CG_D_CLINICS];
        /* 1. clinics about to run out, most urgent first */
        for (c = 0; c < CG_D_CLINICS; c++) {
            order[c] = c;
            cov[c] = cover_days(&d->st[c][i]);
        }
        for (c = 1; c < CG_D_CLINICS; c++) {
            int t = order[c];
            for (k = c - 1; k >= 0 && cov[order[k]] > cov[t]; k--)
                order[k + 1] = order[k];
            order[k + 1] = t;
        }
        for (k = 0; k < CG_D_CLINICS; k++) {
            int r = order[k], to_next = next_delivery(r, day + 1, delay_known) - day;
            cg_d_stock *rs = &d->st[r][i];
            double trigger = to_next + 1 < CG_D_SHORT_DAYS ? to_next + 1 : CG_D_SHORT_DAYS;
            double horizon = to_next + 3 < CG_D_TARGET_DAYS ? to_next + 3 : CG_D_TARGET_DAYS;
            int need, best = -1, best_sp = 0, j;
            if (cov[r] >= trigger)
                continue;
            need = (int)ceil(rate(rs) * horizon) - (cg_d_on_hand(rs) + rs->in_transit);
            if (need <= 0)
                continue;
            for (j = 0; j < CG_D_CLINICS; j++) {
                int sp;
                if (j == r)
                    continue;
                sp = spare(&d->st[j][i], next_delivery(j, day + 1, delay_known) - day, day);
                if (sp < 1 || sp < need / 4)
                    continue;
                if (best < 0 || km_tab[r][j] < km_tab[r][best]) {
                    best = j;
                    best_sp = sp;
                }
            }
            if (best >= 0 && *npq < CG_D_MAX_TRANSFERS && d->ntr < CG_D_MAX_TRANSFERS) {
                pending *p = &pq[(*npq)++];
                cg_d_transfer *t = &d->tr[d->ntr++];
                int q = need < best_sp ? need : best_sp, risk;
                risk = cg_d_at_risk(&d->st[best][i], rate(&d->st[best][i]), day);
                p->arrive = day + 1;
                p->clinic = r;
                p->item = i;
                q = cg_d_take(&d->st[best][i], q, p->lot, &p->n);
                rs->in_transit += q;
                memset(t, 0, sizeof *t);
                t->day = day;
                t->item = i;
                t->from = best;
                t->to = r;
                t->qty = q;
                t->expiry = p->n ? p->lot[0].expiry : -1;
                t->km = km_tab[r][best];
                t->rescue = risk > q ? q : risk;
                snprintf(t->reason, sizeof t->reason,
                         "%s has %.1f days of %s left and its next delivery is %d %s away; "
                         "%s can spare %d %s without running short (%d km)",
                         clinic_short[r], cov[r], item_name[i], to_next, to_next == 1 ? "day" : "days",
                         clinic_short[best], best_sp, unit_n(i, best_sp), t->km);
                if (t->rescue > 0) {
                    size_t l = strlen(t->reason);
                    snprintf(t->reason + l, sizeof t->reason - l,
                             " - %d of them would have expired on %s's shelf",
                             t->rescue, clinic_short[best]);
                }
                d->sum.transfers++;
                d->sum.transfer_units += q;
                d->sum.km += t->km;
                cov[r] = cover_days(rs);
            } else if (cov[r] < 3.0 && d->emerg_due[r][i] < day) {
                int sent = emergency(d, pq, npq, day, r, i, LEAD_NETWORK, need);
                if (sent)
                    alert(d, day, r, i, "NO_DONOR",
                          "%s will run out of %s in %.0f %s and no clinic nearby can spare any - "
                          "the district sends %d %s by emergency delivery",
                          clinic_short[r], item_name[i], cov[r], days_n(cov[r]), sent, unit_n(i, sent));
            }
        }
        /* 2. stock that would expire on the shelf: move it to a clinic that
         *    will use it first */
        for (c = 0; c < CG_D_CLINICS; c++) {
            cg_d_stock *ds = &d->st[c][i];
            int risk = cg_d_at_risk(ds, rate(ds), day), j, best = -1;
            double best_room = 0;
            if (risk < 20 || risk < rate(ds) * 3 || ds->nlots == 0)
                continue;
            /* wait until the batch is close to its date (someone may need it
             * more by then), but leave time to move and use it */
            if (ds->lot[0].expiry - day > CG_D_RESCUE_DAYS || ds->lot[0].expiry - day < 3)
                continue;
            for (j = 0; j < CG_D_CLINICS; j++) {
                cg_d_stock *rs = &d->st[j][i];
                double room;
                int early = 0, l;
                if (j == c)
                    continue;
                for (l = 0; l < rs->nlots; l++)
                    if (rs->lot[l].expiry <= ds->lot[0].expiry)
                        early += rs->lot[l].qty;
                room = rate(rs) * (double)(ds->lot[0].expiry - day - 1) - early - rs->in_transit;
                if (room < risk * 0.5)
                    continue;
                if (best < 0 || km_tab[c][j] < km_tab[c][best]) {
                    best = j;
                    best_room = room;
                }
            }
            if (best >= 0 && *npq < CG_D_MAX_TRANSFERS && d->ntr < CG_D_MAX_TRANSFERS) {
                pending *p = &pq[(*npq)++];
                cg_d_transfer *t = &d->tr[d->ntr++];
                int q = risk < (int)best_room ? risk : (int)best_room;
                char exp[16];
                cg_d_date_short(ds->lot[0].expiry, exp, sizeof exp);
                p->arrive = day + 1;
                p->clinic = best;
                p->item = i;
                q = cg_d_take(ds, q, p->lot, &p->n);
                d->st[best][i].in_transit += q;
                memset(t, 0, sizeof *t);
                t->day = day;
                t->item = i;
                t->from = c;
                t->to = best;
                t->qty = q;
                t->expiry = p->n ? p->lot[0].expiry : -1;
                t->km = km_tab[c][best];
                t->rescue = q;
                snprintf(t->reason, sizeof t->reason,
                         "%d %s at %s expire on %s before %s can use them; %s uses more and will "
                         "finish them in time (%d km)",
                         q, item_name[i], clinic_short[c], exp, clinic_short[c],
                         clinic_short[best], t->km);
                d->sum.transfers++;
                d->sum.transfer_units += q;
                d->sum.km += t->km;
            }
        }
    }
}

void cg_d_run(cg_district *d, const int demand[CG_D_DAYS][CG_D_CLINICS][CG_D_ITEMS],
              int days, int network)
{
    static pending pq[CG_D_MAX_TRANSFERS];
    int npq = 0, day, c, i, k;
    int out_since[CG_D_CLINICS][CG_D_ITEMS];

    if (days > CG_D_DAYS)
        days = CG_D_DAYS;
    memset(d, 0, sizeof *d);
    memset(pq, 0, sizeof pq);
    d->network = network;
    d->days = days;
    d->sum.outbreak_day = -1;
    memcpy(d->demand, demand, sizeof d->demand);
    for (c = 0; c < CG_D_CLINICS; c++) {
        for (i = 0; i < CG_D_ITEMS; i++) {
            cg_d_stock *s = &d->st[c][i];
            add_lot(s, start_tab[c][i][0], start_tab[c][i][1]);
            s->forecast = mean_tab[c][i];
            s->baseline = mean_tab[c][i];
            out_since[c][i] = -1;
            d->emerg_due[c][i] = -1;
        }
    }

    for (day = 0; day < days; day++) {
        int delay_known = day >= DELAY_KNOWN;
        /* morning: transfers and deliveries arrive */
        for (k = 0; k < npq; k++) {
            pending *p = &pq[k];
            int l;
            if (p->arrive != day)
                continue;
            for (l = 0; l < p->n; l++) {
                add_lot(&d->st[p->clinic][p->item], p->lot[l].qty, p->lot[l].expiry);
                d->st[p->clinic][p->item].in_transit -= p->lot[l].qty;
            }
            p->arrive = -1;
        }
        for (c = 0; c < CG_D_CLINICS; c++) {
            if (!delivery_today(c, day))
                continue;
            for (i = 0; i < CG_D_ITEMS; i++) {
                cg_d_stock *s = &d->st[c][i];
                int want = (int)ceil(mean_tab[c][i] * CG_D_PLAN_DAYS) - cg_d_on_hand(s) - s->in_transit;
                add_lot(s, want, day + 300);
            }
        }
        /* batches past their date leave the shelf */
        for (c = 0; c < CG_D_CLINICS; c++) {
            for (i = 0; i < CG_D_ITEMS; i++) {
                cg_d_stock *s = &d->st[c][i];
                int l;
                for (l = 0; l < s->nlots; l++) {
                    if (s->lot[l].expiry < day) {
                        d->sum.expired += s->lot[l].qty;
                        s->lot[l].qty = 0;
                    }
                }
                compact(s);
            }
        }
        /* the day's patients */
        for (c = 0; c < CG_D_CLINICS; c++) {
            for (i = 0; i < CG_D_ITEMS; i++) {
                cg_d_stock *s = &d->st[c][i];
                int want = demand[day][c][i];
                int got = cg_d_take(s, want, NULL, NULL);
                d->served[day][c][i] = got;
                d->sum.dispensed += got;
                d->sum.turned_away += want - got;
                s->forecast = 0.35 * want + 0.65 * s->forecast;
                /* Only the network sees use across clinics: alone, nobody
                 * outside the clinic is watching for a spike. */
                if (cg_d_outbreak_step(s, want) && network) {
                    char extra[120] = "";
                    int q = (int)ceil(s->forecast * CG_D_TARGET_DAYS) - cg_d_on_hand(s) - s->in_transit;
                    int sent = emergency(d, pq, &npq, day, c, i, LEAD_NETWORK, q);
                    if (sent)
                        snprintf(extra, sizeof extra, " The district sends %d %s, arriving in %d days.",
                                 sent, item_unit[i], LEAD_NETWORK);
                    else if (d->emerg_due[c][i] >= day)
                        snprintf(extra, sizeof extra, " Emergency stock is already on its way.");
                    alert(d, day, c, i, "OUTBREAK",
                          "%s use at %s is %.1fx its normal level for 2 days running - %s.%s",
                          item_name[i], clinic_short[c], want / (s->baseline > 0.1 ? s->baseline : 0.1),
                          item_signal[i], extra);
                    if (d->sum.outbreak_day < 0)
                        d->sum.outbreak_day = day;
                }
                if (cg_d_on_hand(s) == 0)
                    d->sum.stockout_days++;
                if (want > got) {
                    if (out_since[c][i] < 0) {
                        char extra[96] = "";
                        out_since[c][i] = day;
                        if (!network) {
                            int sent = emergency(d, pq, &npq, day, c, i, LEAD_ALONE,
                                                 (int)ceil(mean_tab[c][i] * CG_D_TARGET_DAYS));
                            if (sent)
                                snprintf(extra, sizeof extra, " The clinic phones the district: %d %s arrive in %d days.",
                                         sent, item_unit[i], LEAD_ALONE);
                        }
                        alert(d, day, c, i, "RAN_OUT", "%s ran out of %s - %d %s could not be given today.%s",
                              clinic_short[c], item_name[i], want - got, unit_n(i, want - got), extra);
                    }
                } else if (cg_d_on_hand(s) > 0) {
                    out_since[c][i] = -1;
                }
            }
        }
        /* night: the planner */
        if (network)
            plan(d, day, pq, &npq, delay_known);
        for (c = 0; c < CG_D_CLINICS; c++) {
            for (i = 0; i < CG_D_ITEMS; i++) {
                double cv = cover_days(&d->st[c][i]);
                d->stock[day][c][i] = cg_d_on_hand(&d->st[c][i]);
                d->cover10[day][c][i] = cv > 999 ? 9990 : (int)lround(cv * 10.0);
            }
        }
        if (npq > CG_D_MAX_TRANSFERS - 16) {
            /* drop transfers that have arrived */
            int j = 0;
            for (k = 0; k < npq; k++)
                if (pq[k].arrive >= 0)
                    pq[j++] = pq[k];
            npq = j;
        }
    }
    /* stock rescued: units moved because they would have expired */
    for (k = 0; k < d->ntr; k++)
        d->sum.rescued += d->tr[k].rescue;
}

/* ---------------- JSON ------------------------------------------------- */

typedef struct {
    char  *p;
    size_t len, n;
} jbuf;

static void jp(jbuf *b, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

static void jp(jbuf *b, const char *fmt, ...)
{
    va_list ap;
    int w;
    size_t room = b->n < b->len ? b->len - b->n : 0;
    va_start(ap, fmt);
    w = vsnprintf(room ? b->p + b->n : NULL, room, fmt, ap);
    va_end(ap);
    if (w > 0)
        b->n += (size_t)w;
}

static void jstr(jbuf *b, const char *s)
{
    jp(b, "\"");
    for (; *s; s++) {
        if (*s == '"' || *s == '\\')
            jp(b, "\\%c", *s);
        else if ((unsigned char)*s < 0x20)
            jp(b, "\\u%04x", (unsigned char)*s);
        else
            jp(b, "%c", *s);
    }
    jp(b, "\"");
}

static void j3(jbuf *b, const char *name, const int a[CG_D_DAYS][CG_D_CLINICS][CG_D_ITEMS], int days)
{
    int d, c, i;
    jp(b, "\"%s\":[", name);
    for (d = 0; d < days; d++) {
        jp(b, "%s[", d ? "," : "");
        for (c = 0; c < CG_D_CLINICS; c++) {
            jp(b, "%s[", c ? "," : "");
            for (i = 0; i < CG_D_ITEMS; i++)
                jp(b, "%s%d", i ? "," : "", a[d][c][i]);
            jp(b, "]");
        }
        jp(b, "]");
    }
    jp(b, "]");
}

static void jrun(jbuf *b, const cg_district *d)
{
    int k;
    jp(b, "{");
    j3(b, "stock", d->stock, d->days);
    jp(b, ",");
    j3(b, "served", d->served, d->days);
    jp(b, ",");
    j3(b, "cover10", d->cover10, d->days);
    jp(b, ",\"transfers\":[");
    for (k = 0; k < d->ntr; k++) {
        const cg_d_transfer *t = &d->tr[k];
        char exp[12] = "";
        if (t->expiry >= 0)
            cg_d_date(t->expiry, exp, sizeof exp);
        jp(b, "%s{\"day\":%d,\"item\":%d,\"from\":%d,\"to\":%d,\"qty\":%d,\"km\":%d,\"rescue\":%d,\"expires\":",
           k ? "," : "", t->day, t->item, t->from, t->to, t->qty, t->km, t->rescue);
        jstr(b, exp);
        jp(b, ",\"reason\":");
        jstr(b, t->reason);
        jp(b, "}");
    }
    jp(b, "],\"alerts\":[");
    for (k = 0; k < d->nal; k++) {
        const cg_d_alert *a = &d->al[k];
        jp(b, "%s{\"day\":%d,\"clinic\":%d,\"item\":%d,\"kind\":", k ? "," : "", a->day, a->clinic, a->item);
        jstr(b, a->kind);
        jp(b, ",\"text\":");
        jstr(b, a->text);
        jp(b, "}");
    }
    jp(b, "],\"summary\":{\"turned_away\":%d,\"stockout_days\":%d,\"expired\":%d,\"dispensed\":%d,"
          "\"transfers\":%d,\"transfer_units\":%d,\"km\":%d,\"rescued\":%d,\"emergencies\":%d,\"outbreak_day\":%d}}",
       d->sum.turned_away, d->sum.stockout_days, d->sum.expired, d->sum.dispensed, d->sum.transfers,
       d->sum.transfer_units, d->sum.km, d->sum.rescued, d->sum.emergencies, d->sum.outbreak_day);
}

size_t cg_d_json(const cg_district *with, const cg_district *without, unsigned seed,
                 int outbreak_start, char *out, size_t len)
{
    jbuf b = { out, len, 0 };
    int c, i, d;
    char date[16];
    jp(&b, "{\"simulated\":true,\"area\":\"Chiweshe, Mazowe District, Zimbabwe\",\"note\":");
    jstr(&b, "SIMULATED district: five fictional clinics in Chiweshe, Mazowe District, made-up demand, a made-up outbreak and a "
             "made-up flooded road. The forecast is a weighted moving average, not machine learning.");
    jp(&b, ",\"seed\":%u,\"days\":%d,\"outbreak_start\":%d,\"delay\":{\"clinic\":%d,\"from\":%d,\"to\":%d,\"known\":%d}",
       seed, with->days, outbreak_start, DELAY_CLINIC, DELAY_FROM, DELAY_TO, DELAY_KNOWN);
    jp(&b, ",\"settings\":{\"short_days\":%d,\"target_days\":%d,\"keep_extra\":%d,\"plan_days\":%d,"
           "\"rescue_days\":%d,\"lead_alone\":%d,\"lead_network\":%d}",
       CG_D_SHORT_DAYS, CG_D_TARGET_DAYS, CG_D_KEEP_EXTRA, CG_D_PLAN_DAYS, CG_D_RESCUE_DAYS,
       LEAD_ALONE, LEAD_NETWORK);
    jp(&b, ",\"dates\":[");
    for (d = 0; d < with->days; d++) {
        cg_d_date_short(d, date, sizeof date);
        jp(&b, "%s", d ? "," : "");
        jstr(&b, date);
    }
    jp(&b, "],\"clinics\":[");
    for (c = 0; c < CG_D_CLINICS; c++) {
        jp(&b, "%s{\"id\":", c ? "," : "");
        jstr(&b, clinic_id[c]);
        jp(&b, ",\"name\":");
        jstr(&b, clinic_name[c]);
        jp(&b, ",\"short\":");
        jstr(&b, clinic_short[c]);
        jp(&b, ",\"lat\":%.4f,\"lon\":%.4f", clinic_lat[c], clinic_lon[c]);
        jp(&b, ",\"km\":[");
        for (i = 0; i < CG_D_CLINICS; i++)
            jp(&b, "%s%d", i ? "," : "", km_tab[c][i]);
        jp(&b, "],\"normal\":[");
        for (i = 0; i < CG_D_ITEMS; i++)
            jp(&b, "%s%.1f", i ? "," : "", mean_tab[c][i]);
        jp(&b, "]}");
    }
    jp(&b, "],\"items\":[");
    for (i = 0; i < CG_D_ITEMS; i++) {
        jp(&b, "%s{\"name\":", i ? "," : "");
        jstr(&b, item_name[i]);
        jp(&b, ",\"unit\":");
        jstr(&b, item_unit[i]);
        jp(&b, "}");
    }
    jp(&b, "],");
    j3(&b, "demand", with->demand, with->days);
    jp(&b, ",\"with_network\":");
    jrun(&b, with);
    jp(&b, ",\"without_network\":");
    jrun(&b, without);
    jp(&b, "}\n");
    return b.n;
}
