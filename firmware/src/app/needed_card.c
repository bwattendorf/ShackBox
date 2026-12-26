/* See needed_card.h. The card owner's side of the needed flags: all of it
 * runs in the remote task, a step a poll; the screen only leaves notes
 * (g_recheck, the awards picked) and reads needed_card_awards(). */
#define LOG_TAG "needed"
#include "needed_card.h"

#include <stdint.h>
#include <string.h>

#include "needed.h"

#if NEEDED_BUILD

#include "FreeRTOS.h"
#include "task.h"
#include "dxcc.h"        /* dxcc_tab_id: the store was built with this table */
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "log.h"
#include "qso_log.h"     /* qso_log_status: records written */
#include "qso_resolve.h"
#include "qso_time.h"    /* qso_time_now: the UTC for a decode's date */
#include "remote.h"      /* ic705_dir: 0 no card */
#include "sd_paths.h"    /* SDP_BOOK, BOOK_LOG_FILE, BOOK_STA_FILE, BOOK_NEEDED_FILE, BOOK_AWARDS_FILE */
#include "shackbox_awards.h"     /* SBX_QSL_* */
#include "shackbox_logj.h"       /* a line of LOG.STA */
#include "settings.h"    /* settings_get: the "Needed marks" switch */

uint32_t crc32(const void *data, uint32_t n);   /* lib.c */

#define WIN        8192u                /* the log's window: one a poll (a few ms) */
#define SUM_BYTES  64u                  /* the log's bytes before our mark that are checked */
#ifndef NC_IDS_MIN
#define NC_IDS_MIN 1024u                /* contacts edited or deleted, 12 B each: grown when short */
#endif
#ifndef NC_IDS_MAX
#define NC_IDS_MAX 16384u
#endif
#ifndef NC_STA_IDS
#define NC_STA_IDS 131072u              /* contact numbers LOG.STA's confirmations are kept for: 2 bits each */
#endif
#define RETRY_MS   10000u               /* after a card error or no heap; doubled up to RETRY_MAX */
#define RETRY_MAX  600000u
#define REDO_MS    30000u               /* an edit or deletion: rebuilt once the log is quiet this long, */
#define REDO_MAX   300000u              /* or this long after the first of them */
#define SAVE_MS    20000u               /* NEEDED.BIN written once the log is quiet this long */
#define AWARDS_MS  2000u                /* AWARDS.TXT: this long after the last tap */
#define DATE       0x5D99               /* 2026-12-25: a file's date without a clock */
#define ALL_AWARDS 0xFFFFFFFFu

/* ---- the screen's notes ---- */
static volatile int g_recheck = 1;      /* look at the switch now, not in a second */
static volatile uint32_t g_awards = ALL_AWARDS;     /* as picked, or as AWARDS.TXT has it */
static volatile uint32_t g_awards_seq;  /* a pick: counts */

/* ---- the remote task's ---- */
/* a rebuild: LOG.STA, then the log twice, then the awards-only log; the news:
 * the log's, then LOG.STA's */
enum job { J_NONE, J_STA, J_IDS, J_FOLD, J_AFOLD, J_TAIL, J_STATAIL };

/* after the store's own bytes in NEEDED.BIN */
struct nb_tail {
    uint32_t magic;                     /* NB_MAGIC */
    uint32_t sta, sta_sum;              /* how far into LOG.STA it goes, and log_sum() there */
    uint32_t dxcc;                      /* dxcc_tab_id: the entities it was built with */
    uint32_t awd;                       /* AWDLOG.ADI size folded in (awards-only imports) */
    uint32_t crc;                       /* of what is before it */
};
#define NB_MAGIC 0x3254424Eu            /* "NBT2" (bumped: the awards-only log folds in) */

