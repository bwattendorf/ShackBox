/* Hellschreiber receive: see hell_rx.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "dig_half.h"
#include "heap_room.h"
#include "hell_rx.h"
#include "hell_strip.h"
#include "kit_radio.h"
#include "log.h"
#include "shackbox_hellt.h"

#undef LOG_TAG
#define LOG_TAG "hell"

#define RING_N  8192u                   /* 0.5 s of the 16 kHz feed */
#define KEEP_N  (RING_N / 2)            /* fallen behind: this much kept */
#define WF_N    1024u                   /* 8 kHz audio for the waterfall */
#define BLK     160                     /* 20 ms at 8 kHz to the receiver at a time */
#define COLS_N  64u                     /* columns for the page: 3.6 s of them */
#define STACK   1536                    /* words: 6 kB. Measured for the earlier receiver
                                         * (objdump, the frames on the deepest path):
                                         * sbx_hellt_rx_init 928 bytes (libm's sinf), the push 240
                                         * (+ the column closure), log_write 632, this task 104;
                                         * with the saved FPU context under 2 kB. The receiver's
                                         * state is static. Each stop logs what was never used. */
#define POLL_MS 20

static int16_t ring[RING_N];
static volatile uint32_t ring_w;        /* samples written */
static int16_t wf[WF_N];
static volatile uint32_t wf_w;
static int16_t blk[BLK];
static struct dig_half half;            /* this page's own: dig_rx has its */
static uint8_t cols[COLS_N][HELL_ROWS];
static uint32_t cols_w, cols_r;         /* under the critical section */
static struct {
    int mode, tone, autos;
    uint32_t gen, slips;
} want = { .autos = 1 };
static struct hell_rx_status st;
static TaskHandle_t task;

void hell_rx_sample(int16_t s)
{
    ring[ring_w % RING_N] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    ring_w++;
}

/* the receiver (re)started as asked */
static void apply(int mode, int tone)
{
    int bad = mode == HELL_FSK    ? sbx_hellt_rx_fsk(HELL_RATE, tone, tone + HELL_FSK_SHIFT) != 0
              : mode == HELL_FSKR ? sbx_hellt_rx_fsk(HELL_RATE, tone, tone - HELL_FSK_SHIFT) != 0
                                  : sbx_hellt_rx_init(HELL_RATE, tone) != 0;

    if (bad)
        LOGW("the receiver refused the tone %d Hz", tone);
    taskENTER_CRITICAL();
    st.bad = bad;
    st.tone = tone;
    st.signal = 0;
    st.locked = 0;
    cols_r = cols_w;                    /* nothing from before */
    taskEXIT_CRITICAL();
}

/* auto on or off; off keeps the clock it found */
static void set_auto(int on)
{
    if (!on)
        sbx_hellt_rx_trim(sbx_hellt_rx_clock());
    sbx_hellt_rx_auto(on);
}

/* the receiver's columns to the page's queue (the oldest lost if it is full) */
static void take_cols(void)
{
    uint8_t b[4 * HELL_ROWS];
    int k;

    while ((k = sbx_hellt_rx_read(b, 4)) > 0) {
        taskENTER_CRITICAL();
        for (int i = 0; i < k; i++) {
            if (cols_w - cols_r >= COLS_N) {
                cols_r++;
                st.cols_lost++;
            }
            memcpy(cols[cols_w % COLS_N], b + i * HELL_ROWS, HELL_ROWS);
            cols_w++;
        }
        taskEXIT_CRITICAL();
    }
}

/* off, and still not wanted: the task ends. Its handle let go first (in
 * the critical section that reads the request), so that the next start
 * makes a new one; by then the feed is off. */
static int leave(void)
{
    int bye;

    taskENTER_CRITICAL();
    bye = want.mode == HELL_OFF;
    if (bye)
        task = 0;
    taskEXIT_CRITICAL();
    return bye;
}

static void hell_task(void *arg)
{
    uint32_t gen = 0, slips = 0, r = 0;
    int mode = HELL_OFF, lib_lost = 0, autos = -1;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the receivers are built hard-float */
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (want.gen != gen) {
            int m, tone;

            taskENTER_CRITICAL();
            gen = want.gen;
            m = want.mode;
            tone = want.tone;
            slips = want.slips;         /* a new start: the slips asked before it gone */
            taskEXIT_CRITICAL();
            if (m != mode) {
                kit_rx_audio(KIT_RX_MAIN, m != HELL_OFF ? hell_rx_sample : 0);
                r = ring_w;             /* from now: nothing heard before */
                dig_half_reset(&half);
                taskENTER_CRITICAL();
                st.mode = m;            /* the queue's columns and their mode together */
                cols_r = cols_w;
                taskEXIT_CRITICAL();
                if (m == HELL_OFF)
                    LOGI("stopped, %lu bytes of stack never used", (unsigned long)st.stack_free);
            }
            mode = m;
            if (mode != HELL_OFF) {
                apply(mode, tone);
                lib_lost = 0;
            }
        }
        if (mode == HELL_OFF) {
            if (leave())
                break;
            continue;
        }
        if (want.autos != autos) {
            autos = want.autos;
            set_auto(autos);
        }
        while (slips != want.slips) {
            slips++;
            sbx_hellt_rx_slip();
        }
        {
            uint32_t w = ring_w, lost = 0;
            int n = 0, ll;

            if (w - r > RING_N - BLK * 4) {     /* fallen behind: the oldest gone */
                lost = w - r - KEEP_N;
                r = w - KEEP_N;
            }
            while (r != w) {
                int16_t y;

                if (!dig_half_put(&half, ring[r++ % RING_N], &y))
                    continue;
                wf[wf_w % WF_N] = y;
                wf_w++;
                blk[n++] = y;
                if (n == BLK) {
                    sbx_hellt_rx_push(blk, n);
                    n = 0;
                    take_cols();        /* the library keeps 20: take them as they come */
                }
            }
            if (n)
                sbx_hellt_rx_push(blk, n);
            take_cols();
            ll = sbx_hellt_rx_lost();
            taskENTER_CRITICAL();
            st.lost += lost;
            if (ll > lib_lost)
                st.cols_lost += (uint32_t)(ll - lib_lost);
            st.signal = sbx_hellt_rx_signal();
            st.locked = sbx_hellt_rx_locked();
            st.clock_ppm = sbx_hellt_rx_clock();
            st.stack_free = (uint32_t)uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);
            taskEXIT_CRITICAL();
            lib_lost = ll;
        }
    }
    vTaskDelete(0);                     /* the stack back to the heap (the idle task frees it) */
}

