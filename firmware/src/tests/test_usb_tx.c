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
 * second transmission needs a second touch.
 *
 * CAT PTT (Bruce, 2026-12-18): the PC's PTT (civ.c's 1C 00 01/00) keys PC
 * TX only once CAT is on (the operator's touch, Transmit ON, the bench
 * lock), refused otherwise: CAT off, Transmit OFF, the lock, the transmit
 * source compiled off, no touch, every other mode armed since, the
 * microphone on the air, a mode not USB or LSB, out of band, after STOP;
 * each refusal with nothing asked. Keyed through the same gen_tx_start
 * with TXG_SRC_USBAUDIO's limits; PTT off, the USB link going and the PC
 * going quiet unkey it at once (within gen_tx's next polls); PTT off
 * never ends a transmission TX started. CAT ON starts tx_guard's PC TX
 * session (Bruce's exception, 2026-12-18): a VARA-paced session (a frame
 * of 3 s every 4.5 s, no touch a frame) keys 240 frames in the hour and
 * is refused at the 241st; CAT OFF, STOP, the page closing, Transmit OFF
 * and the USB link going end the session; with CAT OFF the PC's PTT keys
 * nothing at all, and outside a session (tx_guard's own test) PC TX's 5
 * tries and 60 an hour hold. */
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

static int asks, asked_s, asked_src = -1, ask_why = -1;

void radio_tx_ask(int seconds, int src)
{
    asks++;
    asked_s = seconds;
    asked_src = src;
    ask_why = tx_guard_may_key(src, radio.hz, radio.mode, 1);
    if (ask_why != TXG_OK)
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

static int civ_ready = 1;               /* the PC's CI-V port set up (the USB link) */

int usb_civ_ready(void)
{
    return civ_ready;
}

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
    cat_allowed = cat_on = cat_starting = starting = 0;
    w.cat = 0;
    civ_ready = 1;
    ask_why = -1;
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
    CHECK_EQ(usb_tx_key(), GEN_TX_NO_SOUND);
    nothing_asked();
    CHECK_EQ(gen_tx_state(), GEN_TX_IDLE);
    CHECK_EQ(src_calls, 1);
    tx_guard_operator();
    CHECK_EQ(usb_tx_key(), GEN_TX_NO_SOUND);    /* and again: the path let go */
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

/* ------------------------------------------------------------ CAT PTT */

static void cat_on_ok(void)
{
    reset();
    unlock();
    CHECK_EQ(usb_tx_cat_allow(1), TXG_OK);
    CHECK(usb_tx_cat_allowed());
    CHECK(gen_tx_armed(GEN_TX_USBAUDIO));
    CHECK(tx_guard_pctx_in_session());          /* tx_guard's PC TX session */
}

static void cat_nothing_asked(void)
{
    CHECK_EQ(asks, 0);
    CHECK_EQ(radio_want_tx, -1);
    CHECK(!radio_tx.on);
    CHECK(gen_tx_now() == 0);
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_AUTO);
    CHECK_EQ(probe_on, 0);
}

static void cat_refusals(void)
{
    /* CAT not on (PC TX not selected): refused, PTT off too */
    reset();
    unlock();
    CHECK(!usb_tx_cat_allowed());
    CHECK_EQ(usb_tx_cat_ptt(1), -1);
    CHECK_EQ(usb_tx_cat_ptt(0), -1);
    run_ticks(5);
    cat_nothing_asked();

    /* turning CAT on: Transmit OFF first, the bench lock, no touch, busy */
    reset();
    tx_guard_set_enabled(0);
    unlock();
    CHECK_EQ(usb_tx_cat_allow(1), TXG_TX_OFF);
    CHECK(!usb_tx_cat_allowed());
    reset();
    CHECK_EQ(GEN_TX_BENCH_USBAUDIO, 0);
    CHECK_EQ(usb_tx_cat_allow(1), TXG_LOCKED);  /* the bench lock, as built */
    CHECK(!usb_tx_cat_allowed());
    CHECK_EQ(usb_tx_cat_ptt(1), -1);
    run_ticks(5);
    cat_nothing_asked();
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_USBAUDIO, 1, 1), 0);
    tx_guard_clock(GEN_TX_PRESS_MS + 100);
    CHECK_EQ(usb_tx_cat_allow(1), TXG_NO_OPERATOR);     /* a hand on the panel, just now */
    CHECK_EQ(usb_tx_cat_ptt(1), -1);
    cat_nothing_asked();
    reset();
    unlock();
    radio_tx.on = 1;                    /* the microphone on the air */
    CHECK_EQ(usb_tx_cat_allow(1), TXG_LOCKED);
    radio_tx.on = 0;

    /* the transmit source compiled off (TX_AUDIO_ARM_ENABLED 0): CAT may be
       on, the PTT is refused, nothing keyed, the source left as it was */
    cat_on_ok();
    audio_enabled = 0;
    CHECK_EQ(usb_tx_cat_ptt(1), -1);
    run_ticks(5);
    cat_nothing_asked();
    audio_enabled = 1;

    /* every other mode armed since: PC TX disarmed, the PTT refused */
    for (int k = 0; k < GEN_TX_KINDS; k++) {
        if (k == GEN_TX_USBAUDIO)
            continue;
        cat_on_ok();
        CHECK_EQ(gen_tx_unlock(k, 1, 1), 0);
        tx_guard_operator();
        CHECK_EQ(gen_tx_arm(k), TXG_OK);
        CHECK(!usb_tx_cat_allowed());
        CHECK_EQ(usb_tx_cat_ptt(1), -1);
        run_ticks(5);
        cat_nothing_asked();
    }

    /* the microphone (or anything) on the air: refused, nothing asked */
    cat_on_ok();
    radio_tx.on = 1;
    CHECK_EQ(usb_tx_cat_ptt(1), -1);
    CHECK_EQ(asks, 0);
    radio_tx.on = 0;

    /* a mode not USB or LSB, and out of band */
    cat_on_ok();
    radio.mode = RADIO_FM;
    CHECK_EQ(usb_tx_cat_ptt(1), -1);
    radio.mode = RADIO_USB;
    radio.hz = 14400000u;
    CHECK_EQ(usb_tx_cat_ptt(1), -1);
    run_ticks(5);
    cat_nothing_asked();

    /* Transmit OFF with CAT on; STOP (or the page closed); CAT OFF */
    cat_on_ok();
    tx_guard_set_enabled(0);
    CHECK_EQ(usb_tx_cat_ptt(1), -1);
    cat_nothing_asked();
    cat_on_ok();
    usb_tx_stop();
    CHECK(!usb_tx_cat_allowed());
    CHECK(!gen_tx_armed(GEN_TX_USBAUDIO));
    CHECK_EQ(usb_tx_cat_ptt(1), -1);
    cat_nothing_asked();
    cat_on_ok();
    CHECK_EQ(usb_tx_cat_allow(0), TXG_OK);
    CHECK(!usb_tx_cat_allowed());
    CHECK_EQ(usb_tx_cat_ptt(1), -1);
    run_ticks(5);
    cat_nothing_asked();
}

