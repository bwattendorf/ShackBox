/* See log_card.h. The one logbook is up to 11 MB, so it is read from the
 * card by streaming (app/qso_resolve.c), never held whole; the id table is
 * carved from the app's own span. Reading is the remote task's; the GUI
 * reads a snapshot. Nothing here keys or tunes. */
#define LOG_TAG "logapp"
#include "log_card.h"


#include "FreeRTOS.h"
#include "task.h"

#include "app_kit.h"
#include "errors.h"
#include "fat.h"
#include "kit_launch.h"
#include "lib.h"
#include "log.h"
#include "log_edit.h"
#include "log_import.h"
#include "log_search.h"
#include "qso_resolve.h"
#include "sd_paths.h"
#include "shackbox_logj.h"

#define IMP_MAX_FILES 24
#define IMP_NAME 16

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
enum { PH_IDLE, PH_START, PH_OPEN, PH_COUNT, PH_PAGE, PH_FIND, PH_WRITE, PH_EXPORT, PH_IMPORT };
static uint32_t want_top;               /* the view asked for */
static int tbl_ready;                   /* the id table is built (filter re-use) */

/* correct / delete: find the winning record, edit a copy, append the result */
static struct log_edit draft;           /* the contact being corrected */
static uint32_t find_id;                /* the id PH_FIND is looking for */
static uint8_t recbuf[512];             /* the found record, then the one to write */
static uint32_t recn;
static int ed_state;            /* LGE_* from log_card.h */

/* export (one file per format, a date range, on the logbook library) */
static struct fat_stream exp_fs;
static uint8_t exp_line[512];           /* the parse scratch for one record */
static uint8_t exp_out[640];            /* one formatted record */
static int exp_fmt;
static uint32_t exp_from, exp_to;
static uint32_t exp_records;

/* import (\SHACKBOX\LOGS\IMPORT, whole-log: dedup, then append new contacts) */
static struct imp_slot *imp_tab;        /* the dedup set, carved from the span */
static uint32_t imp_n;
static struct qso_rslot *rslv_tab;      /* a smaller resolver table beside it */
static uint32_t rslv_n;
static uint32_t imp_max_id;             /* the highest id seen: new ones follow */
static uint32_t imp_book_dir;           /* BOOK's directory, for appends */
static uint32_t imp_done, imp_skip, imp_bad;
static char imp_files[IMP_MAX_FILES][IMP_NAME];
static int imp_nfiles;
static int imp_err;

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

/* the export file name for a format */
static const char *export_name(int fmt)
{
    switch (fmt) {
    case SBX_LOGJ_EXPORT_FULL: return LOG_EXP_FULL;
    case SBX_LOGJ_EXPORT_POTA: return LOG_EXP_POTA;
    case SBX_LOGJ_EXPORT_WWFF: return LOG_EXP_WWFF;
    case SBX_LOGJ_EXPORT_SOTA: return LOG_EXP_SOTA;
    case SBX_LOGJ_EXPORT_TQSL: return LOG_EXP_TQSL;
    default:                   return 0;
    }
}

/* the export's running tally, carried through qso_rslv_feed_stream's emit */
struct export_ctx {
    const char *my_call;
    uint32_t records;
    int err;
};

/* a winning, non-deleted record: write it in the chosen format, in range */
static void export_emit(const uint8_t *rec, uint32_t n, void *user)
{
    struct export_ctx *c = (struct export_ctx *)user;
    int k;

    if (c->err)
        return;
    k = sbx_logj_export_record(rec, n, exp_fmt, c->my_call ? c->my_call : "",
                               exp_from, exp_to, exp_line, sizeof exp_line,
                               exp_out, sizeof exp_out);
    if (k < 0) {
        c->err = 1;
        return;
    }
    if (k == 0)
        return;                         /* out of range, or not in this file */
    if (fat_stream_add(&exp_fs, exp_out, (uint32_t)k)) {
        c->err = 1;
        return;
    }
    c->records++;
}

/* ---- import (whole log): build the dedup set, then append new contacts ---- */

static int book_fill(void *user, uint32_t off, uint8_t *dst, uint32_t n);

