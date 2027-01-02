/* jt9_tx: JT9 transmit (apps/weak/jt9_tx.c, jt9_msg.c; JT9.BIN) on the
 * shared path (app/gen_tx.c) on the PC: LOCKED by its bench switch as it
 * ships, the refusals in their order (Transmit OFF first, the lock next),
 * the standard messages and which one answers which, one transmission a
 * press, asked for only in its minute's start window and in the minutes the
 * other station does not send in, 48.96 s of samples and no more, over and
 * disarmed after it, and every way it stops: STOP, the microphone's PTT,
 * Transmit OFF, the lock, the time lost, the dial or the mode moved,
 * waiting and on the air. Refused on 630 m, with its setting on too. With
 * the host build of shackbox-modes (SBX_MODES_HOST_LIB) each message's
 * samples made audio and read back by our JT9 receiver; without it a
 * stand-in (JT9_FAKE_LIB). The bench lock is opened here, in this test's
 * own process only. Fixtures: K1ABC, W1BAW; grids FN42, JJ00. */
#include <math.h>
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "FreeRTOS.h"
#include "gps.h"
#include "ontime.h"
#include "radio.h"
#include "settings.h"
#include "tx_guard.h"
#include "modes.h"
#include "shackbox_jt9.h"
#include "shackbox_jt65.h"
#include "shackbox_rxmode.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd = 1;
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
    radio_want_tx = seconds;
}

int radio_tx_audio_source(int src) { (void)src; return -1; }
int radio_tx_audio_feed(const int16_t *s, int n) { (void)s; (void)n; return -1; }
int play_ahead_ms(void) { return 0; }

static int32_t utc = -1;
int32_t ontime_day_ms(void) { return utc; }
static int ptt;
int kit_guard_mic(void) { return ptt; }
static struct settings set;
void settings_get(struct settings *s) { *s = set; }

#ifdef JT9_FAKE_LIB
static uint32_t fake_left;
int sbx_jt65_check(const char *text, char *out, int cap)
{
    int n = (int)strlen(text);

    if (n >= cap || strchr(text, '#'))
        return -1;
    memcpy(out, text, (size_t)n + 1);
    return 1;
}
int sbx_jt9_encode(const char *text, uint8_t out[SBX_JT9_SYMBOLS])
{
    for (int i = 0; i < SBX_JT9_SYMBOLS; i++)
        out[i] = 0;
    return strchr(text, '#') ? -1 : 0;
}
int sbx_jt9_tx_start(const char *text, int offset_hz)
{
    (void)text, (void)offset_hz;
    fake_left = SBX_JT9_TX_SAMPLES;
    return 0;
}
int sbx_jt9_tx_next(int16_t *out, int n)
{
    int k = 0;

    for (; k < n && fake_left; k++, fake_left--)
        out[k] = 12288;
    return k;
}
void sbx_jt9_tx_abort(void) { fake_left = 0; }
#endif

#include "tx_at_dial.h"
#include "../app/gen_tx.c"
#include "../apps/weak/jt9_tx.c"

#define HZ_20 14078000u
#define MIN0  (12 * 3600000)            /* noon UTC: an even minute */

static int can_all(uint32_t hz) { (void)hz; return 1; }
static int can_hf(uint32_t hz) { return hz >= 1800000u && hz < 30000000u; }

static void reset(void)
{
    memset(&g, 0, sizeof g);
    memset(&t, 0, sizeof t);
    t.last = -1;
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
    asks = ptt = 0;
    asked_src = -1;
    utc = MIN0 - 4000;
    memset(&set, 0, sizeof set);
    memcpy(set.ft8_call, "W1BAW", 6);
    memcpy(set.ft8_grid, "JJ00", 5);
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    tx_guard_clock(0);
}

static void radio_takes(int keys)
{
    if (radio_want_tx > 0 && keys)
        radio_tx.on = 1;
    if (radio_want_tx == 0)
        radio_tx.on = 0;
    radio_want_tx = -1;
}

