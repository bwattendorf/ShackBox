/* SELCAL receive: see selcal_rx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "kit_radio.h"
#include "kit_time.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "selcal_rx.h"

#undef LOG_TAG
#define LOG_TAG "selcal"

#define RATE    16000                   /* the kit's receive-audio rate (kit_radio.h KIT_RX_RATE) */
#define BLK     256                     /* pushed to the decoder this many samples at a time */
#define POLL_MS 40
#define STACK   2048                    /* words: 8 KB. The decoder's state is in the library's
                                         * .data, not the stack; "selcal" says what was never used. */
#define SELCAL_RING (RATE * 2)          /* 2 s of audio: the task drains it every POLL_MS */
#define KEEP    (SELCAL_RING / 2)       /* fallen behind: this much kept */

/* the receive-audio ring (one writer, the radio task; one reader, the task) */
static int16_t ring[SELCAL_RING];
static volatile uint32_t ring_w;        /* samples written */

/* the heard codes, a ring of the newest (under the critical section) */
static struct selcal_heard heard[SELCAL_HEARD_N];
static int heard_head, heard_n;         /* head = where the next goes; n = kept (<= N) */

/* shared, under the critical section */
static struct selcal_rx_status st = { .tones = SELCAL_TONES_DEFAULT };
static int16_t blk[BLK];                /* the task's: a block being pushed */

/* what the task is asked to do (under the critical section) */
static struct {
    int clear;                          /* forget the heard list */
    int set_tones;                      /* 16 or 32 to re-init with, else 0 */
    int set_target;                     /* 1 apply the target below, -1 clear it, 0 nothing */
    char target[4];                     /* the four characters, not NUL-terminated */
} ask;

static volatile int want;               /* 1 run, 0 stop */
static TaskHandle_t task;

void selcal_rx_sample(int16_t s)
{
    ring[ring_w % SELCAL_RING] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    ring_w++;
}

static void heard_clear(void)
{
    taskENTER_CRITICAL();
    heard_head = heard_n = 0;
    st.n = 0;
    taskEXIT_CRITICAL();
}

static void heard_add(const struct sbx_selcal_code *c)
{
    struct selcal_heard e;
    int i;

    memset(&e, 0, sizeof e);
    for (i = 0; i < 4; i++)
        e.code[i] = c->code[i];
    e.code[4] = 0;
    for (i = 0; i < 4; i++)
        e.tones[i] = c->tones[i];
    e.is_target = c->is_target != 0;
    e.seq = c->seq;
    taskENTER_CRITICAL();
    heard[heard_head] = e;
    heard_head = (heard_head + 1) % SELCAL_HEARD_N;
    if (heard_n < SELCAL_HEARD_N)
        heard_n++;
    st.n = heard_n;
    if (e.is_target) {
        st.alert_seq++;
        for (i = 0; i < 5; i++)
            st.last_target[i] = e.code[i];
    }
    taskEXIT_CRITICAL();
    LOGI("%s%s", e.code, e.is_target ? " (alert)" : "");
}

/* the decoder re-made for @tones (16 or 32); the target re-applied, the
 * heard list cleared. The task only. */
static void init_tones(int tones)
{
    char tgt[5];
    int have;

    taskENTER_CRITICAL();
    for (int i = 0; i < 5; i++)
        tgt[i] = st.target[i];
    have = st.have_target;
    st.tones = tones;
    taskEXIT_CRITICAL();
    st.run = sbx_selcal_init(tones, RATE) == 0 ? 1 : -1;
    if (st.run == 1 && have && sbx_selcal_set_target(tgt) != 0) {
        taskENTER_CRITICAL();           /* the target is not a tone of this alphabet: drop it */
        st.target[0] = 0;
        st.have_target = 0;
        taskEXIT_CRITICAL();
    }
    heard_clear();
}

