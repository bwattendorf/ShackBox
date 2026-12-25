/* ACARS receive: see acars_rx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "acars_rx.h"
#include "kit_time.h"
#include "errors.h"
#include "fat.h"
#include "gps.h"
#include "heap_room.h"
#include "kit_radio.h"
#include "lib.h"
#include "log.h"
#include "page_mem.h"
#include "recfile.h"
#include "remote.h"
#include "sd_paths.h"
#include "sstv_pic.h"

#undef LOG_TAG
#define LOG_TAG "acars"

#define KEEP_N  (ACARS_RING / 2)        /* fallen behind: this much kept */
#define POLL_MS 20
#define RATE    12000
#define DATE    0x5D91                  /* 2026-12-17: a record's file date without the GPS's */
/* words: 8 kB, as the mode detector's. The decoder keeps its state in the
 * library's .data, not on the stack; not measured on the radio: the
 * status keeps what was never used. */
#define STACK   2048

/* the page's block, from the heap while the task runs */
struct acars_blk {
    int16_t ring[ACARS_RING];
    int16_t blk[ACARS_BLK];
    struct sstv_rs rs;
    struct sbx_acars_msg m;
    char text[ACARS_TEXT + 1];
    struct acars_list list;
};

static int16_t *volatile ring;          /* the block's ring while there is one; 0 none */
static volatile uint32_t ring_w;        /* samples written */
static struct acars_blk *cur;           /* the running task's block (under the critical section) */
static TaskHandle_t task;
static volatile int want;
/* shared: under the critical section */
static struct acars_rx_status st = { .save = 1 };
/* the card's queue: records waiting (the task adds, the remote task takes) */
static char queue[ACARS_QUEUE];
static int queued, queued_recs;         /* bytes, records */
static char wbuf[ACARS_QUEUE];          /* the remote task's: what it is writing */
static char rec[ACARS_RECORD];          /* the task's: a record being made */

void acars_rx_sample(int16_t s)
{
    int16_t *r = ring;

    if (!r)
        return;
    r[ring_w % ACARS_RING] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    ring_w++;
}

/* the GPS's date and time if it has them; 0 0 if not */
static void stamp(uint16_t *date, uint16_t *time)
{
    if (gps.time_ok && gps.year >= 2020 && gps.year < 2100) {
        *date = rec_fat_date(gps.year, gps.month, gps.day);
        *time = rec_fat_time(gps.hh, gps.mm, gps.ss);
    } else {
        *date = 0;
        *time = 0;
    }
}

static void copy_field(char *to, const char *from, int size)
{
    int i = 0;

    for (; i < size - 1 && from[i]; i++)
        to[i] = from[i];
    to[i] = 0;
}

void acars_rx_heard(const struct sbx_acars_msg *m, const char *text, uint32_t hz)
{
    struct acars_entry e;
    int len = m->text_len, n = 0, save, kept;

    memset(&e, 0, sizeof e);
    copy_field(e.reg, m->reg, sizeof e.reg);
    copy_field(e.flight, m->flight, sizeof e.flight);
    e.label[0] = (char)m->label[0];
    e.label[1] = (char)m->label[1];
    e.mode = (char)m->mode;
    e.block_id = (char)m->block_id;
    e.bcs_ok = m->bcs_ok != 0;
    e.complete = m->complete != 0;
    e.has_pos = m->has_pos != 0;
    e.pos_at = m->pos_at;
    e.lat_mdeg = m->lat_mdeg;
    e.lon_mdeg = m->lon_mdeg;
    e.parity_errors = m->parity_errors;
    e.hz = hz;
    stamp(&e.date, &e.time);
    if (len > (int)strlen(text))
        len = (int)strlen(text);        /* the text as taken (cut to the buffer) */
    e.cut = len < m->text_len;
    taskENTER_CRITICAL();
    save = st.save;
    kept = cur != 0;
    if (kept) {
        int i = acars_list_add(&cur->list, &e, text, len);

        e = cur->list.e[i];             /* as kept (has_pos checked against the text) */
        st.n = cur->list.n;
    }
    st.seq++;
    taskEXIT_CRITICAL();
    if (!kept) {                        /* no list (the host test): checked as the list does */
        e.len = (uint16_t)(len > ACARS_TEXT ? ACARS_TEXT : len);
        e.cut |= len > ACARS_TEXT;
        if (e.has_pos && e.pos_at + 13 > e.len)
            e.has_pos = 0;
    }
    if (save)
        n = acars_file_text(rec, sizeof rec, &e, text);
    taskENTER_CRITICAL();
    if (n > 0 && queued + n <= ACARS_QUEUE) {
        memcpy(queue + queued, rec, (unsigned)n);
        queued += n;
        queued_recs++;
    } else if (n > 0) {
        st.card_lost++;
        st.seq++;
    }
    taskEXIT_CRITICAL();
    LOGI("%s %s %c%c%s: %u characters%s", e.reg[0] ? e.reg : "-", e.flight[0] ? e.flight : "-", e.label[0],
         e.label[1], e.bcs_ok ? "" : " (BCS failed)", (unsigned)len, e.has_pos ? ", a position" : "");
}

