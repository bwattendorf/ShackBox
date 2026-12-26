/* The one whole-radio logbook and its only writer: see qso_log.h. */
#include "FreeRTOS.h"
#include "task.h"
#include "qso_log.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"
#include "shackbox_logj.h"

#undef LOG_TAG
#define LOG_TAG "qsolog"

#define RETRY   pdMS_TO_TICKS(10000)    /* a card that failed: tried again after this */
#define DATE    0x5D91                  /* 2026-12-17: a file's date when the contact has none */
#define QSO_TAIL (8u * 1024u)           /* the tail read to find the last id and the recent list */

enum { K_ADI, K_STA };                  /* a queued line's file */

/* ---- shared with the remote task, under the critical section ---- */
static struct {
    uint8_t kind;                       /* K_ADI or K_STA */
    uint16_t date, time;                /* FAT's */
    int n;
    char line[QSO_LINE_MAX];
} pend[QSO_PEND];                        /* oldest first */
static int pend_n;
static uint32_t next_id = 1;            /* the next id qso_save gives */
static int id_known;                    /* the tail has been scanned for the last id */
static struct qso_log_status st;

/* the recent contacts, newest last, raw journal records (filled by the
 * remote task from the tail; read by qso_recent as a snapshot) */
static struct {
    char line[QSO_LINE_MAX];
    int n;
} recent[QSO_RECENT_N];
static int recent_n;                    /* how many are filled (0..QSO_RECENT_N) */
static uint32_t recent_seq;             /* bumped when the recent list changes */

/* ---- the worked-before request and a small answer cache ---- */
struct wb_ans { uint32_t hash; int band, cls, ans; int used; };
static struct wb_ans wb_cache[64];
static int wb_cache_at;
static struct {
    int state;                          /* 0 idle, 1 start, 2 searching */
    uint32_t target;
    int band, cls;
    uint32_t lo, hi;
    struct fat_reader rd;
} wb;

/* ---- the remote task's own ---- */
static uint32_t jdir, jdir_of;          /* BOOK's folder for this ic705_dir; 0 not known */
static int need_nl[2];                  /* a file may end inside a cut line: K_ADI, K_STA */
static int failed;
static TickType_t failed_at;
static int want_scan = 1;               /* the tail not yet scanned this mount */
static char wbuf[QSO_LINE_MAX + 2];
static uint8_t tail[QSO_TAIL + 512] __attribute__((aligned(4)));

static void changed(void)               /* inside the critical section */
{
    st.seq++;
}

static uint16_t fat_date(uint32_t d)
{
    if (d / 10000 < 1980 || d / 10000 > 2107)
        return DATE;
    return (uint16_t)((d / 10000 - 1980) << 9 | (d / 100 % 100) << 5 | d % 100);
}

static uint16_t fat_time(uint32_t t)
{
    return (uint16_t)((t / 10000) << 11 | (t / 100 % 100) << 5 | t % 100 / 2);
}

/* queue a built line of @n bytes for file @kind, stamped @date/@time (a
 * contact's; 0 0 for none): 0, or -1 when QSO_PEND are already waiting */
static int queue(int kind, const char *line, int n, uint32_t date, uint32_t time)
{
    int r = -1;

    if (n <= 0 || n > QSO_LINE_MAX)
        return -1;
    taskENTER_CRITICAL();
    if (pend_n < QSO_PEND) {
        pend[pend_n].kind = (uint8_t)kind;
        memcpy(pend[pend_n].line, line, (unsigned)n);
        pend[pend_n].n = n;
        pend[pend_n].date = date ? fat_date(date) : DATE;
        pend[pend_n].time = date ? fat_time(time) : 0;
        pend_n++;
        st.full = 0;
        changed();
        r = 0;
    } else {
        st.full = 1;
        changed();
    }
    taskEXIT_CRITICAL();
    return r;
}

/* ---- GUI side ---- */

int qso_save(struct sbx_logj_entry *e)
{
    char line[QSO_LINE_MAX];
    uint32_t id = 0;
    int n, ready, full;

    if (!e)
        return -1;
    taskENTER_CRITICAL();
    ready = id_known;
    full = pend_n >= QSO_PEND;
    if (ready && !full)
        id = next_id++;
    else
        st.full = full;
    taskEXIT_CRITICAL();
    if (!ready || full)
        return -1;                      /* not ready, or the queue is full: the caller is told */
    e->id = id;
    e->rev = 0;
    n = sbx_logj_write(e, (uint8_t *)line, sizeof line);
    if (n < 0)                          /* will not fit a line: nothing queued (the id just skips) */
        return -1;
    if (queue(K_ADI, line, n, e->date, e->time))
        return -1;
    return (int)id;
}

/* parse one ADIF record and save it (its strings live in the line buffer
 * only during the callback, so qso_save, which serialises at once, is
 * called there) */