static void selcal_task(void *arg)
{
    uint32_t r, done = 0, us = 0;
    int n = 0;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the decoder is built hard-float */
    while (app_kit_radio_up() == 0)     /* the radio first: the settings, the feed */
        vTaskDelay(pdMS_TO_TICKS(100));
    kit_rx_audio(KIT_RX_MAIN, selcal_rx_sample);
    r = ring_w;
    init_tones(st.tones);
    for (;;) {
        int clear, tones, set_target, cleart;
        char tgt[4];
        uint32_t wr, lost = 0;

        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (!want)
            break;
        taskENTER_CRITICAL();
        clear = ask.clear;
        tones = ask.set_tones;
        set_target = ask.set_target == 1;
        cleart = ask.set_target == -1;
        for (int i = 0; i < 4; i++)
            tgt[i] = ask.target[i];
        ask.clear = ask.set_tones = ask.set_target = 0;
        taskEXIT_CRITICAL();
        if (tones == 16 || tones == 32)         /* the alphabet first, so a target is checked against it */
            init_tones(tones);
        if (set_target || cleart) {
            char code[5];
            int ok = 1;

            for (int i = 0; i < 4; i++)
                code[i] = tgt[i];
            code[4] = 0;
            if (set_target && st.run == 1)
                ok = sbx_selcal_set_target(code) == 0;
            else if (st.run == 1)
                sbx_selcal_set_target(0);
            taskENTER_CRITICAL();
            if (set_target && ok) {
                for (int i = 0; i < 5; i++)
                    st.target[i] = code[i];
                st.have_target = 1;
            } else {
                st.target[0] = 0;
                st.have_target = 0;
            }
            taskEXIT_CRITICAL();
        }
        if (clear)
            heard_clear();
        if (st.run != 1)
            continue;
        wr = ring_w;
        if (wr - r > SELCAL_RING - BLK * 2) {   /* fallen behind: the oldest gone */
            lost = wr - r - KEEP;
            r = wr - KEEP;
        }
        while (r != wr) {
            blk[n++] = ring[r++ % SELCAL_RING];
            if (n == BLK) {
                uint32_t t = ticks();
                struct sbx_selcal_code c;

                sbx_selcal_push(blk, n);
                us += (ticks() - t) / (TICKS_PER_MS / 1000);
                n = 0;
                while (sbx_selcal_take(&c) == 1)
                    heard_add(&c);
                if ((done += BLK) >= RATE) {    /* a second of audio: its time */
                    struct sbx_selcal_counts cc;

                    sbx_selcal_counts(&cc);
                    taskENTER_CRITICAL();
                    st.us_per_s = us;
                    st.counts = cc;
                    taskEXIT_CRITICAL();
                    done = us = 0;
                }
            }
        }
        {
            struct sbx_selcal_counts cc;

            sbx_selcal_counts(&cc);
            taskENTER_CRITICAL();
            st.counts = cc;
            st.lost += lost;
            st.stack_free = (uint32_t)uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);
            taskEXIT_CRITICAL();
        }
    }
    kit_rx_audio(KIT_RX_MAIN, 0);
    task = 0;
    vTaskDelete(0);
}

void selcal_rx_start(void)
{
    if (task)
        return;
    want = 1;
    if (xTaskCreate(selcal_task, "selcal", STACK, 0, tskIDLE_PRIORITY + 1, &task) != pdPASS) {
        task = 0;
        st.run = -1;
        LOGE("no room for the decoder's task");
    }
}

void selcal_rx_stop(void)
{
    want = 0;
}

void selcal_rx_set_target(const char *code4, int have)
{
    taskENTER_CRITICAL();
    if (have && code4) {
        for (int i = 0; i < 4; i++)
            ask.target[i] = code4[i];
        ask.set_target = 1;
    } else {
        ask.set_target = -1;
    }
    taskEXIT_CRITICAL();
}

void selcal_rx_set_tones(int tones)
{
    if (tones != 16 && tones != 32)
        return;
    taskENTER_CRITICAL();
    ask.set_tones = tones;
    taskEXIT_CRITICAL();
}

void selcal_rx_clear(void)
{
    taskENTER_CRITICAL();
    ask.clear = 1;
    taskEXIT_CRITICAL();
}

void selcal_rx_status(struct selcal_rx_status *out)
{
    taskENTER_CRITICAL();
    *out = st;
    taskEXIT_CRITICAL();
}

int selcal_rx_get(int i, struct selcal_heard *out)
{
    int ok = 0;

    taskENTER_CRITICAL();
    if (i >= 0 && i < heard_n) {
        int k = (heard_head - 1 - i + 2 * SELCAL_HEARD_N) % SELCAL_HEARD_N;

        *out = heard[k];
        ok = 1;
    }
    taskEXIT_CRITICAL();
    return ok;
}