/* split the id-table region into a resolver table and the dedup set */
static void import_mem(void)
{
    uint8_t *base = (uint8_t *)slots;
    uint32_t region = nslots * (uint32_t)sizeof *slots;
    uint32_t rbytes = region * 2u / 5u;
    uint8_t *ip;

    rslv_tab = (struct qso_rslot *)base;
    rslv_n = rbytes / (uint32_t)sizeof *rslv_tab;
    ip = base + rbytes;
    ip = (uint8_t *)(((uintptr_t)ip + 7u) & ~(uintptr_t)7u);
    imp_tab = (struct imp_slot *)ip;
    imp_n = (uint32_t)((base + region) - ip) / (uint32_t)sizeof *imp_tab;
}

/* a winning existing contact: add its key to the dedup set */
static void imp_build_emit(const uint8_t *rec, uint32_t n, void *user)
{
    uint32_t h = 0;
    int band = 0, cls = 0, kr;
    int64_t stamp = 0;

    (void)user;
    kr = sbx_logj_import_key(rec, n, exp_line, sizeof exp_line, &h, &band, &cls, &stamp);
    if (kr)
        imp_seen(imp_tab, imp_n, h, band, cls, stamp, kr == 2);
}

/* an imported record: skip a dup, else append it as a new contact */
static void imp_file_emit(const uint8_t *rec, uint32_t n, void *user)
{
    uint32_t h = 0;
    int band = 0, cls = 0, kr, k, r;
    int64_t stamp = 0;

    (void)user;
    if (imp_err)
        return;
    kr = sbx_logj_import_key(rec, n, exp_line, sizeof exp_line, &h, &band, &cls, &stamp);
    if (kr == 0) {
        imp_bad++;                              /* no call: skip and count */
        return;
    }
    if (imp_seen(imp_tab, imp_n, h, band, cls, stamp, kr == 2)) {
        imp_skip++;                             /* already in the log (or this file) */
        return;
    }
    if (!log_edit_load(rec, n, &draft)) {
        imp_bad++;
        return;
    }
    k = log_edit_import_record(&draft, ++imp_max_id, exp_out, sizeof exp_out);
    if (k <= 0) {
        imp_bad++;
        return;
    }
    r = fat_append(imp_book_dir, BOOK_LOG_FILE, exp_out, (uint32_t)k, 0, 0);
    if (r) {
        imp_err = r;
        return;
    }
    imp_done++;
}

/* collect the IMPORT folder's file names (the files are read after the walk) */
static void imp_collect(const char *name, uint32_t size, int is_dir, void *ctx)
{
    (void)size;
    (void)ctx;
    if (is_dir || imp_nfiles >= IMP_MAX_FILES)
        return;
    format(imp_files[imp_nfiles], IMP_NAME, "%s", name);
    imp_nfiles++;
}

/* the whole-log import, in one step (seconds, like the export) */
static void import_step(void)
{
    uint32_t dir, cl, size;
    int r;

    imp_done = imp_skip = imp_bad = 0;
    imp_err = 0;
    imp_max_id = 0;
    import_mem();
    if (!rslv_n || !imp_n) {
        ed_state = LGE_FAIL;
        phase = PH_IDLE;
        return;
    }
    imp_reset(imp_tab, imp_n);

    r = sdp_find(SDP_BOOK, BOOK_LOG_FILE, &dir, &cl, &size);
    if (r && r != E_NOFILE) {
        ed_state = LGE_FAIL;
        phase = PH_IDLE;
        return;
    }
    imp_book_dir = dir;
    if (!r && size) {                           /* fold existing contacts into the set */
        fat_reader_open(&book_rd, cl, size);
        qso_rslv_scan_stream(0, book_fill, size, win, WIN_BYTES, rslv_tab, rslv_n);
        for (uint32_t i = 0; i < rslv_n; i++)   /* new ids follow the highest seen */
            if (rslv_tab[i].id > imp_max_id)
                imp_max_id = rslv_tab[i].id;
        fat_reader_open(&book_rd, cl, size);
        qso_rslv_feed_stream(0, book_fill, size, win, WIN_BYTES, rslv_tab, rslv_n,
                             imp_build_emit, 0);
    }

    imp_nfiles = 0;
    sdp_each(SDP_IMPORT, imp_collect, 0);
    for (int f = 0; f < imp_nfiles && !imp_err; f++) {
        if (sdp_find(SDP_IMPORT, imp_files[f], &dir, &cl, &size) || !size)
            continue;
        fat_reader_open(&book_rd, cl, size);    /* book_rd now reads the import file */
        qso_rslv_scan_stream(0, book_fill, size, win, WIN_BYTES, rslv_tab, rslv_n);
        fat_reader_open(&book_rd, cl, size);
        qso_rslv_feed_stream(0, book_fill, size, win, WIN_BYTES, rslv_tab, rslv_n,
                             imp_file_emit, 0);
    }
    if (imp_err) {
        ed_state = LGE_FAIL;
        phase = PH_IDLE;
        return;
    }
    ed_state = LGE_DONE;
    tbl_ready = 0;                               /* re-read with the new contacts */
    snap.state = LGB_READING;
    phase = PH_OPEN;
}