static int adif_save_result;
static void adif_cb(const struct sbx_logj_entry *src, void *user)
{
    struct sbx_logj_entry e = *src;

    (void)user;
    e.id = 0;
    e.rev = 0;
    adif_save_result = qso_save(&e);
}

int qso_save_adif(const char *adif, int n)
{
    uint8_t lb[QSO_LINE_MAX];
    int got;

    if (!adif || n <= 0)
        return -1;
    adif_save_result = -1;
    got = sbx_logj_read((const uint8_t *)adif, (uint32_t)n, lb, sizeof lb, 0, adif_cb, 0, 0);
    return got >= 1 ? adif_save_result : -1;
}

int qso_del(uint32_t id, uint32_t rev)
{
    struct sbx_logj_entry e;
    char line[QSO_LINE_MAX];
    int n;

    if (!id)
        return -1;
    memset(&e, 0, sizeof e);
    e.id = id;
    e.rev = rev + 1;
    e.deleted = 1;
    e.tsrc = 'M';
    n = sbx_logj_write(&e, (uint8_t *)line, sizeof line);
    if (n < 0)
        return -1;
    return queue(K_ADI, line, n, 0, 0);
}

int qso_status(uint32_t id, uint32_t rev, int service, int state_, uint32_t yyyymmdd)
{
    char line[QSO_LINE_MAX];
    int n = sbx_logj_status_write(id, rev, service, state_, yyyymmdd, (uint8_t *)line, sizeof line);

    if (n <= 0 || n + 2 > (int)sizeof line)
        return -1;
    line[n++] = '\r';                   /* one status line to a line (as the records are) */
    line[n++] = '\n';
    return queue(K_STA, line, n, yyyymmdd, 0);
}

/* sbx_logj_read always calls its callback, so a count-only read needs one */
static void nop_cb(const struct sbx_logj_entry *src, void *user)
{
    (void)src;
    (void)user;
}

/* copy the one parsed record out; its strings point into the line buffer
 * sbx_logj_read was given (the caller's), so they live as long as it does */
static void one_cb(const struct sbx_logj_entry *src, void *user)
{
    *(struct sbx_logj_entry *)user = *src;
}

int qso_recent(int i, struct sbx_logj_entry *e, uint8_t *line, uint32_t cap)
{
    char data[QSO_LINE_MAX];
    int ok = 0, n = 0;

    if (i < 0 || !e || !line || cap < QSO_LINE_MAX)
        return 0;
    taskENTER_CRITICAL();
    if (i < recent_n) {                 /* the newest is the last filled */
        n = recent[recent_n - 1 - i].n;
        if (n > 0 && (unsigned)n <= sizeof data) {
            memcpy(data, recent[recent_n - 1 - i].line, (unsigned)n);
            ok = 1;
        }
    }
    taskEXIT_CRITICAL();
    if (!ok)
        return 0;
    memset(e, 0, sizeof *e);
    return sbx_logj_read((const uint8_t *)data, (uint32_t)n, line, cap, 0, one_cb, e, 0) >= 1 ? 1 : 0;
}

void qso_worked_ask(const char *call, int band, int class)
{
    uint32_t h = sbx_logj_call_hash32(call);

    taskENTER_CRITICAL();
    for (int k = 0; k < (int)(sizeof wb_cache / sizeof wb_cache[0]); k++)
        if (wb_cache[k].used && wb_cache[k].hash == h && wb_cache[k].band == band &&
            wb_cache[k].cls == class) {
            taskEXIT_CRITICAL();
            return;                     /* already answered */
        }
    if (wb.state == 0) {                /* one request at a time */
        wb.state = 1;
        wb.target = h;
        wb.band = band;
        wb.cls = class;
    }
    taskEXIT_CRITICAL();
}

int qso_worked_answer(const char *call, int band, int class)
{
    uint32_t h = sbx_logj_call_hash32(call);
    int r = QSO_WB_PENDING;

    taskENTER_CRITICAL();
    for (int k = 0; k < (int)(sizeof wb_cache / sizeof wb_cache[0]); k++)
        if (wb_cache[k].used && wb_cache[k].hash == h && wb_cache[k].band == band &&
            wb_cache[k].cls == class) {
            r = wb_cache[k].ans;
            break;
        }
    taskEXIT_CRITICAL();
    return r;
}

void qso_log_status(struct qso_log_status *s)
{
    taskENTER_CRITICAL();
    *s = st;
    s->pend = pend_n;
    s->next_id = next_id;
    taskEXIT_CRITICAL();
}

/* ---- the card (remote task) ---- */

