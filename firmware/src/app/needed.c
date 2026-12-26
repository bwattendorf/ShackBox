/* "Is this station needed?" -- the radio glue over shackbox-modes'
 * award-rules engine (crates/needed, shackbox_needed.h). See needed.h.
 *
 * The store of worked/confirmed units lives in memory lent from the heap
 * only while the system is ON (freed when OFF, so OFF costs no RAM). Every
 * list asks needed_flag(); the mark is a LETTER and a SHAPE and a theme
 * colour, never colour alone. Nothing here keys, tunes or touches the
 * network; the card work is in needed_card.c.
 *
 * Two tasks: the remote task (needed_card.c) makes, fills, replaces and
 * frees the store; the screen's task asks it. g_lock lies over every use of
 * the live store and over what is read with it (the awards, the date, the
 * positions). It is never held over the card, the log or the heap, only for
 * one answer or one contact added (well under a millisecond), so the screen
 * waits at most LOCK_TICKS for it and otherwise shows no mark that once and
 * asks again (needed_gen). A rebuild fills a second store while the first
 * goes on answering, then the two are swapped. */
#include "needed.h"

#include <stdint.h>
#include <string.h>

#include "shackbox_awards.h" /* sbx_award_qso, SBX_QSL_* */

#if NEEDED_BUILD

#include "FreeRTOS.h"
#include "semphr.h"
#include "dxcc.h"
#include "heap_room.h"

/* small helpers defined below, declared here so they may be used earlier */
static unsigned long nd_dec(const char *s);
static void nd_copy(char *d, const char *s, int cap);
struct adif_bufs;
static void add_all(void *store, struct adif_bufs *b, sbx_needed_contact *c);

/* ---------- the store ---------- */

#define LOCK_TICKS pdMS_TO_TICKS(3) /* the screen's longest wait for one contact being added */
#define MEMO_N 32                   /* row marks remembered: a list is drawn far oftener than it changes */

/* a row's mark as last worked out, for the same question */
struct memo {
    uint32_t h1, h2; /* two hashes of the question; 0 0 empty */
    char letter[6];
};

static SemaphoreHandle_t g_lock; /* made at the first ON, then kept */
static void *g_work;         /* the lent store, or NULL when off */
static void *g_build;        /* the store being filled: g_work, or a second one (the remote task's) */
static struct memo *g_memo;  /* MEMO_N of them, lent with the store */
static uint32_t g_memo_at;
static volatile uint32_t g_gen = 1; /* the answers may have changed: counts */
static volatile uint32_t g_missed;  /* a question met the lock: ask again */
static uint32_t g_mask;      /* the awards that are on (bit per SBX_NA_*) */
static volatile int g_indexed;        /* 1: the store is loaded and good for the log */
static int g_home_known, g_here_known;
static int32_t g_home_lat, g_home_lon, g_here_lat, g_here_lon;
/* the UTC now a decode happens: a contact must carry a valid date/time or
 * the rules reject it as unusable. The radio sets it from its clock; a
 * sensible default lets flags work before the clock is set. */
static uint8_t g_zones;      /* bit n: the store being filled has all zones of dxcc_zones() entity n */
static uint32_t g_now_date = 20240101u, g_now_time = 120000u;

/* the remote task's: until the screen's one answer is done */
static int wr_lock(void)
{
    return !g_lock || xSemaphoreTake(g_lock, portMAX_DELAY) == pdTRUE;
}

/* the screen's: 1 with an indexed store to ask, 0 with none (or not now) */
static int rd_lock(void)
{
    if (!g_lock || !g_indexed)
        return 0;
    if (xSemaphoreTake(g_lock, LOCK_TICKS) != pdTRUE) {
        g_missed++;
        return 0;
    }
    if (g_work && g_indexed && g_mask)
        return 1;
    xSemaphoreGive(g_lock);
    return 0;
}

static void unlock(void)
{
    if (g_lock)
        xSemaphoreGive(g_lock);
}

/* locked: every answer may be another one now */
static void changed(void)
{
    if (g_memo)
        memset(g_memo, 0, MEMO_N * sizeof *g_memo);
    g_gen++;
}

uint32_t needed_gen(void) { return g_gen + g_missed; }

void needed_set_now(uint32_t yyyymmdd, uint32_t hhmmss)
{
    if (!wr_lock())
        return;
    if (yyyymmdd >= 19451101u && yyyymmdd != g_now_date) {
        g_now_date = yyyymmdd;
        changed();
    }
    g_now_time = hhmmss;
    unlock();
}

int needed_is_on(void) { return g_work != 0; }
int needed_is_indexed(void) { return g_work != 0 && g_indexed; }
uint32_t needed_awards_mask(void) { return g_mask; }
void needed_set_awards(uint32_t m)
{
    if (!wr_lock())
        return;
    if (g_mask != m) {
        g_mask = m;
        changed();
    }
    unlock();
}

void needed_set_home(int known, int32_t lat_e6, int32_t lon_e6)
{
    if (!wr_lock())
        return;
    g_home_known = known ? 1 : 0;
    g_home_lat = lat_e6;
    g_home_lon = lon_e6;
    changed();
    unlock();
}
void needed_set_here(int known, int32_t lat_e6, int32_t lon_e6)
{
    if (!wr_lock())
        return;
    g_here_known = known ? 1 : 0;
    g_here_lat = lat_e6;
    g_here_lon = lon_e6;
    changed();
    unlock();
}

/* an empty store from the heap, or NULL: no room */
static void *new_store(void)
{
    uint32_t need = sbx_needed_work_size();
    void *m = heap_room(need) ? pvPortMalloc(need) : 0;

    if (m && sbx_needed_work_init(m, need) != 0) {
        vPortFree(m);
        m = 0;
    }
    return m;
}

static void free_store(void *m)
{
    if (!m)
        return;
    sbx_needed_work_done(m);
    vPortFree(m);
}

/* a half-filled second store given back */
static void drop_build(void)
{
    if (g_build != g_work)
        free_store(g_build);
    g_build = 0;
}

int needed_set_on(int on, uint32_t awards_mask)
{
    if (!on) {
        void *w;
        struct memo *m;

        drop_build();
        if (!wr_lock())
            return needed_is_on();
        w = g_work;                     /* out of the screen's sight first, */
        m = g_memo;
        g_work = 0;
        g_memo = 0;
        g_indexed = 0;
        g_mask = awards_mask;
        changed();
        unlock();
        free_store(w);                  /* then freed */
        if (m)
            vPortFree(m);
        return 0;
    }
    if (!g_work) {
        void *w;

        if (!g_lock && (!heap_room(256) || !(g_lock = xSemaphoreCreateMutex())))
            return 0;                   /* no room: stay off */
        if (!(w = new_store()))
            return 0;
        if (heap_room(MEMO_N * sizeof *g_memo) && (g_memo = pvPortMalloc(MEMO_N * sizeof *g_memo)))
            memset(g_memo, 0, MEMO_N * sizeof *g_memo);     /* (without it: worked out each time) */
        g_indexed = 0; /* not good until a store is loaded or built */
        g_work = w;
    }
    needed_set_awards(awards_mask);
    return 1;
}

uint32_t needed_store_max_bytes(void) { return sbx_needed_max_bytes(); }

void needed_index_drop(void)
{
    if (!g_work)
        return;
    drop_build();
    if (!wr_lock())
        return;
    if (g_indexed) {
        g_indexed = 0;
        changed();
    }
    unlock();
}