static struct {
    uint32_t dir;                       /* ic705_dir as last seen */
    uint32_t awards_seen;               /* g_awards_seq as last seen, */
    uint32_t awards_at;                 /* and when */
    int awards_dirty;
    uint32_t switch_at, clock_at;       /* the switch and the clock last looked at */
    enum job job;
    struct fat_reader rd;
    struct qso_rstream rs;
    uint32_t size;                      /* the log's size the job reads to */
    uint8_t *win;
    struct qso_rslot *slots;
    uint32_t nslots;
    int good;                           /* the store answers for the log up to @covered */
    uint32_t covered;                   /* the end of the last whole record folded in */
    uint32_t awd_covered;               /* AWDLOG.ADI size folded into the store */
    uint32_t sta_size, sta_at;          /* LOG.STA's size, and the start of its first line not read */
    uint8_t *conf;                      /* a rebuild's: CONF_* a contact number, from LOG.STA; 0 none yet */
    uint32_t conf_n;                    /* the numbers it has room for */
    int conf_lost;                      /* a confirmation it had no room for */
    uint32_t written;                   /* qso_log's count as last seen */
    int grown;                          /* the log has more than that */
    uint32_t grown_at;
    int redo;                           /* an edit or a deletion: only a rebuild forgets the old one */
    uint32_t redo_first;
    int unsaved;
    uint32_t saved_try;
    int waiting;                        /* failed: again at retry_at */
    uint32_t retry_at, retry_ms;
} c;

static uint32_t now_ms(void) { return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }

void needed_card_recheck(void) { g_recheck = 1; }
uint32_t needed_card_awards(void) { return g_awards; }

void needed_card_set_awards(uint32_t mask)
{
    g_awards = mask;
    g_awards_seq++;
}

/* @n bytes from the heap if it has the room and its margin, else 0 */
static void *take(uint32_t n)
{
    return heap_room(n) ? pvPortMalloc(n) : 0;
}

static void job_end(void)
{
    if (c.win)
        vPortFree(c.win);
    if (c.slots)
        vPortFree(c.slots);
    if (c.conf)
        vPortFree(c.conf);
    c.win = 0;
    c.slots = 0;
    c.conf = 0;
    c.conf_n = 0;
    c.job = J_NONE;
}

/* the marks go blank ("not indexed"), the reason is logged, again later */
static void give_up(const char *what, const char *why)
{
    job_end();
    needed_index_drop();
    c.good = 0;
    c.retry_ms = !c.retry_ms ? RETRY_MS : c.retry_ms * 2 > RETRY_MAX ? RETRY_MAX : c.retry_ms * 2;
    c.waiting = 1;
    c.retry_at = now_ms() + c.retry_ms;
    LOGW("%s: %s: the log is not indexed, no marks; again in %lu s", what, why, (unsigned long)(c.retry_ms / 1000));
}

static int rd_log(void *user, uint32_t off, uint8_t *dst, uint32_t n)
{
    (void)user;
    return fat_read_at(&c.rd, off, dst, n);
}

/* A check value of the last bytes before @end of the file open in c.rd (the
 * log, LOG.STA): the same file, longer, still has it; another one does not.
 * 0 ok. */
static int log_sum(uint32_t end, uint32_t *sum)
{
    uint32_t from = end > SUM_BYTES ? end - SUM_BYTES : 0, at = from & ~511u, n = c.rd.size - at;
    uint8_t *b;
    int r;

    *sum = 0;
    if (!end)
        return 0;
    if (end > c.rd.size)
        return E_TOOBIG;
    if (n > 1024)
        n = 1024;
    if (!(b = take(1024)))
        return E_NOMEM;
    if (!(r = fat_read_at(&c.rd, at, b, n)))
        *sum = crc32(b + (from - at), end - from) | 1u;
    vPortFree(b);
    return r;
}

/* a file of ours opened in c.rd: 0, E_NOFILE (@size 0) or the card's error */
static int open_file(const char *name, uint32_t *size)
{
    uint32_t dir, cl;
    int r = sdp_find(SDP_BOOK, name, &dir, &cl, size);

    if (r)
        cl = *size = 0;
    fat_reader_open(&c.rd, cl, *size);
    return r;
}

