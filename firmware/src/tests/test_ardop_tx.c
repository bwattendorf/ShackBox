/* ardop_tx: ARDOP's frames (app/ardop_tx.c) on the shared path's AUDIO
 * carrier (app/gen_tx.c) on the PC, the library's session stood in for
 * (its own tests are shackbox-modes' crates/ardop): nothing keyed before
 * the operator arms it, or with Transmit OFF, the bench lock or no touch;
 * a frame the session has lib_ready asked for (ARDOP_TX_ASK_S, TXG_SRC_ARDOP,
 * the radio's frequency and mode), all its samples sent, then
 * sbx_ardop_tx_done; the next frame keyed without a touch (ARQ answers by
 * itself), as an automatic source: STOP ends the session
 * back and start again when one is; refused at the start (CW, out of band,
 * the ARM's sound compiled off), cut by radio.c, and stopped: each ends
 * the session (sbx_ardop_abort) and the arming, nothing retried; the
 * longest frame inside the ask.
 * The station ID (ardop_id.h, 97.119): in front of the session's first
 * frame, again after 8 minutes, on the last frame tx_guard allows, alone
 * at the orderly end; not after STOP or a refusal; late when no frame
 * leaves room. Listening first (#308: the first call went out over whoever
 * was there): a call waits for a clear frequency, the library not asked
 * meanwhile, given up after 30 s; STOP, a PTT and CALL ANYWAY while it
 * waits; answers in a session never wait; the closing ID of unanswered
 * calls does. What a real gateway does: it ends the session itself (the
 * END it waits for goes out before the closing ID); it answers at once
 * (the next frame waits out tx_guard's second instead of being refused);
 * a session near its hour's end is ended in order, the DISC and the ID
 * still inside the limit. The ring between this task and gen_tx's poll: the audio
 * whole and in order, an underrun filled with silence. */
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
/* the last transmission's sound at 48 kHz, as fed */
#define CAP_N (48000 * 10)
static int16_t cap[CAP_N];
static long cap_n;

int radio_tx_audio_source(int src)
{
    if (!audio_enabled)
        return -1;
    audio_src = src;
    return 0;
}