/* the PC's PTT on: asked as TX asks, keyed, the probe on */
static void cat_keyed(int ms)
{
    CHECK_EQ(usb_tx_cat_ptt(1), 0);
    CHECK_EQ(asked_s, USB_TX_ASK_S);
    CHECK_EQ(asked_src, TXG_SRC_USBAUDIO);
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_USB);
    CHECK_EQ(usb_tx_cat_ptt(1), 0);             /* said twice: no second ask */
    run_ticks(2);
    CHECK(radio_tx.on);
    CHECK(usb_tx_busy());
    CHECK_EQ(probe_on, 1);
    run_ticks(ms / 10);
    CHECK(radio_tx.on);
    CHECK_EQ(fed, 0);
}

/* unkeyed within @ticks of gen_tx's polls; CAT still on */
static void cat_off_within(int ticks, int end)
{
    int i;

    for (i = 0; i < ticks && radio_tx.on; i++)
        tick();
    CHECK(!radio_tx.on);
    run_ticks(2);
    CHECK(gen_tx_now() == 0);
    CHECK_EQ(probe_on, 0);
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_AUTO);
    CHECK_EQ(usb_tx_poll(), end);
    CHECK(!usb_tx_busy());
    if (end == USB_TX_END_LINK) {
        CHECK(!usb_tx_cat_allowed());           /* the link gone: CAT and its session over */
        CHECK(!tx_guard_pctx_in_session());
    } else {
        CHECK(usb_tx_cat_allowed());            /* armed while CAT is on */
        CHECK(tx_guard_pctx_in_session());
    }
}

