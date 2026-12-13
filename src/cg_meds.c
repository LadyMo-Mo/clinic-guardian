/* SPDX-License-Identifier: MIT */
#include "cg_meds.h"
#include "cg_gs1.h"
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ---------------- movement queue (hook called after unlocking) ------ */

typedef struct {
    char kind[16];
    char item[40];
    char text[320];
} move_msg;

typedef struct {
    move_msg msg[12];
    int      n;
} move_q;

static void q_add(move_q *q, const char *kind, const char *item, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 4, 5)))
#endif
    ;

static void q_add(move_q *q, const char *kind, const char *item, const char *fmt, ...)
{
    va_list ap;
    move_msg *x;
    if (q->n >= (int)(sizeof q->msg / sizeof q->msg[0]))
        return;
    x = &q->msg[q->n++];
    snprintf(x->kind, sizeof x->kind, "%s", kind);
    snprintf(x->item, sizeof x->item, "%s", item ? item : "");
    va_start(ap, fmt);
    vsnprintf(x->text, sizeof x->text, fmt, ap);
    va_end(ap);
}

static void q_flush(cg_meds *m, move_q *q, uint32_t minute)
{
    int i;
    if (!m->hook)
        return;
    for (i = 0; i < q->n; i++)
        m->hook(m->hook_ctx, minute, q->msg[i].kind, q->msg[i].item, q->msg[i].text);
}

/* ---------------- helpers -------------------------------------------- */

static void restock(cg_med *x)
{
    int i, s = 0;
    for (i = 0; i < x->nlots; i++)
        s += x->lots[i].qty;
    x->stock = s;
}

static void drop_lot(cg_med *x, int i)
{
    memmove(&x->lots[i], &x->lots[i + 1], sizeof(cg_lot) * (size_t)(x->nlots - i - 1));
    x->nlots--;
}

static cg_lot *add_lot(cg_med *x, const char *lot, int expiry_day)
{
    int i;
    for (i = 0; i < x->nlots; i++)
        if (!strcmp(x->lots[i].lot, lot) && x->lots[i].expiry_day == expiry_day)
            return &x->lots[i];
    if (x->nlots >= CG_MAX_LOTS)
        return NULL;
    memset(&x->lots[x->nlots], 0, sizeof(cg_lot));
    snprintf(x->lots[x->nlots].lot, sizeof x->lots[0].lot, "%s", lot);
    x->lots[x->nlots].expiry_day = expiry_day;
    return &x->lots[x->nlots++];
}

static cg_med *find(cg_meds *m, const char *name)
{
    int i;
    for (i = 0; i < m->n; i++)
        if (!strcmp(m->item[i].name, name))
            return &m->item[i];
    return NULL;
}

static cg_med *find_gtin(cg_meds *m, const char *gtin)
{
    int i;
    for (i = 0; i < m->n; i++)
        if (!strcmp(m->item[i].gtin, gtin))
            return &m->item[i];
    return NULL;
}

static cg_med *add(cg_meds *m, const char *name, const char *use, const char *unit,
                   const char *gtin13, int pack, int reorder, int full, int store, int freeze, int heat)
{
    cg_med *x;
    if (m->n >= CG_MAX_MEDS)
        return NULL;
    x = &m->item[m->n++];
    memset(x, 0, sizeof *x);
    snprintf(x->name, sizeof x->name, "%s", name);
    snprintf(x->use, sizeof x->use, "%s", use);
    snprintf(x->unit, sizeof x->unit, "%s", unit);
    snprintf(x->gtin, sizeof x->gtin, "%.13s%d", gtin13, cg_gtin_check_digit(gtin13));
    x->pack_size = pack;
    x->reorder_at = reorder;
    x->full_at = full;
    x->store = store;
    x->freeze_sensitive = freeze;
    x->heat_sensitive = heat;
    return x;
}