static int send(const char *text)
{
    return jt9_tx_send(text, 1500, -1, HZ_20, RADIO_USB);
}

static void poll_at(int32_t at)
{
    utc = at;
    jt9_tx_poll(HZ_20, RADIO_USB);
}

static void open_lock(void)
{
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_JT9, 1, 1), 0);       /* this test's process only */
}

/* what ships: locked, by its own switch; nothing armed, asked or kept */
static void locked(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_JT9];

    reset();
    CHECK_EQ(GEN_TX_BENCH_JT9, 0);
    CHECK_EQ(jt9_tx_locked(), 1);
    CHECK_EQ(gen_tx_kind_of("JT9"), GEN_TX_JT9);
    CHECK_EQ(send("CQ W1BAW JJ00"), TXG_LOCKED);
    CHECK_STR(jt9_tx_why_text(TXG_LOCKED), "locked (bench check first): receive only");
    CHECK_EQ(jt9_tx_busy(), 0);
    jt9_tx_check();
    poll_at(MIN0 + JT9_TX_KEY_AT_MS);
    CHECK_EQ(asks, 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_JT9), 0);
    CHECK_EQ(gen_tx_unlock(GEN_TX_JT9, 1, 0), -1);      /* never from the network */
    CHECK_EQ(jt9_tx_locked(), 1);
    /* its own source and limits */
    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_JT9));
    CHECK(JT9_TX_ASK_S <= tx_guard_ask_max(TXG_SRC_JT9) && JT9_TX_ASK_S <= r->key_s);
    CHECK(SBX_JT9_TX_SAMPLES / 24 + 900 < JT9_TX_ASK_S * 1000);
    CHECK(r->key_s * 1000 < 60000 - JT9_TX_KEY_AT_MS - JT9_TX_LATE_MS);
}

static void refusals(void)
{
    open_lock();
    tx_guard_set_enabled(0);
    CHECK_EQ(jt9_tx_send("", 0, -1, 474200, RADIO_FM), TXG_TX_OFF);     /* OFF before everything */
    tx_guard_set_enabled(1);
    tx_guard_operator();
    CHECK_EQ(jt9_tx_send("CQ W1BAW JJ00", 1500, -1, HZ_20, RADIO_LSB), TXG_NO_MODE);
    CHECK_EQ(jt9_tx_send("CQ W1BAW JJ00", 1500, -1, HZ_20, RADIO_FM), TXG_NO_MODE);
    CHECK_EQ(jt9_tx_send("CQ W1BAW JJ00", 999, -1, HZ_20, RADIO_USB), JT9_TX_OFFSET);
    CHECK_EQ(jt9_tx_send("CQ W1BAW JJ00", 2685, -1, HZ_20, RADIO_USB), JT9_TX_OFFSET);
    CHECK_EQ(jt9_tx_send("CQ W1BAW JJ00", 1500, -1, 14400000u, RADIO_USB), TXG_OUT_OF_BAND);
    CHECK_EQ(send(""), JT9_TX_BAD_TEXT);
    CHECK_EQ(send(0), JT9_TX_BAD_TEXT);
    CHECK_EQ(send("123456789012345678901234"), JT9_TX_BAD_TEXT);
    utc = -1;
    CHECK_EQ(send("CQ W1BAW JJ00"), JT9_TX_NO_TIME);
    utc = MIN0 - 4000;
    set.ft8_call[0] = 0;
    CHECK_EQ(send("CQ W1BAW JJ00"), JT9_TX_NO_CALL);
    memcpy(set.ft8_call, "W1BAW", 6);
    radio_tx.on = 1;
    CHECK_EQ(send("CQ W1BAW JJ00"), GEN_TX_BUSY);
    radio_tx.on = 0;
    tx_guard_clock(GEN_TX_PRESS_MS + 1);
    CHECK_EQ(send("CQ W1BAW JJ00"), TXG_NO_OPERATOR);
    /* the US plan: data has no place in 20 m's phone segment */
    tx_guard_operator();
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), 0);
    tx_guard_operator();
    CHECK_EQ(jt9_tx_send("CQ W1BAW JJ00", 1500, -1, 14250000u, RADIO_USB), TXG_SEG_DATA);
    CHECK_EQ(asks, 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_JT9), 0);
    CHECK_EQ(jt9_tx_busy(), 0);
    for (int w = JT9_TX_BAD_TEXT; w < JT9_TX_WHY_END; w++)
        CHECK(jt9_tx_why_text(w)[0] && strcmp(jt9_tx_why_text(w), "?"));
}

