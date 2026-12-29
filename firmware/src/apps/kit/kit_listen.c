/* A receiver in a card app: see kit_listen.h */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "dig_half.h"
#include "heap_room.h"
#include "kit_listen.h"
#include "kit_radio.h"
#include "scope_rx.h"
#include "shackbox_audio.h"
#include "tx_guard.h"

#define RING    (KIT_RX_RATE * 2)       /* 2 s (the discriminator 1.3 s): what a slow decoder may fall behind */
#define TURN_MS 40
#define STACK   8192                    /* words, 32 KB: the library's decoders build their state on it */

static int16_t ring[RING];
static volatile uint32_t ring_w;        /* the radio task's: samples written */

static struct {
    const struct kit_listener *l;       /* what is asked for; 0 none */
    uint32_t asked;                     /* counts the asks: a new one starts afresh */
    volatile int state;
    volatile uint32_t lost;
    TaskHandle_t task;
} k;

/* the task's own */
static const struct kit_listener *now;
static struct dig_half half;
static int16_t blk[KIT_LISTEN_MAX];
static int blk_n;

static void sample(int16_t s)           /* the radio task */
{
    ring[ring_w % RING] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    ring_w++;
}

/* scope_rx.c's hook (the radio task too): the discriminator, not the transmit audio */
static void disc_sample(int tag, int16_t s)
{
    if (tag == SCOPE_TAG_RX)
        sample(s);
}

/* the discriminator asked for or not (the gui task): every keying refused
 * first, then the samples; let go the other way round, as kit_disc.c */
static void disc(int on)
{
    if (on) {
        tx_guard_set_rx_page(1);
        scope_rx_sample = disc_sample;
    } else if (scope_rx_sample == disc_sample) {
        scope_rx_sample = 0;
        tx_guard_set_rx_page(0);
    }
}

static void one(int16_t s)
{
    blk[blk_n++] = s;
    if (blk_n == KIT_LISTEN_MAX) {
        now->push(blk, blk_n);
        blk_n = 0;
    }
}

static void at_12k(const int16_t *x, int n)
{
    for (int i = 0; i < n; i++)
        one(x[i]);
}

static int begin(void)
{
    blk_n = 0;
    dig_half_reset(&half);
    if (now->rate == 12000) {
        sbx_audio_set_rate(KIT_RX_RATE);
        if (sbx_audio_add(12000, at_12k) < 0)
            return -1;
    }
    return now->start ? now->start() : 0;
}

/* what the ring holds from *@r on, at the listener's rate */
static void drain(uint32_t *r)
{
    uint32_t w = ring_w;
    int16_t s;

    if (w - *r > RING - KIT_RX_RATE / 4) {      /* so far behind that the oldest is, or soon is, written over */
        k.lost += w - *r;
        *r = w;
    }
    for (; *r != w; ++*r) {
        s = ring[*r % RING];
        if (now->rate == 12000)
            sbx_audio_feed(s);
        else if (now->rate != KIT_RX_RATE / 2 || dig_half_put(&half, s, &s))
            one(s);
    }
    if (blk_n)
        now->push(blk, blk_n);
    blk_n = 0;
}

static void listen_task(void *arg)
{
    uint32_t seen = 0, r = 0, asked;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library's decoders */
    for (;;) {
        const struct kit_listener *l;
        int s;

        vTaskDelay(pdMS_TO_TICKS(TURN_MS));
        taskENTER_CRITICAL();
        l = k.l;
        asked = k.asked;
        taskEXIT_CRITICAL();
        if (!l) {
            now = 0;
            continue;
        }
        if (asked != seen) {
            int up = app_kit_radio_up();

            now = 0;
            if (!up)
                continue;
            seen = asked;
            now = l;
            s = up < 0 || begin() ? KIT_LISTEN_FAILED : KIT_LISTEN_ON;
            r = ring_w;
            taskENTER_CRITICAL();
            if (k.asked == asked && k.l)
                k.state = s;
            taskEXIT_CRITICAL();
            if (s != KIT_LISTEN_ON)
                now = 0;
        }
        if (!now)
            continue;
        drain(&r);
        if (now->turn)
            now->turn();
    }
}

int kit_listen(const struct kit_listener *l)
{
    if (!l || !l->push || (l->rate != 8000 && l->rate != 12000 && l->rate != KIT_RX_RATE &&
                          l->rate != KIT_LISTEN_DISC))
        return -1;
    if (!k.task && (!heap_room(STACK * 4 + 1024) ||
                    xTaskCreate(listen_task, "listen", STACK, 0, tskIDLE_PRIORITY + 1, &k.task) != pdPASS)) {
        k.task = 0;
        return -1;
    }
    taskENTER_CRITICAL();
    k.l = l;
    k.asked++;
    k.lost = 0;
    k.state = KIT_LISTEN_WAIT;
    taskEXIT_CRITICAL();
    disc(l->rate == KIT_LISTEN_DISC);
    return kit_rx_audio(KIT_RX_MAIN, l->rate == KIT_LISTEN_DISC ? 0 : sample);
}

void kit_listen_stop(void)
{
    disc(0);
    kit_rx_audio(KIT_RX_MAIN, 0);
    taskENTER_CRITICAL();
    k.l = 0;
    k.state = KIT_LISTEN_OFF;
    taskEXIT_CRITICAL();
}

int kit_listen_state(void)
{
    return k.state;
}

uint32_t kit_listen_lost(void)
{
    return k.lost;
}

void kit_lock(void)
{
    taskENTER_CRITICAL();
}

void kit_unlock(void)
{
    taskEXIT_CRITICAL();
}
