/* xara_tx: XARA's session task (apps/xara/xara.c, xara_tx.c) on the PC with
 * gen_tx.c and tx_guard.c as they are, the modem stood in for: a little
 * ARQ that wants to transmit by its samples, as the real one (its own tests
 * are shackbox-modes' crates/xara-arq). What is asked here is #308: its
 * call went out over whoever was on the frequency.
 * - a clear frequency: the call goes, after listening; the next ones with a
 *   short look before each;
 * - somebody there: not one frame asked for, the modem standing still (no
 *   sample, so no call and no time-out used up), given up after 30 s, said;
 *   a steady carrier from before the app opened the same (its shape);
 * - he leaves: then the call, whole;
 * - CALL ANYWAY: only when offered, only by a touch, at once;
 * - STOP and DISC while it waits: nothing ever goes out;
 * - connected: answers go out at once, whoever is heard. */
#include "rtos.h"
#include <math.h>
#include <stdio.h>
#include "lib.h"
#include "radio.h"
#include "kit_radio.h"
/* app_kit.h takes LVGL along; of it xara.c asks these two alone */
#define APP_KIT_H
struct app_kit_span {
    uint8_t *at;
    uint32_t len;
    const char *what;
};
int app_kit_spans(struct app_kit_span *out, int max);
int app_kit_radio_up(void);
#include "settings.h"
#include "tx_guard.h"
#include "modes.h"
#include "shackbox_xara.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd = 1;
int remote_local(void) { return 1; }
int same_text(const char *a, const char *b) { return !strcmp(a, b); }
void say(const char *fmt, ...) { (void)fmt; }

static struct settings set;
void settings_get(struct settings *s) { *s = set; }

static void (*taker)(int16_t s);
int kit_rx_audio(int rx, void (*take)(int16_t s))
{
    (void)rx;
    taker = take;
    return 0;
}
int app_kit_radio_up(void) { return 1; }
int app_kit_spans(struct app_kit_span *out, int max)
{
    static uint8_t ram[64];

    (void)max;
    out[0].at = ram;
    out[0].len = 4u << 20;
    out[0].what = "test";
    return 1;
}

static int asks;
void radio_tx_ask(int seconds, int src)
{
    asks++;
    CHECK_EQ(src, TXG_SRC_XARA);
    if (tx_guard_may_key(src, radio.hz, radio.mode, 1) == TXG_OK)
        radio_want_tx = seconds;
}
static int audio_src = RADIO_TX_AUDIO_AUTO, ahead_ms;
static long fed;
int radio_tx_audio_source(int src) { audio_src = src; return 0; }
int radio_tx_audio_feed(const int16_t *s, int n)
{
    (void)s;
    if (audio_src != RADIO_TX_AUDIO_ARM)
        return -1;
    ahead_ms += n / 48;
    fed += n;
    return n;
}
int play_ahead_ms(void) { return ahead_ms; }

/* ---- the modem: a call of 1 s, 2 s of listening, four times; its clock
 * is the samples it is given */
#define CALL_N 12000
#define GAP_N  24000
static struct { int state, ev, at, calls, answer_n; long got; } m;
int sbx_xara_heap(void *mem, uint32_t len) { (void)mem, (void)len; return 0; }
int sbx_xara_heap_add(void *mem, uint32_t len) { (void)mem, (void)len; return 0; }
uint32_t sbx_xara_heap_need(int mode) { (void)mode; return 2u << 20; }
uint32_t sbx_xara_heap_used(uint32_t *peak) { *peak = 0; return 0; }
int sbx_xara_init(const char *c, int mode) { (void)c, (void)mode; memset(&m, 0, sizeof m); return 0; }
void sbx_xara_stop(void) {}
void sbx_xara_listen(int on) { CHECK_EQ(on, 0); }
int sbx_xara_connect(const char *t)
{
    (void)t;
    m.state = SBX_XARA_ST_CONNECTING;
    m.at = m.calls = m.answer_n = 0;
    return 0;
}
void sbx_xara_disconnect(void) { m.state = SBX_XARA_ST_CLOSING; }
void sbx_xara_abort(void) { m.state = SBX_XARA_ST_LISTEN; m.answer_n = 0; }
int sbx_xara_send(const uint8_t *d, int n) { (void)d; return n; }
int sbx_xara_read(uint8_t *o, int max) { (void)o, (void)max; return 0; }
int sbx_xara_tx_pending(void) { return 0; }
int sbx_xara_state(void) { return m.state; }
int sbx_xara_event(void) { int e = m.ev; m.ev = 0; return e; }
int sbx_xara_remote(char *o, int max) { (void)max; memcpy(o, "K1ABC", 6); return 5; }
int sbx_xara_level(void) { return 1; }
int sbx_xara_snr_db10(void) { return 0; }
uint32_t sbx_xara_rx_frames(void) { return 0; }
int sbx_xara_ptt(void)
{
    return m.state == SBX_XARA_ST_CONNECTING ? m.at < CALL_N : m.state == SBX_XARA_ST_CONNECTED && m.answer_n > 0;
}
int sbx_xara_hf_process(const int16_t *rx, int16_t *tx, int n)
{
    int ptt = sbx_xara_ptt();

    (void)rx;
    m.got += n;
    for (int i = 0; i < n; i++)
        tx[i] = ptt ? 8000 : 0;
    if (m.state == SBX_XARA_ST_CONNECTING && (m.at += n) >= CALL_N + GAP_N) {
        m.at = 0;
        if (++m.calls == 4) {
            m.state = SBX_XARA_ST_LISTEN;
            m.ev = SBX_XARA_EV_CONNECT_FAILED;
        }
    } else if (m.answer_n > 0) {
        m.answer_n -= n;
    }
    return 0;
}

