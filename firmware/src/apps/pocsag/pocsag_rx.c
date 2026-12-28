/* POCSAG receive: see pocsag_rx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "pocsag_rx.h"
#include "kit_time.h"
#include "errors.h"
#include "fat.h"
#include "gps.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "modes.h"
#include "page_mem.h"
#include "kit_radio.h"
#include "recfile.h"
#include "remote.h"
#include "sd_paths.h"
#include "voc_cmd.h"

#undef LOG_TAG
#define LOG_TAG "pocsag"

#define KEEP_N  (POCSAG_RING / 2)       /* fallen behind: this much kept */
#define POLL_MS 20
#define DATE    0x5D91                  /* 2026-12-17: a record's file date without the GPS's */
#define DRAIN_PASSES 50                 /* at the end: a second at most for the card to take the last pages */
/* words: 8 kB, as ACARS's. The decoder keeps its state in the library's
 * .data, not on the stack; not measured on the radio: the status keeps
 * what was never used. sbx_pocsag_init builds the receiver on the stack
 * first: 10560 bytes deep (tools/stack_depth.py), over the 8 kB it had. */
#define STACK   3200

/* the page's block, from the heap while the task runs */
struct pocsag_blk {
    int16_t ring[POCSAG_RING];
    int16_t blk[POCSAG_BLK];
    struct sbx_pocsag_msg m;
    struct pocsag_list list;
    char rec[POCSAG_RECORD];            /* the task's: a record being made */
    char queue[POCSAG_QUEUE];           /* records waiting (the task adds, the remote task takes) */
    char wbuf[POCSAG_QUEUE];            /* the remote task's: what it is writing */
    int queued, queued_recs;            /* bytes, records */
};

static int16_t *volatile ring;          /* the block's ring while there is one; 0 none */
static volatile uint32_t ring_w;        /* samples written */
static struct pocsag_blk *cur;          /* the running task's block (under the critical section) */
static TaskHandle_t task;
static volatile int want;
static int writing;                     /* the remote task writes from cur->wbuf (under the critical section) */
/* shared: under the critical section */
static struct pocsag_rx_status st = { .save = 1 };

static void lis_start(void)
{
}

void pocsag_rx_samples(const int16_t *x, int n)
{
    int16_t *r = ring;

    if (!r)
        return;
    for (int i = 0; i < n; i++)
        r[(ring_w + (uint32_t)i) % POCSAG_RING] = x[i];
    __asm__ volatile("" ::: "memory");  /* the samples in place before the count */
    ring_w += (uint32_t)n;
}

static const struct dv_listen listener = { "POCSAG", lis_start, pocsag_rx_samples };

/* the GPS's date and time if it has them; date 0 if not */
static void stamp(struct pocsag_entry *e)
{
    if (gps.time_ok && gps.year >= 2020 && gps.year < 2100) {
        e->date = rec_fat_date(gps.year, gps.month, gps.day);
        e->hh = (uint8_t)gps.hh;
        e->mm = (uint8_t)gps.mm;
        e->ss = (uint8_t)gps.ss;
    } else {
        e->date = 0;
    }
}