/* 630 m: refused at the press and by the guard, its setting off or on */
static void not_630m(void)
{
    for (int on = 0; on < 2; on++) {
        open_lock();
        CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), 0);
        tx_guard_set_630m(on);
        tx_guard_operator();
        CHECK_EQ(jt9_tx_send("CQ W1BAW JJ00", 1100, -1, 474200, RADIO_USB), JT9_TX_NOT_630M);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_JT9, 474200, RADIO_USB, 1), TXG_630M);
        CHECK_EQ(asks, 0);
    }
}

/* ---- one transmission */
#define KEEP_N (24000L * 52)
static int16_t kept[KEEP_N];

static long run_out(void)
{
    const struct dv_mode *m;
    int16_t out[LINK_TX_PER];
    long n = 0;

    radio_takes(1);
    gen_tx_poll();
    m = gen_tx_voc_mode();
    CHECK(m != 0);
    if (!m)
        return 0;
    m->tx_start();
    radio_tx_hold = 1;
    gen_tx_poll();
    while (n < KEEP_N - LINK_TX_PER) {
        int r = m->tx_sample(0, out);

        memcpy(&kept[n], out, sizeof out);
        n += LINK_TX_PER;
        if (!r)
            break;
    }
    radio_tx_hold = 0;
    gen_tx_poll();
    radio_takes(0);
    gen_tx_poll();
    return n;
}

#ifndef JT9_FAKE_LIB
/* the values made audio from the minute's second 1, and our receiver on it */
static int heard(const char *want, long n)
{
    static int16_t audio[12000 * 55];
    struct sbx_jt9_decode d;
    double ph = 0;
    int got, match = 0;

    memset(audio, 0, sizeof audio);
    for (long i = 0; i < n; i++) {
        ph += 2 * M_PI * (kept[i] * 4000.0 / 32768) / 24000;
        if (i % 2 == 0 && kept[i])
            audio[12000 + i / 2] = (int16_t)(8000 * sin(ph));
    }
    CHECK_EQ(sbx_rxmode_claim(SBX_RXMODE_JT9), 0);
    CHECK_EQ(sbx_jt9_start(1000, 2778), 0);
    sbx_jt9_push(audio, 12000 * 55);
    got = sbx_jt9_finish();
    for (int i = 0; i < got; i++)
        if (sbx_jt9_decode(i, &d) == 0) {
            match += strcmp(d.text, want) == 0;
            CHECK(d.freq_dhz >= 14990 && d.freq_dhz <= 15010);
            CHECK(d.dt_cs >= -20 && d.dt_cs <= 20);
        }
    CHECK_EQ(got, 1);
    sbx_rxmode_release(SBX_RXMODE_JT9);
    return match;
}
#endif

