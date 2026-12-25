/* Marine DSC receive: see dsc_rx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "dsc_rx.h"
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

#undef LOG_TAG
#define LOG_TAG "dsc"

#define KEEP_N  (DSC_RING / 2)          /* fallen behind: this much kept */
#define POLL_MS 20
#define RATE    KIT_RX_RATE             /* 16 kHz: the feed, pushed as it is */
#define CENTER  1700                    /* the audio frequency half-way between the DSC tones */
#define DATE    0x5D99                  /* 2026-12-25: a record's file date without the GPS's */
#define STACK   4096        /* words: 12.4 KB at most, the receiver made whole on it (sbx_dsc_rx_init) */

/* the page's block, from the heap while the task runs */
struct dsc_blk {
    int16_t ring[DSC_RING];
    int16_t blk[DSC_BLK];
    uint8_t work[DSC_WORK] __attribute__((aligned(8)));     /* the decoder's lent state */
    struct sbx_dsc_call call;
    struct dsc_list list;
};

static int16_t *volatile ring;          /* the block's ring while there is one; 0 none */
static volatile uint32_t ring_w;        /* samples written */
static struct dsc_blk *cur;             /* the running task's block (under the critical section) */
static TaskHandle_t task;
static volatile int want;
static volatile int want_ch;            /* the channel the page asks for */
/* shared: under the critical section */
static struct dsc_rx_status st = { .save = 1 };
/* the card's queue: records waiting (the task adds, the remote task takes) */
static char queue[DSC_QUEUE];
static int queued, queued_recs;         /* bytes, records */
static char wbuf[DSC_QUEUE];            /* the remote task's: what it is writing */
static char rec[DSC_RECORD];            /* the task's: a record being made */

static void dsc_rx_sample(int16_t s)
{
    int16_t *r = ring;

    if (!r)
        return;
    r[ring_w % DSC_RING] = s;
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

void dsc_rx_heard(const struct sbx_dsc_call *c, uint32_t hz)
{
    struct dsc_entry e;
    int n = 0, save, kept;

    memset(&e, 0, sizeof e);
    e.c = *c;
    e.hz = hz;
    stamp(&e.date, &e.time);
    taskENTER_CRITICAL();
    save = st.save;
    kept = cur != 0;
    if (kept) {
        int i = dsc_list_add(&cur->list, c, hz, e.date, e.time);

        e = cur->list.e[i];             /* as kept (id set) */
        st.n = cur->list.n;
    }
    st.seq++;
    taskEXIT_CRITICAL();
    if (save)
        n = dsc_file_text(rec, sizeof rec, &e);
    taskENTER_CRITICAL();
    if (n > 0 && queued + n <= DSC_QUEUE) {
        memcpy(queue + queued, rec, (unsigned)n);
        queued += n;
        queued_recs++;
    } else if (n > 0) {
        st.card_lost++;
        st.seq++;
    }
    taskEXIT_CRITICAL();
    {
        char from[12];

        if (c->has_self_id)
            dsc_mmsi_text(from, sizeof from, c->self_id);
        else
            format(from, sizeof from, "-");
        LOGI("%s from %s%s", dsc_format_name(c->format), from, c->format == 112 ? " (DISTRESS)" : "");
    }
}

/* the decoder's calls, its state and counts */
static void take_out(struct dsc_blk *b)
{
    struct kit_rx rx;
    int phased, afc, syncs, calls;

    kit_rx_get(KIT_RX_MAIN, &rx);
    while (sbx_dsc_rx_poll(&b->call) == 1)
        dsc_rx_heard(&b->call, rx.hz);
    phased = sbx_dsc_rx_state() & 1;
    afc = sbx_dsc_rx_afc();
    syncs = sbx_dsc_rx_syncs();
    calls = sbx_dsc_rx_calls();
    taskENTER_CRITICAL();
    st.phased = phased;
    st.afc = afc;
    st.syncs = syncs;
    st.calls = calls;
    taskEXIT_CRITICAL();
}

/* off, and still not wanted: the task ends. Its handle and the block let
 * go first (in the critical section that reads the request). */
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

static void dsc_task(void *arg)
{
    struct dsc_blk *b = arg;
    uint32_t r = ring_w, done = 0, us = 0;
    int n = 0, audio = 0, ch;

    portTASK_USES_FLOATING_POINT();     /* the decoder is built hard-float */
    taskENTER_CRITICAL();
    ch = want_ch;
    st.bad = sbx_dsc_work_init(b->work, DSC_WORK) != 0 || sbx_dsc_rx_init(ch, RATE, CENTER) != 0;
    st.channel = ch;
    st.run = 1;
    taskEXIT_CRITICAL();
    for (;;) {
        int w = want, wch = want_ch;

        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (w != audio) {               /* the feed on or off */
            kit_rx_audio(KIT_RX_MAIN, w ? dsc_rx_sample : 0);
            audio = w;
            r = ring_w;
        }
        if (!w) {
            if (leave())
                break;
            continue;
        }
        if (wch != ch && !st.bad) {     /* the page chose another channel: start it afresh */
            ch = wch;
            taskENTER_CRITICAL();
            st.bad = sbx_dsc_rx_init(ch, RATE, CENTER) != 0;
            st.channel = ch;
            st.syncs = st.calls = 0;
            taskEXIT_CRITICAL();
            r = ring_w;
            n = 0;
        }
        {
            uint32_t wr = ring_w, lost = 0;

            if (wr - r > DSC_RING - DSC_BLK * 2) {      /* fallen behind: the oldest gone */
                lost = wr - r - KEEP_N;
                r = wr - KEEP_N;
            }
            while (r != wr) {
                b->blk[n++] = b->ring[r++ % DSC_RING];
                if (n == DSC_BLK) {
                    uint32_t t = ticks();

                    if (!st.bad)
                        sbx_dsc_rx_push(b->blk, n);
                    us += (ticks() - t) / (TICKS_PER_MS / 1000);
                    n = 0;
                    if ((done += DSC_BLK) >= RATE) {    /* a second of audio: its time */
                        taskENTER_CRITICAL();
                        st.us_per_s = us;
                        taskEXIT_CRITICAL();
                        done = us = 0;
                    }
                }
            }
            if (!st.bad)
                take_out(b);
            taskENTER_CRITICAL();
            st.lost += lost;
            st.stack_free = (uint32_t)uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);
            taskEXIT_CRITICAL();
        }
    }
    sbx_dsc_work_done();
    /* the radio task may be inside dsc_rx_sample with the old ring: a
     * pass for it to finish before the block goes back */
    vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    vPortFree(b);
    vTaskDelete(0);
}