/* a request for the task; a start makes it if it has ended (or is ending:
 * leave()), HELL_OFF ends it */
static void ask(int mode, int tone)
{
    int make;

    taskENTER_CRITICAL();
    want.mode = mode;
    want.tone = tone;
    want.gen++;
    make = mode != HELL_OFF && !task;
    taskEXIT_CRITICAL();
    if (make) {
        int ok = heap_room(HEAP_TASK(STACK)) &&
                 xTaskCreate(hell_task, "hell", STACK, 0, tskIDLE_PRIORITY + 1, &task) == pdPASS;

        if (!ok) {
            task = 0;
            want.mode = HELL_OFF;
            LOGE("no room for the receiver task (%u bytes free)", (unsigned)xPortGetFreeHeapSize());
        }
        taskENTER_CRITICAL();
        st.no_mem = !ok;
        taskEXIT_CRITICAL();
    }
}

void hell_rx_start(int mode, int tone_hz)
{
    ask(mode == HELL_FSK || mode == HELL_FSKR ? mode : HELL_FELD, tone_hz);
}

void hell_rx_off(void)
{
    ask(HELL_OFF, 0);
}

void hell_rx_auto(int on)
{
    taskENTER_CRITICAL();
    want.autos = !!on;
    taskEXIT_CRITICAL();
}

void hell_rx_slip(void)
{
    taskENTER_CRITICAL();
    want.slips++;
    taskEXIT_CRITICAL();
}

int hell_rx_cols(uint8_t *out, int max)
{
    int n = 0;

    taskENTER_CRITICAL();
    for (; n < max && cols_r != cols_w; n++, cols_r++)
        memcpy(out + n * HELL_ROWS, cols[cols_r % COLS_N], HELL_ROWS);
    taskEXIT_CRITICAL();
    return n;
}

void hell_rx_status(struct hell_rx_status *out)
{
    taskENTER_CRITICAL();
    *out = st;
    taskEXIT_CRITICAL();
}

void hell_rx_audio(int16_t *out, int n)
{
    uint32_t w = wf_w;

    if (n > (int)WF_N)
        n = WF_N;
    for (int i = 0; i < n; i++)
        out[i] = wf[(w - (uint32_t)n + (uint32_t)i) % WF_N];
}