/* the log opened: 0, E_NOFILE (none yet: nothing worked) or the card's error */
static int open_log(void)
{
    return open_file(BOOK_LOG_FILE, &c.size);
}

/* the size of the awards-only log (AWDLOG.ADI), 0 if there is none */
static uint32_t awd_size(void)
{
    uint32_t dir, cl, size;

    return sdp_find(SDP_BOOK, BOOK_AWDLOG_FILE, &dir, &cl, &size) ? 0 : size;
}

/* NEEDED.BIN into the store: 1 if it was built from this log (c.covered is
 * how far), 0 if there is none, or it is not this log's */
static int load_store(void)
{
    uint32_t dir, cl, size, room, end = 0, sum = 0, want;
    struct nb_tail t;
    uint8_t *b;
    int ok;

    if (sdp_find(SDP_BOOK, BOOK_NEEDED_FILE, &dir, &cl, &size) || size <= sizeof t ||
        size > needed_store_max_bytes() + sizeof t)
        return 0;
    room = (size + 511u) & ~511u;       /* fat_load reads whole sectors */
    if (!(b = take(room)))
        return 0;
    ok = !fat_load(cl, size, b, room);
    size -= sizeof t;
    memcpy(&t, b + size, sizeof t);
    ok = ok && t.magic == NB_MAGIC && t.crc == crc32(&t, sizeof t - 4u) && t.dxcc == dxcc_tab_id &&
         needed_store_read(b, size, &end, &sum);
    vPortFree(b);
    if (!ok || log_sum(end, &want) || sum != want)
        return 0;
    if ((ok = open_file(BOOK_STA_FILE, &c.sta_size)) && ok != E_NOFILE)
        return 0;
    ok = !log_sum(t.sta, &want) && want == t.sta_sum;
    if (ok && awd_size() != t.awd)      /* the awards-only log changed: rebuild */
        ok = 0;
    open_log();
    if (!ok)
        return 0;
    c.covered = end;
    c.sta_at = t.sta;
    c.awd_covered = t.awd;
    return 1;
}

static uint16_t file_date(uint16_t *time)
{
    uint32_t d, t;
    char src;

    *time = 0;
    if (!qso_time_now(&d, &t, &src) || d < 19800101u || d > 21071231u)
        return DATE;
    *time = (uint16_t)((t / 10000) << 11 | (t / 100 % 100) << 5 | t % 100 / 2);
    return (uint16_t)((d / 10000 - 1980) << 9 | (d / 100 % 100) << 5 | d % 100);
}

static int put_file(const char *name, const uint8_t *b, uint32_t n)
{
    uint32_t dir;
    uint16_t time, date = file_date(&time);
    int r = sdp_write_dir(SDP_BOOK, date, time, &dir);

    if (!r)
        r = fat_done(fat_write(dir, name, b, n, date, time));
    if (r)
        LOGW("%s not saved: %s", name, error_name(r));
    return r;
}

/* the store to NEEDED.BIN, with how far into the log it goes */
static void save_store(void)
{
    uint32_t size, sum, cap = needed_store_max_bytes();
    struct nb_tail t = { NB_MAGIC, c.sta_at, 0, dxcc_tab_id, c.awd_covered, 0 };
    uint8_t *b;
    int n, r;

    c.saved_try = now_ms();             /* not at once again, whatever comes of it */
    if ((r = open_file(BOOK_LOG_FILE, &size))) {
        if (r == E_NOFILE)
            c.unsaved = 0;              /* no log: an empty store needs no file */
        return;
    }
    if (log_sum(c.covered, &sum))
        return;
    if (((r = open_file(BOOK_STA_FILE, &size)) && r != E_NOFILE) || log_sum(c.sta_at, &t.sta_sum) ||
        !(b = take(cap + sizeof t)))
        return;
    t.crc = crc32(&t, sizeof t - 4u);
    needed_store_stamp(c.covered, sum);
    n = needed_store_save(b, cap);
    if (n > 0)
        memcpy(b + n, &t, sizeof t);
    if (n > 0 && !put_file(BOOK_NEEDED_FILE, b, (uint32_t)n + sizeof t))
        c.unsaved = 0;
    vPortFree(b);
}

