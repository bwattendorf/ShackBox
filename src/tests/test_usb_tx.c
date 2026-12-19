/* usb_tx: the PC's sound on the air (app/usb_tx.c) through the shared
 * path's PC carrier (app/gen_tx.c, tx_guard.c as they are) on the PC:
 * every refusal (Transmit OFF first, the bench lock, the transmit source
 * compiled off, no touch, a mode not USB or LSB, out of band, something
 * else on the air) with nothing asked and the source left as it was; one
 * touch = one transmission (asked once, USB_TX_ASK_S, TXG_SRC_USBAUDIO, the
 * source the PC's USB sound and nothing fed by the ARM); the DSP's probe
 * on while keyed and off after, the source back to AUTO; it ends when the
 * PC goes quiet (not in its first USB_TX_START_MS), when it is at full
 * scale, when no probe sample comes, on STOP and on Transmit OFF; and a
 * second transmission needs a second touch. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "lib.h"
#include "FreeRTOS.h"
#include "task.h"
#include "radio.h"
#include "tx_guard.h"
#include "modes.h"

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

void radio_tx_ask(int seconds, int src)
{
    asks++;
    asked_s = seconds;
    asked_src = src;
    if (tx_guard_may_key(src, radio.hz, radio.mode, 1) != TXG_OK)
        return;
    radio_want_tx = seconds;
}

static int audio_enabled = 1, audio_src = RADIO_TX_AUDIO_AUTO, src_calls;
static long fed;

int radio_tx_audio_source(int src)
{
    src_calls++;
    if (!audio_enabled)
        return -1;
    audio_src = src;
    return 0;
}

int radio_tx_audio_feed(const int16_t *s, int n)
{
    (void)s;
    fed += n;
    return -1;
}

int play_ahead_ms(void) { return 0; }

static int probe_on, probe_calls;

void radio_src_stream(int on)
{
    probe_on = on;
    probe_calls++;
}

#include "../app/gen_tx.c"
#include "../app/usb_tx.c"

#define HZ_20 14100000u

static int16_t pc_level = 8000;         /* the PC's sound, as the probe sees it */
static int probe_sends = 1;             /* the DSP sends probe words when asked */

/* 10 ms: the probe's 480 samples (while on), gen_tx's poll, the radio */
static void tick(void)
{
    tx_guard_clock(10);
    host_rtos_ticks += 10;
    for (int i = 0; probe_on && probe_sends && i < USB_TX_BLOCK; i++)
        usb_tx_probe_sample((int16_t)(i & 1 ? pc_level : -pc_level));
    gen_tx_poll();
    if (radio_want_tx > 0 && !radio_tx.on) {
        radio_tx.on = 1;
        tx_guard_keyed(1);
    } else if (radio_want_tx == 0 && radio_tx.on) {
        radio_tx.on = 0;
        tx_guard_keyed(0);
    }
    radio_want_tx = -1;
}

static void run_ticks(int n)
{
    while (n-- > 0)
        tick();
}

static void reset(void)
{
    memset(&g, 0, sizeof g);
    memset((void *)unlocked, 0, sizeof unlocked);
    memset((void *)armed, 0, sizeof armed);
    memset(&radio_tx, 0, sizeof radio_tx);
    on = 0;
    radio_want_tx = -1;
    radio.rx = 1;
    radio.hz = HZ_20;
    radio.mode = RADIO_USB;
    dsp_from_sd = 1;
    asks = 0;
    asked_src = -1;
    audio_enabled = 1;
    audio_src = RADIO_TX_AUDIO_AUTO;
    src_calls = 0;
    fed = 0;
    probe_on = probe_calls = 0;
    pc_level = 8000;
    probe_sends = 1;
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
}

static void unlock(void)
{
    CHECK_EQ(gen_tx_unlock(GEN_TX_USBAUDIO, 1, 1), 0);
    tx_guard_operator();                /* TRANSMIT: a touch just now */
}

static void nothing_asked(void)
{
    CHECK_EQ(asks, 0);
    CHECK_EQ(radio_want_tx, -1);
    CHECK(!gen_tx_armed(GEN_TX_USBAUDIO));
    CHECK(!usb_tx_busy());
    CHECK(gen_tx_now() == 0);
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_AUTO);
    CHECK_EQ(probe_on, 0);
}