static void stock_lot(cg_med *x, const char *lot, int y, int mo, int d, int qty)
{
    cg_lot *l;
    if (!x)
        return;
    l = add_lot(x, lot, cg_day_from_date(y, mo, d));
    if (l)
        l->qty += qty;
    restock(x);
}

/* ---------------- set-up --------------------------------------------- */

void cg_meds_init_demo(cg_meds *m)
{
    cg_med *x;
    memset(m, 0, sizeof *m);
    pthread_mutex_init(&m->lock, NULL);
    m->base_day = cg_day_from_date(CG_MEDS_BASE_Y, CG_MEDS_BASE_M, CG_MEDS_BASE_D);
    m->today = m->base_day;
    /* Product numbers use the GS1 "restricted circulation" range (02...),
     * so they cannot clash with a real product. WHO: Penta and HepB vaccines
     * are damaged by freezing (shake test); oxytocin and measles-rubella by
     * heat. full_at is the clinic's maximum stock level (SIMULATED): the
 * stock bars are drawn against it. */
    x = add(m, "Oxytocin", "stops bleeding after birth", "doses", "0290000100011", 10, 5, 30,
            DEV_VACCINE_FRIDGE, 0, 1);
    stock_lot(x, "OXY2603", 2027, 3, 31, 6);
    x = add(m, "Penta vaccine", "childhood vaccine", "doses", "0290000100028", 10, 20, 80,
            DEV_VACCINE_FRIDGE, 1, 1);
    stock_lot(x, "PEN2709", 2027, 9, 30, 40);
    x = add(m, "HepB vaccine", "birth-dose vaccine", "doses", "0290000100035", 10, 10, 40,
            DEV_VACCINE_FRIDGE, 1, 1);
    stock_lot(x, "HEB2707", 2027, 7, 31, 30);
    x = add(m, "Measles-rubella vaccine", "childhood vaccine", "doses", "0290000100042", 10, 10, 40,
            DEV_VACCINE_FRIDGE, 0, 1);
    stock_lot(x, "MR2706", 2027, 6, 30, 20);
    x = add(m, "Amoxicillin", "child pneumonia", "tablets", "0290000100059", 20, 40, 240, -1, 0, 0);
    stock_lot(x, "AMX2704", 2027, 4, 30, 120);
    /* one ORS batch runs out of date tonight: the store catches it at midnight */
    x = add(m, "ORS + zinc", "diarrhoea", "sachets", "0290000100066", 20, 30, 120, -1, 0, 0);
    stock_lot(x, "ORS2612", 2026, 12, 14, 20);
    stock_lot(x, "ORS2706", 2027, 6, 30, 60);
}

void cg_meds_set_base_date(cg_meds *m, int y, int mo, int d)
{
    pthread_mutex_lock(&m->lock);
    m->base_day = cg_day_from_date(y, mo, d);
    m->today = m->base_day;
    pthread_mutex_unlock(&m->lock);
}

void cg_meds_set_calendar(cg_meds *m, uint32_t start_of_day)
{
    pthread_mutex_lock(&m->lock);
    m->start_of_day = start_of_day;
    m->today = m->base_day + (int)(start_of_day / 1440u);
    pthread_mutex_unlock(&m->lock);
}

void cg_meds_set_hook(cg_meds *m, cg_meds_move_fn fn, void *ctx)
{
    pthread_mutex_lock(&m->lock);
    m->hook = fn;
    m->hook_ctx = ctx;
    pthread_mutex_unlock(&m->lock);
}

int cg_meds_day_at(const cg_meds *m, uint32_t sim_minute)
{
    return m->base_day + (int)((m->start_of_day + sim_minute) / 1440u);
}

/* ---------------- expiry --------------------------------------------- */

