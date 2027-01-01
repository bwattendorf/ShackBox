/* One decoder's task for a card app: see dig_app.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "dig_app.h"
#include "dig_half.h"
#include "dig_text.h"
#include "kit_radio.h"
#include "log.h"

#undef LOG_TAG
#define LOG_TAG "dig"

#define RING_N  32768u                  /* 2 s of the 16 kHz audio */
#define KEEP_N  (RING_N / 2)            /* fallen behind: this much kept */
#define WF_N    1024u                   /* 8 kHz audio for the waterfall */
#define BLK     160                     /* 20 ms at 8 kHz to the decoder at a time */
#define POLL_MS 20

static int16_t ring[RING_N];
static volatile uint32_t ring_w;        /* samples written */
static int16_t wf[WF_N];
static volatile uint32_t wf_w;
static struct dig_half half;
static struct dig_text text;
static struct dig_rx_status st;
static struct { int on; uint32_t gen; } want;
static TaskHandle_t task;

void dig_rx_sample(int16_t s)
{
    ring[ring_w % RING_N] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    ring_w++;
}

void dig_app_put(const char *t, int n)
{
    taskENTER_CRITICAL();
    for (int i = 0; i < n; i++)
        dig_text_put(&text, (unsigned char)t[i]);
    taskEXIT_CRITICAL();
}

/* what was heard since @r to the decoder; how much was lost first */
static uint32_t feed(uint32_t *r)
{
    static int16_t blk[BLK];
    uint32_t w = ring_w, lost = 0;
    int n = 0;

    if (w - *r > RING_N - BLK * 2) {    /* fallen behind: the oldest gone */
        lost = w - *r - KEEP_N;
        *r = w - KEEP_N;
    }
    while (*r != w) {
        int16_t y;

        if (!dig_half_put(&half, ring[(*r)++ % RING_N], &y))
            continue;
        wf[wf_w % WF_N] = y;
        wf_w++;
        blk[n++] = y;
        if (n == BLK) {
            dig_app.push(blk, n);
            n = 0;
        }
    }
    if (n)
        dig_app.push(blk, n);
    return lost;
}

static void dig_app_task(void *arg)
{
    uint32_t gen = 0, r = 0;
    int on = 0;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the decoders are built hard-float */
    for (;;) {
        struct dig_rx_status s;
        uint32_t lost;

        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (want.gen != gen) {
            int now, fresh, bad = 0;

            taskENTER_CRITICAL();
            gen = want.gen;
            now = want.on;
            taskEXIT_CRITICAL();
            fresh = now && !on;
            if (now != on) {
                kit_rx_audio(KIT_RX_MAIN, now ? dig_rx_sample : 0);
                r = ring_w;             /* from now: nothing heard before */
                dig_half_reset(&half);
                taskENTER_CRITICAL();
                dig_text_clear(&text);
                st.mode = now ? dig_app.mode : DIG_OFF;
                taskEXIT_CRITICAL();
            }
            on = now;
            if (on)
                bad = dig_app.tune(fresh) != 0;
            taskENTER_CRITICAL();
            st.bad = bad;
            st.signal = 0;
            taskEXIT_CRITICAL();
        }
        if (!on)
            continue;
        lost = feed(&r);
        dig_rx_status(&s);
        dig_app.turn(&s);
        s.lost += lost;
        s.stack_free = (uint32_t)uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);
        taskENTER_CRITICAL();
        st = s;                         /* written by this task alone */
        taskEXIT_CRITICAL();
    }
}

int dig_app_start(void)
{
    if (!task && xTaskCreate(dig_app_task, "dig", DIG_APP_STACK, 0, tskIDLE_PRIORITY + 1, &task) != pdPASS) {
        task = 0;
        st.no_mem = 1;
        LOGE("no room for the decoder task (%u bytes free)", (unsigned)xPortGetFreeHeapSize());
        return -1;
    }
    return 0;
}

static void ask(int on)
{
    taskENTER_CRITICAL();
    want.on = on;
    want.gen++;
    taskEXIT_CRITICAL();
}

void dig_app_ask(void)
{
    ask(1);
}

void dig_rx_off(void)
{
    ask(0);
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