int radio_tx_audio_feed(const int16_t *s, int n)
{
    if (!audio_enabled || audio_src != RADIO_TX_AUDIO_ARM)
        return -1;
    for (int i = 0; i < n && cap_n < CAP_N; i++)
        cap[cap_n++] = s[i];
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

int sbx_ardop_tx_samples(void)
{
    return frame_n;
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

int sbx_ardop_tx_pending(void)
{
    return 0;                           /* no session data here */
}

int sbx_ardop_rx_frames(void)
{
    return frames_heard;
}

static int lib_st = SBX_ARDOP_ST_ISS;   /* in a session: the far station answered */
int sbx_ardop_state(void)
{
    return lib_st;
}

#include "tx_at_dial.h"
#include "chan_air.h"
static int air_level = 150;             /* the S-meter's field: noise */
#include "../app/gen_tx.c"
#include "../app/ardop_id.c"
#include "../app/ardop_tx.c"

#define CALL "N0CALL"
static int id_n;                        /* N0CALL's ID, samples at 12 kHz */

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
    cap_n = 0;
    ahead_ms = 0;
    lib_ready = 0;
    frame_n = 12000;
    frame_left = frames_heard = dones = aborts = polls_lib = 0;
    host_rtos_ticks = 0;
    lib_st = SBX_ARDOP_ST_ISS;
    air_level = 150;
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
    chan_air_ms(10, air_level + (int)(host_rtos_ticks / 10 % 5));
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
    CHECK_EQ(ardop_tx_session(CALL, now()), 0);
    id_n = ardop_id_samples(CALL);
}

/* the largest sample of the capture from @at for @n (48 kHz) */
static int cap_peak(long at, long n)
{
    int p = 0;

    for (long i = at; i < at + n && i < cap_n; i++)
        p = abs(cap[i]) > p ? abs(cap[i]) : p;
    return p;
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

/* one frame through, from lib_ready to sbx_ardop_tx_done; @with_id: the
 * ID in front of it */
static int one_frame_id(int with_id)
{
    int i, dones0 = dones, asks0 = asks, idn = with_id ? id_n : 0;
    long fed0 = fed, lead = ARDOP_TX_LEAD_MS * 48L;

    cap_n = 0;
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
    if (fed - fed0 < (long)(frame_n + idn) * 4 + (ARDOP_TX_LEAD_MS + ARDOP_TX_TAIL_MS) * 48L)
        printf("ARDOP: fed %ld at 48 kHz for %d at 12 kHz\n", fed - fed0, frame_n + idn);
    CHECK(fed - fed0 >= (long)(frame_n + idn) * 4 + (ARDOP_TX_LEAD_MS + ARDOP_TX_TAIL_MS) * 48L);
    CHECK(fed - fed0 <= (long)(frame_n + idn) * 4 + (ARDOP_TX_LEAD_MS + ARDOP_TX_TAIL_MS) * 48L + 2000);
    /* the lead silent; the ID's tone (23000) where it should be, or none;
       the frame's samples (9000) after it */
    CHECK(cap_peak(0, lead - 48) < 100);
    if (with_id) {
        CHECK(cap_peak(lead, idn * 4L) > 20000);
        CHECK(cap_peak(lead + idn * 4L + 400, frame_n * 4L - 800) < 12000);
        CHECK(cap_peak(lead + idn * 4L + 400, frame_n * 4L - 800) > 3000);
    } else {
        CHECK(cap_peak(lead, frame_n * 4L) < 12000);
    }
    return i;
}

static int one_frame(void)
{
    return one_frame_id(0);
}

static void session(void)
{
    int t;

    reset();
    armed_ok();
    t = one_frame_id(1);                /* the session's first: the ID in front */
    printf("ARDOP: a 1 s frame and the ID out and unkeyed in %d ms\n", t * 10);
    CHECK(t * 10 < 1400 + id_n / 12);
    CHECK_EQ(aborts, 0);
    CHECK(gen_tx_armed(GEN_TX_ARDOP));  /* armed still: ARQ answers by itself */
    /* the next frames with no touch, the far station answering between */
    for (int k = 0; k < 20; k++) {
        host_rtos_ticks += 2000;        /* the gap, and the far station's frame */
        tx_guard_clock(2000);
        frames_heard++;
        one_frame();                    /* no ID: not 8 minutes yet */
    }
    CHECK_EQ(aborts, 0);
    CHECK_EQ(asks, 21);
    /* the far station silent: it goes on with no touch (the ARQ's own
     * 120 s time-out, crates/ardop, ends it), past the old limit of 10;
     * STOP on the radio ends it at once */
    for (int k = 0; k < 15; k++) {
        host_rtos_ticks += 2000;
        tx_guard_clock(2000);
        one_frame();
    }
    CHECK_EQ(asks, 36);
    CHECK_EQ(aborts, 0);
    ardop_tx_stop();
    for (int i = 0; i < 1500 && !aborts; i++)
        tick();
    CHECK_EQ(aborts, 1);
    CHECK(!gen_tx_armed(GEN_TX_ARDOP));
    CHECK(!radio_tx.on);

    /* the longest frame: inside the ask */
    reset();
    armed_ok();
    frame_n = 12 * 6000;                /* a 2 s leader and 4 s of frame */
    t = one_frame();                    /* no room for the ID beside it */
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
        CHECK_EQ(ardop_tx_why(), w == 0 ? TXG_NO_MODE : w == 1 ? TXG_OUT_OF_BAND : GEN_TX_NO_SOUND);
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
    CHECK_EQ(ardop_tx_id_state(), ARDOP_ID_NOT_SENT);   /* a frame went: the page asks for the ID */
}

/* @ms go by with the far station answering, no frame of ours */
static void wait_ms(uint32_t ms)
{
    host_rtos_ticks += ms;
    tx_guard_clock(ms);
}

/* the ID (97.119): when it goes in front of a frame, alone at the end,
 * and when not */
static void ids(void)
{
    int asks0;
    uint32_t t_id;

    /* a call no ID can be made of, or too long: no session */
    reset();
    armed_ok();
    CHECK_EQ(ardop_tx_session("N0CALL-1", now()), -1);
    CHECK_EQ(ardop_tx_session("", now()), -1);
    CHECK_EQ(ardop_tx_session("0000000000", now()), -1);        /* 13 s of dashes */
    CHECK(ardop_id_samples("0000000000") > ARDOP_ID_MAX_MS * 12);
    CHECK_EQ(ardop_tx_session("VE3ABC/P", now()), 0);
    CHECK(ARDOP_ID_MAX_MS * 12 >= ardop_id_samples("VE3ABC/P"));

    /* the first frame, then 8 minutes later the next */
    reset();
    armed_ok();
    one_frame_id(1);
    t_id = now();                       /* the ID's frame done */
    for (int k = 0; k < 3; k++) {
        wait_ms(60000);
        frames_heard++;
        tx_guard_operator();
        one_frame();
    }
    wait_ms(t_id + ARDOP_ID_EVERY_MS - 2000 - now());
    frames_heard++;
    one_frame();                        /* 7:58 after: not yet */
    wait_ms(3000);
    frames_heard++;
    tx_guard_operator();
    one_frame_id(1);                    /* 8:01 after: the ID again */
    wait_ms(2000);
    frames_heard++;
    one_frame();

    /* the closing ID: alone, one more transmission, then disarmed and
       the session's limit off */
    asks0 = asks;
    CHECK(gen_tx_armed(GEN_TX_ARDOP));
    tx_guard_operator();
    CHECK_EQ(tx_guard_ardop_session(1), TXG_OK);
    ardop_tx_close();
    cap_n = 0;
    for (int i = 0; i < 1000 && (ardop_tx_id_state() != ARDOP_ID_SENT || ardop_tx_on_air()); i++)
        tick();
    CHECK_EQ(asks, asks0 + 1);
    CHECK_EQ(ardop_tx_id_state(), ARDOP_ID_SENT);
    CHECK(cap_n >= id_n * 4L + (ARDOP_TX_LEAD_MS + ARDOP_TX_TAIL_MS) * 48L);
    CHECK(cap_n <= id_n * 4L + (ARDOP_TX_LEAD_MS + ARDOP_TX_TAIL_MS) * 48L + 2000);
    CHECK(cap_peak(ARDOP_TX_LEAD_MS * 48L, id_n * 4L) > 20000);
    CHECK(!gen_tx_armed(GEN_TX_ARDOP));
    CHECK(!tx_guard_ardop_in_session());
    CHECK(!radio_tx.on);
    lib_ready = 1;
    for (int i = 0; i < 100; i++)
        tick();
    CHECK_EQ(asks, asks0 + 1);          /* nothing more */

    /* closed with no frame keyed: nothing sent, disarmed */
    reset();
    armed_ok();
    ardop_tx_close();
    for (int i = 0; i < 100; i++)
        tick();
    CHECK_EQ(asks, 0);
    CHECK_EQ(ardop_tx_id_state(), ARDOP_ID_NONE);
    CHECK(!gen_tx_armed(GEN_TX_ARDOP));

    /* the operator's STOP after a frame: no ID by itself */
    reset();
    armed_ok();
    one_frame_id(1);
    asks0 = asks;
    ardop_tx_stop();
    ardop_tx_close();                   /* even if asked after: disarmed, nothing */
    for (int i = 0; i < 300; i++)
        tick();
    CHECK_EQ(asks, asks0);
    CHECK_EQ(ardop_tx_id_state(), ARDOP_ID_NOT_SENT);
    CHECK(!tx_guard_ardop_in_session());

    /* the closing ID refused (Transmit OFF): not sent, said so */
    reset();
    armed_ok();
    one_frame_id(1);
    asks0 = asks;
    ardop_tx_close();
    tx_guard_set_enabled(0);
    for (int i = 0; i < 100; i++)
        tick();
    CHECK_EQ(ardop_tx_id_state(), ARDOP_ID_NOT_SENT);
    CHECK(!radio_tx.on);

    /* frames too long for the ID beside them: late at 9.5 minutes */
    reset();
    armed_ok();
    frame_n = 12 * 5000;                /* 5 s: no room for N0CALL's 4.4 s */
    one_frame();
    CHECK(!ardop_tx_id_late());
    for (int k = 0; k < 10; k++) {
        wait_ms(60000);
        frames_heard++;
        tx_guard_operator();
        one_frame();
    }
    CHECK(ardop_tx_id_late());
    frame_n = 12000;                    /* a short one: the ID fits again */
    wait_ms(2000);
    frames_heard++;
    one_frame_id(1);
    CHECK(!ardop_tx_id_late());
}

/* the gateway ends the session: the library has the END to send when
 * ARDOP's task hears that it is over and closes */
static void far_ends(void)
{
    int asks0, dones0;

    reset();
    armed_ok();
    one_frame_id(1);
    wait_ms(2000);
    asks0 = asks;
    dones0 = dones;
    frame_n = 12 * 440;
    lib_ready = 1;
    ardop_tx_close();
    for (int i = 0; i < 300 && dones == dones0 && ardop_tx_id_state() == ARDOP_ID_NONE; i++)
        tick();
    CHECK_EQ(dones, dones0 + 1);        /* the END, before the ID */
    CHECK_EQ(asks, asks0 + 1);
    for (int i = 0; i < 1500 && ardop_tx_id_state() != ARDOP_ID_SENT; i++)
        tick();
    CHECK_EQ(asks, asks0 + 2);
    CHECK_EQ(ardop_tx_id_state(), ARDOP_ID_SENT);
    CHECK_EQ(aborts, 0);
    CHECK(!gen_tx_armed(GEN_TX_ARDOP));
}

/* a gateway that answers our short frames at once, its own as short */
static void quick_turns(void)
{
    int dones0;

    CHECK(ARDOP_TX_GAP_MS > tx_guard_rules[TXG_SRC_ARDOP].gap_s * 1000);
    reset();
    armed_ok();
    one_frame_id(1);
    wait_ms(2000);
    frame_n = 12 * 440;                 /* an ACK: a 240 ms leader and the header */
    dones0 = dones;
    for (int k = 1; k <= 10 && !aborts; k++) {
        lib_ready = 1;
        for (int i = 0; i < 400 && dones < dones0 + k && !aborts; i++)
            tick();
        CHECK_EQ(dones, dones0 + k);
        wait_ms(100);
        frames_heard++;
    }
    CHECK_EQ(aborts, 0);
    CHECK_EQ(ardop_tx_why(), TXG_OK);
    CHECK(gen_tx_armed(GEN_TX_ARDOP));
}

/* the hour's frames nearly used in the operator's session: said in time
 * for a DISC (5 tries), an END and the ID */
static void hour_end(void)
{
    reset();
    armed_ok();
    CHECK(!ardop_tx_hour_late());
    CHECK_EQ(tx_guard_ardop_session(1), TXG_OK);
    frame_n = 1200;
    for (int k = 0; k < 300 && !ardop_tx_hour_late() && !aborts; k++) {
        int dones0 = dones;

        wait_ms(1000);
        frames_heard++;
        lib_ready = 1;
        for (int i = 0; i < 900 && dones == dones0 && !aborts; i++)
            tick();
    }
    CHECK_EQ(aborts, 0);
    CHECK(ardop_tx_hour_late());
    CHECK_EQ(asks, 240 - ARDOP_TX_HOUR_KEEP);
    CHECK(ARDOP_TX_HOUR_KEEP >= 7);
}

/* the ring: this task late, gen_tx's poll filling the gap with silence
 * and the frame kept whole and in order */
static void ring_gap(void)
{
    long fed0;
    int i;

    reset();
    armed_ok();
    one_frame_id(1);                    /* the first, with the ID */
    frame_n = 12 * 3000;                /* then 3 s: more than the ring holds */
    wait_ms(2000);
    frames_heard++;
    lib_ready = 1;
    fed0 = fed;
    tick();                             /* asked, the ring filled */
    for (i = 0; i < 150; i++) {         /* 1.5 s with this task not run */
        host_rtos_ticks += 10;
        tx_guard_clock(10);
        gen_tx_poll();
        if (radio_want_tx > 0 && !radio_tx.on) {
            radio_tx.on = 1;
            tx_guard_keyed(1);
        }
        radio_want_tx = -1;
        ahead_ms = ahead_ms > 10 ? ahead_ms - 10 : 0;
    }
    CHECK(radio_tx.on);                 /* kept keyed through the gap */
    CHECK(ardop_tx_underruns() > 0);
    for (i = 0; i < 1000 && ardop_tx_on_air(); i++)
        tick();
    CHECK(!ardop_tx_on_air());
    CHECK_EQ(aborts, 0);
    /* the frame whole: every sample sent, plus the silence the gap needed */
    CHECK(fed - fed0 >= (long)frame_n * 4 + (ARDOP_TX_LEAD_MS + ARDOP_TX_TAIL_MS) * 48L);
    CHECK(a.got == a.total_v);
    CHECK(a.put == a.total);
}

static void ticks_n(int n)
{
    while (n-- > 0)
        tick();
}

/* a CONNECT, the library calling: its first call ready */
static void calling(int level)
{
    reset();
    armed_ok();
    CHECK_EQ(tx_guard_ardop_session(1), TXG_OK);
    lib_st = SBX_ARDOP_ST_CONREQ;
    lib_ready = 1;
    air_level = level;
}

static void listens(void)
{
    int t;

    /* quiet: the call after it has listened */
    calling(150);
    for (t = 0; t < 2000 && !asks; t++)
        tick();
    CHECK(t * 10 >= CHAN_FIRST_MS && t * 10 <= CHAN_FIRST_MS + CHAN_SETTLE_SSB + 200);
    while (ardop_tx_on_air())
        tick();
    /* its repeat: a short look, which fits in the library's 2 s */
    lib_ready = 1;
    for (t = 0; t < 2000 && asks < 2; t++)
        tick();
    CHECK(t * 10 >= CHAN_AGAIN_MS && t * 10 <= 1800);
    while (ardop_tx_on_air())
        tick();
    /* he answers: our next frame at once, though he is heard */
    lib_st = SBX_ARDOP_ST_ISS;
    frames_heard++;
    air_level = 500;
    ticks_n(110);
    lib_ready = 1;
    tick();
    CHECK_EQ(asks, 3);
    while (ardop_tx_on_air())
        tick();
    /* and the closing ID of that session too */
    lib_st = SBX_ARDOP_ST_DISC;
    ticks_n(110);
    ardop_tx_close();
    tick();
    CHECK_EQ(asks, 4);

    /* somebody there: nothing asked, the library not either, then given up */
    calling(150);
    ticks_n(200);
    air_level = 400;
    for (t = 0; t < 6000 && !ardop_tx_no_channel(); t++) {
        tick();
        if (t == 300)
            CHECK_EQ(ardop_tx_waiting(), CHAN_W_BUSY);
    }
    CHECK(t * 10 >= 27000 && t * 10 <= 30500);
    CHECK_EQ(asks, 0);
    CHECK_EQ(polls_lib, 0);
    air_level = 150;
    ticks_n(600);
    CHECK_EQ(asks, 0);                  /* for good */
    CHECK_EQ(ardop_tx_waiting(), CHAN_W_GIVE_UP);
    CHECK(!ardop_tx_may_anyway());

    /* no reading: never clear */
    calling(150);
    chan_air_dead = 1;
    for (t = 0; t < 6000 && !ardop_tx_no_channel(); t++)
        tick();
    CHECK(t < 6000);
    CHECK_EQ(asks, 0);
    chan_air_dead = 0;

    /* STOP while it waits */
    calling(150);
    ticks_n(100);
    air_level = 400;
    ticks_n(300);
    CHECK_EQ(aborts, 0);
    ardop_tx_stop();
    CHECK_EQ(ardop_tx_anyway(), TXG_LOCKED);    /* arms nothing anew */
    ticks_n(3);
    CHECK_EQ(aborts, 1);
    CHECK(!gen_tx_armed(GEN_TX_ARDOP));
    CHECK(!tx_guard_ardop_in_session());
    air_level = 150;
    ticks_n(600);
    CHECK_EQ(asks, 0);

    /* the operator's own PTT while it waits: his, and listened anew after */
    calling(150);
    ticks_n(200);
    radio_tx.on = 1;
    ticks_n(300);
    CHECK_EQ(asks, 0);
    radio_tx.on = 0;
    for (t = 0; t < 2000 && !asks; t++)
        tick();
    CHECK(t * 10 >= CHAN_FIRST_MS);
    CHECK_EQ(asks, 1);

    /* CALL ANYWAY: a touch, Transmit ON; the repeat too; not the next CONNECT */
    calling(150);
    ticks_n(100);
    air_level = 400;
    ticks_n(200);
    CHECK(ardop_tx_may_anyway());
    tx_guard_clock(GEN_TX_PRESS_MS + 100);
    CHECK_EQ(ardop_tx_anyway(), TXG_NO_OPERATOR);
    tick();
    CHECK_EQ(asks, 0);
    tx_guard_operator();
    tx_guard_set_enabled(0);
    CHECK(ardop_tx_anyway() != TXG_OK);
    tx_guard_set_enabled(1);
    CHECK_EQ(asks, 0);
    calling(150);
    ticks_n(100);
    air_level = 400;
    ticks_n(200);
    tx_guard_operator();
    CHECK_EQ(ardop_tx_anyway(), TXG_OK);
    CHECK(!ardop_tx_may_anyway());
    tick();
    CHECK_EQ(asks, 1);
    while (ardop_tx_on_air())
        tick();
    ticks_n(110);
    lib_ready = 1;
    tick();
    CHECK_EQ(asks, 2);
    while (ardop_tx_on_air())
        tick();
    CHECK_EQ(ardop_tx_session(CALL, now()), 0);
    ticks_n(110);
    lib_ready = 1;
    ticks_n(300);
    CHECK_EQ(asks, 2);

    /* nobody answered: the closing ID waits for a clear frequency, 10 s */
    for (int k = 0; k < 2; k++) {
        calling(150);
        for (t = 0; t < 2000 && !asks; t++)
            tick();
        while (ardop_tx_on_air())
            tick();
        air_level = 400;
        ticks_n(100);
        lib_st = SBX_ARDOP_ST_DISC;
        ardop_tx_close();
        CHECK(ardop_tx_closing());
        ticks_n(800);
        CHECK_EQ(asks, 1);
        CHECK(gen_tx_armed(GEN_TX_ARDOP));
        if (k == 0)
            air_level = 150;
        ticks_n(900);
        CHECK_EQ(asks, k ? 1 : 2);
        CHECK_EQ(ardop_tx_id_state(), k ? ARDOP_ID_NOT_SENT : ARDOP_ID_SENT);
        CHECK(!gen_tx_armed(GEN_TX_ARDOP));
        CHECK(!tx_guard_ardop_in_session());
    }
}

int main(void)
{
    listens();
    refusals();
    session();
    ended();
    ids();
    far_ends();
    quick_turns();
    hour_end();
    ring_gap();
    return check_done("test_ardop_tx");
}
