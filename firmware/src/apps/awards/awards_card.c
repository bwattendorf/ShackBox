/* AWARDS.BIN's card driver (the firmware; not in the host test): lends the
 * engine its RAM, reads the radio's own ADIF logs off the card, and writes
 * the ADIF export. The logs are opened read-only and never changed; the
 * export (EXPORT.ADI) and the marker (AWARDS.CFG) are the app's own files
 * in \SHACKBOX\LOGS, written crash-safe (a stream, then a rename).
 *
 * Nothing here receives audio, tunes or keys: it is files and counting. */
#define LOG_TAG "awards"
#include "awards_work.h"

#include <string.h>

#include "FreeRTOS.h"
#include "task.h"

#include "app_kit.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "sd_paths.h"

/* winning-non-deleted resolution of the one logbook (shared with the station
 * page); compiled as its own file (in AWARDS_PAGE and APP_SRC) */
#include "qso_resolve.h"

#define SCRATCH_BYTES  32768u           /* streaming other logs, and the export output */
#define MIN_LOG_BYTES  65536u           /* a span must leave at least this for the main log */
#define POTA_FILES_MAX 64               /* POTA/SOTA day logs read in one scan */
#define READ_CHUNK     4096u
#define DATE           0x5D97           /* 2026-12-23: a file's date without a clock (as memory.c) */

/* the lent RAM, kept across rescans (app_kit_spans gives it once) */
static uint8_t *span_at;
static uint32_t span_len;
static int span_got;

/* the partition (set each scan from the span) */
static uint8_t *scratch;                /* SCRATCH_BYTES */
static uint32_t *seen_mem;              /* the cross-file "count once" set */
static uint32_t seen_words;
static uint8_t *cty_mem;                /* the prefix table's text and index */
static uint8_t *log_buf;                /* the kept main log */
static uint32_t log_cap, log_got;

/* the scan */
static int phase;
enum { PH_IDLE, PH_START, PH_CTY, PH_BOOKLOG, PH_APPLOG, PH_POTA_LIST, PH_POTA_READ, PH_EMLOG, PH_FINISH };
static int any_log;
static char pota_names[POTA_FILES_MAX][13];
static uint32_t pota_dir;
static int pota_n, pota_at;

/* the one logbook, kept so the export can re-read it from the card */
static struct fat_reader book_rd;
static uint32_t book_cl, book_file_size;
static uint32_t book_to_export;         /* numbered winning records above the marker */

/* the export */
static int exp_state;
static uint32_t exp_since, exp_through, exp_records, exp_remaining;
static struct fat_stream exp_fs;

static struct aw_snap snap;             /* the gui task reads a copy with aw_snap() */

static void export_step(void);
static uint32_t read_marker(void);

/* the BOOK id table carved from log_buf, aligned (the Cortex-A9 faults on an
 * unaligned uint32_t); sized from the span so 50,000 ids fit */
static struct qso_rslot *book_table(uint32_t *nslots)
{
    uint32_t pad = (uint32_t)((4u - ((uintptr_t)log_buf & 3u)) & 3u);
    *nslots = (log_cap > pad ? log_cap - pad : 0) / (uint32_t)sizeof(struct qso_rslot);
    return (struct qso_rslot *)(log_buf + pad);
}

static void set_err(const char *what, int r)
{
    format(snap.err, (int)sizeof snap.err, "%s: %s", what, error_name(r));
    snap.state = AW_ERROR;
    phase = PH_IDLE;
}

/* the end of the last whole ADIF record in @buf[0..n] (after its <EOR>),
 * so an incomplete tail is left out; 0 if none is complete */
static uint32_t last_record_end(const uint8_t *buf, uint32_t n)
{
    for (uint32_t i = n; i >= 4; i--) {
        const uint8_t *p = &buf[i - 4];
        if (p[0] == '<' && (p[1] | 0x20) == 'e' && (p[2] | 0x20) == 'o' && (p[3] | 0x20) == 'r') {
            uint32_t e = i;             /* step past a ">" or "R>" that may follow */
            while (e < n && buf[e] != '>')
                e++;
            if (e < n)
                e++;
            return e;
        }
    }
    return 0;
}

/* read up to @cap bytes of @name in folder @dir into @dest; *@got the bytes.
 * 0, E_NOFILE, or a card error. Whole sectors; a bigger file is truncated. */
