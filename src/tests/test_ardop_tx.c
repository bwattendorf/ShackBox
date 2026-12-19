/* ardop_tx: ARDOP's frames (app/ardop_tx.c) on the shared path's AUDIO
 * carrier (app/gen_tx.c) on the PC, the library's session stood in for
 * (its own tests are shackbox-modes' crates/ardop): nothing keyed before
 * the operator arms it, or with Transmit OFF, the bench lock or no touch;
 * a frame the session has lib_ready asked for (ARDOP_TX_ASK_S, TXG_SRC_ARDOP,
 * the radio's frequency and mode), all its samples sent, then
 * sbx_ardop_tx_done; the next frame keyed without a touch (ARQ answers by
 * itself), as an automatic source: its tries run out with no frame heard
 * back and start again when one is; refused at the start (CW, out of band,
 * the ARM's sound compiled off), cut by radio.c, and stopped: each ends
 * the session (sbx_ardop_abort) and the arming, nothing retried; the
 * longest frame inside the ask. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "FreeRTOS.h"
#include "task.h"
#include "radio.h"
#include "tx_guard.h"
#include "modes.h"
#include "shackbox_ardop.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd;
int remote_local(void) { return 1; }
int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}

static int asks, asked_s, asked_src = -1;
static uint32_t asked_hz;

void radio_tx_ask(int seconds, int src)
{
    asks++;
    asked_s = seconds;
    asked_src = src;
    asked_hz = radio.hz;
    if (tx_guard_may_key(src, radio.hz, radio.mode, 1) != TXG_OK)
        return;                         /* radio.c: tx_guard says no, nothing keyed */
    radio_want_tx = seconds;
}

static int audio_enabled, audio_src = RADIO_TX_AUDIO_AUTO;
static long fed;
static int ahead_ms;

int radio_tx_audio_source(int src)
{
    if (!audio_enabled)
        return -1;
    audio_src = src;
    return 0;
}

int radio_tx_audio_feed(const int16_t *s, int n)
{
    (void)s;
    if (!audio_enabled || audio_src != RADIO_TX_AUDIO_ARM)
        return -1;
    fed += n;
    ahead_ms += n / 48;
    return n;
}

int play_ahead_ms(void) { return ahead_ms; }

/* ---- the library's session, a stand-in: a frame of frame_n samples
 * lib_ready whenever lib_ready is set; what was called */
static int lib_ready, frame_n = 12000, frame_left, frames_heard, dones, aborts, polls_lib;

int sbx_ardop_tx_poll(uint32_t now_ms)
{
    (void)now_ms;
    polls_lib++;
    if (!lib_ready)
        return 0;
    lib_ready = 0;
    frame_left = frame_n;
    return 1;
}

int sbx_ardop_tx_audio(int16_t *out, int n)
{
    int k = 0;

    for (; k < n && frame_left > 0; k++, frame_left--)
        out[k] = (int16_t)(frame_left & 1 ? 9000 : -9000);
    return k;
}

void sbx_ardop_tx_done(uint32_t now_ms)
{
    (void)now_ms;
    dones++;
}

void sbx_ardop_abort(void)
{
    aborts++;
}

int sbx_ardop_rx_frames(void)
{
    return frames_heard;
}

#include "../app/gen_tx.c"
#include "../app/ardop_tx.c"

#define HZ_20 14105000u                 /* a 20 m data frequency, upper sideband */

static void reset(void)
{
    memset(&g, 0, sizeof g);
    memset(&a, 0, sizeof a);
    memset(&radio_tx, 0, sizeof radio_tx);
    memset((void *)unlocked, 0, sizeof unlocked);
    memset((void *)armed, 0, sizeof armed);
    radio_want_tx = -1;
    radio_tx_hold = radio_tx_end = radio_tx_digital = 0;
    radio_hold = radio_held = radio_want_dsp_flash = 0;
    radio.rx = 1;
    radio.hz = HZ_20;
    radio.mode = RADIO_USB;
    dsp_from_sd = 1;
    asks = 0;
    asked_src = -1;
    audio_enabled = 1;
    audio_src = RADIO_TX_AUDIO_AUTO;
    fed = 0;
    ahead_ms = 0;
    lib_ready = 0;
    frame_n = 12000;
    frame_left = frames_heard = dones = aborts = polls_lib = 0;
    host_rtos_ticks = 0;
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    tx_guard_clock(0);
}