int needed_store_read(const uint8_t *bytes, uint32_t len, uint32_t *log_id, uint32_t *log_sum)
{
    needed_index_drop();                /* the screen lets go of it: read in place */
    g_zones = 0;
    if (!g_work || sbx_needed_load(g_work, bytes, len) != 1)
        return 0;
    *log_id = sbx_needed_log_id(g_work);
    *log_sum = sbx_needed_log_sum(g_work);
    return 1;
}

int needed_store_load(const uint8_t *bytes, uint32_t len, uint32_t log_id)
{
    uint32_t id, sum;

    /* a store is good only if it was built through the log we hold now;
     * else stale: "log not indexed" until a re-index */
    if (!needed_store_read(bytes, len, &id, &sum) || id != log_id)
        return 0;
    needed_index_done();
    return 1;
}

int needed_store_save(uint8_t *out, uint32_t cap)
{
    if (!g_work)
        return -1;
    return sbx_needed_save(g_work, out, cap);
}

void needed_store_stamp(uint32_t log_id, uint32_t log_sum)
{
    if (!g_work)
        return;
    sbx_needed_set_log_id(g_work, log_id);
    sbx_needed_set_log_sum(g_work, log_sum);
}

uint32_t needed_store_full(void) { return g_work ? sbx_needed_full(g_work) : 0; }

void needed_index_begin(uint32_t log_id)
{
    if (!g_work)
        return;
    drop_build();
    if (needed_is_indexed())
        g_build = new_store();          /* the marks stay as they are meanwhile */
    if (!g_build) {
        needed_index_drop();            /* no room for two: blank until it is done */
        sbx_needed_clear(g_work);
        g_build = g_work;
    }
    sbx_needed_set_log_id(g_build, log_id);
    g_zones = 0;
}

/* ---------- ADIF -> a contact the rules understand ---------- */

/* one scratch contact plus the strings it points at (one at a time, one
 * task): needed_flag and the folding both borrow this. */
struct adif_bufs {
    char call[16], band[10], mode[12], submode[12], prop[12];
    char grid[10], state[6], iota[10], pota[16], sota[16];
    char vucc[24];
    uint16_t dxcc;
    uint8_t cqz, ituz, qsl;
    char cont[3];
    struct dxcc_info may; /* the likely entity, when the call does not tell it surely; dxcc 0: none */
    uint32_t freq_hz;
    uint32_t date, time; /* QSO_DATE YYYYMMDD, TIME_ON HHMMSS */
};

/* copy ADIF field @tag's value into @dst (@cap), lower/upper kept as is;
 * returns 1 if found. A plain forward scan: records are short. */
static int adif_field(const char *rec, int n, const char *tag, char *dst, int cap)
{
    int tl = (int)strlen(tag);
    int i;
    dst[0] = 0;
    for (i = 0; i + 1 < n; i++) {
        if (rec[i] != '<')
            continue;
        /* match "<TAG:" case-insensitively */
        int j = 0;
        int k = i + 1;
        while (j < tl && k < n) {
            char a = rec[k], b = tag[j];
            if (a >= 'a' && a <= 'z')
                a = (char)(a - 32);
            if (b >= 'a' && b <= 'z')
                b = (char)(b - 32);
            if (a != b)
                break;
            j++;
            k++;
        }
        if (j != tl || k >= n || rec[k] != ':')
            continue;
        /* read the length digits */
        k++;
        long len = 0;
        int got = 0;
        while (k < n && rec[k] >= '0' && rec[k] <= '9') {
            len = len * 10 + (rec[k] - '0');
            k++;
            got = 1;
            if (len > 100000)
                return 0;
        }
        if (!got)
            continue;
        /* skip an optional ":type" */
        if (k < n && rec[k] == ':') {
            k++;
            while (k < n && rec[k] != '>')
                k++;
        }
        if (k >= n || rec[k] != '>')
            continue;
        k++;
        int w = 0;
        while (k < n && w < cap - 1 && len > 0) {
            dst[w++] = rec[k++];
            len--;
        }
        dst[w] = 0;
        return 1;
    }
    return 0;
}

static int yes(const char *s) { return s[0] == 'Y' || s[0] == 'y'; }

/* fill @b from one ADIF record; returns 1 if it has at least a call */
static int adif_parse(const char *rec, int n, struct adif_bufs *b)
{
    char tmp[16];
    memset(b, 0, sizeof *b);
    if (!adif_field(rec, n, "CALL", b->call, sizeof b->call) || !b->call[0])
        return 0;
    adif_field(rec, n, "BAND", b->band, sizeof b->band);
    adif_field(rec, n, "MODE", b->mode, sizeof b->mode);
    adif_field(rec, n, "SUBMODE", b->submode, sizeof b->submode);
    adif_field(rec, n, "PROP_MODE", b->prop, sizeof b->prop);
    adif_field(rec, n, "GRIDSQUARE", b->grid, sizeof b->grid);
    adif_field(rec, n, "STATE", b->state, sizeof b->state);
    adif_field(rec, n, "IOTA", b->iota, sizeof b->iota);
    adif_field(rec, n, "POTA_REF", b->pota, sizeof b->pota);
    adif_field(rec, n, "SIG_INFO", tmp, sizeof tmp);
    if (!b->pota[0]) {
        char sig[12];
        adif_field(rec, n, "SIG", sig, sizeof sig);
        if (sig[0] && (sig[0] == 'P' || sig[0] == 'p'))
            memcpy(b->pota, tmp, sizeof b->pota);
    }
    adif_field(rec, n, "SOTA_REF", b->sota, sizeof b->sota);
    adif_field(rec, n, "VUCC_GRIDS", b->vucc, sizeof b->vucc);
    if (adif_field(rec, n, "FREQ", tmp, sizeof tmp)) {
        /* MHz with a dot -> Hz, no float */
        uint32_t hz = 0;
        int frac = 0, fd = 0, i;
        for (i = 0; tmp[i]; i++) {
            if (tmp[i] == '.') {
                frac = 1;
                continue;
            }
            if (tmp[i] < '0' || tmp[i] > '9')
                break;
            hz = hz * 10 + (uint32_t)(tmp[i] - '0');
            if (frac && ++fd == 6)
                break;
        }
        while (frac && fd < 6) {
            hz *= 10;
            fd++;
        }
        if (!frac)
            hz *= 1000000u;
        b->freq_hz = hz;
    }
    if (adif_field(rec, n, "QSO_DATE", tmp, sizeof tmp))
        b->date = (uint32_t)nd_dec(tmp);
    if (adif_field(rec, n, "TIME_ON", tmp, sizeof tmp))
        b->time = (uint32_t)nd_dec(tmp);
    if (adif_field(rec, n, "DXCC", tmp, sizeof tmp))
        b->dxcc = (uint16_t)nd_dec(tmp);
    if (adif_field(rec, n, "CQZ", tmp, sizeof tmp))
        b->cqz = (uint8_t)nd_dec(tmp);
    if (adif_field(rec, n, "ITUZ", tmp, sizeof tmp))
        b->ituz = (uint8_t)nd_dec(tmp);
    adif_field(rec, n, "CONT", b->cont, sizeof b->cont);
    if (adif_field(rec, n, "LOTW_QSL_RCVD", tmp, sizeof tmp) && yes(tmp))
        b->qsl |= SBX_QSL_LOTW;
    if (adif_field(rec, n, "QSL_RCVD", tmp, sizeof tmp) && yes(tmp))
        b->qsl |= SBX_QSL_CARD;
    if (adif_field(rec, n, "EQSL_QSL_RCVD", tmp, sizeof tmp) && yes(tmp))
        b->qsl |= SBX_QSL_EQSL;
    return 1;
}