static int read_file(uint32_t dir, const char *name, uint8_t *dest, uint32_t cap, uint32_t *got)
{
    struct fat_reader rd;
    uint32_t cl, size, want, at = 0;
    int r;

    *got = 0;
    if ((r = fat_find_in(dir, name, 0, &cl, &size)))
        return r;
    if (!size)
        return 0;
    fat_reader_open(&rd, cl, size);
    want = size;
    if (want > (cap / 512u) * 512u)
        want = (cap / 512u) * 512u;
    while (at < want) {
        uint32_t n = want - at > READ_CHUNK ? READ_CHUNK : want - at;
        if ((r = fat_read_at(&rd, at, dest + at, n)))
            return r;
        at += n;
    }
    *got = at < size ? at : size;
    return 0;
}

/* read an ADIF log, trimmed to whole records */
static int read_adif(uint32_t dir, const char *name, uint8_t *dest, uint32_t cap, uint32_t *got)
{
    int r = read_file(dir, name, dest, cap, got);
    if (!r && *got) {
        uint32_t e = last_record_end(dest, *got);
        if (e)
            *got = e;
    }
    return r;
}

/* a POTA/SOTA ADIF file into the scratch, fed through, not kept */
static int feed_pota(const char *name)
{
    uint32_t got;
    int r = read_adif(pota_dir, name, scratch, SCRATCH_BYTES, &got);
    if (r == E_NOFILE)
        return 0;
    if (r)
        return r;
    if (got) {
        aw_core_feed_once(scratch, got);
        any_log = 1;
        snap.logs++;
    }
    return 0;
}

static void collect_pota(const char *name, uint32_t size, int is_dir, void *ctx)
{
    (void)size;
    (void)ctx;
    size_t len = name ? strlen(name) : 0;
    char c0;

    if (is_dir || pota_n >= POTA_FILES_MAX || len < 5 || len > 12)
        return;
    c0 = (char)(name[0] | 0x20);
    if ((c0 != 'a' && c0 != 'h') || !strchr(name, '.'))
        return;
    memcpy(pota_names[pota_n], name, len + 1);
    pota_n++;
}

static void start_mem(void)
{
    uint32_t work_sz = aw_core_work_size();
    uint8_t *at;
    uint32_t len;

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
    if (!span_at || span_len < work_sz + SCRATCH_BYTES + MIN_LOG_BYTES) {
        snap.state = AW_NOMEM;
        phase = PH_IDLE;
        return;
    }
    if (aw_core_reset(span_at, work_sz)) {
        snap.state = AW_NOMEM;
        phase = PH_IDLE;
        return;
    }
    at = span_at + work_sz;
    len = span_len - work_sz;
    while ((uintptr_t)at & 3u) {        /* the card reads into it (drivers/sd.h) */
        at++;
        len--;
    }
    scratch = at;
    at += SCRATCH_BYTES;
    len -= SCRATCH_BYTES;
    /* the cross-file "count once" set: a quarter of the rest (word-aligned),
     * so a contact in the one logbook and in an old file counts once. It
     * lives through every feed phase, beside the BOOK id table. */
    {
        uint32_t pad = (uint32_t)((4u - ((uintptr_t)at & 3u)) & 3u);
        uint32_t seen_bytes;
        at += pad;
        len = len > pad ? len - pad : 0;
        seen_bytes = (len / 4u) & ~3u;
        seen_mem = (uint32_t *)at;
        seen_words = seen_bytes / 4u;
        at += seen_bytes;
        len -= seen_bytes;
    }
    cty_mem = at;                       /* the prefix table carves off the front */
    log_buf = at;                       /* ... then the kept log takes the rest */
    log_cap = len;
    log_got = 0;
    aw_core_dedup_reset(seen_mem, seen_words);
    snap.marker = read_marker();        /* read early: BOOK counts exports above it */
    phase = PH_CTY;
}

