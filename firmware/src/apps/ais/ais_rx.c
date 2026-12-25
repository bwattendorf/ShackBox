/* AIS receive: see ais_rx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "ais_rx.h"
#include "kit_time.h"
#include "errors.h"
#include "fat.h"
#include "gps.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "modes.h"
#include "page_mem.h"
#include "recfile.h"
#include "remote.h"
#include "sd_paths.h"
#include "voc_cmd.h"

#undef LOG_TAG
#define LOG_TAG "ais"

#define KEEP_N  (AIS_RING / 2)          /* fallen behind: this much kept */
#define POLL_MS 20
#define DATE    0x5D91                  /* 2026-12-17: a file's date without the GPS's */
#define DRAIN_PASSES 50                 /* at the end: a second at most for the card */
/* words: 12 kB, from the heap while the page has the task.
 * sbx_ais_init builds the receiver on the stack first: 10160 bytes deep
 * (tools/stack_depth.py); 8 kB overflowed ("stack overflow in task ais",
 * 2026-12-19) */
#define STACK   3072

/* the page's block, from the heap while the task runs */
struct ais_blk {
    int16_t ring[AIS_RING];
    int16_t blk[AIS_BLK];
    struct sbx_ais_msg m;
    char nmea[AIS_NMEA];
    struct ais_table table;
    char queue[AIS_QUEUE];              /* sentences waiting (the task adds, the remote task takes) */
    char wbuf[AIS_QUEUE];               /* the remote task's: what it is writing */
    int queued, queued_msgs;
    int nmea_seq;                       /* 0..9: multi-sentence messages' id */
};

static int16_t *volatile ring;
static volatile uint32_t ring_w;
static struct ais_blk *cur;
static TaskHandle_t task;
static volatile int want;
static int writing;
static struct ais_rx_status st = { .save = 1, .chan = 'A' };

static void lis_start(void)
{
}

void ais_rx_samples(const int16_t *x, int n)
{
    int16_t *r = ring;

    if (!r)
        return;
    for (int i = 0; i < n; i++)
        r[(ring_w + (uint32_t)i) % AIS_RING] = x[i];
    __asm__ volatile("" ::: "memory");
    ring_w += (uint32_t)n;
}

static const struct dv_listen listener = { "AIS", lis_start, ais_rx_samples };

uint32_t ais_rx_now(void)
{
    return (uint32_t)(xTaskGetTickCount() / pdMS_TO_TICKS(1000));
}

void ais_rx_heard(const struct sbx_ais_msg *m, const char *nmea)
{
    struct ais_blk *b;
    int n = nmea ? (int)strlen(nmea) : 0, k;

    taskENTER_CRITICAL();
    b = cur;
    k = b ? ais_table_put(&b->table, m, ais_rx_now()) : -1;
    if (b) {
        st.heard++;
        st.seq++;
        if (!st.save || n <= 0) {
            /* nothing for the card */
        } else if (b->queued + n <= AIS_QUEUE) {
            memcpy(b->queue + b->queued, nmea, (unsigned)n);
            b->queued += n;
            b->queued_msgs++;
        } else {
            st.card_lost++;
        }
    }
    taskEXIT_CRITICAL();
    if (b)
        LOGI("type %ld MMSI %09lu%s", (long)m->type, (unsigned long)m->mmsi, k < 0 ? " (not kept)" : "");
}

static void take_out(struct ais_blk *b)
{
    struct sbx_ais_counts c;
    int ch;

    for (;;) {
        taskENTER_CRITICAL();
        ch = st.chan;
        taskEXIT_CRITICAL();
        if (sbx_ais_read(&b->m, b->nmea, sizeof b->nmea, ch, b->nmea_seq) != 1)
            break;
        b->nmea_seq = (b->nmea_seq + 1) % 10;
        ais_rx_heard(&b->m, b->nmea);
    }
    sbx_ais_counts(&c);
    taskENTER_CRITICAL();
    st.counts = c;
    {
        uint8_t order[AIS_SHIPS];

        st.n = ais_table_order(&b->table, order);
    }
    taskEXIT_CRITICAL();
}