static unsigned long nd_dec(const char *s)
{
    unsigned long v = 0;
    while (*s >= '0' && *s <= '9')
        v = v * 10 + (unsigned long)(*s++ - '0');
    return v;
}

/* The entity, zone and continent @b does not have, from its call: the same
 * rule for a station heard and for a contact in the log, so the two agree.
 * What the record or the caller says goes before what the call says. */
static void place(struct adif_bufs *b)
{
    struct dxcc_info i;
    int known = dxcc_of(b->call, b->grid, &i);

    if (!b->dxcc && known) {
        if (!i.sure) {
            b->may = i;
            return;
        }
        b->dxcc = i.dxcc;
    }
    if (!b->dxcc)
        return;
    if (!known || i.dxcc != b->dxcc)
        dxcc_about(b->dxcc, i.cont, &i.cq);
    if (!b->cqz)
        b->cqz = i.cq;
    if (!b->cont[0])
        memcpy(b->cont, i.cont, sizeof b->cont);
}

static const char *nz(const char *s) { return (s && s[0]) ? s : 0; }

static void fill_contact(sbx_needed_contact *c, const struct adif_bufs *b)
{
    memset(c, 0, sizeof *c);
    c->qso.call = nz(b->call);
    c->qso.band = nz(b->band);
    c->qso.mode = (b->submode[0]) ? b->submode : nz(b->mode);
    c->qso.grid = nz(b->grid);
    c->qso.state = nz(b->state);
    c->qso.iota = nz(b->iota);
    c->qso.pota = nz(b->pota);
    c->qso.sota = nz(b->sota);
    c->qso.vucc = nz(b->vucc);
    c->qso.prop = nz(b->prop);
    c->qso.freq_hz = b->freq_hz;
    c->qso.dxcc = b->dxcc;
    c->qso.cqz = b->cqz;
    c->qso.ituz = b->ituz;
    c->qso.qsl = b->qsl;
    c->qso.date = b->date ? b->date : g_now_date; /* a decode is happening now */
    c->qso.time = b->date ? b->time : g_now_time;
    c->here_known = g_here_known;
    c->here_lat_e6 = g_here_lat;
    c->here_lon_e6 = g_here_lon;
    c->home_known = g_home_known;
    c->home_lat_e6 = g_home_lat;
    c->home_lon_e6 = g_home_lon;
    memcpy(c->cont, b->cont, sizeof c->cont);
}

/* One logged contact into @store. What its call does not tell surely is
 * worked too, but not confirmed: "new" is not said of what may have been
 * worked. An unsure entity counts for the likely one, and for the USA with
 * an American call; a contact of an entity in several zones, without its
 * own, for all of them. */
static void add_all(void *store, struct adif_bufs *b, sbx_needed_contact *c)
{
    uint64_t zones;
    int k;

    place(b);
    fill_contact(c, b);
    sbx_needed_add(store, c);
    c->qso.qsl = 0;
    if (b->may.dxcc) {
        c->qso.dxcc = b->may.dxcc;
        c->qso.cqz = b->may.cq;
        memcpy(c->cont, b->may.cont, sizeof c->cont);
        sbx_needed_add(store, c);
        if (b->may.us && b->may.dxcc != DXCC_USA) {
            c->qso.dxcc = DXCC_USA;
            c->qso.cqz = 0;
            sbx_needed_add(store, c);
        }
    }
    if (!c->qso.cqz && (zones = dxcc_zones(c->qso.dxcc, &k)) && !(g_zones & (1u << k))) {
        g_zones |= (uint8_t)(1u << k);
        c->qso.dxcc = 0;
        c->cont[0] = 0;
        for (c->qso.cqz = 1; c->qso.cqz <= 40; c->qso.cqz++)
            if (zones >> c->qso.cqz & 1)
                sbx_needed_add(store, c);
    }
}

void needed_index_add_qsl(const char *adif, int n, int qsl)
{
    struct adif_bufs b;
    sbx_needed_contact c;
    if (!g_build || !adif_parse(adif, n, &b))
        return;
    b.qsl |= (uint8_t)qsl;
    add_all(g_build, &b, &c);           /* not the screen's yet: no lock */
}

void needed_index_add_adif(const char *adif, int n) { needed_index_add_qsl(adif, n, 0); }

void needed_index_done(void)
{
    void *old = 0;

    if (!g_work || !wr_lock())
        return;
    if (g_build && g_build != g_work) {
        old = g_work;
        g_work = g_build;
    }
    g_build = 0;
    g_indexed = 1;
    changed();
    unlock();
    free_store(old);
}

void needed_after_save(const char *adif, int n)
{
    struct adif_bufs b;
    sbx_needed_contact c;

    if (!needed_is_indexed() || !adif_parse(adif, n, &b))
        return;
    if (!wr_lock())
        return;
    add_all(g_work, &b, &c);
    changed();
    unlock();
}

/* ---------- the path a station was heard on ---------- */

static const char *prop_of_path(int path)
{
    switch (path) {
    case NEEDED_PATH_REPEATER:
        return "RPT";
    case NEEDED_PATH_HOTSPOT:
        return "INTERNET";
    case NEEDED_PATH_SATELLITE:
        return "SAT";
    default:
        return 0;
    }
}

/* build the scratch contact for a candidate (a decode/spot/heard station) */
static void cand_contact(sbx_needed_contact *c, struct adif_bufs *b,
                         const char *call, const char *band, const char *mode,
                         const char *submode, int path, const struct needed_extra *ex)
{
    memset(b, 0, sizeof *b);
    if (call)
        nd_copy(b->call, call, sizeof b->call);
    if (band)
        nd_copy(b->band, band, sizeof b->band);
    if (mode)
        nd_copy(b->mode, mode, sizeof b->mode);
    if (submode)
        nd_copy(b->submode, submode, sizeof b->submode);
    if (ex) {
        if (ex->grid)
            nd_copy(b->grid, ex->grid, sizeof b->grid);
        if (ex->state)
            nd_copy(b->state, ex->state, sizeof b->state);
        if (ex->iota)
            nd_copy(b->iota, ex->iota, sizeof b->iota);
        if (ex->park)
            nd_copy(b->pota, ex->park, sizeof b->pota);
        if (ex->summit)
            nd_copy(b->sota, ex->summit, sizeof b->sota);
        b->dxcc = ex->dxcc;
    }
    {
        const char *p = prop_of_path(path);
        if (p)
            nd_copy(b->prop, p, sizeof b->prop);
    }
    place(b);
    fill_contact(c, b);
}

static void nd_copy(char *d, const char *s, int cap)
{
    int i = 0;
    for (; s[i] && i < cap - 1; i++)
        d[i] = s[i];
    d[i] = 0;
}

/* ---------- flag -> letter, shape, colour ---------- */

/* the base letter for an award index (see needed.h): E Z S G I X P T C */
static char award_letter(uint32_t a)
{
    if (a <= SBX_NA_DXCC_5BAND)
        return 'E';
    if (a <= SBX_NA_WAS_5BAND)
        return 'S';
    if (a == SBX_NA_VUCC || a == SBX_NA_FFMA)
        return 'G';
    if (a >= SBX_NA_WAC_PHONE && a <= SBX_NA_WAC_SAT)
        return 'Z';
    if (a == SBX_NA_WAZ)
        return 'Z';
    if (a == SBX_NA_WPX)
        return 'X';
    if (a == SBX_NA_IOTA)
        return 'I';
    if (a == SBX_NA_USACA)
        return 'C';
    if (a == SBX_NA_POTA_HUNTER || a == SBX_NA_POTA_ACTIVATOR || a == SBX_NA_WWFF)
        return 'P';
    if (a == SBX_NA_SOTA_CHASER || a == SBX_NA_SOTA_ACTIVATOR)
        return 'T';
    return '?';
}