/* ---- AWARDS.TXT ---- */

static void awards_read(void)
{
    uint32_t dir, cl, size, room, seq = g_awards_seq, mask = ALL_AWARDS;
    uint8_t *b;

    if (sdp_find(SDP_BOOK, BOOK_AWARDS_FILE, &dir, &cl, &size) || !size || size > 4096u) {
        g_awards = mask;
        return;
    }
    room = (size + 511u) & ~511u;
    if (!(b = take(room)))
        return;
    if (!fat_load(cl, size, b, room)) {
        mask = needed_awards_load(b, size);
        if (!mask && (size < 10 || memcmp(b, "# ShackBox", 10)))
            mask = ALL_AWARDS;          /* nothing read, and not our "none picked" */
        if (seq == g_awards_seq)        /* no pick meanwhile */
            g_awards = mask;
    }
    vPortFree(b);
}

static void awards_turn(uint32_t now)
{
    if (c.awards_seen != g_awards_seq) {        /* a tap: the marks at once, the file later */
        c.awards_seen = g_awards_seq;
        c.awards_at = now;
        c.awards_dirty = 1;
        needed_set_awards(g_awards);
    }
    if (c.awards_dirty && c.dir && now - c.awards_at >= AWARDS_MS) {
        uint8_t *b = take(1024);
        int n = b ? needed_awards_save(g_awards, (char *)b, 1024) : 0;

        c.awards_dirty = !b || (n > 0 && put_file(BOOK_AWARDS_FILE, b, (uint32_t)n));
        c.awards_at = now + RETRY_MS;           /* not written: again in a while */
        if (b)
            vPortFree(b);
    }
}

/* ---- the index ---- */

static int start_pass(enum job j, uint32_t from)
{
    if (!c.win && !(c.win = take(WIN)))
        return E_NOMEM;
    if (j == J_IDS) {
        if (c.slots)
            vPortFree(c.slots);
        if (!(c.slots = take(c.nslots * (uint32_t)sizeof *c.slots)))
            return E_NOMEM;
    }
    c.job = j;
    qso_rslv_start(&c.rs, from);
    if (j == J_IDS)
        memset(c.slots, 0, c.nslots * sizeof *c.slots);
    return 0;
}

/* ---- LOG.STA: which contacts are confirmed ---- */

#define CONF_LOTW 1u
#define CONF_EQSL 2u

/* the table of confirmations made, or larger, for contact @id: 1 byte for 4 */
static void conf_room(uint32_t id)
{
    uint32_t n = c.conf_n ? c.conf_n : 1024u;
    uint8_t *b;

    while (n <= id)
        n *= 2u;
    if (!(b = take(n / 4u)))
        return;
    memset(b, 0, n / 4u);
    if (c.conf) {
        memcpy(b, c.conf, c.conf_n / 4u);
        vPortFree(c.conf);
    }
    c.conf = b;
    c.conf_n = n;
}

/* A line of it: 1 if it says a contact is confirmed by a service that an
 * award here reads. While rebuilding it is noted for the contact: the last
 * line of a contact and a service is the one that stands (status.rs). */
static int sta_line(const uint8_t *s, uint32_t n)
{
    uint32_t id, bit;
    int service, state;

    if (n < 8 || sbx_logj_status_parse(s, n, &id, 0, &service, &state, 0) || (service != 0 && service != 3))
        return 0;
    bit = service ? CONF_EQSL : CONF_LOTW;
    if (c.job == J_STA) {
        if (state == 5 && id >= c.conf_n && id < NC_STA_IDS)
            conf_room(id);
        if (id < c.conf_n) {
            uint8_t *b = &c.conf[id / 4u], m = (uint8_t)(bit << (id % 4u * 2u));

            *b = state == 5 ? *b | m : *b & (uint8_t)~m;
        } else if (state == 5) {
            c.conf_lost = 1;
        }
    }
    return state == 5;
}