/* load CTY.CSV as the prefix table if it is on the card and leaves room */
static void do_cty(void)
{
    uint32_t dir, cl, size, got, index_sz, text_room, line = 0;
    int kind = 0, r;

    phase = PH_BOOKLOG;
    if (sdp_find(SDP_CONFIG, CTY_FILE, &dir, &cl, &size) || !size)
        return;
    if (read_file(dir, CTY_FILE, cty_mem, log_cap, &got) || !got)
        return;
    index_sz = aw_core_table_size(cty_mem, got, 0);
    if (!index_sz)
        return;
    text_room = ((got + 511u) / 512u) * 512u;
    if (text_room + index_sz + MIN_LOG_BYTES > log_cap)
        return;                         /* no room: run without a table */
    r = aw_core_table_load(cty_mem, got, 0, cty_mem + text_room, index_sz, &line, &kind);
    if (r < 0) {
        snap.table_err_line = line;
        snap.table_err_kind = kind;
        return;
    }
    snap.have_table = 1;
    snap.table_entities = (uint32_t)r;
    log_buf = cty_mem + text_room + index_sz;
    log_cap -= text_room + index_sz;
}

/* feed one winning, non-deleted record of BOOK\LOG.ADI to the tracker, count
 * it toward the export if it is numbered above the marker, and remember its
 * signature so the same contact in an old file counts once */
static void book_feed(const uint8_t *rec, uint32_t n, void *user)
{
    uint32_t id, rev;
    int del;

    (void)user;
    aw_core_feed_once(rec, n);
    if (qso_rec_id(rec, n, &id, &rev, &del) && !del && id > snap.marker)
        book_to_export++;
}

/* qso_rd512: read whole sectors of BOOK at @off into @dst (0 ok, else error) */
static int book_fill(void *user, uint32_t off, uint8_t *dst, uint32_t n)
{
    (void)user;
    return fat_read_at(&book_rd, off, dst, n);
}

/* The one whole-radio logbook, up to 50,000 contacts (11 MB): far too big
 * for any buffer, so it is read from the card TWICE through a small window
 * (scratch), never held whole. Pass one notes every id/rev/del into a table
 * carved from the app's own memory (log_buf), sized from the span so it does
 * not overflow; pass two feeds the winning, non-deleted record of each id.
 * log_truncated (the "+" on the page) is set only if a log really does not
 * fit: more ids than the table holds, or a record bigger than the window. */
static void do_booklog(void)
{
    uint32_t dir, cl, size, nslots;
    struct qso_rslot *slots;
    int r;

    phase = PH_APPLOG;
    book_cl = 0;
    book_file_size = 0;
    book_to_export = 0;
    if ((r = sdp_find(SDP_BOOK, BOOK_LOG_FILE, &dir, &cl, &size))) {
        if (r != E_NOFILE)
            set_err("log", r);
        return;
    }
    if (!size)
        return;
    book_cl = cl;                       /* kept so the export can re-read it */
    book_file_size = size;
    slots = book_table(&nslots);
    if (!nslots) {                      /* no room for even a small table */
        snap.log_truncated = 1;
        return;
    }
    fat_reader_open(&book_rd, cl, size);
    if (qso_rslv_scan_stream(0, book_fill, size, scratch, SCRATCH_BYTES, slots, nslots))
        snap.log_truncated = 1;         /* more ids than fit, or a huge record */
    fat_reader_open(&book_rd, cl, size);    /* rewind for pass two */
    if (qso_rslv_feed_stream(0, book_fill, size, scratch, SCRATCH_BYTES, slots,
                             nslots, book_feed, 0))
        snap.log_truncated = 1;
    any_log = 1;
    snap.logs++;
    format(snap.log_src, (int)sizeof snap.log_src, "%s", BOOK_LOG_FILE);
}

static void do_applog(void)
{
    uint32_t dir, cl, size;
    int r;

    phase = PH_POTA_LIST;
    if ((r = sdp_find(SDP_LOGS, APPLOG_FILE, &dir, &cl, &size))) {
        if (r != E_NOFILE)
            set_err("log", r);
        return;
    }
    if ((r = read_adif(dir, APPLOG_FILE, log_buf, log_cap, &log_got))) {
        set_err("log", r);
        return;
    }
    if (log_got) {
        aw_core_feed_once(log_buf, log_got);
        any_log = 1;
        snap.logs++;
        format(snap.log_src, (int)sizeof snap.log_src, "%s", APPLOG_FILE);
    }
}

static void do_pota_list(void)
{
    phase = PH_POTA_READ;
    pota_n = 0;
    pota_at = 0;
    if (sdp_new_dir(SDP_POTA, &pota_dir) && sdp_old_dir(SDP_POTA, &pota_dir))
        return;
    fat_dir(pota_dir, collect_pota, 0);
}