static uint8_t small(int32_t v)
{
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

void pocsag_rx_heard(const struct sbx_pocsag_msg *m, uint32_t hz)
{
    struct pocsag_entry e;
    struct pocsag_blk *b;
    int len = m->len, n = 0, save;

    if (len < 0)
        len = 0;
    if (len > SBX_POCSAG_TEXT - 1)
        len = SBX_POCSAG_TEXT - 1;
    memset(&e, 0, sizeof e);
    e.ric = m->ric;
    e.function = (uint8_t)(m->function & 3);
    e.kind = (uint8_t)(m->kind == 0 ? POCSAG_TONE : m->kind == 1 ? POCSAG_NUMERIC : POCSAG_ALPHA);
    e.baud = (uint16_t)m->baud;
    e.bad = small(m->bad_codewords);
    e.fixed = small(m->fixed_bits);
    e.hz = hz;
    stamp(&e);
    taskENTER_CRITICAL();
    b = cur;
    save = st.save;
    if (!pocsag_ric_ok(st.ric, e.ric)) {
        st.filtered++;
        st.seq++;
        b = 0;
    } else if (b) {
        int i = pocsag_list_add(&b->list, &e, m->text, len);

        e = b->list.e[i];               /* as kept */
        st.n = b->list.n;
        st.seq++;
    }
    taskEXIT_CRITICAL();
    if (!b)
        return;
    if (save)
        n = pocsag_file_text(b->rec, sizeof b->rec, &e, m->text);
    taskENTER_CRITICAL();
    if (n > 0 && b->queued + n <= POCSAG_QUEUE) {
        memcpy(b->queue + b->queued, b->rec, (unsigned)n);
        b->queued += n;
        b->queued_recs++;
    } else if (n > 0) {
        st.card_lost++;
        st.seq++;
    }
    taskEXIT_CRITICAL();
    /* never the RIC: it is somebody's pager, and logs are sent with bug reports (#136) */
    LOGI("F%d %s %u bit/s: %d characters%s", e.function, pocsag_kind_name(e.kind), (unsigned)e.baud, len,
         e.bad ? " (codewords not put right)" : "");
}

/* the decoder's pages and counts */
static void take_out(struct pocsag_blk *b)
{
    struct sbx_pocsag_counts c;
    struct kit_rx rx;

    kit_rx_get(KIT_RX_MAIN, &rx);
    while (sbx_pocsag_read(&b->m) == 1)
        pocsag_rx_heard(&b->m, rx.hz);
    sbx_pocsag_counts(&c);
    taskENTER_CRITICAL();
    st.counts = c;
    taskEXIT_CRITICAL();
}

/* off, and still not wanted: the task ends. The card's queue written
 * first (DRAIN_PASSES at most); the handle and the block let go in the
 * critical section that reads the request and sees the card not writing,
 * so that the next start makes new ones. 1 to end, 0 to go on. */
static int leave(int *passes)
{
    int bye, left;

    taskENTER_CRITICAL();
    left = cur && cur->queued && st.save;
    bye = !want && !writing && (!left || *passes >= DRAIN_PASSES);
    if (bye) {
        if (left)
            st.card_lost += (uint32_t)cur->queued_recs;
        ring = 0;
        cur = 0;
        task = 0;
        st.run = 0;
        st.seq++;
    }
    taskEXIT_CRITICAL();
    (*passes)++;
    return bye;
}

static void pocsag_task(void *arg)
{
    struct pocsag_blk *b = arg;
    uint32_t r = ring_w, done = 0, us = 0;
    int n = 0, baud = -1, passes = 0;

    portTASK_USES_FLOATING_POINT();     /* the decoder is built hard-float */
    taskENTER_CRITICAL();
    st.run = 1;
    taskEXIT_CRITICAL();
    for (;;) {
        int w = want, nb = st.baud;

        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (!w) {
            if (leave(&passes))
                break;
            continue;
        }
        passes = 0;
        if (nb != baud) {               /* the bit rate chosen: the decoder from the start */
            int bad = sbx_pocsag_init(POCSAG_RATE, nb) != 0;

            baud = nb;
            n = 0;
            r = ring_w;
            taskENTER_CRITICAL();
            st.bad = bad;
            st.seq++;
            taskEXIT_CRITICAL();
        }
        {
            uint32_t wr = ring_w, lost = 0, got = wr - r;

            if (wr - r > POCSAG_RING - POCSAG_BLK * 2) {        /* fallen behind: the oldest gone */
                lost = wr - r - KEEP_N;
                r = wr - KEEP_N;
            }
            while (r != wr) {
                b->blk[n++] = b->ring[r++ % POCSAG_RING];
                if (n == POCSAG_BLK) {
                    uint32_t t = ticks();

                    sbx_pocsag_push(b->blk, n);
                    us += (ticks() - t) / (TICKS_PER_MS / 1000);
                    n = 0;
                    if ((done += POCSAG_BLK) >= POCSAG_RATE) {   /* a second of samples: its time */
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
            st.samples += got;
            st.stack_free = (uint32_t)uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);
            taskEXIT_CRITICAL();
        }
    }
    /* the vocoders' task may be inside pocsag_rx_samples with the old
     * ring: a pass for it to finish before the block goes back */
    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    vPortFree(b);
    vTaskDelete(0);                     /* the stack back to the heap (the idle task frees it) */
}

int pocsag_rx_want(int on)
{
    struct pocsag_blk *b;
    int make;

    if (!on)
        voc_link_listen(0);             /* the discriminator let go (and keying allowed again) */
    taskENTER_CRITICAL();
    want = on != 0;
    make = on && !task;
    taskEXIT_CRITICAL();
    if (!make) {
        if (on)
            voc_link_listen(&listener);
        return 0;
    }
    b = heap_room(sizeof *b + HEAP_TASK(STACK)) ? page_mem_take(sizeof *b, "pocsag") : 0;
    if (b) {
        pocsag_list_clear(&b->list);
        b->list.next_id = 0;
        b->queued = b->queued_recs = 0;
        taskENTER_CRITICAL();
        cur = b;
        ring = b->ring;
        st.n = 0;
        st.filtered = 0;
        st.seq++;
        taskEXIT_CRITICAL();
        if (xTaskCreate(pocsag_task, "pocsag", STACK, b, tskIDLE_PRIORITY + 1, &task) != pdPASS) {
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
    if (!b) {
        LOGE("no room for the decoder (%u bytes free)", (unsigned)xPortGetFreeHeapSize());
        return -1;
    }
    voc_link_listen(&listener);         /* the discriminator to the ring (every keying refused) */
    return 0;
}

void pocsag_rx_status(struct pocsag_rx_status *s)
{
    taskENTER_CRITICAL();
    *s = st;
    taskEXIT_CRITICAL();
}

int pocsag_rx_get(int i, struct pocsag_entry *e, char *text, int cap)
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
        memcpy(text, pocsag_list_text(&cur->list, k), (unsigned)n);
        text[n] = 0;
    }
    taskEXIT_CRITICAL();
    return 0;
}

void pocsag_rx_save(int on)
{
    taskENTER_CRITICAL();
    st.save = on != 0;
    st.seq++;
    taskEXIT_CRITICAL();
}

void pocsag_rx_baud(int baud)
{
    if (baud != 0 && baud != 512 && baud != 1200 && baud != 2400)
        return;
    taskENTER_CRITICAL();
    st.baud = baud;
    st.seq++;
    taskEXIT_CRITICAL();
}

void pocsag_rx_filter(uint32_t ric)
{
    if (ric > POCSAG_RIC_MAX)
        return;
    taskENTER_CRITICAL();
    st.ric = ric;
    st.seq++;
    taskEXIT_CRITICAL();
}

static void card_done(int error, int written, int lost)
{
    taskENTER_CRITICAL();
    writing = 0;
    st.error = error;
    st.written += (uint32_t)written;
    st.card_lost += (uint32_t)lost;
    st.seq++;
    taskEXIT_CRITICAL();
}

void pocsag_rx_poll(void)
{
    struct pocsag_entry when;
    struct pocsag_blk *b;
    uint32_t dir, cl, size;
    uint16_t date, time;
    int n = 0, r, k = 0;

    taskENTER_CRITICAL();
    b = cur;
    if (b && b->queued) {
        n = b->queued;
        k = b->queued_recs;
        memcpy(b->wbuf, b->queue, (unsigned)n);
        b->queued = b->queued_recs = 0;
        writing = 1;                    /* the block kept until card_done */
    }
    taskEXIT_CRITICAL();
    if (!n)
        return;
    if (!ic705_dir) {
        card_done(E_NOCARD, 0, k);
        return;
    }
    stamp(&when);
    date = when.date ? when.date : DATE;
    time = when.date ? rec_fat_time(when.hh, when.mm, when.ss) : 0;
    if ((r = sdp_write_dir(SDP_POCSAG, date, time, &dir))) {  /* \SHACKBOX\POCSAG, else \IC-705\POCSAG */
        card_done(r, 0, k);
        return;
    }
    /* full: the older part replaced by this one, a new file begun */
    if (!fat_find_in(dir, POCSAG_FILE, 0, &cl, &size) && pocsag_rotate_due(size, (uint32_t)n)) {
        r = fat_delete(dir, POCSAG_FILE_OLD);
        if (!r || r == E_NOFILE)
            r = fat_rename(dir, POCSAG_FILE, POCSAG_FILE_OLD);
        if (r) {
            LOGW("%s not moved to %s: %s", POCSAG_FILE, POCSAG_FILE_OLD, error_name(r));
            card_done(r, 0, k);
            return;
        }
        LOGI("%s full (%lu bytes): now %s", POCSAG_FILE, (unsigned long)size, POCSAG_FILE_OLD);
    }
    r = fat_done(fat_append(dir, POCSAG_FILE, (const uint8_t *)b->wbuf, (uint32_t)n, date, time));
    if (r)
        LOGW("%s: %u records not written: %s", POCSAG_FILE, (unsigned)k, error_name(r));
    card_done(r, r ? 0 : k, r ? k : 0);
}

int pocsag_rx_busy(void)
{
    int busy;

    taskENTER_CRITICAL();
    busy = cur && cur->queued && st.save;
    taskEXIT_CRITICAL();
    return busy;
}