/* A window of LOG.STA from c.sta_at on: 1 more, 0 done, <0 the card. A line
 * cut short at the end of the file waits for its rest. */
static int sta_step(int *confirmed)
{
    uint32_t at = c.sta_at & ~511u, n = c.sta_size - at, i, from;
    int r;

    if (c.sta_at >= c.sta_size)
        return 0;
    if (n > WIN)
        n = WIN;
    if ((r = fat_read_at(&c.rd, at, c.win, n)))
        return r < 0 ? r : -1;
    for (i = from = c.sta_at - at; i < n; i++)
        if (c.win[i] == '\n') {
            *confirmed |= sta_line(c.win + from, i - from);
            from = i + 1u;
        }
    if (from == c.sta_at - at && n == WIN)
        from = n;                       /* no line is this long: damaged, on to the next */
    if (from == c.sta_at - at)
        return 0;
    c.sta_at = at + from;
    return c.sta_at < c.sta_size;
}

static int start_ids(void)
{
    int r = open_log();

    c.nslots = NC_IDS_MIN;
    return r ? r : start_pass(J_IDS, 0);
}

/* the whole log again, from its start, LOG.STA first */
static void start_rebuild(void)
{
    int r;

    job_end();
    c.sta_at = 0;
    c.conf_lost = 0;
    r = open_file(BOOK_STA_FILE, &c.sta_size);
    if (r && r != E_NOFILE)
        give_up(BOOK_STA_FILE, error_name(r));
    else if ((r = c.sta_size ? start_pass(J_STA, 0) : start_ids()))
        give_up(BOOK_LOG_FILE, error_name(r));
}

static void now_good(void)
{
    needed_index_done();
    c.good = 1;
    c.retry_ms = 0;
}

static void start(void)
{
    struct qso_log_status s;
    int r;

    qso_log_status(&s);
    c.written = s.written;              /* what is written from here on is new */
    c.grown = 0;
    c.redo = 0;
    if ((r = open_log()) && r != E_NOFILE) {
        give_up(BOOK_LOG_FILE, error_name(r));
        return;
    }
    if (load_store()) {
        now_good();
        c.unsaved = 0;
        LOGI("%s loaded", BOOK_NEEDED_FILE);
        c.grown = c.covered < c.size || c.sta_at < c.sta_size;  /* logged since it was saved */
        c.grown_at = now_ms();
        return;
    }
    if (!c.size) {                      /* no contact yet */
        needed_index_begin(0);
        c.covered = c.sta_at = 0;
        c.unsaved = 0;
        now_good();
        return;
    }
    start_rebuild();
}

/* a rebuild's record: the newest revision, not deleted */
static void fold(const uint8_t *rec, uint32_t n, void *user)
{
    uint32_t id, rev, m = 0;
    int del;

    (void)user;
    if (c.conf_n && qso_rec_id(rec, n, &id, &rev, &del) && id < c.conf_n)
        m = c.conf[id / 4u] >> (id % 4u * 2u);
    needed_index_add_qsl((const char *)rec, (int)n, (m & CONF_LOTW ? SBX_QSL_LOTW : 0) | (m & CONF_EQSL ? SBX_QSL_EQSL : 0));
}

/* an awards-only record (AWDLOG.ADI): no LOG.STA confirmations apply, so its
 * own LOTW_QSL_RCVD etc. (read by needed_index_add_qsl) are all that count */
static void afold(const uint8_t *rec, uint32_t n, void *user)
{
    (void)user;
    needed_index_add_qsl((const char *)rec, (int)n, 0);
}