/* PH_FIND's emit: keep the winning record whose id is the one we want */
static void find_emit(const uint8_t *rec, uint32_t n, void *user)
{
    uint32_t id = 0;

    (void)user;
    qso_rec_id(rec, n, &id, 0, 0);
    if (id == find_id && n <= sizeof recbuf) {
        memcpy(recbuf, rec, n);
        recn = n;
    }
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
    case PH_FIND: {                             /* read the winning record for find_id */
        recn = 0;
        fat_reader_open(&book_rd, book_cl, book_size);
        qso_rslv_feed_stream(0, book_fill, book_size, win, WIN_BYTES, slots, nslots,
                             find_emit, 0);
        if (recn && log_edit_load(recbuf, recn, &draft))
            ed_state = LGE_READY;
        else
            ed_state = LGE_FAIL;
        phase = PH_IDLE;
        break;
    }
    case PH_WRITE: {                            /* append recbuf to BOOK\LOG.ADI */
        uint32_t dir, cl, size;
        int r;

        if ((r = sdp_find(SDP_BOOK, BOOK_LOG_FILE, &dir, &cl, &size))) {
            ed_state = LGE_FAIL;
            set_err("log", r);
            return;
        }
        r = fat_append(dir, BOOK_LOG_FILE, recbuf, recn, 0, 0);
        if (r) {
            ed_state = LGE_FAIL;
            set_err("write", r);
            return;
        }
        ed_state = LGE_DONE;
        tbl_ready = 0;                          /* the log changed: re-read it */
        snap.state = LGB_READING;
        phase = PH_OPEN;
        break;
    }
    case PH_EXPORT: {                           /* one file of the chosen format */
        struct export_ctx c = { kit_launch_arg("call"), 0, 0 };
        const char *name = export_name(exp_fmt);
        uint8_t hdr[96];
        uint32_t dir;
        int hn, r;

        exp_records = 0;
        hn = sbx_logj_export_header(exp_fmt, hdr, sizeof hdr);
        if (hn <= 0 || !name) {
            ed_state = LGE_FAIL;
            phase = PH_IDLE;
            return;
        }
        memset(&exp_fs, 0, sizeof exp_fs);
        if (fat_stream_add(&exp_fs, hdr, (uint32_t)hn)) {
            fat_stream_cancel(&exp_fs);
            ed_state = LGE_FAIL;
            phase = PH_IDLE;
            return;
        }
        fat_reader_open(&book_rd, book_cl, book_size);     /* read the log while writing */
        qso_rslv_feed_stream(0, book_fill, book_size, win, WIN_BYTES, slots, nslots,
                             export_emit, &c);
        if (c.err) {
            fat_stream_cancel(&exp_fs);
            ed_state = LGE_FAIL;
            phase = PH_IDLE;
            return;
        }
        if ((r = sdp_write_dir(SDP_LOGS, 0, 0, &dir)) ||
            (r = fat_done(fat_stream_end(&exp_fs, dir, name, 0, 0)))) {
            fat_stream_cancel(&exp_fs);
            ed_state = LGE_FAIL;
            phase = PH_IDLE;
            return;
        }
        exp_records = c.records;
        ed_state = LGE_DONE;
        phase = PH_IDLE;
        break;
    }
    case PH_IMPORT:
        import_step();
        break;
    default:
        break;
    }
}

