/* CW receive: see dig_rx.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "dig_half.h"
#include "dig_rx.h"
#include "dig_text.h"
#include "dig_tune.h"
#include "heap_room.h"
#include "log.h"
#include "shackbox_cw.h"
#include "radio.h"

#undef LOG_TAG
#define LOG_TAG "dig"

#define RING_N  8192u                   /* 0.5 s of the 16 kHz feed */
#define KEEP_N  (RING_N / 2)            /* fallen behind: this much kept */
#define WF_N    1024u                   /* 8 kHz audio for the waterfall */
#define BLK     160                     /* 20 ms at 8 kHz to the decoder at a time */
/* words: 24 kB, from the heap while a page has the task; the build checks
 * the deepest any mode goes (Makefile STACK_CHECK) */
#define STACK   6144
#define POLL_MS 20

/* in .highram (rtos/app.ld), not cleared at start: the task reads only
 * what was written since it began (r = ring_w) */
static int16_t ring[RING_N] __attribute__((section(".highram"), aligned(4)));
static volatile uint32_t ring_w;        /* samples written */
static int16_t wf[WF_N];
static volatile uint32_t wf_w;
static int16_t blk[BLK];
static struct dig_half half;
static struct dig_text text;
static struct {
    int mode, pitch;
    uint32_t gen;
} want;
static struct dig_rx_status st;
static int heard;                       /* CW: a character since the start (the WPM means something) */
static TaskHandle_t task;

void dig_rx_sample(int16_t s)
{
    ring[ring_w % RING_N] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    ring_w++;
}

/* the decoder's text in (called from sbx_cw_rx_samples, in the task) */
static void cw_text(const char *t)
{
    taskENTER_CRITICAL();
    for (; *t; t++) {
        dig_text_put(&text, (unsigned char)*t);
        heard |= *t != ' ';
    }
    taskEXIT_CRITICAL();
}

static int audio_bit(int mode)
{
    return mode == DIG_CW ? RADIO_AUDIO_CW : 0;
}

/* the decoder (re)started as asked */
static void apply(int pitch)
{
    sbx_cw_on_text(cw_text);
    sbx_cw_rx_start(DIG_RATE, dig_cw_pitch(pitch));
    heard = 0;
    taskENTER_CRITICAL();
    st.bad = 0;
    st.wpm = 0;
    st.signal = 0;
    taskEXIT_CRITICAL();
}

/* off, and still not wanted: the task ends. Its handle let go first (in
 * the critical section that reads the request), so that the next start
 * makes a new one; by then the feed is off and the text cleared. */
static int leave(void)
{
    int bye;

    taskENTER_CRITICAL();
    bye = want.mode == DIG_OFF;
    if (bye)
        task = 0;
    taskEXIT_CRITICAL();
    return bye;
}

static void dig_task(void *arg)
{
    uint32_t gen = 0, r = 0;
    int mode = DIG_OFF;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the decoders are built hard-float */
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (want.gen != gen) {
            int m, pitch;

            taskENTER_CRITICAL();
            gen = want.gen;
            m = want.mode;
            pitch = want.pitch;
            taskEXIT_CRITICAL();
            if (m != mode) {
                radio_audio_use(audio_bit(mode), 0);
                if (m != DIG_OFF)
                    radio_audio_use(audio_bit(m), 1);
                r = ring_w;             /* from now: nothing heard before */
                dig_half_reset(&half);
                taskENTER_CRITICAL();
                dig_text_clear(&text);
                st.mode = m;
                taskEXIT_CRITICAL();
                if (m == DIG_OFF)
                    LOGI("stopped, %lu bytes of stack never used", (unsigned long)st.stack_free);
            }
            mode = m;
            if (mode != DIG_OFF)
                apply(pitch);
            else
                sbx_cw_on_text(0);
        }
        if (mode == DIG_OFF) {
            if (leave())
                break;
            continue;
        }
        {
            uint32_t w = ring_w, lost = 0;
            int n = 0;

            if (w - r > RING_N - BLK * 2) {     /* fallen behind: the oldest gone */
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
                    sbx_cw_rx_samples(blk, n);
                    n = 0;
                }
            }
            if (n)
                sbx_cw_rx_samples(blk, n);
            taskENTER_CRITICAL();
            st.lost += lost;
            st.wpm = heard ? sbx_cw_rx_wpm() : 0;
            taskEXIT_CRITICAL();
            taskENTER_CRITICAL();
            st.stack_free = (uint32_t)uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);
            taskEXIT_CRITICAL();
        }
    }
    vTaskDelete(0);                     /* the stack back to the heap (the idle task frees it) */
}

/* a request for the task; a start makes it if it has ended (or is ending:
 * leave()), DIG_OFF ends it */
static void ask(int mode, int pitch)
{
    int make;

    taskENTER_CRITICAL();
    want.mode = mode;
    want.pitch = pitch;
    want.gen++;
    make = mode != DIG_OFF && !task;
    taskEXIT_CRITICAL();
    if (make) {
        int ok = heap_room(HEAP_TASK(STACK)) &&
                 xTaskCreate(dig_task, "dig", STACK, 0, tskIDLE_PRIORITY + 1, &task) == pdPASS;

        if (!ok) {
            task = 0;
            want.mode = DIG_OFF;
            LOGE("no room for the decoder task (%u bytes free)", (unsigned)xPortGetFreeHeapSize());
        }
        taskENTER_CRITICAL();
        st.no_mem = !ok;
        taskEXIT_CRITICAL();
    }
}

void dig_rx_cw(int pitch_hz)
{
    ask(DIG_CW, pitch_hz);
}

void dig_rx_off(void)
{
    ask(DIG_OFF, 0);
}

void dig_rx_clear(void)
{
    taskENTER_CRITICAL();
    dig_text_clear(&text);
    taskEXIT_CRITICAL();
}

void dig_rx_status(struct dig_rx_status *out)
{
    taskENTER_CRITICAL();
    *out = st;
    taskEXIT_CRITICAL();
}

uint32_t dig_rx_text(char *out, int cap, uint32_t seen)
{
    uint32_t seq;

    taskENTER_CRITICAL();
    seq = text.seq;
    if (seq != seen && cap > 0) {
        int n = text.len < cap - 1 ? text.len : cap - 1;

        memcpy(out, text.buf + text.len - n, (size_t)n);    /* the newest, if it must be cut */
        out[n] = 0;
    }
    taskEXIT_CRITICAL();
    return seq;
}

uint32_t dig_rx_audio(int16_t *out, int n)
{
    uint32_t w = wf_w;

    if (n > (int)WF_N)
        n = WF_N;
    for (int i = 0; i < n; i++)
        out[i] = wf[(w - (uint32_t)n + (uint32_t)i) % WF_N];
    return w;
}
