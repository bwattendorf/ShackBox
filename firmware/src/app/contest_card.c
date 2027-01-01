/* MENU > FIELD > CONTEST and the card: see contest_card.h */
#include "FreeRTOS.h"
#include "task.h"
#include "contest_card.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "page_mem.h"
#include "remote.h"
#include "sd_paths.h"

#undef LOG_TAG
#define LOG_TAG "contest"

#define RETRY   pdMS_TO_TICKS(10000)    /* a card that failed: tried again after this */
#define DATE    0x5D91                  /* 2026-12-17: a file's date with no clock */

/* The book: from the heap while the page is open. While the journal is
 * read (CC_READING) it is the remote task's; then (CC_READY) the GUI
 * task's. A page closed during the reading leaves it to the remote task
 * (orphan), which gives it back when the reading ends. */
static struct contest_book *book;
static struct contest_book *orphan;
static int want_read;

/* under the critical section */
static struct contest_card_status st;
static struct {
    char line[CONTEST_LINE_MAX];
    int n;
    uint16_t date, time;                /* FAT's */
} pend[CONTEST_PEND];                   /* oldest first */
static int pend_n;
static int want_new;
/* the export's part: the GUI fills it while x_n is 0, the remote task
 * writes it from here (in .bss: never given back under it) */
static char xbuf[CONTEST_CHUNK];
static int x_n, x_first;
static char x_name[13];

/* the remote task's own */
static uint32_t jdir, jdir_of;          /* the journal's folder, for this ic705_dir; 0 not known */
static int need_nl;                     /* the file may end inside a line: start with CR LF */
static int failed;
static TickType_t failed_at;
static char wbuf[CONTEST_LINE_MAX + 2];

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

/* ---------------------------------------------------------- GUI side */

int contest_card_open(void)
{
    struct contest_book *b;

    if (book)
        return 0;
    if (!(b = page_mem_take(sizeof *b, "contest log"))) {
        taskENTER_CRITICAL();
        st.state = CC_NOMEM;
        changed();
        taskEXIT_CRITICAL();
        return -1;
    }
    contest_book_clear(b);
    taskENTER_CRITICAL();
    book = b;
    want_read = 1;
    st.state = CC_READING;
    st.no_card = st.bad_read = 0;
    memset(&st.load, 0, sizeof st.load);
    st.new_state = st.new_k = 0;
    st.export_error = 0;
    changed();
    taskEXIT_CRITICAL();
    return 0;
}

void contest_card_close(void)
{
    struct contest_book *b;

    taskENTER_CRITICAL();
    b = book;
    book = 0;
    if (b && st.state == CC_READING && !want_read) {
        orphan = b;                     /* being read: the remote task gives it back */
        b = 0;
    }
    want_read = 0;
    st.state = CC_CLOSED;
    changed();
    taskEXIT_CRITICAL();
    vPortFree(b);                       /* the lines and the export part waiting stay */
}

struct contest_book *contest_card_book(void)
{
    return st.state == CC_READY ? book : 0;
}

void contest_card_status(struct contest_card_status *s)
{
    taskENTER_CRITICAL();
    *s = st;
    s->pend = pend_n;
    s->export_busy = x_n > 0;
    taskEXIT_CRITICAL();
}