/* only a rebuild forgets a contact, or finds the one a confirmation is of */
static void want_redo(void)
{
    if (!c.redo)
        c.redo_first = now_ms();
    c.redo = 1;
}

/* a record new in the log. A new contact, or an edited one as it is now, is
 * added; what an edit or deletion takes away only a rebuild can forget */
static void tail_rec(const uint8_t *rec, uint32_t n, void *user)
{
    uint32_t id, rev;
    int del;

    (void)user;
    if (qso_rec_id(rec, n, &id, &rev, &del) && (rev || del)) {
        want_redo();
    } else {
        del = 0;
    }
    if (!del)
        needed_after_save((const char *)rec, (int)n);
}

/* LOG.STA's turn */
static void step_sta(void)
{
    int confirmed = 0, r = sta_step(&confirmed);

    if (confirmed && c.job == J_STATAIL)
        want_redo();
    if (r < 0) {
        give_up(BOOK_STA_FILE, "the card could not be read");
    } else if (!r && c.job == J_STA) {
        if (c.conf_lost)
            LOGW("%s: no room for all its confirmations: some contacts stay not confirmed", BOOK_STA_FILE);
        if ((r = start_ids()))
            give_up(BOOK_LOG_FILE, error_name(r));
    } else if (!r) {
        c.unsaved = 1;
        job_end();
    }
}

static void step(void)
{
    static const enum qso_rpass what[] = { [J_IDS] = QSO_R_REVISED, [J_FOLD] = QSO_R_EMIT,
                                           [J_AFOLD] = QSO_R_ALL, [J_TAIL] = QSO_R_ALL };
    uint32_t full;
    int r;

    if (c.job == J_STA || c.job == J_STATAIL) {
        step_sta();
        return;
    }
    r = qso_rslv_step(&c.rs, 0, rd_log, c.size, c.win, WIN, c.slots, c.nslots, what[c.job],
                          c.job == J_TAIL ? tail_rec : c.job == J_AFOLD ? afold : fold, 0);

    if (r < 0) {
        give_up(c.job == J_AFOLD ? BOOK_AWDLOG_FILE : BOOK_LOG_FILE, "the card could not be read");
        return;
    }
    if (r)
        return;                         /* more, next poll */
    if (c.job == J_IDS) {
        if (c.rs.flag & QSO_R_FULL && c.nslots * 4u <= NC_IDS_MAX &&
            heap_room(c.nslots * 3u * sizeof *c.slots)) {
            c.nslots *= 4u;             /* more edits than that: again with a larger table */
            if ((r = start_pass(J_IDS, 0)))
                give_up(BOOK_LOG_FILE, error_name(r));
            return;
        }
        if (c.rs.flag & QSO_R_FULL)
            LOGW("more than %lu edited or deleted contacts: the old copies of some count as worked",
                 (unsigned long)c.nslots);
        needed_index_begin(0);
        start_pass(J_FOLD, 0);          /* (takes nothing) */
        return;
    }
    if (c.rs.flag & QSO_R_BIG)
        LOGW("%s: a record of more than %u bytes left out",
             c.job == J_AFOLD ? BOOK_AWDLOG_FILE : BOOK_LOG_FILE, WIN - 516u);
    if (c.job == J_AFOLD)
        c.awd_covered = awd_size();    /* the awards-only log is folded in */
    else
        c.covered = qso_rslv_end(&c.rs);
    if (c.job == J_TAIL) {              /* then what LOG.STA has more */
        if ((r = open_file(BOOK_STA_FILE, &c.sta_size)) && r != E_NOFILE)
            give_up(BOOK_STA_FILE, error_name(r));
        else if (c.sta_size < c.sta_at)
            want_redo();                /* another file: all of it again */
        c.job = c.job ? J_STATAIL : J_NONE;
        return;
    }
    if (c.job == J_FOLD) {             /* the log is folded: now the awards-only log */
        uint32_t asz = awd_size();

        if (asz && open_file(BOOK_AWDLOG_FILE, &asz) == 0 && asz) {
            c.size = asz;
            if ((r = start_pass(J_AFOLD, 0)))
                give_up(BOOK_AWDLOG_FILE, error_name(r));
            return;
        }
        c.awd_covered = 0;             /* none to fold */
    }
    if (c.job == J_FOLD || c.job == J_AFOLD) {
        now_good();
        if ((full = needed_store_full()))
            LOGW("a list is full (%lu): nothing on it is marked new any more", (unsigned long)full);
        LOGI("%s indexed: %lu bytes", BOOK_LOG_FILE, (unsigned long)c.covered);
        c.saved_try = now_ms() - SAVE_MS;       /* saved at the next turn */
        c.grown_at = c.saved_try;
    }
    c.unsaved = 1;
    job_end();
}