static void cat_keys(void)
{
    int a;

    /* PTT on, PTT off: off at once (gen_tx's next poll) */
    cat_on_ok();
    cat_keyed(2000);
    CHECK_EQ(asks, 1);
    CHECK_EQ(usb_tx_cat_ptt(0), 0);
    cat_off_within(2, USB_TX_END_NONE);
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    /* the next frame: the PTT again, no touch needed while CAT is on */
    tx_guard_clock(1000);               /* TXG_SRC_USBAUDIO's gap */
    cat_keyed(1000);
    CHECK_EQ(asks, 2);
    CHECK_EQ(usb_tx_cat_ptt(0), 0);
    cat_off_within(2, USB_TX_END_NONE);

    /* the USB link goes: off at once */
    cat_on_ok();
    cat_keyed(1000);
    civ_ready = 0;
    cat_off_within(2, USB_TX_END_LINK);

    /* the PC goes quiet (PTT left on): over as for TX */
    cat_on_ok();
    cat_keyed(2000);
    pc_level = 100;
    cat_off_within(USB_TX_QUIET_MS / 10 + 6, USB_TX_END_QUIET);

    /* STOP mid-transmission: off, and CAT off */
    cat_on_ok();
    cat_keyed(1000);
    usb_tx_stop();
    for (int i = 0; i < 3 && radio_tx.on; i++)
        tick();
    CHECK(!radio_tx.on);
    CHECK(!usb_tx_cat_allowed());
    run_ticks(2);
    a = asks;
    CHECK_EQ(usb_tx_cat_ptt(1), -1);
    CHECK_EQ(asks, a);

    /* Transmit OFF mid-transmission: off */
    cat_on_ok();
    cat_keyed(1000);
    tx_guard_set_enabled(0);
    for (int i = 0; i < 3 && radio_tx.on; i++)
        tick();
    CHECK(!radio_tx.on);

    /* PTT off does not end a transmission TX started */
    cat_on_ok();
    CHECK_EQ(usb_tx_key(), TXG_OK);
    run_ticks(50);
    CHECK(radio_tx.on);
    CHECK_EQ(usb_tx_cat_ptt(0), 0);             /* CAT on: taken, nothing to end */
    run_ticks(5);
    CHECK(radio_tx.on);
    CHECK_EQ(usb_tx_cat_ptt(1), -1);            /* TX's own on the air */
    usb_tx_stop();
    run_ticks(3);
    CHECK(!radio_tx.on);
}

/* a VARA-like session: a frame of 3 s every 4.5 s on the PC's PTT, the
 * operator's hands off the radio. How many frames key before
 * TXG_SRC_USBAUDIO's limits (as they are) hold it, and which limit. */
static int vara_frames(int frames, int touch_every, int *why)
{
    int keyed_n = 0;

    *why = TXG_OK;
    for (int f = 0; f < frames; f++) {
        if (touch_every && f && f % touch_every == 0)
            tx_guard_operator();        /* a hand on the panel */
        ask_why = -1;
        if (usb_tx_cat_ptt(1)) {
            *why = -1;
            break;
        }
        run_ticks(300);
        if (!radio_tx.on) {             /* asked, not keyed: tx_guard said no */
            *why = ask_why;
            break;
        }
        keyed_n++;
        usb_tx_cat_ptt(0);
        run_ticks(150);
        CHECK(!radio_tx.on);
        usb_tx_poll();
    }
    return keyed_n;
}

