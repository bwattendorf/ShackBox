/* The one station look-up, the card's side: see stn_card.h */
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "hs_pos.h"
#include "ids.h"
#include "lib.h"
#include "remote.h"
#include "maiden.h"
#include "qso_resolve.h"
#include "sd_paths.h"
#include "shackbox_lookup.h"
#include "stn_card.h"
#include "timeset.h"

#define PART      2048                  /* a file read so much a time: whole sectors */
#define SLOTS     1536                  /* ... LOOKUP.BIN: whole records too (8 of 192 bytes) */
#define LINE      96                    /* a line of STATIONS.CSV or LOOKUP.CSV */
#define ID_TURNS  50                    /* IDS.BIN's answer (ids.c, the same task) is given up on after */
#define STN_BOOK_TAIL (192u * 1024u)    /* the one logbook: its last so much is resolved here */
#define STN_BOOK_IDS  1024              /* ... its id table (12 B each); more ids marks cut */
_Static_assert(SLOTS % SBX_LOOKUP_CACHE_LEN == 0 && SLOTS % 512 == 0, "LOOKUP.BIN: records whole in a part");

/* ------------------------------------------------- questions and answers */

struct slot {
    struct stn_q q;                     /* the key: call, id, id_kind; nothing else in it */
    struct stn_info i;                  /* what is known so far */
    uint32_t used, made;                /* ms: last asked for, last answered */
    uint32_t gen;                       /* which question: 0 the slot is free */
    uint8_t asked;                      /* waiting for the remote task, or under way */
    uint8_t have;                       /* answered whole once: shown until the new answer is whole */
    uint8_t logs, had_logs;
};
static struct slot slots[STN_KEEP];
static struct {                         /* stn_saved()'s: of one question */
    struct stn_q q;
    int n;
    struct sbx_lookup_rec rec[STN_SAVED_N];
} online;
static uint32_t gens;                   /* questions so far */
static uint32_t answered, last_sectors;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* 1: an answer worth asking again soon: something was not ready */
static int unsettled(const struct stn_info *i)
{
    for (int k = 0; k < STN_F_N; k++)
        if (i->st[k] == STN_ST_CHECKING || i->st[k] == STN_ST_NOCARD || i->st[k] == STN_ST_NOMEM)
            return 1;
    return 0;
}

/* 1: the saved records kept are @q's (inside the lock) */
static int saved_of(const struct stn_q *q)
{
    return online.q.id == q->id && online.q.id_kind == q->id_kind && !strcmp(online.q.call, q->call);
}

int stn_ask(const struct stn_q *q, int logs, struct stn_info *out)
{
    struct stn_q key;
    struct slot *s = 0, *old;
    uint32_t now = now_ms(), keep;
    int whole;

    memset(&key, 0, sizeof key);
    stn_norm(q->call, key.call);
    if (q->id && q->id_kind != STN_ID_NONE) {
        key.id = q->id;
        key.id_kind = q->id_kind;
    }
    if (!key.call[0] && !key.id) {
        stn_begin(out, q);
        return 1;                       /* not a station: nothing more to say */
    }
    stn_begin(out, &key);

    taskENTER_CRITICAL();
    old = &slots[0];
    for (int k = 0; k < STN_KEEP; k++) {
        struct slot *t = &slots[k];

        if (t->gen && t->q.id == key.id && t->q.id_kind == key.id_kind && !strcmp(t->q.call, key.call))
            s = t;
        if (!t->gen || (old->gen && now - t->used > now - old->used))
            old = t;
    }
    keep = s && unsettled(&s->i) ? 5000 : STN_KEEP_MS;
    if (!s) {
        s = old;
        memset(s, 0, sizeof *s);
        s->q = key;
        s->gen = ++gens ? gens : ++gens;
        s->asked = 1;
        s->i = *out;
    } else if (!s->asked && (logs > s->had_logs || (logs == STN_ASK_PAGE && !saved_of(&key)) || now - s->made > keep)) {
        s->asked = 1;                   /* again: what is known stays shown meanwhile */
        s->gen = ++gens ? gens : ++gens;
    } else if (s->asked && logs > s->logs) {
        s->gen = ++gens ? gens : ++gens;        /* under way without the logs: from the start */
    }
    if (logs > s->logs)
        s->logs = (uint8_t)logs;
    s->used = now;
    *out = s->i;
    whole = !s->asked;
    taskEXIT_CRITICAL();

    /* what the station sent this time is the page's, not the kept answer's */
    {
        struct stn_from sent = { q->sent_at, STN_S_SENT, 0 };
        struct stn_info own;

        stn_begin(&own, q);
        if (own.pos_from.src == STN_S_SENT) {
            stn_pos(out, sent, own.lat_e6, own.lon_e6, 0);
            memcpy(out->grid, own.grid, sizeof out->grid);
        }
    }
    return whole;
}

