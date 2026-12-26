/* See log_card.h. The one logbook is up to 11 MB, so it is read from the
 * card by streaming (app/qso_resolve.c), never held whole; the id table is
 * carved from the app's own span. Reading is the remote task's; the GUI
 * reads a snapshot. Nothing here keys or tunes. */
#define LOG_TAG "logapp"
#include "log_card.h"

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "app_kit.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "log_search.h"
#include "qso_resolve.h"
#include "sd_paths.h"
#include "shackbox_logj.h"

#define WIN_BYTES 4096u                 /* the streaming window (whole sectors) */

/* the lent RAM, kept across passes */
static uint8_t *span_at;
static uint32_t span_len;
static int span_got;

/* the partition */
static uint8_t *win;                    /* WIN_BYTES: the streaming window */
static struct qso_rslot *slots;
static uint32_t nslots;

/* the one logbook on the card */
static struct fat_reader book_rd;
static uint32_t book_cl, book_size;

/* the scan */
static int phase;
enum { PH_IDLE, PH_START, PH_OPEN, PH_COUNT, PH_PAGE };
static uint32_t want_top;               /* the view asked for */
static int tbl_ready;                   /* the id table is built (filter re-use) */

/* the search filter (off = plain browse) */
static struct log_filter flt;
static int flt_on;

static struct log_snap snap;

/* the filtered emit: parse the winning record, keep it only if it matches */
struct match_ctx {
    struct log_row *row;
    int ok;
};

static void match_cb(const struct sbx_logj_entry *e, void *user)
{
    struct match_ctx *mc = (struct match_ctx *)user;
    if (log_match(e, &flt, 0))          /* sent=0: 'unsent' not wired to LOG.STA yet */
        mc->ok = log_row_from_entry(e, mc->row);
}

/* the stream callback: plain when off, filtered when a search is set */
static void card_emit(const uint8_t *rec, uint32_t n, void *user)
{
    struct log_win *w = (struct log_win *)user;
    struct log_row row;
    struct match_ctx mc;
    uint8_t line[512];

    if (!flt_on) {
        log_win_emit(rec, n, w);
        return;
    }
    mc.row = &row;
    mc.ok = 0;
    sbx_logj_read(rec, n, line, sizeof line, 0, match_cb, &mc, 0);
    if (mc.ok)
        log_win_put(w, &row);
}

static void set_err(const char *what, int r)
{
    format(snap.err, (int)sizeof snap.err, "%s: %s", what, error_name(r));
    snap.state = LGB_ERROR;
    phase = PH_IDLE;
}

/* qso_rd512: whole sectors of BOOK at @off into @dst (0 ok, else a card error) */
static int book_fill(void *user, uint32_t off, uint8_t *dst, uint32_t n)
{
    (void)user;
    return fat_read_at(&book_rd, off, dst, n);
}

static void start_mem(void)
{
    uint8_t *at;
    uint32_t len, pad;

    if (!span_got) {
        struct app_kit_span sp[6];
        int n = app_kit_spans(sp, 6), best = -1;
        for (int i = 0; i < n; i++)
            if (best < 0 || sp[i].len > sp[best].len)
                best = i;
        if (best >= 0) {
            span_at = sp[best].at;
            span_len = sp[best].len;
        }
        span_got = 1;
    }
    if (!span_at || span_len < WIN_BYTES + 512u) {
        snap.state = LGB_NOMEM;
        phase = PH_IDLE;
        return;
    }
    at = span_at;
    len = span_len;
    win = at;
    at += WIN_BYTES;
    len -= WIN_BYTES;
    pad = (uint32_t)((4u - ((uintptr_t)at & 3u)) & 3u);     /* align the id table */
    at += pad;
    len = len > pad ? len - pad : 0;
    slots = (struct qso_rslot *)at;
    nslots = len / (uint32_t)sizeof *slots;
    phase = PH_OPEN;
}

/* reverse the file-order window rows into the newest-first page */
static void publish_page(struct log_row *rows, uint32_t got)
{
    taskENTER_CRITICAL();
    snap.n = got;
    for (uint32_t k = 0; k < got && k < LOG_VIS; k++)
        snap.page[k] = rows[got - 1 - k];
    snap.state = LGB_READY;
    taskEXIT_CRITICAL();
}