/* which family a flag belongs to, so we can read the right status for the
 * band/mode suffix: 0 none, 1 DXCC (entity), 2 WAS (state) */
static int bm_family_of_flag(uint32_t flag)
{
    if (flag == SBX_FLAG_NEW_ENTITY_BM)
        return 1;
    if (flag == SBX_FLAG_NEW_STATE_BM)
        return 2;
    return 0;
}

/* the highest "new on band/mode" status among the on-awards of a family:
 * 2 band, 3 mode, 4 both; 0 none. */
static int bm_suffix_status(sbx_needed_contact *c, int family)
{
    uint32_t a;
    int best = 0;
    for (a = 0; a < SBX_NA_COUNT; a++) {
        if (!(g_mask & (1u << a)))
            continue;
        int fam = (a <= SBX_NA_DXCC_5BAND) ? 1 : (a <= SBX_NA_WAS_5BAND) ? 2 : 0;
        if (fam != family)
            continue;
        int st = sbx_needed_status(g_work, c, a);
        if (st == SBX_STATUS_NEW_ON_BAND_AND_MODE)
            return 4;
        if (st == SBX_STATUS_NEW_ON_BAND && best < 2)
            best = 2;
        else if (st == SBX_STATUS_NEW_ON_MODE && best < 3)
            best = 3;
    }
    return best;
}

/* the highest-priority "does not count" reason among the on-awards (for the
 * "-" mark); 0 when at least one on-award would count. */
static int top_reason(sbx_needed_contact *c)
{
    /* the order reasons are shown in: path first, then mode/band, then the
     * rest. A station that counts for any on-award gets no "-", nor does one
     * whose entity or state is only not known (render). */
    static const int order[] = {SBX_REASON_VIA_REPEATER, SBX_REASON_VIA_LINK,
                                SBX_REASON_DV_IS_PHONE, SBX_REASON_SIXTY_METERS,
                                SBX_REASON_SAT_ONLY, SBX_REASON_HF,
                                SBX_REASON_CROSS_BAND, SBX_REASON_CROSS_MODE,
                                SBX_REASON_SHIP_OR_AIRCRAFT, SBX_REASON_MODE_NOT_IN_AWARD,
                                SBX_REASON_BAND_NOT_IN_AWARD, SBX_REASON_OUTSIDE_LOCATION,
                                SBX_REASON_STATE_NOT_KNOWN, SBX_REASON_NOT_THIS_UNIT};
    uint32_t a;
    int seen[32];
    int any_counts = 0;
    unsigned i;
    memset(seen, 0, sizeof seen);
    for (a = 0; a < SBX_NA_COUNT; a++) {
        if (!(g_mask & (1u << a)))
            continue;
        int r = sbx_needed_classify(c, a, 0);
        if (r == SBX_REASON_NONE)
            any_counts = 1;
        else if (r >= 0 && r < 32)
            seen[r] = 1;
    }
    if (any_counts)
        return SBX_REASON_NONE; /* worked/confirmed already: a blank, not a "-" */
    for (i = 0; i < sizeof order / sizeof order[0]; i++)
        if (seen[order[i]])
            return order[i];
    return SBX_REASON_NONE;
}

static void render(struct needed_result *o, sbx_needed_contact *c,
                   const struct needed_extra *ex)
{
    uint32_t f = o->flag;
    o->letter[0] = 0;
    o->shape = NEEDED_SHAPE_NONE;
    o->colour = NEEDED_COL_NONE;
    o->reason = 0;
    switch (f) {
    case SBX_FLAG_NEW_ENTITY:
        o->letter[0] = 'E';
        o->letter[1] = 0;
        o->shape = NEEDED_SHAPE_SOLID;
        o->colour = NEEDED_COL_ORANGE;
        break;
    case SBX_FLAG_NEW_ZONE:
        o->letter[0] = 'Z';
        o->letter[1] = 0;
        o->shape = NEEDED_SHAPE_SOLID;
        o->colour = NEEDED_COL_ORANGE;
        break;
    case SBX_FLAG_NEW_STATE:
        o->letter[0] = 'S';
        o->letter[1] = 0;
        o->shape = NEEDED_SHAPE_SOLID;
        o->colour = NEEDED_COL_SKY;
        break;
    case SBX_FLAG_NEW_ENTITY_BM:
    case SBX_FLAG_NEW_STATE_BM: {
        int st = bm_suffix_status(c, bm_family_of_flag(f));
        int w = 0;
        o->letter[w++] = (f == SBX_FLAG_NEW_ENTITY_BM) ? 'E' : 'S';
        if (st == 2 || st == 4)
            o->letter[w++] = 'b';
        if (st == 3 || st == 4)
            o->letter[w++] = 'm';
        o->letter[w] = 0;
        o->shape = NEEDED_SHAPE_HOLLOW;
        o->colour = (f == SBX_FLAG_NEW_ENTITY_BM) ? NEEDED_COL_ORANGE : NEEDED_COL_SKY;
        break;
    }
    case SBX_FLAG_NEW_GRID:
        o->letter[0] = 'G';
        o->letter[1] = 0;
        o->shape = NEEDED_SHAPE_SOLID;
        o->colour = NEEDED_COL_YELLOW;
        break;
    case SBX_FLAG_NEW_IOTA:
        o->letter[0] = 'I';
        o->letter[1] = 0;
        o->shape = NEEDED_SHAPE_SOLID;
        o->colour = NEEDED_COL_ORANGE;
        break;
    case SBX_FLAG_NEW_REFERENCE:
        o->letter[0] = (ex && ex->summit && ex->summit[0] && !(ex->park && ex->park[0])) ? 'T' : 'P';
        o->letter[1] = 0;
        o->shape = NEEDED_SHAPE_SOLID;
        o->colour = NEEDED_COL_YELLOW;
        break;
    case SBX_FLAG_NEW_PREFIX:
        o->letter[0] = 'X';
        o->letter[1] = 0;
        o->shape = NEEDED_SHAPE_SOLID;
        o->colour = NEEDED_COL_ORANGE;
        break;
    case SBX_FLAG_MAYBE_STATE:
        o->letter[0] = 'S';
        o->letter[1] = '?';
        o->letter[2] = 0;
        o->shape = NEEDED_SHAPE_HOLLOW;
        o->colour = NEEDED_COL_GREY;
        break;
    case NEEDED_FLAG_MAYBE_ENTITY:
        o->letter[0] = 'E';
        o->letter[1] = '?';
        o->letter[2] = 0;
        o->shape = NEEDED_SHAPE_HOLLOW;
        o->colour = NEEDED_COL_GREY;
        break;
    case SBX_FLAG_WORKED_NOT_CONFIRMED:
        o->letter[0] = '?';
        o->letter[1] = 0;
        o->shape = NEEDED_SHAPE_DOTTED;
        o->colour = NEEDED_COL_GREY;
        break;
    case SBX_FLAG_WANTED_CALL:
        o->letter[0] = 'W';
        o->letter[1] = 0;
        o->shape = NEEDED_SHAPE_SOLID;
        o->colour = NEEDED_COL_YELLOW;
        break;
    default: {
        int r = top_reason(c);
        o->reason = r;
        if (r != SBX_REASON_NONE && r != SBX_REASON_NOT_THIS_UNIT && r != SBX_REASON_STATE_NOT_KNOWN) {
            o->letter[0] = '-';
            o->letter[1] = 0;
            o->shape = NEEDED_SHAPE_NONE;
            o->colour = NEEDED_COL_GREY;
        }
        break;
    }
    }
}