/* off, and still not wanted: the task ends, after the card's queue (see pocsag_rx.c) */
static int leave(int *passes)
{
    int bye, left;

    taskENTER_CRITICAL();
    left = cur && cur->queued && st.save;
    bye = !want && !writing && (!left || *passes >= DRAIN_PASSES);
    if (bye) {
        if (left)
            st.card_lost += (uint32_t)cur->queued_msgs;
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

static void ais_task(void *arg)
{
    struct ais_blk *b = arg;
    uint32_t r = ring_w, done = 0, us = 0;
    int n = 0, passes = 0, bad;

    portTASK_USES_FLOATING_POINT();     /* the decoder is built hard-float */
    bad = sbx_ais_init(AIS_RATE) != 0;
    taskENTER_CRITICAL();
    st.run = 1;
    st.bad = bad;
    st.seq++;
    taskEXIT_CRITICAL();
    for (;;) {
        int w = want;

        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (!w) {
            if (leave(&passes))
                break;
            continue;
        }
        passes = 0;
        {
            uint32_t wr = ring_w, lost = 0, got = wr - r;

            if (wr - r > AIS_RING - AIS_BLK * 2) {
                lost = wr - r - KEEP_N;
                r = wr - KEEP_N;
            }
            while (r != wr) {
                b->blk[n++] = b->ring[r++ % AIS_RING];
                if (n == AIS_BLK) {
                    uint32_t t = ticks();

                    sbx_ais_push(b->blk, n);
                    us += (ticks() - t) / (TICKS_PER_MS / 1000);
                    n = 0;
                    if ((done += AIS_BLK) >= AIS_RATE) {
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
    vTaskDelay(pdMS_TO_TICKS(POLL_MS)); /* the vocoders' task may still be in ais_rx_samples */
    vPortFree(b);
    vTaskDelete(0);
}

int ais_rx_want(int on)
{
    struct ais_blk *b;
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
    b = heap_room(sizeof *b + HEAP_TASK(STACK)) ? page_mem_take(sizeof *b, "ais") : 0;
    if (b) {
        ais_table_clear(&b->table);
        b->queued = b->queued_msgs = 0;
        b->nmea_seq = 0;
        taskENTER_CRITICAL();
        cur = b;
        ring = b->ring;
        st.n = 0;
        st.heard = 0;
        st.seq++;
        taskEXIT_CRITICAL();
        if (xTaskCreate(ais_task, "ais", STACK, b, tskIDLE_PRIORITY + 1, &task) != pdPASS) {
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

void ais_rx_status(struct ais_rx_status *s)
{
    taskENTER_CRITICAL();
    *s = st;
    taskEXIT_CRITICAL();
}

int ais_rx_get(int i, struct ais_ship *s)
{
    uint8_t order[AIS_SHIPS];
    int n, r = -1;

    taskENTER_CRITICAL();
    if (cur) {
        n = ais_table_order(&cur->table, order);
        if (i >= 0 && i < n) {
            *s = cur->table.s[order[i]];
            r = 0;
        }
    }
    taskEXIT_CRITICAL();
    return r;
}

void ais_rx_save(int on)
{
    taskENTER_CRITICAL();
    st.save = on != 0;
    st.seq++;
    taskEXIT_CRITICAL();
}

void ais_rx_chan(int ch)
{
    if (ch != 'A' && ch != 'B')
        return;
    taskENTER_CRITICAL();
    st.chan = ch;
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

void ais_rx_poll(void)
{
    struct ais_blk *b;
    uint32_t dir, cl, size;
    uint16_t date = DATE, time = 0;
    int n = 0, r, k = 0;

    taskENTER_CRITICAL();
    b = cur;
    if (b && b->queued) {
        n = b->queued;
        k = b->queued_msgs;
        memcpy(b->wbuf, b->queue, (unsigned)n);
        b->queued = b->queued_msgs = 0;
        writing = 1;                    /* the block kept until card_done */
    }
    taskEXIT_CRITICAL();
    if (!n)
        return;
    if (!ic705_dir) {
        card_done(E_NOCARD, 0, k);
        return;
    }
    if (gps.time_ok && gps.year >= 2020 && gps.year < 2100) {
        date = rec_fat_date(gps.year, gps.month, gps.day);
        time = rec_fat_time(gps.hh, gps.mm, gps.ss);
    }
    if ((r = sdp_write_dir(SDP_AIS, date, time, &dir))) {    /* \SHACKBOX\AIS, else \IC-705\AIS */
        card_done(r, 0, k);
        return;
    }
    if (!fat_find_in(dir, AIS_FILE, 0, &cl, &size) && ais_rotate_due(size, (uint32_t)n)) {
        r = fat_delete(dir, AIS_FILE_OLD);
        if (!r || r == E_NOFILE)
            r = fat_rename(dir, AIS_FILE, AIS_FILE_OLD);
        if (r) {
            LOGW("%s not moved to %s: %s", AIS_FILE, AIS_FILE_OLD, error_name(r));
            card_done(r, 0, k);
            return;
        }
        LOGI("%s full (%lu bytes): now %s", AIS_FILE, (unsigned long)size, AIS_FILE_OLD);
    }
    r = fat_done(fat_append(dir, AIS_FILE, (const uint8_t *)b->wbuf, (uint32_t)n, date, time));
    if (r)
        LOGW("%s: %u messages not written: %s", AIS_FILE, (unsigned)k, error_name(r));
    card_done(r, r ? 0 : k, r ? k : 0);
}

int ais_rx_busy(void)
{
    int busy;

    taskENTER_CRITICAL();
    busy = cur && cur->queued && st.save;
    taskEXIT_CRITICAL();
    return busy;
}