void log_start(void)
{
    memset(&snap, 0, sizeof snap);
    log_filter_all(&flt);
    flt_on = 0;
    tbl_ready = 0;
    ed_state = LGE_IDLE;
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
        log_filter_all(&flt);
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

/* --- correct and delete (docs/LOGGING_DESIGN.md C1.1): both APPEND a record
 * to BOOK\LOG.ADI; the file is never rewritten in place. --- */

/* begin a correction: read the winning record for @id into the draft. The
 * screen waits for log_edit_status() == LGE_READY, then edits the draft. */
int log_correct_begin(uint32_t id)
{
    if (phase != PH_IDLE || snap.state == LGB_READING || !tbl_ready)
        return -1;
    find_id = id;
    recn = 0;
    ed_state = LGE_FINDING;
    phase = PH_FIND;
    return 0;
}

struct log_edit *log_edit_draft(void)
{
    return &draft;
}

int log_edit_status(void)
{
    return ed_state;                            /* LE_* */
}

void log_edit_clear(void)
{
    if (ed_state != LGE_WRITING)                 /* never while a write is in flight */
        ed_state = LGE_IDLE;
}

/* save the corrected draft as a new revision (serialise here, append in the
 * poll). 0 queued, -1 refused (not ready, or it would not fit). */
int log_correct_commit(void)
{
    int n;

    if (ed_state != LGE_READY || phase != PH_IDLE)
        return -1;
    n = log_edit_record(&draft, recbuf, sizeof recbuf);
    if (n <= 0) {
        ed_state = LGE_FAIL;
        return -1;
    }
    recn = (uint32_t)n;
    ed_state = LGE_WRITING;
    phase = PH_WRITE;
    return 0;
}

/* delete contact @id (winning revision @rev): append a deletion record. */
int log_delete(uint32_t id, uint32_t rev)
{
    int n;

    if (!id || phase != PH_IDLE || snap.state == LGB_READING)
        return -1;
    n = log_edit_delete_record(id, rev, recbuf, sizeof recbuf);
    if (n <= 0)
        return -1;
    recn = (uint32_t)n;
    ed_state = LGE_WRITING;
    phase = PH_WRITE;
    return 0;
}

/* export the one logbook in @fmt (SBX_LOGJ_EXPORT_*) for dates in [from, to]
 * (0 = open). One file per format in \SHACKBOX\LOGS; the log is read, never
 * changed. 0 queued, -1 refused (busy, or the id table is not built yet). */
int log_export_begin(int fmt, uint32_t from, uint32_t to)
{
    if (phase != PH_IDLE || snap.state == LGB_READING || !tbl_ready || !book_size)
        return -1;
    if (!export_name(fmt))
        return -1;
    exp_fmt = fmt;
    exp_from = from;
    exp_to = to;
    ed_state = LGE_WRITING;
    phase = PH_EXPORT;
    return 0;
}

uint32_t log_export_count(void)
{
    return exp_records;
}

/* import every ADIF file in \SHACKBOX\LOGS\IMPORT (whole log): a contact that
 * matches one already in the log, or a copy earlier in the same import, is
 * skipped (so the same file twice adds nothing); a record with no call is
 * skipped and counted; the rest are appended as new contacts. 0 queued, -1
 * refused. Watch log_edit_status() for LGE_DONE/LGE_FAIL. */
int log_import_begin(void)
{
    if (phase != PH_IDLE || snap.state == LGB_READING || !nslots)
        return -1;
    ed_state = LGE_WRITING;
    phase = PH_IMPORT;
    return 0;
}

uint32_t log_import_count(void)
{
    return imp_done;
}

uint32_t log_import_skipped(void)
{
    return imp_skip;
}

uint32_t log_import_bad(void)
{
    return imp_bad;
}

int log_busy(void)
{
    return phase == PH_WRITE || phase == PH_FIND || phase == PH_EXPORT ||
           phase == PH_IMPORT || ed_state == LGE_WRITING;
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