static void one(const char *text)
{
    long n;
    int why = -1;

    open_lock();
    CHECK_EQ(send(text), TXG_OK);
    CHECK_EQ(send(text), GEN_TX_BUSY);          /* one at a time */
    CHECK_EQ(jt9_tx_busy(), 1);
    CHECK_EQ(jt9_tx_wait_s(), 5);
    poll_at(MIN0 + JT9_TX_KEY_AT_MS);
    CHECK_EQ(asks, 0);                          /* not before weak_task has made it once */
    jt9_tx_check();
    poll_at(MIN0 + JT9_TX_KEY_AT_MS - 1);
    CHECK_EQ(asks, 0);
    poll_at(MIN0 + JT9_TX_KEY_AT_MS + JT9_TX_LATE_MS);
    CHECK_EQ(asks, 0);                          /* too late: the next minute */
    poll_at(MIN0 + 60000 + JT9_TX_KEY_AT_MS + 40);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_JT9);
    CHECK_EQ(asked_s, JT9_TX_ASK_S);
    CHECK_EQ(jt9_tx_on_air(), 1);
    n = run_out();
    CHECK(n >= SBX_JT9_TX_SAMPLES && n < SBX_JT9_TX_SAMPLES + 2 * LINK_TX_PER);  /* 48.96 s, a block's rest */
    CHECK(kept[SBX_JT9_TX_SAMPLES - 1] != 0 && kept[n - 1] == 0);
#ifndef JT9_FAKE_LIB
    CHECK_EQ(heard(text, n), 1);
#endif
    poll_at(MIN0 + 60000 + 51000);
    CHECK_EQ(jt9_tx_busy(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_JT9), 0);      /* one press, one transmission */
    CHECK_EQ(jt9_tx_ended(&why), 1);
    CHECK_EQ(why, TXG_OK);
    CHECK_EQ(jt9_tx_ended(&why), 0);
    for (int m = 2; m < 6; m++)
        poll_at(MIN0 + m * 60000 + JT9_TX_KEY_AT_MS);
    CHECK_EQ(asks, 1);
}

/* the minutes: the other station's are left alone, and never two of ours
 * side by side (the source's gap would refuse the second) */
static void minutes(void)
{
    for (int p = 0; p < 2; p++) {
        open_lock();
        CHECK_EQ(jt9_tx_send("K1ABC W1BAW -12", 1500, p, HZ_20, RADIO_USB), TXG_OK);
        jt9_tx_check();
        poll_at(MIN0 + (1 - p) * 60000 + JT9_TX_KEY_AT_MS);
        CHECK_EQ(asks, 0);
        poll_at(MIN0 + (2 + p) * 60000 + JT9_TX_KEY_AT_MS);
        CHECK_EQ(asks, 1);
        run_out();
        poll_at(utc + 50000);
        tx_guard_operator();
        CHECK_EQ(send("CQ W1BAW JJ00"), TXG_OK);        /* any minute, but not the next */
        jt9_tx_check();
        poll_at(MIN0 + (3 + p) * 60000 + JT9_TX_KEY_AT_MS);
        CHECK_EQ(asks, 1);
        poll_at(MIN0 + (4 + p) * 60000 + JT9_TX_KEY_AT_MS);
        CHECK_EQ(asks, 2);
    }
    /* over midnight */
    open_lock();
    utc = 86400000 - 30000;
    CHECK_EQ(send("CQ W1BAW JJ00"), TXG_OK);
    jt9_tx_check();
    CHECK_EQ(jt9_tx_wait_s(), 31);
    poll_at(JT9_TX_KEY_AT_MS);
    CHECK_EQ(asks, 1);
}

/* a text JT9 would change or has no place for: nothing asked */
static void cannot(const char *text)
{
    int why = 0;

    open_lock();
    CHECK_EQ(send(text), TXG_OK);
    jt9_tx_check();
    poll_at(MIN0 + JT9_TX_KEY_AT_MS);
    CHECK_EQ(asks, 0);
    CHECK_EQ(radio_tx_digital, 0);
    CHECK_EQ(jt9_tx_busy(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_JT9), 0);
    CHECK_EQ(jt9_tx_ended(&why), -1);
    CHECK_EQ(why, JT9_TX_BAD_TEXT);
}

/* every way to stop, waiting for the minute (@air 0) and on the air (1):
 * nothing is asked after it, what was on is let go, nothing stays armed */