static void wb_store(int ans)           /* cache the worked-before answer, clear the request */
{
    taskENTER_CRITICAL();
    wb_cache[wb_cache_at].hash = wb.target;
    wb_cache[wb_cache_at].band = wb.band;
    wb_cache[wb_cache_at].cls = wb.cls;
    wb_cache[wb_cache_at].ans = ans;
    wb_cache[wb_cache_at].used = 1;
    wb_cache_at = (wb_cache_at + 1) % (int)(sizeof wb_cache / sizeof wb_cache[0]);
    wb.state = 0;
    taskEXIT_CRITICAL();
}

/* BOOK's folder: where the log is, else where new files go */
static int open_dir(uint16_t date, uint16_t time)
{
    uint32_t cl, size;
    int r;

    if (!ic705_dir)
        return E_NOCARD;
    if (jdir && jdir_of == ic705_dir)
        return 0;
    jdir = 0;
    r = sdp_find(SDP_BOOK, BOOK_LOG_FILE, &jdir, &cl, &size);
    if (r == E_NOFILE)
        r = sdp_write_dir(SDP_BOOK, date, time, &jdir);
    if (r) {
        jdir = 0;
        return r;
    }
    jdir_of = ic705_dir;
    return 0;
}

/* read the last QSO_TAIL bytes of file @cl/@size into tail[]: the bytes
 * read, or -1 (card error); *@from is the file offset the tail starts at */
static int read_tail(uint32_t cl, uint32_t size, uint32_t *from)
{
    struct fat_reader rd;
    uint32_t off = 0, want;

    if (size > QSO_TAIL)
        off = (size - QSO_TAIL) & ~511u;        /* a sector's start */
    want = size - off;
    fat_reader_open(&rd, cl, size);
    if (fat_read_at(&rd, off, tail, want))
        return -1;
    *from = off;
    return (int)want;
}

struct scan { uint32_t max_id; };

static void scan_cb(const struct sbx_logj_entry *e, void *user)
{
    struct scan *s = user;

    if (e->id > s->max_id)
        s->max_id = e->id;
}

/* @p's five bytes are "<EOR>", in any case */
static int is_eor(const uint8_t *p)
{
    static const char *t = "<EOR>";

    for (int i = 0; i < 5; i++) {
        uint8_t c = p[i];
        if (c >= 'a' && c <= 'z')
            c = (uint8_t)(c - 32);
        if (c != (uint8_t)t[i])
            return 0;
    }
    return 1;
}

/* keep a whole record, newest at the end (a ring of QSO_RECENT_N) */
static void recent_add(const uint8_t *rec, int n)
{
    taskENTER_CRITICAL();
    if (recent_n < QSO_RECENT_N) {
        memcpy(recent[recent_n].line, rec, (unsigned)n);
        recent[recent_n].n = n;
        recent_n++;
    } else {
        memmove(&recent[0], &recent[1], (QSO_RECENT_N - 1) * sizeof recent[0]);
        memcpy(recent[QSO_RECENT_N - 1].line, rec, (unsigned)n);
        recent[QSO_RECENT_N - 1].n = n;
    }
    recent_seq++;
    taskEXIT_CRITICAL();
}

/* the newest QSO_RECENT_N whole records from the tail bytes */
static void fill_recent(const uint8_t *buf, int len)
{
    int start = 0;

    taskENTER_CRITICAL();
    recent_n = 0;
    taskEXIT_CRITICAL();
    for (int i = 0; i + 5 <= len; i++) {
        if (buf[i] == '<' && is_eor(buf + i)) {
            int end = i + 5, s = start, n;

            while (s < end && (buf[s] == '\r' || buf[s] == '\n' || buf[s] == ' '))
                s++;
            n = end - s;
            if (n > 0 && n <= QSO_LINE_MAX) {
                char lb[QSO_LINE_MAX];

                if (sbx_logj_read(buf + s, (uint32_t)n, (uint8_t *)lb, sizeof lb, 0, nop_cb, 0, 0) >= 1)
                    recent_add(buf + s, n);     /* a whole record */
            }
            start = end;
            i = end - 1;
        }
    }
}

/* find the last id and the newest records from the tail */
static void scan_tail(void)
{
    uint32_t dir, cl, size = 0, from = 0, skipped = 0;
    struct scan s = { 0 };
    char lb[QSO_LINE_MAX];
    int n;

    if (!ic705_dir || sdp_find(SDP_BOOK, BOOK_LOG_FILE, &dir, &cl, &size) || !size) {
        want_scan = 0;
        taskENTER_CRITICAL();
        id_known = 1;                   /* no log yet: ids start at 1 */
        recent_n = 0;
        taskEXIT_CRITICAL();
        return;
    }
    n = read_tail(cl, size, &from);
    if (n < 0) {
        LOGW("%s: the tail not read", BOOK_LOG_FILE);
        return;                         /* want_scan stays set: tried again next poll */
    }
    want_scan = 0;
    sbx_logj_read(tail, (uint32_t)n, (uint8_t *)lb, sizeof lb, 0, scan_cb, &s, &skipped);
    fill_recent(tail, n);
    taskENTER_CRITICAL();
    if (s.max_id + 1 > next_id)         /* never lower it: a pending save may hold a higher id */
        next_id = s.max_id + 1;
    id_known = 1;
    changed();
    taskEXIT_CRITICAL();
    LOGI("%s: last id %lu (tail %d B)", BOOK_LOG_FILE, (unsigned long)s.max_id, n);
}