#include "tx_at_dial.h"
#include "chan_air.h"
#include "../app/gen_tx.c"
#include "../apps/xara/xara_tx.c"
/* (two files with a static start, audio, ring ...) */
#undef LOG_TAG
#define ring xara_ring
#define vTaskDelayUntil(last, t) vTaskDelay(t)
#define vTaskSuspend(t) ((void)0)
#include "../apps/xara/xara.c"

/* ------------------------------------------------------------ the air */
enum { ALONE, TALKING, WHISTLING };
static int other;
static uint32_t rnd = 2463534242u, air_ms_n;
static int over_him;                    /* ms of ours on the air while he was there */

static double noise(void)
{
    double a = 0;

    for (int i = 0; i < 6; i++) {
        rnd ^= rnd << 13, rnd ^= rnd >> 17, rnd ^= rnd << 5;
        a += (rnd >> 8) / 16777216.0 - 0.5;
    }
    return a * 1.41;                    /* sd 1 */
}

static void tick(void)
{
    static double ph, pitch;
    double p = 1;

    for (int i = 0; i < 160; i++) {     /* 10 ms of the 16 kHz feed */
        double s = 300 * noise(), a = 0, t = air_ms_n / 1000.0 + i / 16000.0;

        if (other == TALKING) {
            pitch += 2 * 3.14159265 * (130 + 25 * sin(4.4 * t)) / 16000;
            for (int h = 3; h < 20; h++)
                a += sin(h * pitch) / (1 + fabs(h - 6) * 0.5);
            a *= fmod(t, 5) > 3.7 ? 0 : fmod(t, 0.27) < 0.18 ? 2500 : 200;
        } else if (other == WHISTLING) {
            ph += 2 * 3.14159265 * 1430 / 16000;
            a = 5000 * sin(ph);
        }
        s += a;
        p += s * s / 160;
        if (taker)
            taker((int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s));
    }
    air_ms_n += 10;
    chan_air_ms(10, (int)(575 + 51.84 * log10(p / 32768 / 32768)));
    tx_guard_clock(10);
    host_tasks_run(1);
    gen_tx_poll();
    if (radio_want_tx > 0 && !radio_tx.on) {
        radio_tx.on = 1;
        tx_guard_keyed(1);
    } else if (radio_want_tx == 0 && radio_tx.on) {
        radio_tx.on = 0;
        tx_guard_keyed(0);
    }
    radio_want_tx = -1;
    over_him += radio_tx.on && other ? 10 : 0;
    ahead_ms = ahead_ms > 10 ? ahead_ms - 10 : 0;
}

static void run(int ms)
{
    for (; ms > 0; ms -= 10)
        tick();
}

static struct xara_status now_st(void)
{
    struct xara_status s;

    xara_get(&s);
    return s;
}

static void call(void)
{
    asks = over_him = 0;            /* his: since this call */
    fed = 0;
    tx_guard_operator();
    CHECK_EQ(xara_connect("K1ABC", 2300), TXG_OK);
}

static int until_asked(int most)
{
    int t = 0;

    for (; t < most && !asks; t += 10)
        tick();
    return t;
}

static void begin(void)
{
    memset(&set, 0, sizeof set);
    snprintf(set.ft8_call, sizeof set.ft8_call, "N0CALL");
    radio.rx = 1;
    radio.hz = 14105000u;
    radio.mode = RADIO_USB;
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    CHECK_EQ(gen_tx_unlock(GEN_TX_XARA, 1, 1), 0);
}