static uint32_t now(void)
{
    return (uint32_t)host_rtos_ticks;
}

/* 10 ms: the session's poll, the radio's, the SHARC taking 10 ms */
static void tick(void)
{
    host_rtos_ticks += 10;
    tx_guard_clock(10);                 /* tx_guard's clock: the time gone by */
    ardop_tx_poll(now());
    gen_tx_poll();
    if (radio_want_tx > 0 && !radio_tx.on) {
        radio_tx.on = 1;
        tx_guard_keyed(1);
    } else if (radio_want_tx == 0 && radio_tx.on) {
        radio_tx.on = 0;
        tx_guard_keyed(0);
    }
    radio_want_tx = -1;
    ahead_ms = ahead_ms > 10 ? ahead_ms - 10 : 0;
}

static void armed_ok(void)
{
    CHECK_EQ(gen_tx_unlock(GEN_TX_ARDOP, 1, 1), 0);
    tx_guard_operator();                /* CONNECT: a touch just now */
    CHECK_EQ(ardop_tx_arm(), TXG_OK);
}

static void refusals(void)
{
    reset();
    CHECK_EQ(GEN_TX_BENCH_ARDOP, 0);
    CHECK(ardop_tx_locked());
    CHECK_EQ(ardop_tx_arm(), TXG_LOCKED);
    tx_guard_set_enabled(0);
    CHECK_EQ(gen_tx_unlock(GEN_TX_ARDOP, 1, 1), 0);
    CHECK_EQ(ardop_tx_arm(), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    tx_guard_clock(GEN_TX_PRESS_MS + 1000);
    CHECK_EQ(ardop_tx_arm(), TXG_NO_OPERATOR);
    /* not armed: a frame lib_ready is not even asked for */
    lib_ready = 1;
    for (int i = 0; i < 50; i++)
        tick();
    CHECK_EQ(asks, 0);
    CHECK_EQ(polls_lib, 0);
    CHECK(!ardop_tx_on_air());
}

/* one frame through, from lib_ready to sbx_ardop_tx_done */
static int one_frame(void)
{
    int i, dones0 = dones, asks0 = asks;
    long fed0 = fed;

    lib_ready = 1;
    tick();
    CHECK_EQ(asks, asks0 + 1);
    CHECK_EQ(asked_s, ARDOP_TX_ASK_S);
    CHECK_EQ(asked_src, TXG_SRC_ARDOP);
    CHECK_EQ(asked_hz, HZ_20);
    CHECK(ardop_tx_on_air());
    for (i = 0; i < 1500 && dones == dones0 && !aborts; i++)
        tick();
    CHECK_EQ(dones, dones0 + 1);
    CHECK(!ardop_tx_on_air());
    CHECK(!radio_tx.on);
    /* every sample at 48 kHz, the lead and the tail */
    if (fed - fed0 < (long)frame_n * 4 + (ARDOP_TX_LEAD_MS + ARDOP_TX_TAIL_MS) * 48L)
        printf("ARDOP: fed %ld at 48 kHz for %d at 12 kHz\n", fed - fed0, frame_n);
    CHECK(fed - fed0 >= (long)frame_n * 4 + (ARDOP_TX_LEAD_MS + ARDOP_TX_TAIL_MS) * 48L);
    CHECK(fed - fed0 <= (long)frame_n * 4 + (ARDOP_TX_LEAD_MS + ARDOP_TX_TAIL_MS) * 48L + 2000);
    return i;
}

static void session(void)
{
    int t;

    reset();
    armed_ok();
    t = one_frame();
    printf("ARDOP: a 1 s frame out and unkeyed in %d ms\n", t * 10);
    CHECK(t * 10 < 1400);
    CHECK_EQ(aborts, 0);
    CHECK(gen_tx_armed(GEN_TX_ARDOP));  /* armed still: ARQ answers by itself */
    /* the next frames with no touch, the far station answering between */
    for (int k = 0; k < 20; k++) {
        host_rtos_ticks += 2000;        /* the gap, and the far station's frame */
        tx_guard_clock(2000);
        frames_heard++;
        one_frame();
    }
    CHECK_EQ(aborts, 0);
    CHECK_EQ(asks, 21);
    /* the far station silent: its tries run out, the session over */
    for (int k = 0; k < 15 && !aborts; k++) {
        host_rtos_ticks += 2000;
        tx_guard_clock(2000);
        lib_ready = 1;
        for (int i = 0; i < 1500 && (lib_ready || ardop_tx_on_air()) && !aborts; i++)
            tick();
    }
    printf("ARDOP: %d frames asked, the last %d with nothing heard back\n", asks,
           asks - 21);
    CHECK(asks - 21 <= tx_guard_rules[TXG_SRC_ARDOP].tries + 1);
    CHECK_EQ(aborts, 1);
    CHECK(!gen_tx_armed(GEN_TX_ARDOP));
    CHECK(!radio_tx.on);

    /* the longest frame: inside the ask */
    reset();
    armed_ok();
    frame_n = 12 * 6000;                /* a 2 s leader and 4 s of frame */
    t = one_frame();
    printf("ARDOP: the longest frame (6 s) out in %d ms\n", t * 10);
    CHECK(t * 10 < (ARDOP_TX_ASK_S - 1) * 1000);
    CHECK_EQ(aborts, 0);
}

static void ended(void)
{
    /* CW, out of the band, the ARM's sound compiled off: refused at the
       start, the session ended, nothing asked */
    for (int w = 0; w < 3; w++) {
        reset();
        armed_ok();
        if (w == 0)
            radio.mode = RADIO_CW;
        else if (w == 1)
            radio.hz = 14400000u;
        else
            audio_enabled = 0;
        lib_ready = 1;
        tick();
        CHECK_EQ(asks, 0);
        CHECK_EQ(aborts, 1);
        CHECK_EQ(dones, 1);
        CHECK_EQ(ardop_tx_why(), w == 0 ? TXG_NO_MODE : w == 1 ? TXG_OUT_OF_BAND : TXG_LOCKED);
        CHECK(!gen_tx_armed(GEN_TX_ARDOP));
        lib_ready = 1;
        for (int i = 0; i < 100; i++)
            tick();
        CHECK_EQ(asks, 0);              /* nothing retried */
    }

    /* cut by radio.c (its own limit, SWR) half way */
    reset();
    armed_ok();
    lib_ready = 1;
    tick();
    for (int i = 0; i < 30; i++)
        tick();
    CHECK(radio_tx.on);
    radio_tx.on = 0;
    tick();
    tick();
    CHECK_EQ(aborts, 1);
    CHECK(!gen_tx_armed(GEN_TX_ARDOP));
    CHECK(!ardop_tx_on_air());

    /* the operator's stop while a frame is out, and while idle */
    reset();
    armed_ok();
    lib_ready = 1;
    tick();
    for (int i = 0; i < 30; i++)
        tick();
    ardop_tx_stop();
    for (int i = 0; i < 5; i++)
        tick();
    CHECK(!radio_tx.on);
    CHECK_EQ(aborts, 1);
    CHECK_EQ(ardop_tx_why(), TXG_OK);
    CHECK(!ardop_tx_on_air());
    for (int i = 0; i < 50; i++)
        tick();
    CHECK_EQ(aborts, 1);                /* once */
    reset();
    armed_ok();
    tick();
    ardop_tx_stop();
    tick();
    CHECK_EQ(aborts, 1);
    lib_ready = 1;
    for (int i = 0; i < 50; i++)
        tick();
    CHECK_EQ(asks, 0);

    /* Transmit OFF while a frame is out */
    reset();
    armed_ok();
    lib_ready = 1;
    tick();
    tick();
    tx_guard_set_enabled(0);
    for (int i = 0; i < 5; i++)
        tick();
    CHECK(!radio_tx.on);
    CHECK_EQ(aborts, 1);
}

int main(void)
{
    refusals();
    session();
    ended();
    return check_done("test_ardop_tx");
}