/* the decoder's messages, its state and counts */
static void take_out(struct acars_blk *b)
{
    struct sbx_acars_counts c;
    struct kit_rx rx;
    int s;

    kit_rx_get(KIT_RX_MAIN, &rx);
    while (sbx_acars_take(&b->m, b->text, sizeof b->text) == 1)
        acars_rx_heard(&b->m, b->text, rx.hz);
    s = sbx_acars_state();
    sbx_acars_counts(&c);
    taskENTER_CRITICAL();
    st.state = s;
    st.counts = c;
    taskEXIT_CRITICAL();
}

/* off, and still not wanted: the task ends. Its handle and the block let
 * go first (in the critical section that reads the request), so that the
 * next start makes new ones. */
static int leave(void)
{
    int bye;

    taskENTER_CRITICAL();
    bye = !want;
    if (bye) {
        ring = 0;
        cur = 0;
        task = 0;
        st.run = 0;
    }
    taskEXIT_CRITICAL();
    return bye;
}

static void acars_task(void *arg)
{
    struct acars_blk *b = arg;
    uint32_t r = ring_w, done = 0, us = 0;
    int n = 0, audio = 0;

    portTASK_USES_FLOATING_POINT();     /* the decoder is built hard-float */
    sstv_rs_reset(&b->rs);
    taskENTER_CRITICAL();
    st.bad = sbx_acars_init(RATE) != 0;
    st.run = 1;
    taskEXIT_CRITICAL();
    for (;;) {
        int w = want;

        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (w != audio) {               /* the feed on or off: on before any sample is read */
            kit_rx_audio(KIT_RX_MAIN, w ? acars_rx_sample : 0);
            audio = w;
            r = ring_w;
        }
        if (!w) {
            if (leave())
                break;
            continue;
        }
        {
            uint32_t wr = ring_w, lost = 0;
            int16_t y;

            if (wr - r > ACARS_RING - ACARS_BLK * 2) {  /* fallen behind: the oldest gone */
                lost = wr - r - KEEP_N;
                r = wr - KEEP_N;
            }
            while (r != wr) {
                if (!sstv_rs_put(&b->rs, b->ring[r++ % ACARS_RING], &y))
                    continue;
                b->blk[n++] = y;
                if (n == ACARS_BLK) {
                    uint32_t t = ticks();

                    sbx_acars_push(b->blk, n);
                    us += (ticks() - t) / (TICKS_PER_MS / 1000);
                    n = 0;
                    if ((done += ACARS_BLK) >= RATE) {      /* a second of audio: its time */
                        taskENTER_CRITICAL();
                        st.us_per_s = us;
                        taskEXIT_CRITICAL();
                        done = us = 0;
                    }
                }
            }
            take_out(b);
            taskENTER_CRITICAL();
            st.lost += lost;
            st.stack_free = (uint32_t)uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);
            taskEXIT_CRITICAL();
        }
    }
    /* the radio task may be inside acars_rx_sample with the old ring: a
     * pass for it to finish before the block goes back */
    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    vPortFree(b);
    vTaskDelete(0);                     /* the stack back to the heap (the idle task frees it) */
}