enum { S_STOP, S_PTT, S_OFF, S_LOCK, S_TIME, S_DIAL, S_MODE, S_N };
static void stops(int how, int air)
{
    static const int whys[S_N] = { TXG_OK, JT9_TX_PTT, TXG_TX_OFF, TXG_OK, JT9_TX_NO_TIME, JT9_TX_MOVED, JT9_TX_MOVED };
    uint32_t hz = HZ_20;
    int mode = RADIO_USB, why = -1, ends = !air || how <= S_LOCK;

    open_lock();
    CHECK_EQ(send("CQ W1BAW JJ00"), TXG_OK);
    jt9_tx_check();
    if (air) {
        poll_at(MIN0 + JT9_TX_KEY_AT_MS);
        CHECK_EQ(asks, 1);
        radio_takes(1);
        gen_tx_poll();
        CHECK_EQ(radio_tx.on, 1);
    }
    switch (how) {
    case S_STOP: jt9_tx_stop(); break;
    case S_PTT: ptt = 1; break;
    case S_OFF: tx_guard_set_enabled(0); break;
    case S_LOCK: CHECK_EQ(gen_tx_unlock(GEN_TX_JT9, 0, 0), 0); break;
    case S_TIME: utc = -1; break;
    case S_DIAL: hz += 10; break;
    default: mode = RADIO_LSB; break;
    }
    if (how != S_TIME)
        utc = MIN0 + (air ? 5000 : JT9_TX_KEY_AT_MS);
    jt9_tx_poll(hz, mode);
    gen_tx_poll();
    CHECK_EQ(asks, air);
    if (!ends) {                        /* the time lost in it: it ends as it would; the dial: radio.c's to judge */
        CHECK_EQ(jt9_tx_busy(), 1);
        return;
    }
    if (air) {
        CHECK_EQ(radio_want_tx, 0);     /* let go at the radio loop's next poll */
        radio_takes(0);
        gen_tx_poll();
        CHECK_EQ(gen_tx_state(), GEN_TX_IDLE);
        CHECK_EQ(radio_tx.on, 0);
        CHECK_EQ(radio_tx_digital, 0);
    }
    jt9_tx_poll(HZ_20, RADIO_USB);
    CHECK_EQ(jt9_tx_busy(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_JT9), 0);
    CHECK_EQ(jt9_tx_ended(&why), -1);
    CHECK_EQ(why, whys[how]);
    ptt = 0;
    tx_guard_set_enabled(1);
    poll_at(MIN0 + 120000 + JT9_TX_KEY_AT_MS);
    CHECK_EQ(asks, air);                /* and no later minute */
}

/* ---- the messages */
static struct jt9_qso q;

static const char *made(int step, int snr)
{
    static char m[JT9_TEXT];

    q.step = (uint8_t)step;
    q.snr = (int8_t)snr;
    return jt9_make(m, &q, "W1BAW", "JJ00aa", "TNX 73 GL") ? "(none)" : m;
}

