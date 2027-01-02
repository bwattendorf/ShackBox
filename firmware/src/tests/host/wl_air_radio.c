/* see wl_air.h. A file of its own: ardop.c and wl_run.c both have a static
 * st, ask, events ... */
#include "rtos.h"
#include <math.h>
#include <stdio.h>
#include "lib.h"
#include "radio.h"
#include "kit_radio.h"
#include "settings.h"
#include "tx_guard.h"
#include "modes.h"
#include "shackbox_ardop.h"
#include "wl_air.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd;
int remote_local(void) { return 1; }
int same_text(const char *a, const char *b) { return !strcmp(a, b); }

static void (*audio_taker)(int16_t s);
int kit_rx_audio(int rx, void (*take)(int16_t s))
{
    (void)rx;
    audio_taker = take;
    return 0;
}

void radio_tx_ask(int seconds, int src)
{
    int why = tx_guard_may_key(src, radio.hz, radio.mode, 1);

    if (why != TXG_OK) {
        printf("air: not keyed: %s\n", tx_guard_why_text(why));
        return;
    }
    radio_want_tx = seconds;
}

/* gen_tx's sound at 48 kHz, on its way to the SHARC */
#define FIFO_N 48000
static int16_t fifo[FIFO_N];
static int fifo_n, audio_src = RADIO_TX_AUDIO_AUTO;

int radio_tx_audio_source(int src)
{
    audio_src = src;
    return 0;
}
int radio_tx_audio_feed(const int16_t *s, int n)
{
    if (audio_src != RADIO_TX_AUDIO_ARM || fifo_n + n > FIFO_N)
        return -1;
    memcpy(fifo + fifo_n, s, (size_t)n * 2);
    fifo_n += n;
    return n;
}
int play_ahead_ms(void) { return fifo_n / 48; }

#include "tx_at_dial.h"
#include "chan_air.h"
#include "../../app/gen_tx.c"
#include "../../app/ardop_id.c"
#include "../../app/ardop_tx.c"
#include "../../app/ardop.c"

static int key_ms, longest;

void air_radio_init(const char *call)
{
    (void)call;
    radio.rx = 1;
    radio.hz = 14105000u;
    radio.mode = RADIO_USB;
    dsp_from_sd = 1;
    radio_want_tx = -1;
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    gen_tx_unlock(GEN_TX_ARDOP, 1, 1);
}

void air_touch(void) { tx_guard_operator(); }
int air_keyed(void) { return radio_tx.on; }
int air_longest_ms(void) { return longest; }
int air_session_limit(void) { return tx_guard_ardop_in_session(); }

/* what the S-meter reads of it: its power over 10 ms (src/dsp/status.c) */
static void meter(const int16_t *in)
{
    double p = 1;

    for (int i = 0; i < AIR_BLK; i++)
        p += (double)in[i] * in[i] / AIR_BLK;
    chan_air_ms(10, (int)(575 + 51.84 * log10(p / 32768 / 32768)));
}

/* 12 kHz to the 16 kHz of the receive feed: 4 samples from 3, each from
 * the 16 around it (a windowed sinc) */
static void hear(const int16_t *in)
{
    static double x[AIR_BLK + 16], h[4][16];
    static int made;

    if (!made) {
        made = 1;
        for (int p = 0; p < 4; p++)
            for (int k = 0; k < 16; k++) {
                double t = k - 7 - p * 0.75, a = 3.14159265358979 * t;

                h[p][k] = (t > -1e-9 && t < 1e-9 ? 1 : sin(a) / a) * (0.5 + 0.5 * cos(a / 8.75));
            }
    }
    memmove(x, x + AIR_BLK, 16 * sizeof x[0]);
    for (int i = 0; i < AIR_BLK; i++)
        x[16 + i] = in[i];
    for (int i = 0; i < AIR_BLK; i += 3)
        for (int p = 0; p < 4; p++) {
            double y = 0;

            for (int k = 0; k < 16; k++)
                y += h[p][k] * x[i + k];
            if (audio_taker)
                audio_taker((int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y));
        }
}

void air_radio_tick(const int16_t in[AIR_BLK], int16_t out[AIR_BLK])
{
    hear(in);
    meter(in);
    tx_guard_clock(10);
    host_tasks_run(1);                  /* ARDOP's task: its vTaskDelay moves the clock 10 ms */
    gen_tx_poll();
    if (radio_want_tx > 0 && !radio_tx.on) {
        radio_tx.on = 1;
        key_ms = 0;
        tx_guard_keyed(1);
    } else if (radio_want_tx == 0 && radio_tx.on) {
        radio_tx.on = 0;
        tx_guard_keyed(0);
    }
    radio_want_tx = -1;
    memset(out, 0, AIR_BLK * sizeof out[0]);
    if (radio_tx.on) {
        int n = fifo_n < AIR_BLK * 4 ? fifo_n : AIR_BLK * 4;

        key_ms += 10;
        longest = key_ms > longest ? key_ms : longest;
        for (int i = 0; i * 4 < n; i++)
            out[i] = fifo[i * 4];
        fifo_n -= n;
        memmove(fifo, fifo + n, (size_t)fifo_n * 2);
    } else {
        fifo_n = 0;
    }
}