int dsc_rx_want(int on, int ch)
{
    struct dsc_blk *b;
    int make;

    taskENTER_CRITICAL();
    want = on != 0;
    if (on)
        want_ch = ch == SBX_DSC_VHF ? SBX_DSC_VHF : SBX_DSC_MF;
    make = on && !task;
    taskEXIT_CRITICAL();
    if (!make)
        return 0;
    b = heap_room(sizeof *b + HEAP_TASK(STACK)) ? page_mem_take(sizeof *b, "dsc") : 0;
    if (b && sbx_dsc_work_size() > DSC_WORK) {      /* the lent area is not big enough */
        LOGE("the decoder needs %u bytes, DSC_WORK is %u", (unsigned)sbx_dsc_work_size(), (unsigned)DSC_WORK);
        vPortFree(b);
        b = 0;
    }
    if (b) {
        dsc_list_clear(&b->list);
        b->list.next_id = 0;
        taskENTER_CRITICAL();
        cur = b;
        ring = b->ring;
        st.n = 0;
        st.seq++;
        taskEXIT_CRITICAL();
        if (xTaskCreate(dsc_task, "dsc", STACK, b, tskIDLE_PRIORITY + 1, &task) != pdPASS) {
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

void dsc_rx_status(struct dsc_rx_status *s)
{
    taskENTER_CRITICAL();
    *s = st;
    taskEXIT_CRITICAL();
}

int dsc_rx_get(int i, struct dsc_entry *e)
{
    int k;

    taskENTER_CRITICAL();
    if (!cur || i < 0 || i >= cur->list.n) {
        taskEXIT_CRITICAL();
        return -1;
    }
    k = cur->list.n - 1 - i;            /* 0 the newest */
    *e = cur->list.e[k];
    taskEXIT_CRITICAL();
    return 0;
}

void dsc_rx_save(int on)
{
    taskENTER_CRITICAL();
    st.save = on != 0;
    st.seq++;
    taskEXIT_CRITICAL();
}

int dsc_rx_busy(void)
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

void dsc_rx_poll(void)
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
    if ((r = sdp_write_dir(SDP_DSC, date, time, &dir))) {       /* \SHACKBOX\DSC, else \IC-705\DSC */
        card_done(r, 0, k);
        return;
    }
    /* full: the older part replaced by this one, a new file begun */
    if (!fat_find_in(dir, DSC_FILE, 0, &cl, &size) && dsc_rotate_due(size, (uint32_t)n)) {
        r = fat_delete(dir, DSC_FILE_OLD);
        if (!r || r == E_NOFILE)
            r = fat_rename(dir, DSC_FILE, DSC_FILE_OLD);
        if (r) {
            LOGW("%s not moved to %s: %s", DSC_FILE, DSC_FILE_OLD, error_name(r));
            card_done(r, 0, k);
            return;
        }
        LOGI("%s full (%lu bytes): now %s", DSC_FILE, (unsigned long)size, DSC_FILE_OLD);
    }
    r = fat_done(fat_append(dir, DSC_FILE, (const uint8_t *)wbuf, (uint32_t)n, date, time));
    if (r)
        LOGW("%s: %u records not written: %s", DSC_FILE, (unsigned)k, error_name(r));
    card_done(r, r ? 0 : k, r ? k : 0);
}
