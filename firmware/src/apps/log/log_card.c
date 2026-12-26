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
#include "log_tidy.h"
#include "qso_resolve.h"
#include "sd_paths.h"
#include "shackbox_logj.h"

#define IMP_MAX_FILES 24
#define IMP_NAME 16

#define WIN_BYTES 4096u                 /* the streaming window (whole sectors) */
#define FLUSH_BYTES 65536u              /* fat_stream parts: a whole number of
                                         * clusters (64 KB fits any cluster) */

/* the lent RAM, kept across passes */
static uint8_t *span_at;
static uint32_t span_len;
static int span_got;

/* the partition */
static uint8_t *win;                    /* WIN_BYTES: the streaming window */
static uint8_t *flush;                  /* FLUSH_BYTES: the fat_stream batch */
static struct qso_rslot *slots;
static uint32_t nslots;

/* the one logbook on the card */
static struct fat_reader book_rd;
static uint32_t book_cl, book_size;

/* the scan */
static int phase;
enum { PH_IDLE, PH_START, PH_OPEN, PH_COUNT, PH_PAGE, PH_FIND, PH_WRITE, PH_EXPORT,
       PH_IMPORT, PH_BACKUP, PH_TIDY };
static uint32_t want_top;               /* the view asked for */
static int tbl_ready;                   /* the id table is built (filter re-use) */
static int recovered;                   /* crash recovery has run this session */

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
static uint32_t imp_done, imp_skip, imp_bad, imp_unchk;
static char imp_files[IMP_MAX_FILES][IMP_NAME];
static int imp_nfiles;
static int imp_err;
static int imp_award;                   /* "awards only": keep out of LOG.ADI */
static const char *imp_target;          /* the file new contacts are appended to */

/* tidy / backup */
static uint32_t tidy_kept;              /* contacts the last tidy wrote to LOG.NEW */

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

/* A batching writer over exp_fs. fat_stream parts must be a whole number of
 * clusters except the last (fat.h), so record-sized adds are gathered into
 * `flush` (FLUSH_BYTES, a whole number of clusters) and flushed in full
 * chunks; slab_end adds the remainder as the last part and names the file.
 * A failed fat_stream_add has already cancelled the chain (fat.h). */
static uint32_t slab_n;
static int slab_err;

static void slab_begin(void)
{
    slab_n = 0;
    slab_err = 0;
    memset(&exp_fs, 0, sizeof exp_fs);
}

static void slab_add(const uint8_t *d, uint32_t m)
{
    if (slab_err)
        return;
    while (m) {
        uint32_t room = FLUSH_BYTES - slab_n;
        uint32_t k = m < room ? m : room;
        int r;

        memcpy(flush + slab_n, d, k);
        slab_n += k;
        d += k;
        m -= k;
        if (slab_n == FLUSH_BYTES) {            /* a full part (whole clusters) */
            if ((r = fat_stream_add(&exp_fs, flush, FLUSH_BYTES))) {
                slab_err = r;
                return;
            }
            slab_n = 0;
        }
    }
}

/* 0 (the file is named), else the card error. */
static int slab_end(uint32_t dir, const char *name)
{
    int r;

    if (slab_err)
        return slab_err;                        /* a failed add already cancelled */
    if (slab_n && (r = fat_stream_add(&exp_fs, flush, slab_n)))
        return r;                               /* the last part; it cancelled too */
    return fat_done(fat_stream_end(&exp_fs, dir, name, 0, 0));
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
    slab_add(exp_out, (uint32_t)k);
    if (slab_err) {
        c->err = 1;
        return;
    }
    c->records++;
}

/* ---- tidy and backup (docs/LOGGING_DESIGN.md C1.1) ---- */

static int book_fill(void *user, uint32_t off, uint8_t *dst, uint32_t n);

/* a winning, non-deleted record: append it verbatim to the stream (LOG.NEW) */
struct tidy_ctx {
    uint32_t kept;
    int err;
};

static void tidy_emit(const uint8_t *rec, uint32_t n, void *user)
{
    struct tidy_ctx *c = (struct tidy_ctx *)user;

    if (c->err)
        return;
    slab_add(rec, n);
    if (slab_err) {
        c->err = 1;
        return;
    }
    c->kept++;
}

/* count every record (QSO_R_ALL) of the file book_rd now reads */
struct count_ctx {
    uint32_t n;
};

static void count_emit(const uint8_t *rec, uint32_t n, void *user)
{
    (void)rec, (void)n;
    ((struct count_ctx *)user)->n++;
}

/* the newest contact's QSO_DATE (for a backup file's name) */
struct bk_ctx {
    uint32_t max_date;
};