int cg_meds_tick(cg_meds *m, uint32_t sim_minute)
{
    move_q q;
    int i, j, total = 0, day;
    char date[12];

    q.n = 0;
    pthread_mutex_lock(&m->lock);
    day = cg_meds_day_at(m, sim_minute);
    if (day > m->today)
        m->today = day;
    for (i = 0; i < m->n; i++) {
        cg_med *x = &m->item[i];
        for (j = 0; j < x->nlots;) {
            if (x->lots[j].expiry_day < m->today) {
                int qty = x->lots[j].qty;
                cg_day_str(x->lots[j].expiry_day, date, sizeof date);
                if (qty > 0) {
                    x->expired_units += qty;
                    snprintf(x->expired_lot, sizeof x->expired_lot, "%s", x->lots[j].lot);
                    q_add(&q, "EXPIRED", x->name, "%s lot %s: %d %s passed their expiry date (%s) - out of usable stock",
                          x->name, x->lots[j].lot, qty, x->unit, date);
                    total += qty;
                }
                drop_lot(x, j);
                continue;
            }
            j++;
        }
        restock(x);
    }
    pthread_mutex_unlock(&m->lock);
    q_flush(m, &q, sim_minute);
    return total;
}

void cg_meds_expired_removed(cg_meds *m, uint32_t sim_minute)
{
    move_q q;
    int i;
    q.n = 0;
    pthread_mutex_lock(&m->lock);
    for (i = 0; i < m->n; i++) {
        cg_med *x = &m->item[i];
        if (x->expired_units) {
            q_add(&q, "REMOVED", x->name, "%d expired %s of %s (lot %s) moved to the returns box",
                  x->expired_units, x->unit, x->name, x->expired_lot);
            x->expired_units = 0;
        }
    }
    pthread_mutex_unlock(&m->lock);
    q_flush(m, &q, sim_minute);
}

/* ---------------- using stock (earliest expiry first) --------------- */

int cg_meds_use_at(cg_meds *m, const char *name, int n, uint32_t sim_minute)
{
    move_q q;
    cg_med *x;
    int left = -1;
    q.n = 0;
    pthread_mutex_lock(&m->lock);
    x = find(m, name);
    if (x) {
        int want = n;
        while (want > 0 && x->nlots > 0) {
            int i, best = 0, take;
            for (i = 1; i < x->nlots; i++)
                if (x->lots[i].expiry_day < x->lots[best].expiry_day)
                    best = i;
            take = x->lots[best].qty < want ? x->lots[best].qty : want;
            x->lots[best].qty -= take;
            want -= take;
            x->used_total += take;
            restock(x);
            q_add(&q, "DISPENSE", x->name, "%s: %d %s from lot %s, %d left", x->name, take, x->unit,
                  x->lots[best].lot, x->stock);
            if (x->lots[best].qty == 0)
                drop_lot(x, best);
        }
        restock(x);
        left = x->stock;
    }
    pthread_mutex_unlock(&m->lock);
    q_flush(m, &q, sim_minute);
    return left;
}

int cg_meds_use(cg_meds *m, const char *name, int n)
{
    return cg_meds_use_at(m, name, n, 0);
}

/* ---------------- deliveries and scans ------------------------------- */

int cg_meds_accept_note(cg_meds *m, const char *line, const uint8_t *key, size_t key_len,
                        uint32_t sim_minute)
{
    cg_notice nt;
    move_q q;
    int rc = cg_notice_verify(line, key, key_len, &nt);
    q.n = 0;
    pthread_mutex_lock(&m->lock);
    if (rc == 0) {
        if (m->nnotes >= CG_MAX_NOTES) {
            /* forget the oldest note: its packs have long been scanned */
            memmove(&m->note[0], &m->note[1], sizeof(cg_notice) * (CG_MAX_NOTES - 1));
            m->nnotes--;
        }
        m->note[m->nnotes++] = nt;
        q_add(&q, "NOTE_OK", "", "Signed delivery note %s from %s accepted: %d packs, lot %s",
              nt.shipment, nt.supplier, nt.nserial, nt.lot);
    } else {
        q_add(&q, "NOTE_REJECTED", "", "Delivery note %s rejected: %s",
              rc == 1 ? nt.shipment : "?",
              rc == 1 ? "its seal does not match - it was changed after signing" : "unreadable");
    }
    pthread_mutex_unlock(&m->lock);
    q_flush(m, &q, sim_minute);
    return rc;
}