static void messages(void)
{
    static const struct { const char *text; int step; } us[] = {
        { "W1BAW K1ABC FN42", JT9_REPORT }, { "W1BAW K1ABC", JT9_REPORT }, { "W1BAW K1ABC -07", JT9_R_REPORT },
        { "W1BAW K1ABC R-07", JT9_RRR }, { "W1BAW K1ABC RO", JT9_RRR }, { "W1BAW K1ABC RRR", JT9_73 },
        { "W1BAW K1ABC 73", JT9_73 },
    };
    char call[JT9_CALL], rest[8], m[JT9_TEXT];

    memset(&q, 0, sizeof q);
    CHECK_STR(made(JT9_CQ, 0), "CQ W1BAW JJ00");
    CHECK_STR(made(JT9_ANSWER, 0), "(none)");           /* no station picked */
    memcpy(q.call, "K1ABC", 6);
    CHECK_STR(made(JT9_ANSWER, 0), "K1ABC W1BAW JJ00");
    CHECK_STR(made(JT9_REPORT, -7), "K1ABC W1BAW -07");
    CHECK_STR(made(JT9_REPORT, 3), "K1ABC W1BAW -01");  /* JT65's range */
    CHECK_STR(made(JT9_R_REPORT, -40), "K1ABC W1BAW R-30");
    CHECK_STR(made(JT9_RRR, -7), "K1ABC W1BAW RRR");
    CHECK_STR(made(JT9_73, -7), "K1ABC W1BAW 73");
    CHECK_STR(made(JT9_OWN, -7), "TNX 73 GL");
    CHECK_EQ(jt9_make(m, &q, "", "JJ00", ""), -1);
    /* who sent it */
    CHECK_EQ(jt9_from("CQ K1ABC FN42", call, rest), 0);
    CHECK_STR(call, "K1ABC");
    CHECK_STR(rest, "FN42");
    CHECK_EQ(jt9_from("CQ 123 K1ABC FN42", call, rest), 0);
    CHECK_STR(call, "K1ABC");
    CHECK_EQ(jt9_from("CQ DX K1ABC", call, rest), 0);
    CHECK_STR(call, "K1ABC");
    CHECK_EQ(jt9_from("TNX 73 GL", call, rest), -1);
    CHECK_EQ(jt9_from("", call, rest), -1);
    /* tapped: a CQ is answered with our grid, in the minutes it does not send in */
    memset(&q, 0, sizeof q);
    CHECK_EQ(jt9_heard(&q, "CQ K1ABC FN42", -12, 1797999960u, "W1BAW", 1), 1);
    CHECK_STR(q.call, "K1ABC");
    CHECK_EQ(q.step, JT9_ANSWER);
    CHECK_EQ(q.snr, -12);
    CHECK_EQ(q.parity, 1);              /* heard in an even minute */
    CHECK_EQ(jt9_heard(&q, "CQ K1ABC FN42", -12, 1797999960u + 60u, "W1BAW", 1), 1);
    CHECK_EQ(q.parity, 0);
    /* a new decode moves the contact on, each to the message that follows */
    for (int i = 0; i < (int)(sizeof us / sizeof us[0]); i++) {
        CHECK_EQ(jt9_heard(&q, us[i].text, -9, 1797999960u, "W1BAW", 0), 1);
        CHECK_EQ(q.step, us[i].step);
    }
    CHECK_STR(q.got, "-07");
    /* not by others' traffic, nor another station calling us in the middle */
    CHECK_EQ(jt9_heard(&q, "K2XYZ K1ABC -07", -9, 1797999960u, "W1BAW", 0), 0);
    CHECK_EQ(jt9_heard(&q, "W1BAW K3XYZ FN42", -9, 1797999960u, "W1BAW", 0), 0);
    CHECK_EQ(jt9_heard(&q, "CQ K1ABC FN42", -9, 1797999960u, "W1BAW", 0), 0);
    CHECK_EQ(jt9_heard(&q, "K1ABC W1BAW -07", -9, 1797999960u, "W1BAW", 1), 0);     /* our own */
    CHECK_STR(q.call, "K1ABC");
    /* while we call CQ, anyone's answer */
    q.step = JT9_CQ;
    CHECK_EQ(jt9_heard(&q, "W1BAW K3XYZ FN42", -9, 1797999960u, "W1BAW", 0), 1);
    CHECK_STR(q.call, "K3XYZ");
    CHECK_STR(q.got, "");
    CHECK_EQ(q.step, JT9_REPORT);
    /* the operator's own text is not taken from the TX line */
    q.step = JT9_OWN;
    CHECK_EQ(jt9_heard(&q, "W1BAW K3XYZ -05", -9, 1797999960u, "W1BAW", 0), 0);
    /* MSG goes round what can be sent */
    for (int i = 0, step = JT9_OWN; i < JT9_STEPS; i++) {
        jt9_next(&q, 1);
        step = (step + 1) % JT9_STEPS;
        CHECK_EQ(q.step, step);
    }
    memset(&q, 0, sizeof q);
    jt9_next(&q, 0);
    CHECK_EQ(q.step, JT9_CQ);           /* nobody picked, no text: CQ alone */
    jt9_next(&q, 1);
    CHECK_EQ(q.step, JT9_OWN);
}