static void bk_date_cb(const struct sbx_logj_entry *e, void *user)
{
    struct bk_ctx *c = (struct bk_ctx *)user;

    if (e->date > c->max_date)
        c->max_date = e->date;
}

static void bk_date_emit(const uint8_t *rec, uint32_t n, void *user)
{
    uint8_t line[512];

    sbx_logj_read(rec, n, line, sizeof line, 0, bk_date_cb, user, 0);
}

/* ---- import (whole log): build the dedup set, then append new contacts ---- */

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
    int band = 0, cls = 0, kr, k, r, seen;
    int64_t stamp = 0;

    (void)user;
    if (imp_err)
        return;
    kr = sbx_logj_import_key(rec, n, exp_line, sizeof exp_line, &h, &band, &cls, &stamp);
    if (kr == 0) {
        imp_bad++;                              /* no call: skip and count */
        return;
    }
    seen = imp_seen(imp_tab, imp_n, h, band, cls, stamp, kr == 2);
    if (seen == IMP_DUP) {
        imp_skip++;                             /* already in the log (or this file) */
        return;
    }
    if (seen == IMP_FULL)
        imp_unchk++;                            /* kept, but could not be checked */
    if (!log_edit_load(rec, n, &draft)) {
        imp_bad++;
        return;
    }
    k = log_edit_import_record(&draft, ++imp_max_id, exp_out, sizeof exp_out);
    if (k <= 0) {
        imp_bad++;
        return;
    }
    r = fat_append(imp_book_dir, imp_target, exp_out, (uint32_t)k, 0, 0);
    if (r) {
        imp_err = r;
        return;
    }
    imp_done++;
}

/* fold one existing file's winning contacts into the dedup set, so a contact
 * already in it is not imported again; if @for_maxid, note its highest id so
 * new ones in that file continue after it. 0, E_NOFILE (nothing) or a card error. */