static void refusals(void)
{
    reset();
    unlock();
    tx_guard_set_enabled(0);
    CHECK_EQ(usb_tx_key(), TXG_TX_OFF);         /* first */
    nothing_asked();

    reset();
    CHECK_EQ(GEN_TX_BENCH_USBAUDIO, 0);
    CHECK(usb_tx_locked());
    CHECK_EQ(usb_tx_key(), TXG_LOCKED);         /* the bench lock */
    nothing_asked();

    reset();
    unlock();
    audio_enabled = 0;                          /* TX_AUDIO_ARM_ENABLED 0: as built */
    CHECK_EQ(usb_tx_key(), TXG_LOCKED);
    nothing_asked();
    CHECK_EQ(gen_tx_state(), GEN_TX_IDLE);
    CHECK_EQ(src_calls, 1);
    tx_guard_operator();
    CHECK_EQ(usb_tx_key(), TXG_LOCKED);         /* and again: the path let go */
    CHECK_EQ(src_calls, 2);

    reset();
    unlock();
    tx_guard_clock(GEN_TX_PRESS_MS + 1000);
    CHECK_EQ(usb_tx_key(), TXG_NO_OPERATOR);
    nothing_asked();

    reset();
    unlock();
    radio.mode = RADIO_FM;                      /* USB and LSB only */
    CHECK_EQ(usb_tx_key(), TXG_NO_MODE);
    radio.mode = RADIO_CW;
    CHECK_EQ(usb_tx_key(), TXG_NO_MODE);
    radio.mode = RADIO_USB;
    radio.hz = 14400000;                        /* out of the band */
    CHECK_EQ(usb_tx_key(), TXG_OUT_OF_BAND);
    nothing_asked();

    reset();
    unlock();
    radio_tx.on = 1;                            /* something else on the air */
    CHECK_EQ(usb_tx_key(), TXG_LOCKED);
    radio_tx.on = 0;
    nothing_asked();
}

/* TRANSMIT: asked, keyed, the probe on; @ms of the PC sending */
static void keyed(int ms)
{
    reset();
    unlock();
    CHECK_EQ(usb_tx_key(), TXG_OK);
    CHECK(usb_tx_busy());
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_s, USB_TX_ASK_S);
    CHECK_EQ(asked_src, TXG_SRC_USBAUDIO);
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_USB);    /* the PC's USB sound */
    CHECK_EQ(usb_tx_key(), TXG_LOCKED);         /* a second touch while it is on */
    run_ticks(2);
    CHECK(radio_tx.on);
    CHECK_EQ(probe_on, 1);
    run_ticks(ms / 10);
    CHECK(radio_tx.on);
    CHECK(usb_tx_peak() >= pc_level - 1);
    CHECK_EQ(fed, 0);                           /* nothing fed by the ARM */
}

/* over: unkeyed, the probe off, the source back, disarmed by the poll */
static void over(int end)
{
    CHECK(!radio_tx.on);
    CHECK_EQ(probe_on, 0);
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_AUTO);
    CHECK(gen_tx_now() == 0);
    CHECK_EQ(usb_tx_poll(), end);
    CHECK(!usb_tx_busy());
    CHECK(!gen_tx_armed(GEN_TX_USBAUDIO));
    CHECK_EQ(usb_tx_poll(), USB_TX_END_NONE);   /* said once */
    CHECK_EQ(usb_tx_peak(), 0);
}

static void ends(void)
{
    int i;

    /* the PC stops: over USB_TX_QUIET_MS later */
    keyed(3000);
    pc_level = 100;
    for (i = 0; i < 200 && radio_tx.on; i++)
        tick();
    CHECK(i * 10 >= USB_TX_QUIET_MS && i * 10 <= USB_TX_QUIET_MS + 60);
    run_ticks(2);
    over(USB_TX_END_QUIET);
    CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
    /* one touch, one transmission: again only with a touch */
    tx_guard_clock(GEN_TX_PRESS_MS + 100);
    CHECK_EQ(usb_tx_key(), TXG_NO_OPERATOR);
    CHECK_EQ(asks, 1);

    /* quiet at the start: allowed USB_TX_START_MS, then over */
    reset();
    unlock();
    pc_level = 0;
    CHECK_EQ(usb_tx_key(), TXG_OK);
    for (i = 0; i < 400 && (radio_tx.on || i < 3); i++)
        tick();
    CHECK(i * 10 >= USB_TX_START_MS && i * 10 <= USB_TX_START_MS + 100);
    run_ticks(2);
    over(USB_TX_END_QUIET);

    /* at full scale: over in USB_TX_LOUD_MS */
    keyed(500);
    pc_level = 32767;
    for (i = 0; i < 200 && radio_tx.on; i++)
        tick();
    CHECK(i * 10 >= USB_TX_LOUD_MS && i * 10 <= USB_TX_LOUD_MS + 60);
    run_ticks(2);
    over(USB_TX_END_LOUD);

    /* no probe words: the level cannot be watched, over */
    keyed(500);
    probe_sends = 0;
    for (i = 0; i < 200 && radio_tx.on; i++)
        tick();
    CHECK(i * 10 >= USB_TX_NO_PROBE_MS - 20 && i * 10 <= USB_TX_NO_PROBE_MS + 60);
    run_ticks(2);
    over(USB_TX_END_NO_PROBE);

    /* STOP */
    keyed(1000);
    usb_tx_stop();
    run_ticks(3);
    over(USB_TX_END_NONE);
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);

    /* Transmit OFF */
    keyed(1000);
    tx_guard_set_enabled(0);
    run_ticks(3);
    over(USB_TX_END_NONE);

    /* the longest: radio.c's ask (30 s), then gen_tx's own end */
    keyed(USB_TX_ASK_S * 1000 - 100);
    for (i = 0; i < 600 && radio_tx.on; i++)
        tick();
    CHECK(!radio_tx.on);
    run_ticks(400);
    CHECK(gen_tx_now() == 0);
    CHECK_EQ(probe_on, 0);
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_AUTO);
}

int main(void)
{
    refusals();
    ends();
    return check_done("test_usb_tx");
}