static void turn(uint32_t now)
{
    struct qso_log_status s;
    int r;

    if (c.job) {
        step();
        return;
    }
    if (c.waiting && (int32_t)(now - c.retry_at) < 0)
        return;
    c.waiting = 0;
    if (!c.good) {
        start();
        return;
    }
    qso_log_status(&s);
    if (s.written != c.written) {       /* the log's one writer has appended */
        c.written = s.written;
        c.grown = 1;
        c.grown_at = now;
    }
    if (c.grown) {                      /* the new records: read back as they are on the card */
        c.grown = 0;
        if ((r = open_log()) || c.size < c.covered || (r = start_pass(J_TAIL, c.covered)))
            give_up(BOOK_LOG_FILE, r ? error_name(r) : "shorter than it was");
        return;
    }
    if (c.redo) {
        if (now - c.grown_at < REDO_MS && now - c.redo_first < REDO_MAX)
            return;
        c.redo = 0;
        start_rebuild();                /* the marks stay up as they are until it is done */
        return;
    }
    if (c.unsaved && now - c.grown_at >= SAVE_MS && now - c.saved_try >= SAVE_MS)
        save_store();
}

static void switch_off(void)
{
    job_end();
    c.good = c.waiting = 0;
    c.retry_ms = 0;
    needed_set_on(0, g_awards);
}

void needed_card_poll(void)
{
    uint32_t now = now_ms(), date, time;
    struct settings st;
    int look = g_recheck;
    char src;

    if (ic705_dir != c.dir) {           /* another card, or none: another log */
        c.dir = ic705_dir;
        job_end();
        needed_index_drop();
        c.good = c.waiting = 0;
        c.retry_ms = 0;
        if (c.dir && !c.awards_dirty)
            awards_read();
        look = 1;
    }
    awards_turn(now);
    if (look || now - c.switch_at >= 1000u) {
        g_recheck = 0;
        c.switch_at = now;
        settings_get(&st);
        if (st.needed_marks != NEEDED_SAVED_ON) {
            if (needed_is_on()) {
                switch_off();
                LOGI("marks OFF: the heap given back");
            }
        } else if (!needed_is_on() && (look || !c.waiting || (int32_t)(now - c.retry_at) >= 0)) {
            c.clock_at = now - 60000u;
            if (needed_set_on(1, g_awards)) {
                c.waiting = 0;
                LOGI("marks ON");
            } else {
                give_up("marks", "no room in the heap");
            }
        }
    }
    if (!needed_is_on())
        return;
    if (now - c.clock_at >= 60000u) {
        c.clock_at = now;
        if (qso_time_now(&date, &time, &src))
            needed_set_now(date, time);
    }
    if (c.dir)
        turn(now);
}

#else /* !NEEDED_BUILD */

void needed_card_poll(void) {}
void needed_card_recheck(void) {}
void needed_card_set_awards(uint32_t mask) { (void)mask; }
uint32_t needed_card_awards(void) { return 0; }

#endif /* NEEDED_BUILD */