static int imp_fold_existing(const char *name, int for_maxid)
{
    uint32_t dir, cl, size;
    int r = sdp_find(SDP_BOOK, name, &dir, &cl, &size);

    if (r == E_NOFILE || !size)
        return 0;
    if (r)
        return r;
    fat_reader_open(&book_rd, cl, size);
    qso_rslv_scan_stream(0, book_fill, size, win, WIN_BYTES, rslv_tab, rslv_n);
    if (for_maxid)
        for (uint32_t i = 0; i < rslv_n; i++)
            if (rslv_tab[i].id > imp_max_id)
                imp_max_id = rslv_tab[i].id;
    fat_reader_open(&book_rd, cl, size);
    qso_rslv_feed_stream(0, book_fill, size, win, WIN_BYTES, rslv_tab, rslv_n,
                         imp_build_emit, 0);
    return 0;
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

/* one import, in one step (seconds, like the export). Whole-log appends new
 * contacts to LOG.ADI; "awards only" appends them to AWDLOG.ADI instead (kept
 * out of the browsable log, folded into the award marks by needed_card), and
 * dedups against both LOG.ADI and AWDLOG.ADI so nothing is double-counted. */
static void import_step(void)
{
    uint32_t dir, cl, size;

    imp_done = imp_skip = imp_bad = imp_unchk = 0;
    imp_err = 0;
    imp_max_id = 0;
    imp_target = imp_award ? BOOK_AWDLOG_FILE : BOOK_LOG_FILE;
    import_mem();
    if (!rslv_n || !imp_n) {
        ed_state = LGE_FAIL;
        phase = PH_IDLE;
        return;
    }
    imp_reset(imp_tab, imp_n);

    if (sdp_write_dir(SDP_BOOK, 0, 0, &imp_book_dir)) {   /* where appends go */
        ed_state = LGE_FAIL;
        phase = PH_IDLE;
        return;
    }
    /* fold existing contacts in so they are not imported again. Whole-log:
     * LOG.ADI (and new ids follow its highest). Awards-only: LOG.ADI too (so a
     * logged contact is not re-added), plus AWDLOG.ADI (new ids follow ITS
     * highest, a separate id space from LOG.ADI). */
    if (imp_fold_existing(BOOK_LOG_FILE, !imp_award) ||
        (imp_award && imp_fold_existing(BOOK_AWDLOG_FILE, 1))) {
        ed_state = LGE_FAIL;
        phase = PH_IDLE;
        return;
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
    if (!imp_award) {                           /* LOG.ADI grew: re-read the browse */
        tbl_ready = 0;
        snap.state = LGB_READING;
        phase = PH_OPEN;
    } else {
        phase = PH_IDLE;                        /* LOG.ADI unchanged */
    }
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
    if (!span_at || span_len < WIN_BYTES + FLUSH_BYTES + 512u) {
        snap.state = LGB_NOMEM;
        phase = PH_IDLE;
        return;
    }
    at = span_at;
    len = span_len;
    win = at;
    at += WIN_BYTES;
    len -= WIN_BYTES;
    flush = at;                                             /* the fat_stream batch */
    at += FLUSH_BYTES;
    len -= FLUSH_BYTES;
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
        if (!recovered) {                       /* finish an interrupted tidy first */
            log_recover();
            recovered = 1;
        }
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
        slab_begin();
        slab_add(hdr, (uint32_t)hn);
        fat_reader_open(&book_rd, book_cl, book_size);     /* read the log while writing */
        qso_rslv_feed_stream(0, book_fill, book_size, win, WIN_BYTES, slots, nslots,
                             export_emit, &c);
        if ((c.err && !slab_err) ||
            (!slab_err && (r = sdp_write_dir(SDP_LOGS, 0, 0, &dir)))) {
            fat_stream_cancel(&exp_fs);          /* a format/dir error: drop the chain */
            ed_state = LGE_FAIL;
            phase = PH_IDLE;
            return;
        }
        if (slab_err || (r = slab_end(dir, name))) {   /* a card error (already cancelled) */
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
    case PH_BACKUP: {                           /* a verbatim dated copy of LOG.ADI */
        struct bk_ctx bc = { 0 };
        char name[13];
        uint32_t dir, cl, size, off;
        int r;

        fat_reader_open(&book_rd, book_cl, book_size);   /* newest date -> the name */
        qso_rslv_feed_stream(0, book_fill, book_size, win, WIN_BYTES, slots, nslots,
                             bk_date_emit, &bc);
        sdp_book_backup_name(name, bc.max_date);

        slab_begin();                            /* a verbatim copy, batched */
        fat_reader_open(&book_rd, book_cl, book_size);
        for (off = 0; off < book_size && !slab_err;) {
            uint32_t k = book_size - off;

            if (k > WIN_BYTES)
                k = WIN_BYTES;
            if ((r = fat_read_at(&book_rd, off, win, k))) {
                fat_stream_cancel(&exp_fs);
                ed_state = LGE_FAIL;
                phase = PH_IDLE;
                return;
            }
            slab_add(win, k);
            off += k;
        }
        if (slab_err || (r = sdp_find(SDP_BOOK, BOOK_LOG_FILE, &dir, &cl, &size))) {
            if (!slab_err)
                fat_stream_cancel(&exp_fs);
            ed_state = LGE_FAIL;
            phase = PH_IDLE;
            return;
        }
        if ((r = slab_end(dir, name))) {
            ed_state = LGE_FAIL;
            phase = PH_IDLE;
            return;
        }
        ed_state = LGE_DONE;
        phase = PH_IDLE;
        break;
    }
    case PH_TIDY: {                             /* compact to LOG.NEW, check, rename */
        struct tidy_ctx tc = { 0, 0 };
        struct count_ctx cc = { 0 };
        struct qso_rstream t;
        uint32_t dir, cl, size;
        int r, step;

        slab_begin();                            /* 1) winning records -> LOG.NEW */
        fat_reader_open(&book_rd, book_cl, book_size);
        qso_rslv_feed_stream(0, book_fill, book_size, win, WIN_BYTES, slots, nslots,
                             tidy_emit, &tc);
        if (tc.err) {                            /* a card write failed (already cancelled) */
            ed_state = LGE_FAIL;
            phase = PH_IDLE;
            return;
        }
        if ((r = sdp_find(SDP_BOOK, BOOK_LOG_FILE, &dir, &cl, &size))) {
            fat_stream_cancel(&exp_fs);
            ed_state = LGE_FAIL;
            phase = PH_IDLE;
            return;
        }
        if ((r = slab_end(dir, BOOK_NEW_FILE))) {
            ed_state = LGE_FAIL;
            phase = PH_IDLE;
            return;
        }
        /* 2) check LOG.NEW reads whole and holds exactly the kept records */
        if ((r = sdp_find(SDP_BOOK, BOOK_NEW_FILE, &dir, &cl, &size)) || !size) {
            ed_state = LGE_FAIL;
            phase = PH_IDLE;
            return;
        }
        fat_reader_open(&book_rd, cl, size);
        qso_rslv_start(&t, 0);
        do {
            step = qso_rslv_step(&t, 0, book_fill, size, win, WIN_BYTES, 0, 0,
                                 QSO_R_ALL, count_emit, &cc);
        } while (step == 1);
        if (step < 0 || cc.n != tc.kept) {       /* not whole: drop LOG.NEW, keep LOG.ADI */
            fat_delete(dir, BOOK_NEW_FILE);
            ed_state = LGE_FAIL;
            phase = PH_IDLE;
            return;
        }
        /* 3) rename: LOG.ADI -> LOG.BAK, LOG.NEW -> LOG.ADI (recovery finishes a cut) */
        fat_delete(dir, BOOK_BAK_FILE);          /* rename does not overwrite */
        if ((r = fat_rename(dir, BOOK_LOG_FILE, BOOK_BAK_FILE)) ||
            (r = fat_rename(dir, BOOK_NEW_FILE, BOOK_LOG_FILE))) {
            ed_state = LGE_FAIL;                  /* log_recover() puts LOG.ADI back */
            phase = PH_IDLE;
            return;
        }
        /* 4) the caches point at the old offsets now: drop them (never stale) */
        fat_delete(dir, BOOK_IDX_FILE);
        fat_delete(dir, BOOK_CALLS_FILE);
        tidy_kept = tc.kept;
        ed_state = LGE_DONE;
        tbl_ready = 0;
        snap.state = LGB_READING;
        phase = PH_OPEN;
        break;
    }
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
    imp_award = 0;
    ed_state = LGE_WRITING;
    phase = PH_IMPORT;
    return 0;
}

/* "awards only": import for the award marks, kept out of the browsable log
 * (AWDLOG.ADI, folded by needed_card). 0 queued, -1 refused. */
int log_import_awards_begin(void)
{
    if (phase != PH_IDLE || snap.state == LGB_READING || !nslots)
        return -1;
    imp_award = 1;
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

uint32_t log_import_unchecked(void)
{
    return imp_unchk;
}

/* back up the one logbook as a verbatim dated copy. 0 queued, -1 refused. */
int log_backup_begin(void)
{
    if (phase != PH_IDLE || snap.state == LGB_READING || !tbl_ready || !book_size)
        return -1;
    ed_state = LGE_WRITING;
    phase = PH_BACKUP;
    return 0;
}

/* tidy the one logbook (compact winners, check, rename). 0 queued, -1 refused. */
int log_tidy_begin(void)
{
    if (phase != PH_IDLE || snap.state == LGB_READING || !tbl_ready || !book_size)
        return -1;
    tidy_kept = 0;
    ed_state = LGE_WRITING;
    phase = PH_TIDY;
    return 0;
}

uint32_t log_tidy_kept(void)
{
    return tidy_kept;
}

/* Finish an interrupted tidy, or restore the backup, so LOG.ADI is whole and
 * no contact is lost. Pure recovery decision in log_tidy.c; here it reads
 * which of the three files exist and carries out the renames/deletes. */
int log_recover(void)
{
    uint32_t dir, cl, size;
    int present = 0, act;

    if (sdp_find(SDP_BOOK, BOOK_LOG_FILE, &dir, &cl, &size) == 0)
        present |= TDY_ADI;
    if (sdp_find(SDP_BOOK, BOOK_BAK_FILE, &dir, &cl, &size) == 0)
        present |= TDY_BAK;
    if (sdp_find(SDP_BOOK, BOOK_NEW_FILE, &dir, &cl, &size) == 0)
        present |= TDY_NEW;
    act = tidy_recover(present);
    if (!act)
        return 0;
    if (sdp_write_dir(SDP_BOOK, 0, 0, &dir))    /* the BOOK folder (it exists) */
        return 0;
    if (act & TDY_DELETE_NEW)
        fat_delete(dir, BOOK_NEW_FILE);
    if (act & TDY_RENAME_NEW_TO_ADI)
        fat_rename(dir, BOOK_NEW_FILE, BOOK_LOG_FILE);
    if (act & TDY_RENAME_BAK_TO_ADI)
        fat_rename(dir, BOOK_BAK_FILE, BOOK_LOG_FILE);
    if (act & (TDY_RENAME_NEW_TO_ADI | TDY_RENAME_BAK_TO_ADI)) {
        fat_delete(dir, BOOK_IDX_FILE);         /* the caches may be stale now */
        fat_delete(dir, BOOK_CALLS_FILE);
    }
    return act;
}

int log_busy(void)
{
    return phase == PH_WRITE || phase == PH_FIND || phase == PH_EXPORT ||
           phase == PH_IMPORT || phase == PH_BACKUP || phase == PH_TIDY ||
           ed_state == LGE_WRITING;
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