static void dials(void)
{
    CHECK_EQ(jt9_dial_next(474200, can_all), 1839000);
    CHECK_EQ(jt9_dial_next(475000, can_all), 474200);           /* this band's first */
    CHECK_EQ(jt9_dial_next(3900000, can_all), 3572000);
    CHECK_EQ(jt9_dial_next(7074000, can_all), 7078000);
    CHECK_EQ(jt9_dial_next(7078000, can_all), 10140000);
    CHECK_EQ(jt9_dial_next(14250000, can_all), 14078000);
    CHECK_EQ(jt9_dial_next(50312000, can_all), 474200);         /* round */
    CHECK_EQ(jt9_dial_next(145500000, can_all), 474200);
    CHECK_EQ(jt9_dial_next(28078000, can_hf), 1839000);         /* a dial the radio cannot take is passed */
    /* each: USB data at the page's first offset is inside the US plan, 630 m's apart */
    reset();
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), 0);
    for (int i = 1; i < jt9_dials_n; i++) {
        CHECK_EQ(tx_guard_freq(jt9_dials[i], RADIO_USB, 1), TXG_OK);
        CHECK_EQ(tx_guard_seg_why(TXG_SRC_JT9, jt9_dials[i], RADIO_USB, 1), TXG_OK);
    }
}

/* the time's source changes while a transmission is out (rtos/ontime.h: the
 * GPS, the network, the PC, or none any more): the clock steps, and nothing
 * moves: not asked again, not stopped */
static void clock_steps(void)
{
    static const int32_t step[] = { 400, -400, 1000, -1000, 7000, -7000, 60000 };
    int32_t at;

    open_lock();
    CHECK_EQ(send("CQ W1BAW JJ00"), TXG_OK);
    jt9_tx_check();
    for (int i = 0; i < 13000 && !asks; i++) {
        utc += 10;
        jt9_tx_poll(HZ_20, RADIO_USB);
    }
    CHECK_EQ(asks, 1);
    radio_takes(1);
    gen_tx_poll();
    radio_tx_hold = 1;                  /* the voc task: sending */
    gen_tx_poll();
    at = utc;
    for (unsigned i = 0; i <= sizeof step / sizeof step[0]; i++) {
        utc = i < sizeof step / sizeof step[0] ? at + step[i] : -1;
        jt9_tx_poll(HZ_20, RADIO_USB);
        gen_tx_poll();
        CHECK_EQ(asks, 1);
        CHECK_EQ(radio_want_tx, -1);
        CHECK_EQ(gen_tx_state(), GEN_TX_ON);
        CHECK_EQ(radio_tx.on, 1);
    }
}

int main(void)
{
#ifdef JT9_FAKE_LIB
    printf("samples: the test's stand-in (no host build of shackbox-modes)\n");
#else
    printf("samples and receiver: shackbox-modes' own (its host build)\n");
#endif
    locked();
    refusals();
    not_630m();
    messages();
    dials();
    one("CQ W1BAW JJ00");
    one("K1ABC W1BAW JJ00");
    one("K1ABC W1BAW -07");
    one("K1ABC W1BAW R-07");
    one("K1ABC W1BAW RRR");
    one("K1ABC W1BAW 73");
    one("TNX 73 GL");
    minutes();
#ifdef JT9_FAKE_LIB
    cannot("TNX #1");
#else
    cannot("TNX #1");
    cannot("CQ PJ4/K1ABC FK52");        /* too long for free text, no standard message */
    cannot("THIS IS TOO LONG");
    cannot("TNX 73 GL ");               /* read back without its last space: not the same text */
#endif
    for (int how = 0; how < S_N; how++) {
        stops(how, 0);
        stops(how, 1);
    }
    clock_steps();
    return check_done("test_jt9_tx");
}