int acars_rx_want(int on)
{
    struct acars_blk *b;
    int make;

    taskENTER_CRITICAL();
    want = on != 0;
    make = on && !task;
    taskEXIT_CRITICAL();
    if (!make)
        return 0;
    b = heap_room(sizeof *b + HEAP_TASK(STACK)) ? page_mem_take(sizeof *b, "acars") : 0;
    if (b) {
        acars_list_clear(&b->list);
        b->list.next_id = 0;
        taskENTER_CRITICAL();
        cur = b;
        ring = b->ring;
        st.n = 0;
        st.seq++;
        taskEXIT_CRITICAL();
        if (xTaskCreate(acars_task, "acars", STACK, b, tskIDLE_PRIORITY + 1, &task) != pdPASS) {
            taskENTER_CRITICAL();
            ring = 0;
            cur = 0;
            taskEXIT_CRITICAL();
            vPortFree(b);
            b = 0;
        }
    }
    taskENTER_CRITICAL();
    st.no_mem = !b;
    if (!b) {
        task = 0;
        want = 0;
    }
    st.seq++;
    taskEXIT_CRITICAL();
    if (!b)
        LOGE("no room for the decoder (%u bytes free)", (unsigned)xPortGetFreeHeapSize());
    return b ? 0 : -1;
}

void acars_rx_status(struct acars_rx_status *s)
{
    taskENTER_CRITICAL();
    *s = st;
    taskEXIT_CRITICAL();
}

int acars_rx_get(int i, struct acars_entry *e, char *text, int cap)
{
    int k, n;

    taskENTER_CRITICAL();
    if (!cur || i < 0 || i >= cur->list.n) {
        taskEXIT_CRITICAL();
        return -1;
    }
    k = cur->list.n - 1 - i;            /* 0 the newest */
    *e = cur->list.e[k];
    if (text && cap > 0) {
        n = e->len < cap - 1 ? e->len : cap - 1;
        memcpy(text, acars_list_text(&cur->list, k), (unsigned)n);
        text[n] = 0;
    }
    taskEXIT_CRITICAL();
    return 0;
}

void acars_rx_save(int on)
{
    taskENTER_CRITICAL();
    st.save = on != 0;
    st.seq++;
    taskEXIT_CRITICAL();
}

int acars_rx_busy(void)
{
    return queued != 0;
}

static void card_done(int error, int written, int lost)
{
    taskENTER_CRITICAL();
    st.error = error;
    st.written += (uint32_t)written;
    st.card_lost += (uint32_t)lost;
    st.seq++;
    taskEXIT_CRITICAL();
}

void acars_rx_poll(void)
{
    uint32_t dir, cl, size;
    uint16_t date, time;
    int n, r, k;

    taskENTER_CRITICAL();
    n = queued;
    k = queued_recs;
    if (n) {
        memcpy(wbuf, queue, (unsigned)n);
        queued = queued_recs = 0;
    }
    taskEXIT_CRITICAL();
    if (!n)
        return;
    if (!ic705_dir) {
        card_done(E_NOCARD, 0, k);
        return;
    }
    stamp(&date, &time);
    if (!date)
        date = DATE;
    if ((r = sdp_write_dir(SDP_ACARS, date, time, &dir))) {    /* \SHACKBOX\ACARS, else \IC-705\ACARS */
        card_done(r, 0, k);
        return;
    }
    /* full: the older part replaced by this one, a new file begun */
    if (!fat_find_in(dir, ACARS_FILE, 0, &cl, &size) && acars_rotate_due(size, (uint32_t)n)) {
        r = fat_delete(dir, ACARS_FILE_OLD);
        if (!r || r == E_NOFILE)
            r = fat_rename(dir, ACARS_FILE, ACARS_FILE_OLD);
        if (r) {
            LOGW("%s not moved to %s: %s", ACARS_FILE, ACARS_FILE_OLD, error_name(r));
            card_done(r, 0, k);
            return;
        }
        LOGI("%s full (%lu bytes): now %s", ACARS_FILE, (unsigned long)size, ACARS_FILE_OLD);
    }
    r = fat_done(fat_append(dir, ACARS_FILE, (const uint8_t *)wbuf, (uint32_t)n, date, time));
    if (r)
        LOGW("%s: %u records not written: %s", ACARS_FILE, (unsigned)k, error_name(r));
    card_done(r, r ? 0 : k, r ? k : 0);
}