void stn_forget(void)
{
    taskENTER_CRITICAL();
    for (int k = 0; k < STN_KEEP; k++)
        slots[k].made = now_ms() - STN_KEEP_MS - 1;
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------ one at a time */

enum { AT_PLUG, AT_IDS, AT_STATIONS, AT_BIN, AT_CSV, AT_LOGS, AT_POTA, AT_DONE };

struct log_name {
    char name[13];
    uint32_t day;                       /* the six digits in it: the newest first */
};

struct work {
    uint8_t buf[PART] __attribute__((aligned(8)));    /* what the heap gives; the card needs 4 */
    struct stn_q q;
    struct stn_info i;
    uint32_t gen;
    int logs, at, turns;
    /* the file being read */
    struct fat_reader r;
    uint32_t done, size, stamp;         /* bytes read of size */
    int open;
    uint32_t sectors;
    /* STATIONS.CSV, LOOKUP.CSV: a line on its way in */
    char line[LINE];
    int line_n, line_over;
    int hit;                            /* 1 the home call's line found, 2 the call's own */
    struct sbx_lookup_rec rec[STN_SAVED_N];     /* each service's, its call "" none */
    struct hs_cache *cache;             /* LOOKUP.CSV, a line at a time: hs_pos.c's reader */
    /* the logs */
    struct stn_log log;
    struct stn_past past;
    int log_i, log_read;
    struct log_name name[STN_LOG_FILES];
    int names;
    /* the one logbook (BOOK\LOG.ADI): resolved to winning, non-deleted */
    int book_file;                      /* the open log is BOOK */
    uint32_t book_tail0;                /* where its tail began (sector-aligned) */
    struct qso_rslot book_slot[STN_BOOK_IDS];
};
static struct work *w;

/* FAT's date and time (as fat_find_stamp gives them) as Unix seconds */
static uint32_t stamp_unix(uint32_t s)
{
    uint32_t d = s >> 16, t = s & 0xFFFF;

    return timeset_unix_of((int)(1980 + (d >> 9)), (int)(d >> 5 & 15), (int)(d & 31), (int)(t >> 11),
                           (int)(t >> 5 & 63), (int)(t & 31) * 2);
}

/* what is known so far to the pages; @done: it is all */
static void publish(int done)
{
    taskENTER_CRITICAL();
    for (int k = 0; k < STN_KEEP; k++)
        if (slots[k].gen == w->gen) {
            if (done || !slots[k].have)
                slots[k].i = w->i;
            if (done) {
                slots[k].asked = 0;
                slots[k].have = 1;
                slots[k].had_logs = (uint8_t)w->logs;
                slots[k].made = now_ms();
            }
        }
    taskEXIT_CRITICAL();
}

/* 1: the question under way is still wanted */
static int wanted(void)
{
    int r = 0;

    taskENTER_CRITICAL();
    for (int k = 0; k < STN_KEEP; k++)
        r |= slots[k].gen == w->gen;
    taskEXIT_CRITICAL();
    return r;
}

/* the oldest question into @q: 1, or 0 none */
static int next_question(struct stn_q *q, uint32_t *gen, int *logs)
{
    struct slot *s = 0;

    taskENTER_CRITICAL();
    for (int k = 0; k < STN_KEEP; k++)
        if (slots[k].gen && slots[k].asked && (!s || gens - slots[k].gen > gens - s->gen))
            s = &slots[k];
    if (s) {
        *q = s->q;
        *gen = s->gen;
        *logs = s->logs;
    }
    taskEXIT_CRITICAL();
    return s != 0;
}

/* a card's error as a source's state */
static int state_of(int r)
{
    return r == E_NOFILE ? STN_ST_NOFILE : r == E_NOCARD ? STN_ST_NOCARD : STN_ST_BAD;
}

/* file @name of kind @kind, or of enum sdp_file @f (@kind < 0): open to be
 * read from its start, or its last @tail bytes (0: all): 0, or a card's error */
static int open_file(int kind, int f, const char *name, uint32_t tail)
{
    uint32_t dir, cluster, size;
    int r;

    w->open = 0;
    w->line_n = w->line_over = 0;
    if (kind < 0) {
        if ((r = sdp_file_dir(f, &dir)))
            return r;
        name = sdp_file_name(f);
    } else if ((r = sdp_find(kind, name, &dir, &cluster, &size))) {
        return r;
    }
    if ((r = fat_find_stamp(dir, name, 0, &cluster, &size, &w->stamp)))
        return r;
    fat_reader_open(&w->r, cluster, size);
    w->size = size;
    w->done = tail && size > tail ? (size - tail) & ~511u : 0;
    w->open = 1;
    return 0;
}

/* the file's next part (at most @n bytes) into w->buf: its bytes, 0 at the
 * end, -1 the card */
static int part(int n)
{
    uint32_t left = w->size - w->done;

    if (!left)
        return 0;
    if ((uint32_t)n > left)
        n = (int)left;
    if (fat_read_at(&w->r, w->done, w->buf, (uint32_t)n))
        return -1;
    w->done += (uint32_t)n;
    w->sectors += ((uint32_t)n + 511) / 512;
    return n;
}

/* the lines whole in w->buf[0..@n) to @fn; @n 0: the file's end, a last
 * line without its own */
static void lines(int n, void (*fn)(const char *line))
{
    for (int k = 0; k < n + !n; k++) {
        char c = n ? (char)w->buf[k] : '\n';

        if (c == '\n') {
            w->line[w->line_n] = 0;
            if (w->line_n && !w->line_over)
                fn(w->line);
            w->line_n = w->line_over = 0;
        } else if (c && w->line_n < LINE - 1) {
            w->line[w->line_n++] = c;
        } else {
            w->line_over = 1;           /* too long, or not text: not a line of ours */
        }
    }
}

/* ---- the sources */

static int in_plug(void)
{
    return stn_cp_look(&w->i, &w->q);
}

/* IDS.BIN by the ID: STN_ST_*, STN_ST_WAIT while ids.c looks */
static int in_ids(void)
{
    struct stn_from f = { 0, STN_S_IDS, 0 };
    struct ids_info in;
    uint32_t id = w->i.dmr[0] ? w->i.dmr[0] : w->i.p25, cluster, size, stamp, dmr[2];
    int r;

    if (!id)
        return STN_ST_NOID;
    if ((r = ids_get(id, &in)) < 0) {
        if (++w->turns > ID_TURNS)
            return STN_ST_BAD;
        ids_want(id);
        return STN_ST_WAIT;
    }
    if (!r)
        return ids_state() > 0 ? STN_ST_MISS : ids_state() < 0 ? STN_ST_BAD : STN_ST_NOFILE;
    if (!fat_find_stamp(ic705_dir, IDS_FILE, 0, &cluster, &size, &stamp))
        f.at = stamp_unix(stamp);
    if (w->i.call[0] && !stn_same(w->i.call, in.callsign))
        return STN_ST_MISS;             /* the ID is another station's there: its name is not this one's */
    stn_set_call(&w->i, in.callsign);
    stn_name(&w->i, f, in.name);
    stn_place(&w->i, f, in.city, in.state, in.country);
    dmr[0] = id;
    dmr[1] = 0;
    if (w->i.dmr[0])
        stn_ids(&w->i, f, dmr, 1, 0, 0);
    return STN_ST_FOUND;
}

static void stations_line(const char *line)
{
    struct stn_from f = { stamp_unix(w->stamp), STN_S_STATIONS, 0 };
    int32_t lat, lon;

    if (w->hit == 2)
        return;
    if (!hs_pos_card_find(line, w->i.call, &lat, &lon)) {
        if (w->hit)                     /* the call's own line over its home call's */
            w->i.pos_from.src = STN_S_NONE;
        w->hit = 2;
        stn_pos(&w->i, f, lat, lon, 0);
    } else if (!w->hit && w->i.portable && !hs_pos_card_find(line, w->i.base, &lat, &lon)) {
        w->hit = 1;
        stn_pos(&w->i, f, lat, lon, 1);
    }
}

static void csv_line(const char *line)
{
    const struct hs_cache_ent *e;
    struct stn_from f = { 0, STN_S_ONLINE, 0 };

    if (!hs_cache_read(w->cache, line))
        return;
    e = &w->cache->e[0];
    if (!stn_same(e->call, w->i.call))
        return;
    f.at = e->saved;
    f.svc = e->svc;
    w->hit = 1;
    stn_pos(&w->i, f, e->lat_e6, e->lon_e6, strcmp(e->call, w->i.call) != 0);
}

/* a saved online answer (LOOKUP.BIN, docs/cloud/lookups.md) */
static void saved(const struct sbx_lookup_rec *r)
{
    struct stn_from f = { r->fetched, STN_S_ONLINE, (uint8_t)r->source };
    const uint32_t dmr[2] = { r->dmr_id, 0 };
    int32_t lat, lon;

    w->hit = 1;
    if (r->source >= 0 && r->source < STN_SAVED_N && (!w->rec[r->source].call[0] || r->fetched > w->rec[r->source].fetched))
        w->rec[r->source] = *r;
    stn_name(&w->i, f, r->name);
    stn_place(&w->i, f, r->qth, r->state, r->country);
    if (r->has_pos)
        stn_pos(&w->i, f, r->lat_e6, r->lon_e6, strcmp(r->call, w->i.call) != 0);
    else if (r->grid[0] && !maiden_pos(r->grid, &lat, &lon))
        stn_pos(&w->i, f, lat, lon, strcmp(r->call, w->i.call) != 0);
    if (r->grid[0] && w->i.pos_from.src == STN_S_ONLINE && w->i.pos_from.at == f.at && w->i.pos_from.svc == f.svc)
        format(w->i.grid, sizeof w->i.grid, "%s", r->grid);     /* as it was given: 4 characters stay 4 */
    stn_ids(&w->i, f, dmr, 1, 0, 0);
    if (r->dxcc && (!w->i.dxcc || r->source == SBX_LOOKUP_QRZ)) {
        w->i.dxcc = r->dxcc;
        w->i.cq = r->cq;
        w->i.itu = r->itu;
    }
}

/* the saved records for the station page; @w 0: no card, none */
static void keep_saved(const struct stn_q *q, const struct work *w)
{
    taskENTER_CRITICAL();
    online.q = *q;
    online.n = 0;
    for (int k = 0; w && k < STN_SAVED_N; k++)
        if (w->rec[k].call[0])
            online.rec[online.n++] = w->rec[k];
    taskEXIT_CRITICAL();
}

int stn_saved(const struct stn_q *q, int n, struct sbx_lookup_rec *out)
{
    char call[STN_CALL];
    int r;

    stn_norm(q->call, call);
    taskENTER_CRITICAL();
    r = n >= 0 && n < online.n && online.q.id == (q->id_kind ? q->id : 0) && !strcmp(online.q.call, call);
    if (r)
        *out = online.rec[n];
    taskEXIT_CRITICAL();
    return r;
}

static void bin_part(int n)
{
    struct sbx_lookup_rec r;

    for (int svc = SBX_LOOKUP_QRZ; svc <= SBX_LOOKUP_APRSFI; svc++) {
        if (!sbx_lookup_cache_find(w->buf, (uint32_t)n, svc, w->i.call, &r))
            saved(&r);
        else if (w->i.portable && !sbx_lookup_cache_find(w->buf, (uint32_t)n, svc, w->i.base, &r))
            saved(&r);
    }
}

/* ---- the logs */

static uint32_t digits(const char *s)
{
    uint32_t v = 0;

    for (; *s && *s != '.'; s++)
        if (*s >= '0' && *s <= '9')
            v = v * 10 + (uint32_t)(*s - '0');
    return v;
}

/* POTA's logs, H<yymmdd>.ADI and A<yymmdd><k>.ADI: the newest STN_LOG_FILES */
static void pota_name(const char *name, uint32_t size, int is_dir, void *arg)
{
    unsigned n = strlen(name);
    uint32_t day = digits(&name[1]) / (name[0] == 'A' && n > 11 ? 10 : 1);
    int k;

    (void)arg;
    if (is_dir || !size || n < 5 || n > 12 || strcmp(&name[n - 4], ".ADI"))
        return;
    for (k = 0; k < w->names; k++)
        if (!strcmp(w->name[k].name, name))
            return;                     /* in the new folder and the old one */
    if (w->names < STN_LOG_FILES) {
        k = w->names++;
    } else {                            /* full: the oldest goes */
        w->past.cut = 1;
        k = 0;
        for (int j = 1; j < w->names; j++)
            if (w->name[j].day < w->name[k].day)
                k = j;
        if (w->name[k].day >= day)
            return;
    }
    memcpy(w->name[k].name, name, n + 1);
    w->name[k].day = day;
}

/* the next log opened: 1, or 0 no more */
static int next_log(void)
{
    /* BOOK\LOG.ADI (the one whole-radio logbook) is read first, from its own
     * folder (SDP_BOOK), and its revisions are resolved (feed_book_resolved):
     * the highest revision of each contact wins and a deleted one is not
     * shown. The older per-mode files follow, read as they are. A contact in
     * more than one file is counted once by stn_log's date-minute dedup.
     * Only the tail is read, so w->past.cut marks when there is more. */
    static const struct { const char *name; uint8_t log; int sdp; } logs[] = {
        { BOOK_LOG_FILE, STN_L_APPS, SDP_BOOK },
        { APPLOG_FILE, STN_L_APPS, SDP_LOGS }, { EMG_ADIF_FILE, STN_L_EMG, SDP_LOGS },
        { CONTEST_FILE, STN_L_CONTEST, SDP_LOGS },
    };
    const int fixed = sizeof logs / sizeof logs[0];

    w->book_file = 0;
    for (;;) {
        int k = w->log_i++, r;
        int is_book = k == 0;

        if (k < fixed) {
            r = open_file(logs[k].sdp, 0, logs[k].name, is_book ? STN_BOOK_TAIL : STN_LOG_TAIL);
            if (!r)
                stn_log_file(&w->log, logs[k].log);
        } else if (k - fixed < w->names) {
            r = open_file(SDP_POTA, 0, w->name[k - fixed].name, STN_LOG_TAIL);
            if (!r)
                stn_log_file(&w->log, STN_L_POTA);
        } else {
            return 0;
        }
        if (!r) {
            w->log_read = 1;
            w->book_file = is_book;
            w->book_tail0 = w->done;     /* open_file set it to the tail's start */
            w->past.cut |= w->done != 0;
            return 1;
        }
        if (r != E_NOFILE)
            w->i.st[STN_F_LOGS] = STN_ST_BAD;
    }
}

/* qso_rd512 over the open BOOK reader, offset into its tail */
static int book_tail_fill(void *user, uint32_t off, uint8_t *dst, uint32_t n)
{
    (void)user;
    return fat_read_at(&w->r, w->book_tail0 + off, dst, n);
}

/* feed one winning, non-deleted record (one ADIF line) of BOOK to stn_log */
static void book_emit(const uint8_t *rec, uint32_t n, void *user)
{
    (void)user;
    stn_log_feed(&w->log, (const char *)rec, (int)n);
}

/* BOOK\LOG.ADI: resolve its tail to the winning, non-deleted revision of
 * each contact (the rule crates/logbook::merge and AWARDS use) and feed only
 * those to stn_log, so a deleted contact is not shown as worked and an edit
 * shows its latest call and band. The tail is read from the card twice
 * (fat_read_at is random-access; w->buf is the window), never held whole;
 * its id table is w->book_slot. More ids than the table holds marks the
 * result cut (an id that overflowed is kept, never silently lost). */
static void feed_book_resolved(void)
{
    uint32_t tail = w->size - w->book_tail0;
    int ov;

    ov = qso_rslv_scan_stream(0, book_tail_fill, tail, w->buf, PART, w->book_slot, STN_BOOK_IDS);
    ov |= qso_rslv_feed_stream(0, book_tail_fill, tail, w->buf, PART, w->book_slot, STN_BOOK_IDS,
                               book_emit, 0);
    w->sectors += 2u * ((tail + 511u) / 512u);
    if (ov)
        w->past.cut = 1;
}

/* ---- a turn */

static void step_to(int at)
{
    w->at = at;
    w->open = 0;
    w->hit = 0;
    w->turns = 0;
}

/* a file of enum sdp_file read a part a turn: STN_ST_WAIT until its end */
static int file_turn(int f, int size, void (*use)(int n))
{
    int n, r;

    if (!w->i.call[0])
        return STN_ST_MISS;             /* these files are by call, and there is none */
    if (!w->open && (r = open_file(-1, f, 0, 0)))
        return state_of(r);
    n = part(size);
    if (n < 0)
        return STN_ST_BAD;
    use(n);
    return n ? STN_ST_WAIT : w->hit ? STN_ST_FOUND : STN_ST_MISS;
}

static void use_stations(int n) { lines(n, stations_line); }
static void use_csv(int n)      { lines(n, csv_line); }

static void turn(void)
{
    int r;

    switch (w->at) {
    case AT_PLUG:
        w->i.st[STN_F_PLUG] = (uint8_t)in_plug();
        step_to(AT_IDS);
        break;
    case AT_IDS:
        if ((r = in_ids()) == STN_ST_WAIT)
            return;
        w->i.st[STN_F_IDS] = (uint8_t)r;
        step_to(AT_STATIONS);
        break;
    case AT_STATIONS:
        if ((r = file_turn(SDF_STATIONS, PART, use_stations)) == STN_ST_WAIT)
            return;
        w->i.st[STN_F_STATIONS] = (uint8_t)r;
        step_to(AT_BIN);
        break;
    case AT_BIN:
        if ((r = file_turn(SDF_LOOKUP, SLOTS, bin_part)) == STN_ST_WAIT)
            return;
        w->i.st[STN_F_ONLINE] = (uint8_t)r;
        if (w->logs == STN_ASK_PAGE)
            keep_saved(&w->q, w);
        step_to(AT_CSV);
        break;
    case AT_CSV: {
        uint32_t dir, cluster, size;

        /* the hotspot map's places by call: only when there is such a file */
        if (!w->open && w->i.call[0] && !w->cache && !sdp_find(SDP_CONFIG, HSC_FILE, &dir, &cluster, &size) &&
            (w->cache = pvPortMalloc(sizeof *w->cache)))
            open_file(SDP_CONFIG, 0, HSC_FILE, 0);
        if (w->open) {
            if ((r = part(PART)) >= 0)
                use_csv(r);
            if (r > 0)
                return;
            if (w->hit)
                w->i.st[STN_F_ONLINE] = STN_ST_FOUND;
        }
        if (w->cache)
            vPortFree(w->cache);
        w->cache = 0;
        step_to(w->logs && w->i.call[0] ? AT_LOGS : AT_DONE);
        break;
    }
    case AT_LOGS:
        stn_log_start(&w->log, w->i.base, &w->past);
        (void)sdp_each(SDP_POTA, pota_name, 0);
        step_to(next_log() ? AT_POTA : AT_DONE);
        if (w->at == AT_POTA)
            w->open = 1;
        else if (!w->i.st[STN_F_LOGS])
            w->i.st[STN_F_LOGS] = STN_ST_NOFILE;
        break;
    case AT_POTA:                       /* each log in turn, a part a turn */
        if (w->book_file) {             /* the one logbook: resolve it in one go */
            feed_book_resolved();
            stn_log_end(&w->log);
            w->i.past = w->past;
            w->book_file = 0;
            if (next_log())
                return;
            if (w->i.st[STN_F_LOGS] != STN_ST_BAD)
                w->i.st[STN_F_LOGS] = w->past.n ? STN_ST_FOUND : STN_ST_MISS;
            step_to(AT_DONE);
            break;
        }
        r = part(PART);
        if (r > 0) {
            stn_log_feed(&w->log, (const char *)w->buf, r);
            return;
        }
        stn_log_end(&w->log);
        if (r < 0)
            w->i.st[STN_F_LOGS] = STN_ST_BAD;
        w->i.past = w->past;
        if (next_log())
            return;
        if (w->i.st[STN_F_LOGS] != STN_ST_BAD)
            w->i.st[STN_F_LOGS] = w->past.n ? STN_ST_FOUND : STN_ST_MISS;
        step_to(AT_DONE);
        break;
    default:
        break;
    }
    publish(w->at == AT_DONE);
}

/* the question answered without the card: every source in state @st */
static void no_answer(const struct stn_q *q, uint32_t gen, int logs, int st)
{
    struct stn_info i;

    if (logs == STN_ASK_PAGE)
        keep_saved(q, 0);
    stn_begin(&i, q);
    for (int k = 0; k < STN_F_N; k++)
        i.st[k] = (uint8_t)st;
    taskENTER_CRITICAL();
    for (int k = 0; k < STN_KEEP; k++)
        if (slots[k].gen == gen) {
            slots[k].i = i;
            slots[k].asked = 0;
            slots[k].have = 1;
            slots[k].had_logs = slots[k].logs;
            slots[k].made = now_ms();
        }
    taskEXIT_CRITICAL();
}

static void work_done(void)
{
    if (w->cache)
        vPortFree(w->cache);
    vPortFree(w);
    w = 0;
}

void stn_card_poll(void)
{
    struct stn_q q;
    uint32_t gen;
    int logs;

    if (!w) {
        if (!next_question(&q, &gen, &logs))
            return;
        if (!ic705_dir && card_open()) {
            no_answer(&q, gen, logs, STN_ST_NOCARD);
            return;
        }
        if (!(w = pvPortMalloc(sizeof *w))) {
            no_answer(&q, gen, logs, STN_ST_NOMEM);
            return;
        }
        memset(w, 0, sizeof *w);
        w->q = q;
        w->gen = gen;
        w->logs = logs;
        stn_begin(&w->i, &q);
    }
    if (!wanted()) {                    /* its slot went to another call */
        work_done();
        return;
    }
    turn();
    if (w->at == AT_DONE) {
        answered++;
        last_sectors = w->sectors;
        work_done();
    }
}

void stn_card_report(void)
{
    say("station look-ups: %lu answered, the last read %lu sectors of STATIONS.CSV, LOOKUP.BIN and the logs\n",
        (unsigned long)answered, (unsigned long)last_sectors);
}