static void do_pota_read(void)
{
    if (pota_at >= pota_n) {
        phase = PH_EMLOG;
        return;
    }
    int r = feed_pota(pota_names[pota_at]);   /* one file a poll */
    if (r && r != E_NOFILE)
        LOGW("POTA log %s not read: %s", pota_names[pota_at], error_name(r));
    pota_at++;
}

static void do_emlog(void)
{
    uint32_t dir, got;
    int r;

    phase = PH_FINISH;
    if ((r = sdp_new_dir(SDP_LOGS, &dir)) && (r = sdp_old_dir(SDP_LOGS, &dir)))
        return;
    r = read_adif(dir, EMG_ADIF_FILE, scratch, SCRATCH_BYTES, &got);
    if (r == E_NOFILE)
        return;
    if (r) {
        LOGW("emergency log not read: %s", error_name(r));
        return;
    }
    if (got) {
        aw_core_feed_once(scratch, got);
        any_log = 1;
        snap.logs++;
    }
}

/* the marker (AWARDS.CFG "MARK=<n>") in \SHACKBOX\LOGS */
static uint32_t read_marker(void)
{
    uint32_t dir, cl, size, mark = 0;
    uint8_t buf[64];

    if (sdp_find(SDP_LOGS, AWARDS_MARK, &dir, &cl, &size) || !size || size > sizeof buf)
        return 0;
    if (fat_load(cl, size, buf, sizeof buf))
        return 0;
    for (uint32_t i = 0; i + 5 <= size; i++)
        if (!memcmp(buf + i, "MARK=", 5)) {
            for (uint32_t j = i + 5; j < size && buf[j] >= '0' && buf[j] <= '9'; j++)
                mark = mark * 10u + (uint32_t)(buf[j] - '0');
            break;
        }
    return mark;
}

static int write_marker(uint32_t mark)
{
    uint32_t dir;
    char line[32];
    int n, r;

    if ((r = sdp_write_dir(SDP_LOGS, DATE, 0, &dir)))
        return r;
    n = format(line, (int)sizeof line, "MARK=%lu\n", (unsigned long)mark);
    return fat_done(fat_write(dir, AWARDS_MARK, (const uint8_t *)line, (uint32_t)n, DATE, 0));
}

static void do_finish(void)
{
    aw_core_totals(&snap.counted, &snap.skipped, &snap.overflow);
    /* snap.marker was read in start_mem; book_to_export was counted while the
     * one logbook was fed (its numbered winning records above the marker) */
    snap.to_export = book_to_export;
    snap.state = any_log ? AW_DONE : AW_NOLOG;
    phase = PH_IDLE;
}

/* ---- the public card driver ---- */

void aw_start(void)
{
    memset(&snap, 0, sizeof snap);
    snap.state = AW_READING;
    any_log = 0;
    exp_state = AWX_IDLE;
    phase = PH_START;
}

void aw_rescan(void)
{
    if (phase != PH_IDLE || snap.state == AW_READING || exp_state == AWX_RUNNING)
        return;
    memset(&snap, 0, sizeof snap);
    snap.state = AW_READING;
    any_log = 0;
    phase = PH_START;                   /* start_mem reuses the span it has */
}

void aw_poll(void)
{
    if (exp_state == AWX_RUNNING) {
        export_step();
        return;
    }
    switch (phase) {
    case PH_START: start_mem(); break;
    case PH_CTY: do_cty(); break;
    case PH_BOOKLOG: do_booklog(); break;
    case PH_APPLOG: do_applog(); break;
    case PH_POTA_LIST: do_pota_list(); break;
    case PH_POTA_READ: do_pota_read(); break;
    case PH_EMLOG: do_emlog(); break;
    case PH_FINISH: do_finish(); break;
    default: break;
    }
}

int aw_busy(void)
{
    return exp_state == AWX_RUNNING;
}

void aw_leaving(void)
{
    if (exp_state == AWX_RUNNING)
        fat_stream_cancel(&exp_fs);
    exp_state = AWX_IDLE;
    phase = PH_IDLE;
}

void aw_snap(struct aw_snap *s)
{
    taskENTER_CRITICAL();
    *s = snap;
    taskEXIT_CRITICAL();
}

/* ---- the export ---- */