/* DXCC, WAC and WAZ */
#define ENTITY_MASK (((2u << SBX_NA_DXCC_5BAND) - 1u) | (1u << SBX_NA_WAZ) | \
                     ((2u << SBX_NA_WAC_SAT) - (1u << SBX_NA_WAC_PHONE)))

/* locked, on and indexed */
static void answer(const char *call, const char *band, const char *mode,
                   const char *submode, int path, const struct needed_extra *extra,
                   struct needed_result *out)
{
    sbx_needed_contact c;
    struct adif_bufs b;
    uint32_t flag = 0, more = 0, maybe = 0;
    cand_contact(&c, &b, call, band, mode, submode, path, extra);
    {
        int sure = (extra && extra->state_sure) || !(extra && extra->state && extra->state[0]);
        const char *maybe_states = (extra && !extra->state_sure) ? extra->maybe_states : 0;
        int wanted = (extra && extra->wanted) ? 1 : 0;
        if (sbx_needed_evaluate(g_work, &c, g_mask, sure, maybe_states, wanted, &flag, &more, &maybe) != 0)
            return;
    }
    /* the call tells only the likely entity: a guess, after all that is sure */
    if (b.may.dxcc && (flag == SBX_FLAG_NONE || flag == SBX_FLAG_WORKED_NOT_CONFIRMED)) {
        sbx_needed_contact g = c;
        uint32_t f = 0, m, y;

        g.qso.dxcc = b.may.dxcc;
        g.qso.cqz = b.may.cq;
        memcpy(g.cont, b.may.cont, sizeof g.cont);
        if (!sbx_needed_evaluate(g_work, &g, g_mask & ENTITY_MASK, 1, 0, 0, &f, &m, &y) &&
            (f == SBX_FLAG_NEW_ENTITY || f == SBX_FLAG_NEW_ZONE)) {
            flag = NEEDED_FLAG_MAYBE_ENTITY;
            more = maybe = 0;
        }
    }
    out->on = 1;
    out->flag = flag;
    out->more = more;
    out->maybe = maybe;
    render(out, &c, extra);
}

void needed_flag(const char *call, const char *band, const char *mode,
                 const char *submode, int path, const struct needed_extra *extra,
                 struct needed_result *out)
{
    memset(out, 0, sizeof *out);
    if (!nz(call) || !nz(band) || !rd_lock())
        return; /* no amateur band, off or not indexed: on=0, letter empty */
    answer(call, band, mode, submode, path, extra, out);
    unlock();
}

/* ---------- words for a touched row / the entry card ---------- */

/* English (0) and Japanese (1) text for a reason code (SBX_REASON_*), in
 * our own words -- keyed off the stable numbers, not copied from anywhere.
 * Index == the reason code. */
static const char *const reason_en[] = {
    "counts",
    "via a repeater: counts for nothing",
    "via a hotspot or link: counts for nothing",
    "digital voice counts as Phone, not Digital",
    "60 m: no ARRL award counts 60 m",
    "satellite: counts only for the Satellite award",
    "on HF: this award starts at 6 m",
    "band not in this award",
    "before the award's first day",
    "after the award's last day",
    "confirmation not accepted by this award",
    "outside the award's distance circle",
    "a ship or aircraft station",
    "a cross-band contact",
    "a cross-mode contact",
    "state not known",
    "not this award's unit",
    "mode not in this award",
    "not a usable contact",
};
static const char *const reason_ja[] = {
    "\xe6\x9c\x89\xe5\x8a\xb9",                                                                 /* 有効 */
    "\xe4\xb8\xad\xe7\xb6\x99\xe5\x99\xa8\xe7\xb5\x8c\xe7\x94\xb1\xef\xbc\x9a\xe7\x84\xa1\xe5\x8a\xb9", /* 中継器経由：無効 */
    "\xe3\x83\x9b\xe3\x83\x83\xe3\x83\x88\xe3\x82\xb9\xe3\x83\x9d\xe3\x83\x83\xe3\x83\x88\xe7\xb5\x8c\xe7\x94\xb1\xef\xbc\x9a\xe7\x84\xa1\xe5\x8a\xb9", /* ホットスポット経由：無効 */
    "\xe3\x83\x87\xe3\x82\xb8\xe3\x82\xbf\xe3\x83\xab\xe9\x9f\xb3\xe5\xa3\xb0\xe3\x81\xaf\xe9\x9b\xbb\xe8\xa9\xb1\xe6\x89\xb1\xe3\x81\x84", /* デジタル音声は電話扱い */
    "60m\xef\xbc\x9a\xe8\xb3\x9e\xe3\x81\xab\xe7\x84\xa1\xe5\x8a\xb9",                           /* 60m：賞に無効 */
    "\xe8\xa1\x9b\xe6\x98\x9f\xef\xbc\x9a\xe8\xa1\x9b\xe6\x98\x9f\xe8\xb3\x9e\xe3\x81\xae\xe3\x81\xbf", /* 衛星：衛星賞のみ */
    "HF\xef\xbc\x9a\xe3\x81\x93\xe3\x81\xae\xe8\xb3\x9e\xe3\x81\xaf" "6m\xe4\xbb\xa5\xe4\xb8\x8a", /* HF：この賞は6m以上 */
    "\xe3\x81\x93\xe3\x81\xae\xe8\xb3\x9e\xe3\x81\xab\xe3\x81\xaa\xe3\x81\x84\xe3\x83\x90\xe3\x83\xb3\xe3\x83\x89", /* この賞にないバンド */
    "\xe8\xb3\x9e\xe3\x81\xae\xe9\x96\x8b\xe5\xa7\x8b\xe6\x97\xa5\xe3\x81\xae\xe5\x89\x8d",       /* 賞の開始日の前 */
    "\xe8\xb3\x9e\xe3\x81\xae\xe7\xb5\x82\xe4\xba\x86\xe6\x97\xa5\xe3\x81\xae\xe5\xbe\x8c",       /* 賞の終了日の後 */
    "\xe3\x81\x93\xe3\x81\xae\xe8\xb3\x9e\xe3\x81\xaf\xe3\x81\x93\xe3\x81\xae\xe7\xa2\xba\xe8\xaa\x8d\xe3\x82\x92\xe8\xaa\x8d\xe3\x82\x81\xe3\x81\xaa\xe3\x81\x84", /* この賞はこの確認を認めない */
    "\xe8\xb3\x9e\xe3\x81\xae\xe8\xb7\x9d\xe9\x9b\xa2\xe5\x9c\x8f\xe5\xa4\x96",                   /* 賞の距離圏外 */
    "\xe8\x88\xb9\xe8\x88\xb6\xe3\x81\xbe\xe3\x81\x9f\xe3\x81\xaf\xe8\x88\xaa\xe7\xa9\xba\xe5\xb1\x80", /* 船舶または航空局 */
    "\xe3\x82\xaf\xe3\x83\xad\xe3\x82\xb9\xe3\x83\x90\xe3\x83\xb3\xe3\x83\x89\xe4\xba\xa4\xe4\xbf\xa1", /* クロスバンド交信 */
    "\xe3\x82\xaf\xe3\x83\xad\xe3\x82\xb9\xe3\x83\xa2\xe3\x83\xbc\xe3\x83\x89\xe4\xba\xa4\xe4\xbf\xa1", /* クロスモード交信 */
    "\xe5\xb7\x9e\xe4\xb8\x8d\xe6\x98\x8e",                                                     /* 州不明 */
    "\xe3\x81\x93\xe3\x81\xae\xe8\xb3\x9e\xe3\x81\xae\xe5\xaf\xbe\xe8\xb1\xa1\xe5\xa4\x96",       /* この賞の対象外 */
    "\xe3\x81\x93\xe3\x81\xae\xe8\xb3\x9e\xe3\x81\xab\xe3\x81\xaa\xe3\x81\x84\xe3\x83\xa2\xe3\x83\xbc\xe3\x83\x89", /* この賞にないモード */
    "\xe4\xbd\xbf\xe3\x81\x88\xe3\x81\xaa\xe3\x81\x84\xe4\xba\xa4\xe4\xbf\xa1",                   /* 使えない交信 */
};