int main(void)
{
    long got;
    int t;

    begin();
    other = WHISTLING;                  /* there before the app was */
    xara_start();
    run(3000);
    CHECK_EQ(now_st().state, XARA_IDLE);

    /* somebody there, all along: nothing asked for, and the modem has not
       used up one of its calls */
    call();
    run(4000);
    CHECK_EQ(now_st().state, XARA_CALLING);
    CHECK_EQ(now_st().wait, XARA_WAIT_BUSY);
    got = m.got;
    run(5000);
    CHECK_EQ(m.got, got);
    CHECK_EQ(m.calls, 0);
    t = 9000;
    for (; t < 60000 && now_st().state == XARA_CALLING; t += 10)
        tick();
    printf("xara: given up after %d ms\n", t);
    CHECK(t >= 29000 && t <= 31500);
    CHECK_EQ(asks, 0);
    CHECK_EQ(now_st().no_channel, 1);
    CHECK_EQ(xara_tx_frames(), 0);
    CHECK(!gen_tx_armed(GEN_TX_XARA));
    run(10000);
    CHECK_EQ(asks, 0);

    /* a voice; STOP while it waits; DISC while it waits */
    other = TALKING;
    for (int k = 0; k < 2; k++) {
        run(3000);
        call();
        run(5000);
        CHECK_EQ(now_st().wait, XARA_WAIT_BUSY);
        CHECK_EQ(now_st().no_channel, 0);
        if (k)
            xara_disconnect();
        else
            xara_stop();
        run(50);
        CHECK_EQ(now_st().state, XARA_IDLE);
        CHECK_EQ(now_st().wait, XARA_WAIT_NO);
        CHECK(!gen_tx_armed(GEN_TX_XARA));
        CHECK_EQ(xara_call_anyway(), TXG_LOCKED);       /* arms nothing anew */
        other = ALONE;
        run(6000);
        CHECK_EQ(asks, 0);
        other = TALKING;
    }

    /* he leaves: the call, its first sample on; its repeats after a look */
    run(3000);
    call();
    run(6000);
    CHECK_EQ(asks, 0);
    other = ALONE;
    t = until_asked(20000);
    printf("xara: called %d ms after he left\n", t);
    CHECK(t >= 1200 && t <= 2700);      /* (he may have been in a breath) */
    run(1500);
    CHECK(fed >= CALL_N * 4L);          /* the whole call */
    CHECK_EQ(xara_tx_underruns(), 0);
    for (int i = 0; i < 2000 && now_st().state == XARA_CALLING; i++)
        tick();
    CHECK_EQ(asks, 4);                  /* all its calls: none eaten by the wait */
    CHECK_EQ(now_st().last_event, SBX_XARA_EV_CONNECT_FAILED);
    CHECK_EQ(now_st().no_channel, 0);
    run(4000);

    /* quiet for long: at once (the modem's 100 ms of it first) */
    call();
    t = until_asked(20000);
    CHECK(t <= 200);
    xara_stop();
    run(3500);

    /* CALL ANYWAY */
    other = TALKING;
    run(3000);
    call();
    run(500);
    CHECK_EQ(now_st().may_anyway, 0);
    CHECK_EQ(xara_call_anyway(), TXG_LOCKED);
    run(3000);
    CHECK_EQ(now_st().may_anyway, 1);
    run(GEN_TX_PRESS_MS);
    CHECK_EQ(xara_call_anyway(), TXG_NO_OPERATOR);      /* only a touch */
    run(100);
    CHECK_EQ(asks, 0);
    tx_guard_operator();
    CHECK_EQ(xara_call_anyway(), TXG_OK);
    CHECK(until_asked(1000) <= 20);
    run(8000);
    CHECK(asks >= 3);                   /* and its repeats */

    /* connected: an answer is never held up, whoever is heard */
    m.state = SBX_XARA_ST_CONNECTED;
    run(3000);
    CHECK_EQ(now_st().state, XARA_CONNECTED);
    asks = 0;
    m.answer_n = 6000;
    CHECK(until_asked(1000) <= 200);
    run(1500);
    xara_stop();
    run(100);
    CHECK_EQ(now_st().state, XARA_IDLE);
    /* the next CONNECT waits again */
    run(3000);
    call();
    run(4000);
    CHECK_EQ(asks, 0);
    CHECK_EQ(now_st().wait, XARA_WAIT_BUSY);
    xara_stop();
    run(50);
    CHECK_EQ(over_him, 0);
    return check_done("test_xara_tx");
}
