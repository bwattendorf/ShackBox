/* Fox hunting's track to the card: see fox_card.h */
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "fox_card.h"
#include "fox_log.h"
#include "gps.h"
#include "lib.h"
#include "log.h"
#include "page_mem.h"
#include "recfile.h"
#include "remote.h"

#undef LOG_TAG
#define LOG_TAG "fox"
#define DATE 0x5B87                     /* 2025-12-07: a file's date without the GPS's (as rec.c) */

/* under the critical section: the page's (LVGL task) and the closed one
 * still to write (remote task) */
static struct fox_out *page, *closing;
static void *closing_block;
static uint32_t dir, dir_of;            /* \IC-705\FOX's first cluster, in this \IC-705 */

int fox_card_open(struct fox_out *o)
{
    int r = 0;

    taskENTER_CRITICAL();
    if (closing)
        r = -1;
    else {
        memset(o, 0, sizeof *o);
        o->new_file = 1;
        page = o;
    }
    taskEXIT_CRITICAL();
    return r;
}

void fox_card_line(struct fox_out *o, const char *t, int n)
{
    taskENTER_CRITICAL();
    if (n > 0 && o->len[o->fill] + n <= FOX_OUT) {
        memcpy(o->buf[o->fill] + o->len[o->fill], t, (unsigned)n);
        o->len[o->fill] += (uint16_t)n;
        o->lines[o->fill]++;
    } else {
        o->lost++;
    }
    taskEXIT_CRITICAL();
}

void fox_card_new(struct fox_out *o)
{
    taskENTER_CRITICAL();
    o->split[o->fill] = (uint16_t)(o->len[o->fill] + 1);
    taskEXIT_CRITICAL();
}

void fox_card_close(struct fox_out *o, void *block)
{
    int now;

    taskENTER_CRITICAL();
    if (page == o)
        page = 0;
    now = !o->busy && !o->len[0] && !o->len[1];
    if (!now) {
        closing = o;
        closing_block = block;
    }
    taskEXIT_CRITICAL();
    if (now)
        vPortFree(block);
}

void fox_card_status(const struct fox_out *o, struct fox_card_status *s)
{
    taskENTER_CRITICAL();
    memcpy(s->name, o->name, sizeof s->name);
    s->written = o->written;
    s->lost = o->lost;
    s->waiting = o->lines[0] + o->lines[1];
    s->error = o->error;
    taskEXIT_CRITICAL();
}

/* the GPS's date and time if it has them, else DATE */
static void stamp(uint16_t *date, uint16_t *time)
{
    if (gps.time_ok && gps.year >= 2020 && gps.year < 2100) {
        *date = rec_fat_date(gps.year, gps.month, gps.day);
        *time = rec_fat_time(gps.hh, gps.mm, gps.ss);
    } else {
        *date = DATE;
        *time = 0;
    }
}

/* "FOX0042.CSV": 42; -1 not one of ours */
static int number_of(const char *name)
{
    int n = 0;

    for (int i = 0; i < 3; i++)
        if ((name[i] & ~0x20) != "FOX"[i])
            return -1;
    for (int i = 3; i < 7; i++) {
        if (name[i] < '0' || name[i] > '9')
            return -1;
        n = n * 10 + name[i] - '0';
    }
    if (name[7] != '.' || (name[8] & ~0x20) != 'C' || (name[9] & ~0x20) != 'S' || (name[10] & ~0x20) != 'V' ||
        name[11])
        return -1;
    return n;
}

static void highest(const char *name, uint32_t size, int is_dir, void *top_p)
{
    int n = is_dir ? -1 : number_of(name);

    (void)size;
    if (n > *(int *)top_p)
        *(int *)top_p = n;
}

/* a new file in SDP_FOX's folder with the head line: its name into @name */
static int new_file(char name[13])
{
    uint16_t date, time;
    char path[32];
    int r, top = 0;

    stamp(&date, &time);
    if (dir_of != ic705_dir)
        dir = 0;
    if (!dir && (r = sdp_write_dir(SDP_FOX, date, time, &dir))) {
        dir = 0;
        return r;
    }
    dir_of = ic705_dir;
    if ((r = sdp_each(SDP_FOX, highest, &top)))     /* both folders: no number used twice */
        return r;
    if (top >= 9999)
        return E_DIRFULL;
    format(name, 13, "FOX%04d.CSV", top + 1);
    r = fat_done(fat_append(dir, name, (const uint8_t *)FOX_CSV_HEAD, sizeof FOX_CSV_HEAD - 1, date, time));
    sdp_path(SDP_FOX, SDP_AT_WRITE, path, sizeof path);
    if (!r)
        LOGI("track to %s\\%s", path, name);
    return r;
}