static void cat_vara_limits(void)
{
    int why, n;

    /* CAT ON: 240 frames in the hour with no touch a frame (a touch every
       100 frames, 7.5 minutes, for the operator-idle stop, which still
       holds), the 241st refused by the budget */
    cat_on_ok();
    n = vara_frames(300, 100, &why);
    CHECK_EQ(n, TX_GUARD_PCTX_SESSION_PER_HOUR);
    CHECK_EQ(n, 240);
    CHECK_EQ(why, TXG_BUDGET);
    CHECK_EQ(gen_tx_result(), GEN_TX_REFUSED);
    CHECK(!radio_tx.on);
    printf("CAT PTT, a VARA-paced session: %d frames keyed (%d min), the next refused (%s)\n", n, n * 45 / 600,
           why == TXG_BUDGET ? "TXG_BUDGET, 240 an hour in the session" : "?");

    /* no touch at all: the budget only, no limit set (OFF by default) */
    cat_on_ok();
    n = vara_frames(300, 0, &why);
    CHECK_EQ(n, TX_GUARD_PCTX_SESSION_PER_HOUR);
    CHECK_EQ(why, TXG_BUDGET);

    /* a limit chosen: the operator-idle stop after 10 minutes */
    cat_on_ok();
    tx_guard_set_auto_min(10);
    n = vara_frames(300, 0, &why);
    CHECK_EQ(why, TXG_NO_OPERATOR);
    CHECK(n * 4500 >= tx_guard_auto_min() * 60000 - 4500 && n * 4500 <= tx_guard_auto_min() * 60000 + 4500);
    printf("CAT PTT, no touch at all: %d frames, then the operator-idle stop (%d min)\n", n, tx_guard_auto_min());

    /* CAT OFF: the PC's PTT keys nothing, from the first frame */
    cat_on_ok();
    CHECK_EQ(usb_tx_cat_allow(0), TXG_OK);
    CHECK(!tx_guard_pctx_in_session());
    n = vara_frames(10, 0, &why);
    CHECK_EQ(n, 0);
    CHECK_EQ(why, -1);
    CHECK_EQ(asks, 0);

    /* the session ended by tx_guard (Transmit OFF and ON again, or its
       idle end): CAT is over too, nothing keys */
    cat_on_ok();
    tx_guard_set_enabled(0);
    tx_guard_set_enabled(1);
    CHECK(!usb_tx_cat_allowed());
    CHECK_EQ(usb_tx_cat_ptt(1), -1);
    CHECK_EQ(usb_tx_poll(), USB_TX_END_NONE);
    CHECK(!gen_tx_armed(GEN_TX_USBAUDIO));      /* cleaned up by the page's poll */
    CHECK_EQ(asks, 0);
}

/* what ends the session: CAT OFF, STOP (and the page closing), the USB link
   going while idle; CAT ON needs the PC on the CI-V port */
static void cat_session_ends(void)
{
    cat_on_ok();
    usb_tx_cat_allow(0);
    CHECK(!tx_guard_pctx_in_session());
    cat_on_ok();
    usb_tx_stop();
    CHECK(!tx_guard_pctx_in_session());
    CHECK(!gen_tx_armed(GEN_TX_USBAUDIO));
    cat_on_ok();
    civ_ready = 0;                      /* unplugged, nothing on the air */
    CHECK_EQ(usb_tx_poll(), USB_TX_END_LINK);
    CHECK(!tx_guard_pctx_in_session());
    CHECK(!usb_tx_cat_allowed());
    CHECK(!gen_tx_armed(GEN_TX_USBAUDIO));
    civ_ready = 1;
    CHECK_EQ(usb_tx_cat_ptt(1), -1);
    /* CAT ON with no PC on the CI-V port: refused, no session */
    reset();
    unlock();
    civ_ready = 0;
    CHECK_EQ(usb_tx_cat_allow(1), TXG_LOCKED);
    CHECK(!tx_guard_pctx_in_session());
    CHECK(!gen_tx_armed(GEN_TX_USBAUDIO));
    /* the bench lock: no session either */
    reset();
    CHECK_EQ(usb_tx_cat_allow(1), TXG_LOCKED);
    CHECK(!tx_guard_pctx_in_session());
}

int main(void)
{
    refusals();
    ends();
    cat_refusals();
    cat_keys();
    cat_vara_limits();
    cat_session_ends();
    return check_done("test_usb_tx");
}