/* the queued lines appended: 0 or an E_ code */
static int flush(void)
{
    for (;;) {
        uint16_t date = DATE, time = 0;
        int n, k = 0, r, kind;
        const char *name;

        taskENTER_CRITICAL();
        n = pend_n ? pend[0].n : 0;
        kind = pend_n ? pend[0].kind : 0;
        if (n) {
            date = pend[0].date;
            time = pend[0].time;
        }
        taskEXIT_CRITICAL();
        if (!n)
            return 0;
        if ((r = open_dir(date, time)))
            return r;
        name = kind == K_STA ? BOOK_STA_FILE : BOOK_LOG_FILE;
        if (need_nl[kind]) {            /* the file may end inside a cut line */
            wbuf[k++] = '\r';
            wbuf[k++] = '\n';
        }
        taskENTER_CRITICAL();
        memcpy(wbuf + k, pend[0].line, (unsigned)n);
        taskEXIT_CRITICAL();
        r = fat_append(jdir, name, (const uint8_t *)wbuf, (uint32_t)(n + k), date, time);
        if (r) {
            need_nl[kind] = 1;          /* some of it may be there */
            LOGW("%s: a line not written: %s", name, error_name(r));
            return r;
        }
        need_nl[kind] = 0;
        taskENTER_CRITICAL();
        pend_n--;
        memmove(&pend[0], &pend[1], (unsigned)pend_n * sizeof pend[0]);
        if (kind == K_ADI)
            st.written++;
        st.error = 0;
        changed();
        taskEXIT_CRITICAL();
        if (kind == K_ADI)
            want_scan = 1;              /* the recent list and (for an import's gap) ids may change */
    }
}

/* one step of the worked-before binary search over CALLS.IDX */
static void wb_step(void)
{
    uint32_t dir, cl, size, mid, sector, off, h;
    uint8_t sec[512] __attribute__((aligned(4)));
    int r;

    if (wb.state == 1) {                /* start: find and open the table */
        if (!ic705_dir || (r = sdp_find(SDP_BOOK, BOOK_CALLS_FILE, &dir, &cl, &size))) {
            wb_store(QSO_WB_UNKNOWN);   /* no table: not known */
            return;
        }
        if (size < SBX_LOGJ_CALLTABLE_ENTRY) {
            wb_store(QSO_WB_UNKNOWN);
            return;
        }
        fat_reader_open(&wb.rd, cl, size);
        wb.lo = 0;
        wb.hi = size / SBX_LOGJ_CALLTABLE_ENTRY;
        wb.state = 2;
        return;
    }
    if (wb.lo >= wb.hi) {
        wb_store(QSO_WB_NEVER);         /* not in the table */
        return;
    }
    mid = wb.lo + (wb.hi - wb.lo) / 2;
    sector = mid / SBX_LOGJ_CALLTABLE_PER_SECTOR;
    {
        uint32_t at = sector * 512u;        /* read only what the file holds in this sector */
        uint32_t rn = wb.rd.size - at < 512u ? wb.rd.size - at : 512u;

        if (fat_read_at(&wb.rd, at, sec, rn)) {
            wb_store(QSO_WB_UNKNOWN);       /* a card error: not known */
            return;
        }
    }
    off = (mid % SBX_LOGJ_CALLTABLE_PER_SECTOR) * SBX_LOGJ_CALLTABLE_ENTRY;
    h = sbx_logj_calltable_hash(sec + off);
    if (h == wb.target)
        wb_store(sbx_logj_calltable_worked(sec + off, wb.band, wb.cls) ? QSO_WB_WORKED : QSO_WB_NOT);
    else if (h < wb.target)
        wb.lo = mid + 1;
    else
        wb.hi = mid;
}

void qso_log_poll(void)
{
    int r = 0, wb_busy;

    if (want_scan)
        scan_tail();
    if (failed && xTaskGetTickCount() - failed_at < RETRY)
        return;
    failed = 0;
    r = flush();
    taskENTER_CRITICAL();
    wb_busy = wb.state != 0;
    taskEXIT_CRITICAL();
    if (!r && wb_busy)
        wb_step();
    if (r) {
        taskENTER_CRITICAL();
        st.error = r;
        changed();
        taskEXIT_CRITICAL();
        failed = 1;
        failed_at = xTaskGetTickCount();
    }
}