/* @n bytes of @o's lines to its file (a new one first if asked) */
static int put(struct fox_out *o, const char *t, int n)
{
    uint16_t date, time;
    int r;

    if (n <= 0)
        return 0;
    if (!ic705_dir)
        return E_NOCARD;
    if (o->new_file || !o->name[0]) {
        char name[13];

        if ((r = new_file(name)))
            return r;
        taskENTER_CRITICAL();
        memcpy(o->name, name, sizeof name);
        o->new_file = 0;
        taskEXIT_CRITICAL();
    }
    stamp(&date, &time);
    return fat_done(fat_append(dir, o->name, (const uint8_t *)t, (uint32_t)n, date, time));
}

/* the lines of a half: 1 for each line ended in @t's first @n bytes */
static uint32_t count_lines(const char *t, int n)
{
    uint32_t k = 0;

    for (int i = 0; i < n; i++)
        k += t[i] == '\n';
    return k;
}

/* the lines in @t (@n bytes) written (@r 0) or lost */
static void account(struct fox_out *o, const char *t, int n, int r)
{
    uint32_t k = count_lines(t, n);

    taskENTER_CRITICAL();
    if (r)
        o->lost += k;
    else
        o->written += k;
    taskEXIT_CRITICAL();
}

/* one half of the closing block's, or the page's, written if due: 1 if
 * one was (more may be) */
static int step(uint32_t now_ms)
{
    struct fox_out *o;
    int h, len, split, r, last, freed = 0;
    void *block = 0;

    taskENTER_CRITICAL();
    last = closing != 0;
    o = closing ? closing : page;
    if (!o || o->busy) {
        taskEXIT_CRITICAL();
        return 0;
    }
    h = o->fill;
    if (!o->len[h] && !o->split[h]) {
        if (last && !o->len[h ^ 1]) {   /* the closed one: all written */
            block = closing_block;
            closing = 0;
            closing_block = 0;
            freed = 1;
        }
        taskEXIT_CRITICAL();
        if (freed)
            vPortFree(block);
        return 0;
    }
    if (!last && o->len[h] < FOX_OUT / 2 && (uint32_t)(now_ms - o->last_ms) < FOX_FLUSH_MS) {
        taskEXIT_CRITICAL();
        return 0;
    }
    o->fill = (uint8_t)(h ^ 1);
    o->busy = 1;
    len = o->len[h];
    split = o->split[h];
    taskEXIT_CRITICAL();

    /* outside the critical section: the page fills the other half meanwhile */
    if (split) {                        /* CLEAR: the lines before it, then a new file */
        int r1 = put(o, o->buf[h], split - 1);

        account(o, o->buf[h], split - 1, r1);
        taskENTER_CRITICAL();
        o->new_file = 1;
        taskEXIT_CRITICAL();
        r = put(o, o->buf[h] + split - 1, len - (split - 1));
        account(o, o->buf[h] + split - 1, len - (split - 1), r);
        if (!r)
            r = r1;
    } else {
        r = put(o, o->buf[h], len);
        account(o, o->buf[h], len, r);
    }
    if (r)
        LOGW("lines not written (%d)", r);
    taskENTER_CRITICAL();
    o->error = r;
    o->len[h] = 0;
    o->lines[h] = 0;
    o->split[h] = 0;
    o->last_ms = now_ms;
    o->busy = 0;
    taskEXIT_CRITICAL();
    return 1;
}

void fox_card_poll(uint32_t now_ms)
{
    /* at most both halves of the closed block and both of the page's */
    for (int i = 0; i < 5 && step(now_ms); i++)
        ;
    step(now_ms);                       /* the closed block given back once written */
}

int fox_card_busy(void)
{
    return closing != 0;
}

struct fox_mem *fox_mem_take(int *why)
{
    struct fox_mem *m;
    int wait;

    taskENTER_CRITICAL();
    wait = closing != 0;
    taskEXIT_CRITICAL();
    if (wait) {                         /* not even asked: the heap has both otherwise */
        *why = FOX_MEM_WAIT;
        return 0;
    }
    m = page_mem_take(sizeof *m, "fox track");
    if (!m) {
        *why = FOX_MEM_NONE;
        return 0;
    }
    fox_log_init(&m->log);
    if (fox_card_open(&m->out)) {       /* closed meanwhile: cannot be (one page at a time) */
        vPortFree(m);
        *why = FOX_MEM_WAIT;
        return 0;
    }
    *why = FOX_MEM_OK;
    return m;
}

void fox_mem_give(struct fox_mem *m)
{
    if (m)
        fox_card_close(&m->out, m);
}