/* status phrases, index == SBX_STATUS_* */
static const char *const status_en[] = {
    "", /* does not count: the reason is used instead */
    "new one", "new on this band", "new on this mode", "new on band and mode",
    "worked, not confirmed", "confirmed",
};
static const char *const status_ja[] = {
    "",
    "\xe6\x96\xb0\xe8\xa6\x8f",                                   /* 新規 */
    "\xe3\x81\x93\xe3\x81\xae\xe3\x83\x90\xe3\x83\xb3\xe3\x83\x89\xe3\x81\xa7\xe6\x96\xb0\xe8\xa6\x8f", /* このバンドで新規 */
    "\xe3\x81\x93\xe3\x81\xae\xe3\x83\xa2\xe3\x83\xbc\xe3\x83\x89\xe3\x81\xa7\xe6\x96\xb0\xe8\xa6\x8f", /* このモードで新規 */
    "\xe3\x83\x90\xe3\x83\xb3\xe3\x83\x89\xe3\x81\xa8\xe3\x83\xa2\xe3\x83\xbc\xe3\x83\x89\xe3\x81\xa7\xe6\x96\xb0\xe8\xa6\x8f", /* バンドとモードで新規 */
    "\xe4\xba\xa4\xe4\xbf\xa1\xe6\xb8\x88\xe3\x80\x81\xe6\x9c\xaa\xe7\xa2\xba\xe8\xaa\x8d",       /* 交信済、未確認 */
    "\xe7\xa2\xba\xe8\xaa\x8d\xe6\xb8\x88",                       /* 確認済 */
};

/* award names, index == SBX_NA_* */
static const char *const award_name_en[] = {
    "DXCC Mixed", "DXCC CW", "DXCC Phone", "DXCC Digital", "DXCC Satellite",
    "DXCC Challenge", "DXCC 5-Band", "WAS Mixed", "WAS CW", "WAS Phone",
    "WAS Digital", "WAS RTTY", "WAS Satellite", "WAS Triple Play", "WAS America 250",
    "WAS 5-Band", "VUCC", "Fred Fish Memorial", "WAC Phone", "WAC CW",
    "WAC Digital", "WAC Image", "WAC Satellite", "WAZ", "WPX",
    "IOTA", "USA-CA", "POTA Hunter", "POTA Activator", "SOTA Chaser",
    "SOTA Activator", "WWFF",
};
static const char *const award_key_tab[] = {
    "DXCC-MIXED", "DXCC-CW", "DXCC-PHONE", "DXCC-DIGITAL", "DXCC-SAT",
    "DXCC-CHALLENGE", "DXCC-5BAND", "WAS-MIXED", "WAS-CW", "WAS-PHONE",
    "WAS-DIGITAL", "WAS-RTTY", "WAS-SAT", "WAS-TRIPLEPLAY", "WAS-AMERICA250",
    "WAS-5BAND", "VUCC", "FFMA", "WAC-PHONE", "WAC-CW",
    "WAC-DIGITAL", "WAC-IMAGE", "WAC-SAT", "WAZ", "WPX",
    "IOTA", "USACA", "POTA-HUNTER", "POTA-ACTIVATOR", "SOTA-CHASER",
    "SOTA-ACTIVATOR", "WWFF",
};

const char *needed_award_key(uint32_t a)
{
    return (a < SBX_NA_COUNT) ? award_key_tab[a] : 0;
}
const char *needed_award_name(uint32_t a, int lang)
{
    (void)lang; /* on-screen names stay in English (call signs, award names) */
    return (a < SBX_NA_COUNT) ? award_name_en[a] : 0;
}
int needed_award_checked(uint32_t a) { return sbx_needed_award_checked(a); }