void log_poll(void)
{
    switch (phase) {
    case PH_START:
        start_mem();
        break;
    case PH_OPEN: {
        uint32_t dir, cl, size;
        int r;

        snap.truncated = 0;
        if ((r = sdp_find(SDP_BOOK, BOOK_LOG_FILE, &dir, &cl, &size))) {
            if (r == E_NOFILE) {
                snap.state = LGB_NOLOG;
                snap.total = 0;
                snap.n = 0;
            } else {
                set_err("log", r);
            }
            phase = PH_IDLE;
            return;
        }
        book_cl = cl;
        book_size = size;
        if (!size || !nslots) {
            snap.state = size ? LGB_NOMEM : LGB_NOLOG;
            snap.total = 0;
            snap.n = 0;
            phase = PH_IDLE;
            return;
        }
        fat_reader_open(&book_rd, book_cl, book_size);
        if (qso_rslv_scan_stream(0, book_fill, book_size, win, WIN_BYTES, slots, nslots))
            snap.truncated = 1;
        tbl_ready = 1;
        phase = PH_COUNT;
        break;
    }
    case PH_COUNT: {
        struct log_win w;

        log_win_reset(&w, 0, 0, 0, 0);          /* count only */
        fat_reader_open(&book_rd, book_cl, book_size);
        qso_rslv_feed_stream(0, book_fill, book_size, win, WIN_BYTES, slots, nslots,
                             card_emit, &w);
        snap.total = w.total;
        phase = PH_PAGE;
        break;
    }
    case PH_PAGE: {
        struct log_row rows[LOG_VIS];
        struct log_win w;
        uint32_t top, vis, lo, hi;

        top = want_top;
        if (top > snap.total)
            top = snap.total;
        vis = snap.total - top;
        if (vis > LOG_VIS)
            vis = LOG_VIS;
        hi = snap.total - top;                  /* file-order window [lo, hi) */
        lo = hi - vis;
        snap.top = top;
        log_win_reset(&w, rows, vis, lo, hi);
        fat_reader_open(&book_rd, book_cl, book_size);
        qso_rslv_feed_stream(0, book_fill, book_size, win, WIN_BYTES, slots, nslots,
                             card_emit, &w);
        publish_page(rows, w.got);
        phase = PH_IDLE;
        break;
    }
    default:
        break;
    }
}

void log_start(void)
{
    memset(&snap, 0, sizeof snap);
    memset(&flt, 0, sizeof flt);
    flt_on = 0;
    tbl_ready = 0;
    snap.state = LGB_READING;
    want_top = 0;
    phase = PH_START;
}

void log_rescan(void)
{
    if (phase != PH_IDLE || snap.state == LGB_READING)
        return;
    tbl_ready = 0;                              /* the file may have changed */
    snap.state = LGB_READING;
    phase = PH_OPEN;                            /* start_mem keeps its span */
}

/* set (or clear, @f NULL) the search filter, then re-count and re-page.
 * The id table does not depend on the filter, so re-use it when it is built. */
void log_search_set(const struct log_filter *f)
{
    if (phase != PH_IDLE || snap.state == LGB_READING)
        return;                                 /* mid-read: ignore */
    if (f) {
        flt = *f;
        flt_on = log_filter_active(f);
    } else {
        memset(&flt, 0, sizeof flt);
        flt_on = 0;
    }
    want_top = 0;
    snap.state = LGB_READING;
    phase = tbl_ready ? PH_COUNT : PH_OPEN;
}

void log_filter_get(struct log_filter *f)
{
    *f = flt;
}

int log_filter_on(void)
{
    return flt_on;
}

void log_scroll(int rows)
{
    long t;

    if (snap.state != LGB_READY)
        return;
    t = (long)snap.top + rows;
    if (t < 0)
        t = 0;
    if (snap.total > LOG_VIS && (uint32_t)t > snap.total - LOG_VIS)
        t = (long)(snap.total - LOG_VIS);
    else if (snap.total <= LOG_VIS)
        t = 0;
    if ((uint32_t)t == snap.top)
        return;
    want_top = (uint32_t)t;
    snap.state = LGB_READING;
    phase = PH_PAGE;
}

int log_busy(void)
{
    return 0;                                   /* nothing is written yet */
}

void log_leaving(void)
{
    phase = PH_IDLE;
}

void log_snap_get(struct log_snap *s)
{
    taskENTER_CRITICAL();
    *s = snap;
    taskEXIT_CRITICAL();
}