void aw_export_begin(void)
{
    if (snap.state != AW_DONE && snap.state != AW_NOLOG)
        return;
    if (exp_state == AWX_RUNNING)
        return;
    exp_since = snap.marker;
    exp_through = snap.marker;
    exp_records = 0;
    exp_remaining = snap.to_export;
    if (!exp_remaining) {
        exp_state = AWX_NONE;
        return;
    }
    memset(&exp_fs, 0, sizeof exp_fs);
    exp_state = AWX_RUNNING;
}

/* the export's running tally, carried through qso_rslv_feed_stream's emit */
struct exp_ctx {
    uint32_t since;     /* the marker: only numbered contacts above it */
    uint32_t through;   /* the highest id written */
    uint32_t records;
    int err;            /* a card write failed */
};

/* qso_rslv_feed_stream gives only winning, non-deleted records; write the
 * numbered ones above the marker to the export stream (the one logbook's
 * contacts, not just the old APPLOG) */
static void export_emit(const uint8_t *rec, uint32_t n, void *user)
{
    struct exp_ctx *c = user;
    uint32_t id, rev;
    int del;

    if (c->err)
        return;
    if (!qso_rec_id(rec, n, &id, &rev, &del) || del || id <= c->since)
        return;                         /* unnumbered, deleted, or at/below the marker */
    if (fat_stream_add(&exp_fs, rec, n)) {
        c->err = 1;
        return;
    }
    c->records++;
    if (id > c->through)
        c->through = id;
}

/* Write EXPORT.ADI of the ONE logbook's numbered contacts above the marker,
 * winning revision, non-deleted: BOOK\LOG.ADI streamed from the card once
 * (never held whole), so the export carries every contact, not only the old
 * APPLOG. Done in one step (seconds for a big log, like the scan); the page
 * shows "exporting" until it finishes. */
static void export_step(void)
{
    static const char head[] = "ShackBox: export for upload\n<ADIF_VER:5>3.1.8<EOH>\n";
    struct exp_ctx c = { exp_since, exp_since, 0, 0 };
    struct qso_rslot *slots;
    uint32_t nslots, dir;
    int r;

    slots = book_table(&nslots);
    if (!book_file_size || !nslots) {   /* no one logbook, or no room for the table */
        exp_state = AWX_NONE;
        return;
    }
    if (fat_stream_add(&exp_fs, (const uint8_t *)head, sizeof head - 1)) {
        fat_stream_cancel(&exp_fs);
        exp_state = AWX_ERROR;
        format(snap.err, (int)sizeof snap.err, "export: card error");
        return;
    }
    fat_reader_open(&book_rd, book_cl, book_file_size);
    qso_rslv_scan_stream(0, book_fill, book_file_size, scratch, SCRATCH_BYTES, slots, nslots);
    fat_reader_open(&book_rd, book_cl, book_file_size);     /* rewind for pass two */
    qso_rslv_feed_stream(0, book_fill, book_file_size, scratch, SCRATCH_BYTES, slots,
                         nslots, export_emit, &c);
    if (c.err) {
        fat_stream_cancel(&exp_fs);
        exp_state = AWX_ERROR;
        format(snap.err, (int)sizeof snap.err, "export: card error");
        return;
    }
    if ((r = sdp_write_dir(SDP_LOGS, DATE, 0, &dir)) ||
        (r = fat_done(fat_stream_end(&exp_fs, dir, AWARDS_EXPORT, DATE, 0)))) {
        fat_stream_cancel(&exp_fs);
        exp_state = AWX_ERROR;
        format(snap.err, (int)sizeof snap.err, "export: %s", error_name(r));
        return;
    }
    if ((r = write_marker(c.through)))
        LOGW("export written, marker not saved: %s", error_name(r));
    taskENTER_CRITICAL();
    snap.marker = c.through;
    snap.to_export = 0;
    taskEXIT_CRITICAL();
    exp_records = c.records;
    exp_through = c.through;
    exp_remaining = 0;
    exp_state = AWX_DONE;
    LOGI("exported %lu contacts through #%lu to %s", (unsigned long)exp_records,
         (unsigned long)exp_through, AWARDS_EXPORT);
}

int aw_export_state(uint32_t *records, uint32_t *remaining)
{
    if (records)
        *records = exp_records;
    if (remaining)
        *remaining = exp_remaining;
    return exp_state;
}