static void log_scan(cg_meds *m, uint32_t minute, const char *item, const cg_pack *p,
                     cg_pack_result r)
{
    cg_scan *s;
    if (m->nscans == CG_MAX_SCANS) {
        memmove(&m->scan[0], &m->scan[1], sizeof(cg_scan) * (CG_MAX_SCANS - 1));
        m->nscans--;
    }
    s = &m->scan[m->nscans++];
    memset(s, 0, sizeof *s);
    s->sim_minute = minute;
    snprintf(s->item, sizeof s->item, "%s", item ? item : "");
    snprintf(s->lot, sizeof s->lot, "%s", p ? p->lot : "");
    snprintf(s->serial, sizeof s->serial, "%s", p ? p->serial : "");
    s->result = r;
    m->scans_total++;
    if (r != CG_PACK_GENUINE)
        m->scans_failed++;
}

cg_pack_result cg_meds_scan(cg_meds *m, const char *code, uint32_t sim_minute)
{
    cg_pack p;
    cg_pack_result r;
    cg_med *x = NULL;
    move_q q;
    int ni = -1, si = -1;

    q.n = 0;
    pthread_mutex_lock(&m->lock);
    if (cg_pack_parse(code, &p)) {
        r = CG_PACK_BAD_CODE;   /* nothing to set aside: scan it again */
        log_scan(m, sim_minute, "", NULL, r);
        pthread_mutex_unlock(&m->lock);
        return r;
    }
    if (!cg_gtin_valid(p.gtin)) {
        r = CG_PACK_BAD_CHECK_DIGIT;
    } else if (!(x = find_gtin(m, p.gtin))) {
        r = CG_PACK_UNKNOWN_PRODUCT;
    } else {
        r = cg_pack_check(&p, m->note, m->nnotes, m->today, &ni, &si);
    }
    if (!x && r != CG_PACK_BAD_CHECK_DIGIT)
        x = find_gtin(m, p.gtin);
    m->last_check[0] = '\0';
    if (r == CG_PACK_GENUINE && m->nverifier) {
        cg_auth_result a;
        cg_verify_chain(m->verifier, m->nverifier, &p, m->today, &a);
        switch (a.verdict) {
        case CG_AUTH_RECALLED:        r = CG_PACK_RECALLED; break;
        case CG_AUTH_UNKNOWN_PRODUCT: r = CG_PACK_UNKNOWN_PRODUCT; break;
        case CG_AUTH_EXPIRED:         r = CG_PACK_EXPIRED; break;
        case CG_AUTH_SERIAL_USED:     r = CG_PACK_DUPLICATE; break;
        case CG_AUTH_BAD_CHECK_DIGIT: r = CG_PACK_BAD_CHECK_DIGIT; break;
        case CG_AUTH_SERIAL_UNKNOWN:  r = CG_PACK_NOT_ON_NOTE; break;
        default: break;
        }
        if (a.verdict == CG_AUTH_UNAVAILABLE)
            snprintf(m->last_check, sizeof m->last_check, "not checked against a list (%.100s not reachable)", a.skipped);
        else
            snprintf(m->last_check, sizeof m->last_check, "%.40s: %.80s%s%.24s%s", a.source, a.detail,
                     a.skipped[0] ? " (" : "", a.skipped, a.skipped[0] ? " not reachable)" : "");
        if (r == CG_PACK_GENUINE) {
            int i;
            for (i = 0; i < m->nverifier; i++)
                if (m->verifier[i]->dispensed)
                    m->verifier[i]->dispensed(m->verifier[i], &p);
        }
    }
    log_scan(m, sim_minute, x ? x->name : "", &p, r);

    if (r == CG_PACK_GENUINE && x) {
        cg_lot *l = add_lot(x, p.lot, p.expiry_day);
        char date[12];
        m->note[ni].scanned[si] = 1;
        cg_day_str(p.expiry_day, date, sizeof date);
        if (l) {
            l->qty += x->pack_size;
            restock(x);
            q_add(&q, "RECEIVE", x->name, "%s: +%d %s, lot %s (expires %s), serial %s genuine, %d in stock%s%s",
                  x->name, x->pack_size, x->unit, p.lot, date, p.serial, x->stock,
                  m->last_check[0] ? "; " : "", m->last_check);
        }
    } else {
        if (x) {
            x->failed_packs++;
            snprintf(x->failed_reason, sizeof x->failed_reason, "%s", cg_pack_result_text(r));
        } else {
            m->failed_unknown++;
        }
        q_add(&q, "SET_ASIDE", x ? x->name : "", "Pack %s%s serial %s, lot %s set aside: %s%s%s%s",
              x ? "of " : "", x ? x->name : p.gtin, p.serial, p.lot, cg_pack_result_text(r),
              m->last_check[0] ? " (" : "", m->last_check, m->last_check[0] ? ")" : "");
    }
    pthread_mutex_unlock(&m->lock);
    q_flush(m, &q, sim_minute);
    return r;
}