int contest_card_line(const char *line, int n, uint32_t date, uint32_t time)
{
    int r = -1;

    if (n <= 0 || n > CONTEST_LINE_MAX)
        return -1;
    taskENTER_CRITICAL();
    if (st.state == CC_READY && !want_new && pend_n < CONTEST_PEND) {
        memcpy(pend[pend_n].line, line, (unsigned)n);
        pend[pend_n].n = n;
        pend[pend_n].date = date ? fat_date(date) : DATE;
        pend[pend_n].time = date ? fat_time(time) : 0;
        pend_n++;
        changed();
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

int contest_card_new(void)
{
    int r = -1;

    taskENTER_CRITICAL();
    if ((st.state == CC_READY || st.state == CC_TOOBIG) && !want_new) {
        want_new = 1;
        st.new_state = 1;
        st.new_k = 0;
        changed();
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

char *contest_card_export_space(void)
{
    return x_n ? 0 : xbuf;
}

int contest_card_export_put(const char *name, int n, int first)
{
    int r = -1;

    if (n <= 0 || n > CONTEST_CHUNK || strlen(name) >= sizeof x_name)
        return -1;
    taskENTER_CRITICAL();
    if (!x_n) {
        strcpy(x_name, name);
        x_first = first;
        x_n = n;
        if (first)
            st.export_error = 0;
        changed();
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

void contest_card_dir(char *out, int size)
{
    sdp_path(SDP_LOGS, SDP_AT_WRITE, out, size);
}

/* ---------------------------------------------------------- the card */

static void card_error(int r)
{
    taskENTER_CRITICAL();
    st.error = r;
    changed();
    taskEXIT_CRITICAL();
}

/* the journal's folder: where the file is, else where new files go */
static int open_dir(uint16_t date, uint16_t time)
{
    uint32_t cl, size;
    int r;

    if (!ic705_dir)
        return E_NOCARD;
    if (jdir && jdir_of == ic705_dir)
        return 0;
    jdir = 0;
    r = sdp_find(SDP_LOGS, CONTEST_FILE, &jdir, &cl, &size);
    if (!r && size)
        need_nl = 1;                    /* another card's, not read: its end not known (a blank line costs nothing) */
    if (r == E_NOFILE) {
        need_nl = 0;
        r = sdp_write_dir(SDP_LOGS, date, time, &jdir);
    }
    if (r) {
        jdir = 0;
        return r;
    }
    jdir_of = ic705_dir;
    return 0;
}

/* the journal read into the book */
static void read_journal(void)
{
    struct contest_book *b;
    struct contest_load ld;
    uint32_t dir, cl, size = 0, room;
    char *text = 0;
    int r, state = CC_READY, no_card = 0, bad = 0, free_it = 0;

    taskENTER_CRITICAL();
    b = want_read ? book : 0;
    want_read = 0;
    taskEXIT_CRITICAL();
    if (!b)
        return;
    memset(&ld, 0, sizeof ld);
    contest_book_clear(b);
    r = ic705_dir ? sdp_find(SDP_LOGS, CONTEST_FILE, &dir, &cl, &size) : E_NOCARD;
    if (r == E_NOCARD) {
        no_card = 1;
    } else if (r && r != E_NOFILE) {
        bad = 1;                        /* the card failing: nothing appended to it unread */
        state = CC_TOOBIG;
    } else if (!r && size > CONTEST_FILE_MAX) {
        LOGW("%s: %lu bytes, more than a log holds", CONTEST_FILE, (unsigned long)size);
        state = CC_TOOBIG;
    } else if (!r && size) {
        room = (size + 511) / 512 * 512;
        if (!heap_room(room) || !(text = pvPortMalloc(room))) {
            state = CC_NOMEM;
        } else if (fat_load(cl, size, (uint8_t *)text, room)) {
            LOGW("%s: not read", CONTEST_FILE);
            bad = 1;
            state = CC_TOOBIG;
        } else {
            contest_load(b, text, (int)size, &ld);
            need_nl = text[size - 1] != '\n';
            jdir = dir;
            jdir_of = ic705_dir;
            LOGI("%s: %d lines, %d skipped%s", CONTEST_FILE, ld.lines, ld.bad, ld.cut ? ", the last cut short" : "");
        }
        vPortFree(text);
    } else if (r == E_NOFILE) {
        need_nl = 0;
    }
    taskENTER_CRITICAL();
    if (orphan == b) {
        orphan = 0;
        free_it = 1;
    } else if (book == b) {
        st.state = state;
        st.no_card = no_card;
        st.bad_read = bad;
        st.load = ld;
        changed();
    }
    taskEXIT_CRITICAL();
    if (free_it)
        vPortFree(b);
}

/* the lines waiting appended: 0 or an E_ code */
static int flush(void)
{
    for (;;) {
        uint16_t date = DATE, time = 0;
        int n, k = 0, r;

        taskENTER_CRITICAL();
        n = pend_n ? pend[0].n : 0;
        if (n) {
            date = pend[0].date;
            time = pend[0].time;
        }
        taskEXIT_CRITICAL();
        if (!n)
            return 0;
        if ((r = open_dir(date, time)))
            return r;
        if (need_nl) {                  /* the file may end inside a cut line */
            wbuf[k++] = '\r';
            wbuf[k++] = '\n';
        }
        taskENTER_CRITICAL();
        memcpy(wbuf + k, pend[0].line, (unsigned)n);
        taskEXIT_CRITICAL();
        r = fat_append(jdir, CONTEST_FILE, (const uint8_t *)wbuf, (uint32_t)(n + k), date, time);
        if (r) {
            need_nl = 1;                /* some of it may be there */
            LOGW("%s: a line not written: %s", CONTEST_FILE, error_name(r));
            return r;
        }
        need_nl = 0;
        taskENTER_CRITICAL();
        pend_n--;
        memmove(&pend[0], &pend[1], (unsigned)pend_n * sizeof pend[0]);
        st.written++;
        st.error = 0;
        changed();
        taskEXIT_CRITICAL();
    }
}

/* NEW: the journal kept under the first CONTnnnn.TXT free */
static int keep_old(void)
{
    char name[16];
    uint32_t cl, size;
    int r, k = 0;

    if ((r = open_dir(DATE, 0)))
        return r;
    if (fat_find_in(jdir, CONTEST_FILE, 0, &cl, &size) == 0) {
        for (k = 1; k <= 9999; k++) {
            if (contest_old_name(name, sizeof name, k))
                return E_DIRFULL;
            r = fat_find_in(jdir, name, 0, &cl, &size);
            if (r == E_NOFILE)
                break;
            if (r)
                return r;
        }
        if (k > 9999)
            return E_DIRFULL;
        if ((r = fat_rename(jdir, CONTEST_FILE, name)))
            return r;
        LOGI("%s kept as %s", CONTEST_FILE, name);
    }
    need_nl = 0;
    taskENTER_CRITICAL();
    want_new = 0;
    st.new_state = 2;
    st.new_k = k;
    if (st.state == CC_TOOBIG && book) {
        contest_book_clear(book);       /* nothing read: an empty log */
        st.state = CC_READY;
    }
    changed();
    taskEXIT_CRITICAL();
    return 0;
}

static int export_part(void)
{
    int n, first, r;

    taskENTER_CRITICAL();
    n = x_n;
    first = x_first;
    taskEXIT_CRITICAL();
    if (!n)
        return 0;
    r = open_dir(DATE, 0);
    if (!r && first) {
        r = fat_done(fat_delete(jdir, x_name));
        if (r == E_NOFILE)
            r = 0;
    }
    if (!r)
        r = fat_append(jdir, x_name, (const uint8_t *)xbuf, (uint32_t)n, DATE, 0);
    taskENTER_CRITICAL();
    if (r)
        st.export_error = r;
    x_n = 0;                            /* written or not: the page goes on, or stops on the error */
    changed();
    taskEXIT_CRITICAL();
    if (r)
        LOGW("%s: not written: %s", x_name, error_name(r));
    return 0;
}

void contest_card_poll(void)
{
    int r = 0, nw;

    if (want_read)
        read_journal();
    if (failed && xTaskGetTickCount() - failed_at < RETRY)
        return;
    failed = 0;
    if (!r)
        r = flush();
    taskENTER_CRITICAL();
    nw = want_new && !pend_n;
    taskEXIT_CRITICAL();
    if (!r && nw && (r = keep_old())) {
        taskENTER_CRITICAL();
        want_new = 0;
        st.new_state = -1;
        changed();
        taskEXIT_CRITICAL();
        LOGW("%s not kept: %s", CONTEST_FILE, error_name(r));
    }
    if (!r)
        r = export_part();
    if (r) {
        card_error(r);
        failed = 1;
        failed_at = xTaskGetTickCount();
    }
}