/* append @s to @out (cap), keeping it NUL-terminated; returns the new length */
static int app(char *out, int w, uint32_t cap, const char *s)
{
    while (*s && (uint32_t)w < cap - 1)
        out[w++] = *s++;
    out[w] = 0;
    return w;
}
static int app_u(char *out, int w, uint32_t cap, uint32_t v)
{
    char t[12];
    int k = 0;
    if (v == 0)
        t[k++] = '0';
    while (v) {
        t[k++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (k > 0 && (uint32_t)w < cap - 1)
        out[w++] = t[--k];
    out[w] = 0;
    return w;
}

static const char *reason_str(int r, int lang)
{
    if (r < 0 || r > SBX_REASON_BAD_CONTACT)
        r = 0;
    return lang ? reason_ja[r] : reason_en[r];
}
static const char *status_str(int st, int lang)
{
    if (st < 0 || st > SBX_STATUS_CONFIRMED)
        st = 0;
    return lang ? status_ja[st] : status_en[st];
}

int needed_detail_text(const char *call, const char *band, const char *mode,
                       const char *submode, int path, const struct needed_extra *extra,
                       int lang, char *out, uint32_t cap)
{
    sbx_needed_contact c;
    struct adif_bufs b;
    uint32_t a;
    int lines = 0, w = 0;
    if (cap)
        out[0] = 0;
    if (cap < 2 || !rd_lock())
        return 0;
    cand_contact(&c, &b, call, band, mode, submode, path, extra);
    for (a = 0; a < SBX_NA_COUNT; a++) {
        char lead[3];
        if (!(g_mask & (1u << a)))
            continue;
        lead[0] = award_letter(a);
        lead[1] = ' ';
        lead[2] = 0;
        w = app(out, w, cap, lead);
        w = app(out, w, cap, needed_award_name(a, lang));
        w = app(out, w, cap, ": ");
        int r = sbx_needed_classify(&c, a, 0);
        if (r == SBX_REASON_NOT_THIS_UNIT && !c.qso.dxcc && (1u << a) & ENTITY_MASK) {
            w = app(out, w, cap, lang ? "\xe5\x91\xbc\xe5\x87\xba\xe7\xac\xa6\xe5\x8f\xb7\xe3\x81\xa0\xe3\x81\x91\xe3\x81\xa7\xe3\x81\xaf\xe4\xb8\x8d\xe6\x98\x8e" /* 呼出符号だけでは不明 */
                                      : "the call alone does not tell");
        } else if (r != SBX_REASON_NONE) {
            w = app(out, w, cap, reason_str(r, lang));
        } else {
            int st = sbx_needed_status(g_work, &c, a);
            w = app(out, w, cap, status_str(st, lang));
        }
        w = app(out, w, cap, "\n");
        lines++;
    }
    unlock();
    return lines;
}

int needed_line(const char *call, const char *band, const char *mode,
                    const char *submode, int path, const struct needed_extra *extra,
                    int lang, char *out, uint32_t cap)
{
    struct needed_result rz;
    int w = 0;
    if (cap)
        out[0] = 0;
    needed_flag(call, band, mode, submode, path, extra, &rz);
    if (!rz.on || cap < 2)
        return 0;
    if (rz.flag == SBX_FLAG_NONE) {
        if (rz.reason)
            w = app(out, w, cap, reason_str(rz.reason, lang));
        else
            w = app(out, w, cap, lang ? "\xe4\xba\xa4\xe4\xbf\xa1\xe6\xb8\x88" /* 交信済 */ : "worked before");
        return w;
    }
    /* a short phrase from the flag, plus "(+N more)" */
    switch (rz.flag) {
    case SBX_FLAG_NEW_ENTITY:
        w = app(out, w, cap, lang ? "\xe6\x96\xb0\xe8\xa6\x8f\xe3\x82\xa8\xe3\x83\xb3\xe3\x83\x86\xe3\x82\xa3\xe3\x83\x86\xe3\x82\xa3" /* 新規エンティティ */ : "new entity");
        break;
    case SBX_FLAG_NEW_ZONE:
        w = app(out, w, cap, lang ? "\xe6\x96\xb0\xe8\xa6\x8f\xe3\x82\xbe\xe3\x83\xbc\xe3\x83\xb3" /* 新規ゾーン */ : "new zone/continent");
        break;
    case SBX_FLAG_NEW_STATE:
        w = app(out, w, cap, lang ? "\xe6\x96\xb0\xe8\xa6\x8f\xe5\xb7\x9e" /* 新規州 */ : "new state");
        break;
    case SBX_FLAG_NEW_ENTITY_BM:
    case SBX_FLAG_NEW_STATE_BM:
        w = app(out, w, cap, status_str(SBX_STATUS_NEW_ON_BAND_AND_MODE, lang));
        break;
    case SBX_FLAG_NEW_GRID:
        w = app(out, w, cap, lang ? "\xe6\x96\xb0\xe8\xa6\x8f\xe3\x82\xb0\xe3\x83\xaa\xe3\x83\x83\xe3\x83\x89" /* 新規グリッド */ : "new grid");
        break;
    case SBX_FLAG_NEW_IOTA:
        w = app(out, w, cap, lang ? "\xe6\x96\xb0\xe8\xa6\x8f\xe5\xb3\xb6" /* 新規島 */ : "new island (IOTA)");
        break;
    case SBX_FLAG_NEW_REFERENCE:
        w = app(out, w, cap, lang ? "\xe6\x96\xb0\xe8\xa6\x8f\xe5\x8f\x82\xe7\x85\xa7" /* 新規参照 */ : "new park/summit");
        break;
    case SBX_FLAG_NEW_PREFIX:
        w = app(out, w, cap, lang ? "\xe6\x96\xb0\xe8\xa6\x8f\xe3\x83\x97\xe3\x83\xaa\xe3\x83\x95\xe3\x82\xa3\xe3\x83\x83\xe3\x82\xaf\xe3\x82\xb9" /* 新規プリフィックス */ : "new prefix");
        break;
    case SBX_FLAG_MAYBE_STATE:
        w = app(out, w, cap, lang ? "\xe6\x96\xb0\xe8\xa6\x8f\xe5\xb7\x9e\xe3\x81\x8b\xe3\x82\x82" /* 新規州かも */ : "maybe a new state");
        break;
    case NEEDED_FLAG_MAYBE_ENTITY:
        w = app(out, w, cap, lang ? "\xe6\x96\xb0\xe8\xa6\x8f\xe3\x82\xa8\xe3\x83\xb3\xe3\x83\x86\xe3\x82\xa3\xe3\x83\x86\xe3\x82\xa3\xe3\x81\x8b\xe3\x82\x82" /* 新規エンティティかも */ : "maybe a new entity");
        break;
    case SBX_FLAG_WORKED_NOT_CONFIRMED:
        w = app(out, w, cap, status_str(SBX_STATUS_WORKED_NOT_CONFIRMED, lang));
        break;
    case SBX_FLAG_WANTED_CALL:
        w = app(out, w, cap, lang ? "\xe6\x8e\xa2\xe3\x81\x97\xe3\x81\xa6\xe3\x81\x84\xe3\x82\x8b\xe5\xb1\x80" /* 探している局 */ : "a wanted call");
        break;
    default:
        break;
    }
    if (rz.more) {
        w = app(out, w, cap, " (+");
        w = app_u(out, w, cap, rz.more);
        w = app(out, w, cap, lang ? "\xe4\xbb\xb6)" /* 件) */ : " more)");
    }
    return w;
}

/* ---------- the alert sound ---------- */

#define NEEDED_SOUND_N 16
#define NEEDED_SOUND_GAP_MS (10u * 60u * 1000u) /* ten minutes */
static struct {
    char call[12];
    uint32_t at;
    int used;
} s_recent[NEEDED_SOUND_N];

static int recently_sounded(const char *call, uint32_t now_ms)
{
    int i;
    for (i = 0; i < NEEDED_SOUND_N; i++) {
        if (s_recent[i].used && strcmp(s_recent[i].call, call) == 0) {
            if ((uint32_t)(now_ms - s_recent[i].at) < NEEDED_SOUND_GAP_MS)
                return 1;
            s_recent[i].used = 0; /* older than the gap: free it */
        }
    }
    return 0;
}

/* a string into both hashes, its end too (FNV-1a and a second multiplier) */
static void mix(struct memo *k, const char *s)
{
    do {
        uint8_t ch = s ? (uint8_t)*s : 0;
        k->h1 = (k->h1 ^ ch) * 16777619u;
        k->h2 = (k->h2 + ch + 1u) * 2654435761u;
        k->h2 ^= k->h2 >> 15;
    } while (s && *s++);
}

int needed_mark(const char *call, const char *band, const char *mode,
                const char *submode, int path, const struct needed_extra *extra,
                char *out, uint32_t cap)
{
    struct memo k = { 2166136261u, 1u, "" };
    int w = 0, i = MEMO_N;
    if (!out || cap == 0)
        return 0;
    out[0] = 0;
    if (!nz(call) || !nz(band) || !g_indexed)
        return 0;
    mix(&k, call);
    mix(&k, band);
    mix(&k, mode);
    mix(&k, submode);
    if (extra) {
        mix(&k, extra->grid);
        mix(&k, extra->state);
        mix(&k, extra->maybe_states);
        mix(&k, extra->park);
        mix(&k, extra->summit);
        mix(&k, extra->iota);
        k.h1 ^= (uint32_t)extra->dxcc << 8 | (uint32_t)(extra->state_sure != 0) << 1 | (uint32_t)(extra->wanted != 0);
    }
    k.h1 = (k.h1 ^ (uint32_t)path << 28) * 16777619u;
    if (!rd_lock())
        return 0;
    if (g_memo)
        for (i = 0; i < MEMO_N && (g_memo[i].h1 != k.h1 || g_memo[i].h2 != k.h2); i++)
            ;
    if (i < MEMO_N) {
        k = g_memo[i];
    } else {
        struct needed_result rz;
        memset(&rz, 0, sizeof rz);
        answer(call, band, mode, submode, path, extra, &rz);
        memcpy(k.letter, rz.letter, sizeof k.letter);
        if (g_memo)
            g_memo[g_memo_at++ % MEMO_N] = k;
    }
    unlock();
    if (!k.letter[0])
        return 0;
    w = app(out, w, cap, k.letter);
    w = app(out, w, cap, " ");
    return w;
}

static void remember_sound(const char *call, uint32_t now_ms)
{
    int i, oldest = 0;
    uint32_t oa = 0;
    for (i = 0; i < NEEDED_SOUND_N; i++) {
        if (!s_recent[i].used) {
            oldest = i;
            goto put;
        }
        if ((uint32_t)(now_ms - s_recent[i].at) >= oa) {
            oa = (uint32_t)(now_ms - s_recent[i].at);
            oldest = i;
        }
    }
put:
    nd_copy(s_recent[oldest].call, call, sizeof s_recent[oldest].call);
    s_recent[oldest].at = now_ms;
    s_recent[oldest].used = 1;
}

int needed_sound(int on, uint32_t flag, const char *call, int tx_active, uint32_t now_ms)
{
    int kind;
    if (!on || tx_active || !call || !call[0])
        return NEEDED_SOUND_NONE;
    switch (flag) {
    case SBX_FLAG_NEW_ENTITY:
    case SBX_FLAG_NEW_ZONE:
    case SBX_FLAG_NEW_STATE:
    case SBX_FLAG_NEW_GRID:
    case SBX_FLAG_NEW_IOTA:
    case SBX_FLAG_NEW_REFERENCE:
    case SBX_FLAG_NEW_PREFIX:
        kind = NEEDED_SOUND_NEW;
        break;
    case SBX_FLAG_NEW_ENTITY_BM:
    case SBX_FLAG_NEW_STATE_BM:
        kind = NEEDED_SOUND_BM;
        break;
    default:
        return NEEDED_SOUND_NONE; /* a guess, worked-not-confirmed, wanted, none */
    }
    if (recently_sounded(call, now_ms))
        return NEEDED_SOUND_NONE;
    remember_sound(call, now_ms);
    return kind;
}

/* ---------- AWARDS.TXT ---------- */

uint32_t needed_awards_load(const uint8_t *text, uint32_t len)
{
    return sbx_needed_read_awards(text, len);
}

/* the families, in file order, with the award indices under each */
struct fam {
    const char *kw;
    const uint8_t idx[9];
    int n;
};
static const struct fam FAMS[] = {
    {"DXCC", {0, 1, 2, 3, 4, 5, 6, 0, 0}, 7},
    {"WAS", {7, 8, 9, 10, 11, 12, 13, 14, 15}, 9},
    {"VUCC", {16, 0, 0, 0, 0, 0, 0, 0, 0}, 1},
    {"FFMA", {17, 0, 0, 0, 0, 0, 0, 0, 0}, 1},
    {"WAC", {18, 19, 20, 21, 22, 0, 0, 0, 0}, 5},
    {"WAZ", {23, 0, 0, 0, 0, 0, 0, 0, 0}, 1},
    {"WPX", {24, 0, 0, 0, 0, 0, 0, 0, 0}, 1},
    {"IOTA", {25, 0, 0, 0, 0, 0, 0, 0, 0}, 1},
    {"USACA", {26, 0, 0, 0, 0, 0, 0, 0, 0}, 1},
    {"POTA", {27, 28, 0, 0, 0, 0, 0, 0, 0}, 2},
    {"SOTA", {29, 30, 0, 0, 0, 0, 0, 0, 0}, 2},
    {"WWFF", {31, 0, 0, 0, 0, 0, 0, 0, 0}, 1},
};

/* the variant keyword of an award within its family (the part after '-',
 * or the key itself for a single-variant family) */
static const char *variant_kw(uint32_t a)
{
    const char *k = award_key_tab[a];
    const char *dash = strchr(k, '-');
    return dash ? dash + 1 : k;
}

int needed_awards_save(uint32_t mask, char *out, uint32_t cap)
{
    unsigned fi;
    int w = 0;
    if (cap < 2)
        return -1;
    out[0] = 0;
    w = app(out, w, cap, "# ShackBox awards I am working on (AWARDS.TXT)\n");
    for (fi = 0; fi < sizeof FAMS / sizeof FAMS[0]; fi++) {
        const struct fam *f = &FAMS[fi];
        int i, on_count = 0;
        for (i = 0; i < f->n; i++)
            if (mask & (1u << f->idx[i]))
                on_count++;
        if (on_count == 0)
            continue; /* leave the family out (off) */
        w = app(out, w, cap, f->kw);
        w = app(out, w, cap, " ON");
        if (on_count < f->n) {
            for (i = 0; i < f->n; i++)
                if (mask & (1u << f->idx[i])) {
                    w = app(out, w, cap, " ");
                    w = app(out, w, cap, variant_kw(f->idx[i]));
                }
        }
        w = app(out, w, cap, "\n");
        if ((uint32_t)w >= cap - 1)
            return -1;
    }
    return w;
}

#else /* !NEEDED_BUILD : stubs so a build without it still links */

int needed_set_on(int on, uint32_t m) { (void)on; (void)m; return 0; }
int needed_is_on(void) { return 0; }
int needed_is_indexed(void) { return 0; }
void needed_set_awards(uint32_t m) { (void)m; }
uint32_t needed_awards_mask(void) { return 0; }
void needed_set_home(int k, int32_t a, int32_t b) { (void)k; (void)a; (void)b; }
void needed_set_here(int k, int32_t a, int32_t b) { (void)k; (void)a; (void)b; }
void needed_set_now(uint32_t d, uint32_t t) { (void)d; (void)t; }
void needed_flag(const char *call, const char *band, const char *mode, const char *sm,
                 int path, const struct needed_extra *ex, struct needed_result *out)
{ (void)call; (void)band; (void)mode; (void)sm; (void)path; (void)ex; memset(out, 0, sizeof *out); }
int needed_detail_text(const char *c, const char *b, const char *m, const char *s,
                       int p, const struct needed_extra *e, int l, char *o, uint32_t cap)
{ (void)c; (void)b; (void)m; (void)s; (void)p; (void)e; (void)l; if (cap) o[0] = 0; return 0; }
int needed_line(const char *c, const char *b, const char *m, const char *s,
                    int p, const struct needed_extra *e, int l, char *o, uint32_t cap)
{ (void)c; (void)b; (void)m; (void)s; (void)p; (void)e; (void)l; if (cap) o[0] = 0; return 0; }
int needed_mark(const char *c, const char *b, const char *m, const char *s,
                int p, const struct needed_extra *e, char *o, uint32_t cap)
{ (void)c; (void)b; (void)m; (void)s; (void)p; (void)e; if (cap) o[0] = 0; return 0; }
int needed_sound(int on, uint32_t f, const char *c, int tx, uint32_t t)
{ (void)on; (void)f; (void)c; (void)tx; (void)t; return 0; }
uint32_t needed_awards_load(const uint8_t *t, uint32_t n) { (void)t; (void)n; return 0; }
int needed_awards_save(uint32_t m, char *o, uint32_t cap) { (void)m; if (cap) o[0] = 0; return -1; }
const char *needed_award_key(uint32_t a) { (void)a; return 0; }
const char *needed_award_name(uint32_t a, int l) { (void)a; (void)l; return 0; }
int needed_award_checked(uint32_t a) { (void)a; return -1; }
int needed_store_load(const uint8_t *b, uint32_t n, uint32_t id) { (void)b; (void)n; (void)id; return 0; }
int needed_store_save(uint8_t *o, uint32_t cap) { (void)o; (void)cap; return -1; }
uint32_t needed_store_max_bytes(void) { return 0; }
void needed_index_begin(uint32_t id) { (void)id; }
void needed_index_add_adif(const char *a, int n) { (void)a; (void)n; }
void needed_index_add_qsl(const char *a, int n, int q) { (void)a; (void)n; (void)q; }
void needed_index_done(void) {}
void needed_after_save(const char *a, int n) { (void)a; (void)n; }
void needed_index_drop(void) {}
uint32_t needed_gen(void) { return 0; }
int needed_store_read(const uint8_t *b, uint32_t n, uint32_t *id, uint32_t *sum) { (void)b; (void)n; (void)id; (void)sum; return 0; }
void needed_store_stamp(uint32_t id, uint32_t sum) { (void)id; (void)sum; }
uint32_t needed_store_full(void) { return 0; }

#endif /* NEEDED_BUILD */