int cg_meds_add_verifier(cg_meds *m, cg_verifier *v)
{
    int rc = -1;
    pthread_mutex_lock(&m->lock);
    if (m->nverifier < (int)(sizeof m->verifier / sizeof m->verifier[0])) {
        m->verifier[m->nverifier++] = v;
        rc = 0;
    }
    pthread_mutex_unlock(&m->lock);
    return rc;
}

void cg_meds_failed_handed_over(cg_meds *m, uint32_t sim_minute)
{
    move_q q;
    int i;
    q.n = 0;
    pthread_mutex_lock(&m->lock);
    for (i = 0; i < m->n; i++) {
        cg_med *x = &m->item[i];
        if (x->failed_packs) {
            q_add(&q, "HANDED_OVER", x->name, "%d suspect pack(s) of %s sealed in a bag for the district pharmacist",
                  x->failed_packs, x->name);
            x->failed_packs = 0;
        }
    }
    if (m->failed_unknown) {
        q_add(&q, "HANDED_OVER", "", "%d suspect pack(s) of unknown products sealed for the district pharmacist",
              m->failed_unknown);
        m->failed_unknown = 0;
    }
    pthread_mutex_unlock(&m->lock);
    q_flush(m, &q, sim_minute);
}

/* the demo supplier and the unlicensed seller */
int cg_meds_sim_delivery(cg_meds *m, const char *item, int packs, int on_note,
                         uint32_t sim_minute)
{
    char serials[CG_NOTICE_MAX_SERIALS][21];
    const char *sp[CG_NOTICE_MAX_SERIALS];
    char gtin[15] = "", lot[21] = "", shipment[24], line[1024], code[96];
    int i, ok = 0, expiry, today;
    cg_med *x;

    if (packs < 1)
        return 0;
    if (packs > CG_NOTICE_MAX_SERIALS)
        packs = CG_NOTICE_MAX_SERIALS;
    pthread_mutex_lock(&m->lock);
    x = find(m, item);
    if (x) {
        snprintf(gtin, sizeof gtin, "%s", x->gtin);
        /* lot name: first three letters + year/month of expiry */
        today = m->today;
        expiry = today + 340;
        {
            int y, mo, d, k = 0;
            char pre[4] = "XXX";
            /* same letters as the batches already on the shelf */
            const char *s = x->nlots ? x->lots[0].lot : x->name;
            for (; *s && k < 3; s++)
                if (isalpha((unsigned char)*s))
                    pre[k++] = (char)toupper((unsigned char)*s);
            cg_date_from_day(expiry, &y, &mo, &d);
            if (on_note)
                snprintf(lot, sizeof lot, "%s%02d%02d", pre, y % 100, mo);
            else    /* a seller's batch number: no supplier issued it */
                snprintf(lot, sizeof lot, "%s%02dX%d", pre, y % 100, mo % 10);
        }
    }
    pthread_mutex_unlock(&m->lock);
    if (!x)
        return -1;

    snprintf(shipment, sizeof shipment, "DMS-%04u", (unsigned)(sim_minute % 10000u));
    for (i = 0; i < packs; i++) {
        /* genuine serials come from the supplier; the seller's are invented */
        snprintf(serials[i], sizeof serials[i], on_note ? "S%05u" : "9%06u",
                 on_note ? 41000u + sim_minute * 16u + (unsigned)i
                         : 731900u + sim_minute + (unsigned)i * 7u);
        sp[i] = serials[i];
    }
    if (on_note) {
        if (cg_notice_make("District Medical Stores", shipment, gtin, lot, expiry, sp, packs,
                           (const uint8_t *)CG_SUPPLIER_DEMO_KEY, strlen(CG_SUPPLIER_DEMO_KEY),
                           line, sizeof line) == 0)
            cg_meds_accept_note(m, line, (const uint8_t *)CG_SUPPLIER_DEMO_KEY,
                                strlen(CG_SUPPLIER_DEMO_KEY), sim_minute);
    }
    for (i = 0; i < packs; i++) {
        cg_pack p;
        memset(&p, 0, sizeof p);
        snprintf(p.gtin, sizeof p.gtin, "%s", gtin);
        snprintf(p.lot, sizeof p.lot, "%.20s", lot);
        snprintf(p.serial, sizeof p.serial, "%.20s", serials[i]);
        p.expiry_day = expiry;
        /* what the scanner hands over: "]d2" and the raw element string,
         * with the 0x1D separator after the batch (see cg_gs1.c) */
        memcpy(code, "]d2", 3);
        if (cg_gs1_raw(&p, code + 3, sizeof code - 3) < 0)
            cg_pack_format(&p, code, sizeof code);
        if (cg_meds_scan(m, code, sim_minute) == CG_PACK_GENUINE)
            ok++;
    }
    return ok;
}

/* ---------------- cold-chain exposure -------------------------------- */

void cg_meds_checked(cg_meds *m, int store)
{
    int i;
    pthread_mutex_lock(&m->lock);
    for (i = 0; i < m->n; i++) {
        if (m->item[i].store == store) {
            m->item[i].freeze_exposed = 0;
            m->item[i].heat_exposed = 0;
        }
    }
    pthread_mutex_unlock(&m->lock);
}

void cg_meds_observe(cg_meds *m, int store, float temp_c, float crit_lo, float crit_hi)
{
    int i;
    if (isnan(temp_c))
        return;
    pthread_mutex_lock(&m->lock);
    for (i = 0; i < m->n; i++) {
        cg_med *x = &m->item[i];
        if (x->store != store)
            continue;
        if (x->freeze_sensitive && temp_c <= crit_lo)
            x->freeze_exposed = 1;
        if (x->heat_sensitive && temp_c >= crit_hi)
            x->heat_exposed = 1;
    }
    pthread_mutex_unlock(&m->lock);
}

/* ---------------- reports -------------------------------------------- */

void cg_meds_snapshot(cg_meds *m, cg_med *out, int *n)
{
    pthread_mutex_lock(&m->lock);
    memcpy(out, m->item, sizeof m->item);
    *n = m->n;
    pthread_mutex_unlock(&m->lock);
}

void cg_meds_scans(cg_meds *m, cg_scan *out, int *n, unsigned *total, unsigned *failed,
                   int *notes)
{
    pthread_mutex_lock(&m->lock);
    memcpy(out, m->scan, sizeof m->scan);
    *n = m->nscans;
    if (total)
        *total = m->scans_total;
    if (failed)
        *failed = m->scans_failed;
    if (notes)
        *notes = m->nnotes;
    pthread_mutex_unlock(&m->lock);
}
