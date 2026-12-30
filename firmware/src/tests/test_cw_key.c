/* cw_key: CW keyed per element. The ARM's side (drivers/cw_key.c: the
 * keyer's runs, the hold, the stuck key, the refusals) feeding the
 * SHARC's (dsp/cwkey.c, the 64 words, the key of upstream's keyer,
 * dsp/keyer.c, whose envelope, its rise time set to 5 ms here, keys the
 * carrier in dsp/tx.c), as radio.c and dsp/main.c join them, run here
 * sample by sample on the PC.
 *
 * The keyer is shackbox-modes' own (sbx_cw_*, its host build, as
 * test_acars_rx) when it is there; without it a stand-in below with the
 * standard timing (PARIS: a dot one unit of 1200 / WPM ms, a dash three,
 * gaps one, three and seven), and the test says which. Either way what
 * is checked is that the carrier's elements are as long as the keyer's,
 * at 6..48 WPM, whenever the radio task's polls come (up to the lead
 * late). */
#include <math.h>
#include <stdio.h>
#include "host.h"
#include "lib.h"

/* ---- the SHARC's side, as test_ssb_tx builds it */
#include "../dsp/filt.c"
#include "../dsp/txlim.c"
#include "../dsp/txsrc.c"
#include "../dsp/cwkey.c"
#include "../dsp/fmath.c"
#include "../dsp/txeq.c"
#include "../dsp/tx.c"
#include "../dsp/keyer.h"                /* upstream's keyer, its own unit (Makefile) */
/* the first sample a key may go down after the transmit bit (keyer.c settle) */
#define K0 (KEYER_SETTLE_N - 1)

void link_tx_start(void) {}
int link_tx_on;
float link_tx(float mic) { return 0.0f; }
float link_tx_audio(float mic) { return 0.0f; }   /* FreeDV's (armlink.c) */

/* ---- the ARM's side; its ticks through a seam, for the stuck key */
static int tick_stuck;                  /* 1: the keyer's key held down */
int test_cw_tick(void);
#define sbx_cw_tick test_cw_tick
#include "../drivers/cw_key.c"
#undef sbx_cw_tick
int sbx_cw_tick(void);

int test_cw_tick(void)
{
    int d = sbx_cw_tick();

    return tick_stuck ? 1 : d;
}

/* radio.c's: the request, recorded */
static int asked_s, asked_src = -1, asks;

void radio_tx_ask(int seconds, int src)
{
    asked_s = seconds;
    asked_src = src;
    asks++;
}

#ifdef CW_FAKE_LIB
/* ---- the stand-in keyer: the standard timing, the letters the test sends */
static struct {
    char q[CW_KEY_TEXT * 2];
    int n, at;                          /* queued, sent */
    int unit;                           /* ms */
    int el[64], el_n, el_at, left, down;
    int hang, since;
} fk = { .unit = 60, .hang = 200 };

static const char *code_of(char c)
{
    switch (c) {
    case 'P': return ".--.";
    case 'A': return ".-";
    case 'R': return ".-.";
    case 'I': return "..";
    case 'S': return "...";
    case 'E': return ".";
    case 'T': return "-";
    case '0': return "-----";
    default: return 0;
    }
}

void sbx_cw_set_speed(int wpm, int char_wpm, int weight)
{
    fk.unit = (1200 + wpm / 2) / wpm;
}

int sbx_cw_send(const char *t)
{
    int n = 0;

    while (*t && fk.n < (int)sizeof fk.q)
        fk.q[fk.n++] = *t++, n++;
    return n;
}

int sbx_cw_busy(void)
{
    return fk.at < fk.n || fk.left > 0;
}

void sbx_cw_abort(void)
{
    fk.n = fk.at = fk.left = fk.down = fk.el_n = fk.el_at = 0;
    fk.since = fk.hang;
}

void sbx_cw_set_hang_ms(int ms)
{
    fk.hang = ms;
}

/* the next character's elements: +units key down, -units up */
static void next_char(void)
{
    char c = fk.q[fk.at++];
    const char *p = code_of(c);

    fk.el_n = fk.el_at = 0;
    if (c == ' ') {
        fk.el[fk.el_n++] = -4;          /* 3 after the letter, 4 more: 7 */
        return;
    }
    for (; p && *p; p++) {
        fk.el[fk.el_n++] = *p == '.' ? 1 : 3;
        fk.el[fk.el_n++] = p[1] ? -1 : -3;
    }
}

int sbx_cw_tick(void)
{
    while (fk.left == 0) {
        if (fk.el_at < fk.el_n) {
            int e = fk.el[fk.el_at++];

            fk.down = e > 0;
            fk.left = (e > 0 ? e : -e) * fk.unit;
        } else if (fk.at < fk.n) {
            next_char();
        } else {
            fk.down = 0;
            break;
        }
    }
    if (fk.left > 0)
        fk.left--;
    fk.since = fk.down ? 0 : fk.since + 1;
    return fk.down;
}

int sbx_cw_ptt(void)
{
    return fk.down || fk.at < fk.n || fk.el_at < fk.el_n || fk.left > 0 || fk.since < fk.hang;
}
#endif

/* ---------------------------------------------------------------- the air */

/* the SHARC's transmitter, @n samples, the transmit bit @on, CW; the
 * carrier's envelope (|z| / FM_LEVEL) into @env (if not 0) */
static double peak_z;                   /* the highest |z| seen */

static void air(int on, int n, float *env)
{
    int k;

    for (k = 0; k < n; k++) {
        float i, q;
        double m;

        keyer_frame(on);                /* as dsp/main.c: the keyer, then the transmitter */
        tx_frame(on, RX_CW, 0.0f, &i, &q);
        m = sqrt((double)i * i + (double)q * q);
        if (m > peak_z)
            peak_z = m;
        if (env)
            env[k] = (float)(m / FM_LEVEL);
    }
}

/* the transmit bit off and the ramp down: the transmitter idle */
static void air_off(void)
{
    air(0, 2 * RAMP_N, 0);
    cwkey_word(CW_KEY_GATE_OFF & 0xFFFFFF);
}

/* --------------------------------------------- the SHARC's side alone */

static float envl[48 * 30000];          /* up to 30 s of envelope */

/* the gate off (the PTT, "tx on"): a steady carrier, as before */
static void gate_off_steady(void)
{
    air_off();
    air(1, 4800, envl);
    CHECK(envl[RAMP_N - 1] > 0.999f);
    CHECK(envl[4799] > 0.999f);
    air_off();
}

/* The gate on, a run of 100 ms down: the carrier rises over 5 ms on the
 * raised cosine, holds, falls on the same curve, then nothing; with no
 * run queued the key is up. */
static void ramp_shape(void)
{
    double worst = 0.0;
    int n;

    air_off();
    cwkey_word(CW_KEY_GATE_ON & 0xFFFFFF);
    air(1, KEYER_SETTLE_N + 480, envl); /* settled, nothing queued: no carrier */
    CHECK(envl[KEYER_SETTLE_N + 479] == 0.0f);
    cwkey_word(CW_KEY_WORD(1, 100) & 0xFFFFFF);
    cwkey_word(CW_KEY_WORD(0, 20) & 0xFFFFFF);
    air(1, 4800 + 2 * RAMP_N, envl);
    for (n = 0; n < RAMP_N; n++) {      /* up: sample n has step n + 1 */
        double want = 0.5 - 0.5 * cos(M_PI * (n + 1) / RAMP_N);

        if (fabs(envl[n] - want) > worst)
            worst = fabs(envl[n] - want);
    }
    for (n = 0; n < RAMP_N; n++) {      /* down from sample 4800 */
        double want = 0.5 - 0.5 * cos(M_PI * (RAMP_N - 1 - n) / RAMP_N);

        if (fabs(envl[4800 + n] - want) > worst)
            worst = fabs(envl[4800 + n] - want);
    }
    printf("ramp: the 5 ms raised cosine up and down, worst error %.1e\n", worst);
    CHECK(worst < 1e-4);
    CHECK(envl[RAMP_N - 1] == 1.0f);    /* full after 5 ms */
    CHECK(envl[4799] == 1.0f);          /* held for the run */
    CHECK(envl[4800 + RAMP_N - 1] == 0.0f);
    CHECK(envl[4800 + RAMP_N + 100] == 0.0f);
    CHECK_EQ(cwkey_counts(), 0);        /* ran out on key up: no underrun */
    air_off();
}

/* Underrun, overflow, the stuck key, counted; the key up after each */
static void sharc_guards(void)
{
    int k;

    air_off();
    cwkey_counts();
    cwkey_word(CW_KEY_GATE_ON & 0xFFFFFF);
    cwkey_word(CW_KEY_WORD(1, 20) & 0xFFFFFF);
    air(1, KEYER_SETTLE_N + 48 * 40, envl);     /* the ARM stopped: key up after the run */
    CHECK(envl[K0 - 1] == 0.0f);     /* nothing before the transmitter settled */
    CHECK(envl[K0 + 48 * 10] == 1.0f);
    CHECK(envl[K0 + 48 * 20 + RAMP_N] == 0.0f);
    CHECK_EQ(cwkey_counts(), 1);
    air_off();
    cwkey_word(CW_KEY_GATE_ON & 0xFFFFFF);
    for (k = 0; k <= CWKEY_N; k++)      /* one too many */
        cwkey_word(CW_KEY_WORD(1, 10) & 0xFFFFFF);
    air(1, KEYER_SETTLE_N + 48 * 20, envl);
    CHECK(envl[K0 + 48 * 10] == 0.0f);      /* emptied: no carrier */
    CHECK_EQ(cwkey_counts(), 1 << 8);
    air_off();
    /* held down 3 s in two runs: cut at CWKEY_MAX_DOWN_MS, and later
       runs dropped until a gate word */
    cwkey_word(CW_KEY_GATE_ON & 0xFFFFFF);
    cwkey_word(CW_KEY_WORD(1, 1000) & 0xFFFFFF);
    cwkey_word(CW_KEY_WORD(1, 2000) & 0xFFFFFF);
    air(1, KEYER_SETTLE_N + 48 * 2000, envl);
    CHECK(envl[K0 + 48 * CWKEY_MAX_DOWN_MS - 1] == 1.0f);
    CHECK(envl[K0 + 48 * CWKEY_MAX_DOWN_MS + RAMP_N] == 0.0f);
    CHECK(envl[K0 + 48 * 1999] == 0.0f);
    cwkey_word(CW_KEY_WORD(1, 50) & 0xFFFFFF);
    air(1, 48 * 60, envl);
    CHECK(envl[48 * 30] == 0.0f);       /* still cut */
    CHECK_EQ(cwkey_counts(), 1 << 16);
    air_off();
}

/* ------------------------------------------- the ARM's side and the air */

/* a little generator for the radio task's late polls */
static uint32_t lcg = 12345;

static int rnd(int n)
{
    lcg = lcg * 1103515245u + 12345u;
    return (int)((lcg >> 16) % (uint32_t)n);
}

/* As radio.c: the request taken with its text, the gate on, the keyer
 * started, then a poll every 10 ms (late by up to @late ms more), the
 * runs to the SHARC, until the keyer lets go; the SHARC's samples run
 * meanwhile. The envelope into envl[], its length in samples returned;
 * *hold_ms how long the transmitter was held. */
static int last_state;                  /* cw_key_poll's last answer */

static int send_air(const char *text, int wpm, int late, int *hold_ms)
{
    uint32_t w[CW_KEY_WORDS], ms = 0;
    int n = 0, k;

    air_off();
    cwkey_counts();                     /* the counts from here */
    CHECK_EQ(cw_key_send(text, wpm, RADIO_CW), TXG_OK);
    CHECK_EQ(asked_src, TXG_SRC_CW);
    CHECK_EQ(cw_key_take(TXG_SRC_CW), 1);
    cwkey_word(CW_KEY_GATE_ON & 0xFFFFFF);
    cw_key_start(ms);
    for (;;) {
        int m, step, st = cw_key_poll(ms, w, &m);

        CHECK(m <= CW_KEY_WORDS);
        for (k = 0; k < m; k++)
            cwkey_word(w[k] & 0xFFFFFF);
        if (st != CW_KEY_HOLD) {
            last_state = st;
            break;
        }
        step = 10 + (late ? rnd(late + 1) : 0);
        if (n + step * 48 > (int)(sizeof envl / sizeof envl[0]))
            break;
        air(1, step * 48, envl + n);
        n += step * 48;
        ms += (uint32_t)step;
    }
    *hold_ms = (int)ms;
    cw_key_stop();
    air_off();
    return n;
}

/* the runs of the envelope at its half-way points (the ramps are
 * symmetric: a run's length is the key's), ms; key-down runs positive */
static int runs_of(const float *e, int n, int *r, int max)
{
    int k, start = -1, m = 0, up = 1, last = 0;

    for (k = 0; k < n && m < max; k++) {
        int d = e[k] >= 0.5f;

        if (start < 0) {
            if (d) {
                start = k;
                up = 0;
                last = k;
            }
            continue;
        }
        if (d != !up) {
            r[m++] = (d ? -1 : 1) * (k - last);
            last = k;
            up = !d;
        }
    }
    return m;
}

/* "PARIS PARIS" at @wpm: every mark one or three units, every gap one,
 * three or seven, within the keyer's 1 ms (and the sample's 1/48 ms);
 * 28 marks; the carrier never over the CW level; no underrun. */
static void timing(int wpm, int late)
{
    int r[128], m, k, marks = 0, bad = 0, hold;
    int n = send_air("PARIS PARIS", wpm, late, &hold);
#ifdef CW_FAKE_LIB
    double unit = (1200 + wpm / 2) / wpm, worst = 0.0;     /* the stand-in's whole ms */
#else
    double unit = 1200.0 / wpm, worst = 0.0;
#endif

    m = runs_of(envl, n, r, 128);
    for (k = 0; k < m; k++) {
        double ms = fabs(r[k]) / 48.0, units = ms / unit, e;
        int u = (int)(units + 0.5);

        if (r[k] > 0)
            marks++;
        e = fabs(ms - u * unit);
        if (e > worst)
            worst = e;
        if (r[k] > 0 ? (u != 1 && u != 3) : (u != 1 && u != 3 && u != 7))
            bad++;
        if (e > 1.0 + 1.0 / 48)
            bad++;
    }
    CHECK_EQ(last_state, CW_KEY_END);
    printf("%2d WPM, polls up to %2d ms late: %d marks, worst %.3f ms off the unit's multiple; "
           "held %d ms\n", wpm, late, marks, worst, hold);
    CHECK_EQ(marks, 28);
    CHECK_EQ(bad, 0);
    CHECK_EQ(cwkey_counts(), 0);
    CHECK(peak_z <= FM_LEVEL * (1.0 + 1e-6));
}

/* The keyer's key stuck down: cut by the ARM after CW_KEY_MAX_DOWN_MS
 * (cw_key_stuck: radio.c ends the transmission), and the carrier down
 * with it; a 60 s CW transmission ended by tx_guard's own limit. */
static void stuck_key(void)
{
    int hold, n, k, down = 0;

    tick_stuck = 1;
    n = send_air("E", 20, 0, &hold);
    tick_stuck = 0;
    for (k = 0; k < n; k++)
        down += envl[k] > 0.0f;
    printf("stuck key: cut after %d ms, carrier %d ms\n", hold, down / 48);
    CHECK_EQ(last_state, CW_KEY_STUCK);
    CHECK(hold >= CW_KEY_MAX_DOWN_MS - CW_KEY_LEAD_MS - 10);
    CHECK(hold <= CW_KEY_MAX_DOWN_MS + 20);
    CHECK(down / 48 <= CW_KEY_MAX_DOWN_MS + CW_KEY_RAMP_MS);
    /* the source's key-down limit (tx_guard_rules: 60 s) */
    tx_guard_set_ptt_lock(0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_CW, 7030000u, RADIO_CW, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(tx_guard_elapse(59000), TXG_OK);
    CHECK_EQ(tx_guard_elapse(2000), TXG_TIME_OUT);
    tx_guard_keyed(0);
}

/* KEY SPEED's whole range (radio_ui.c, the console's "keyer wpm"),
 * stock's 6..48 WPM: SEND takes every speed in it, and nothing past it */
static void every_key_speed(void)
{
    tx_guard_init();
    tx_guard_operator();                /* a hand on the radio since the start (tx_guard.h) */
    tx_guard_set_enabled(1);
    CHECK_EQ(CW_KEY_WPM_MIN, 6);
    CHECK_EQ(CW_KEY_WPM_MAX, 48);
    for (int wpm = 6; wpm <= 48; wpm++) {
        int r;

        asks = 0;
        r = cw_key_send("CQ", wpm, RADIO_CW);
        if (r != TXG_OK)
            printf("  SEND refused at %d WPM\n", wpm);
        CHECK_EQ(r, TXG_OK);
        CHECK_EQ(asks, 1);
        CHECK_EQ(cw_key_take(TXG_SRC_CW), 1);
        cw_key_stop();
    }
    CHECK_EQ(cw_key_send("CQ", 5, RADIO_CW), TXG_LOCKED);
    CHECK_EQ(cw_key_send("CQ", 49, RADIO_CW), TXG_LOCKED);
    CHECK_EQ(cw_key_take(TXG_SRC_CW), 0);
    /* KEY SPEED's clamp (radio_ui.c) never leaves SEND's range */
    for (int wpm = -100; wpm <= 100; wpm++) {
        int c = cw_key_wpm_clamp(wpm);

        CHECK(c >= 6 && c <= 48);
        CHECK(wpm < 6 || wpm > 48 || c == wpm);
    }
}

/* the keyer's speed at start (app/main.c): a settings file with the MULTI
 * items saved but KEY SPEED never turned holds key_wpm 0; the start gives
 * the default instead, and SEND takes it (Fix 2026-12-20) */
static void start_speed(void)
{
    tx_guard_init();
    tx_guard_operator();                /* (a hand) */
    tx_guard_set_enabled(1);
    CHECK_EQ(cw_key_wpm_start(1, 0), CW_KEY_WPM_DEF);
    CHECK_EQ(CW_KEY_WPM_DEF, 20);
    CHECK_EQ(cw_key_wpm_start(0, 0), 20);
    CHECK_EQ(cw_key_wpm_start(0, 30), 20);      /* not saved: whatever the byte holds */
    CHECK_EQ(cw_key_wpm_start(1, 30), 30);
    for (int w = -10; w <= 300; w++) {
        int got = cw_key_wpm_start(1, w);

        CHECK(got >= CW_KEY_WPM_MIN && got <= CW_KEY_WPM_MAX);
        CHECK_EQ(got, w >= CW_KEY_WPM_MIN && w <= CW_KEY_WPM_MAX ? w : 20);
    }
    asks = 0;
    CHECK_EQ(cw_key_send("CQ", cw_key_wpm_start(1, 0), RADIO_CW), TXG_OK);
    CHECK_EQ(asks, 1);
    CHECK_EQ(cw_key_take(TXG_SRC_CW), 1);
    cw_key_stop();
    CHECK_EQ(cw_key_send("CQ", 0, RADIO_CW), TXG_LOCKED);      /* what the start gave before */
    tx_guard_init();
    tx_guard_operator();                /* (a hand) */
}

/* Transmit OFF: refused first, nothing asked, nothing queued; not CW;
 * the limits; one message at a time */
static void refusals(void)
{
    tx_guard_init();
    tx_guard_operator();                /* (a hand) */
    asks = 0;
    CHECK_EQ(cw_key_send("CQ", 20, RADIO_CW), TXG_TX_OFF);
    CHECK_EQ(cw_key_send("CQ", 20, RADIO_USB), TXG_TX_OFF);    /* the switch before anything */
    CHECK_EQ(asks, 0);
    CHECK_EQ(cw_key_take(TXG_SRC_CW), 0);
    tx_guard_set_enabled(1);
    CHECK_EQ(cw_key_send("CQ", 20, RADIO_USB), TXG_NO_MODE);
    CHECK_EQ(cw_key_send("CQ", 20, RADIO_FM), TXG_NO_MODE);
    CHECK_EQ(cw_key_send("", 20, RADIO_CW), TXG_LOCKED);
    CHECK_EQ(cw_key_send(0, 20, RADIO_CW), TXG_LOCKED);
    CHECK_EQ(cw_key_send("CQ", 5, RADIO_CW), TXG_LOCKED);
    CHECK_EQ(cw_key_send("CQ", 49, RADIO_CW), TXG_LOCKED);
    {
        char t[CW_KEY_TEXT + 1];

        memset(t, 'E', sizeof t - 1);
        t[CW_KEY_TEXT] = 0;
        CHECK_EQ(cw_key_send(t, 20, RADIO_CW), TXG_LOCKED);
    }
    CHECK(CW_KEY_TEXT >= 161);          /* #109 A3: a 160-character CW macro fits */
    CHECK_EQ(asks, 0);
    CHECK_EQ(asks, 0);
    CHECK_EQ(cw_key_send("CQ", 20, RADIO_CWR), TXG_OK);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_CW);
    CHECK_EQ(asked_s, CW_KEY_ASK_S);
    CHECK_EQ(cw_key_send("CQ", 20, RADIO_CW), TXG_LOCKED);     /* one waiting */
    CHECK_EQ(cw_key_take(TXG_SRC_CW), 1);
    cw_key_stop();                      /* refused by the radio task: dropped */
    CHECK_EQ(cw_key_take(TXG_SRC_CW), 0);
    /* someone else's request taken first: the text dropped */
    CHECK_EQ(cw_key_send("CQ", 20, RADIO_CW), TXG_OK);
    CHECK_EQ(cw_key_take(TXG_SRC_FT8), 0);
    CHECK_EQ(cw_key_take(TXG_SRC_CW), 0);
    CHECK_EQ(cw_key_send("CQ", 20, RADIO_CW), TXG_OK);     /* free again */
    CHECK_EQ(cw_key_take(TXG_SRC_ASKED), 0);
    /* turned OFF meanwhile: nothing more is taken */
    tx_guard_set_enabled(0);
    CHECK_EQ(cw_key_send("CQ", 20, RADIO_CW), TXG_TX_OFF);
    CHECK_EQ(cw_key_take(TXG_SRC_CW), 0);
    tx_guard_set_enabled(1);
}

/* #109 A3: the longest message the library's keyer queues (CW_KEY_TEXT -
 * 1, 255 bytes) goes in whole and is asked for once; the queue's answer
 * is checked, never half a message */
static void long_text(void)
{
    static char t[CW_KEY_TEXT];

    tx_guard_init();
    tx_guard_operator();                /* (a hand) */
    tx_guard_set_enabled(1);
    asks = 0;
    memset(t, 'E', sizeof t - 1);
    t[sizeof t - 1] = 0;
    CHECK_EQ(cw_key_send(t, 20, RADIO_CW), TXG_OK);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_CW);
    CHECK_EQ(cw_key_take(TXG_SRC_CW), 1);
    CHECK(sbx_cw_busy());
    cw_key_stop();
    tx_guard_set_enabled(0);
}

/* The antenna sweep's CW ID (cw_key_send_id, app/sweep_tx.c): the same
 * refusals in the same order, asked as TXG_SRC_SWEEP_ID; its text goes
 * out with its own request only, and CW's with CW's only; keyed inside
 * an open sweep it gets the sweep's 5 %, outside one tx_guard refuses it */
static void sweep_id(void)
{
    static const uint8_t table[8] = { 0x10, 0x20, 0x40, 0x60, 0x90, 0xB0, 0xE0, 0xF0 };

    tx_guard_init();
    tx_guard_operator();                /* (a hand) */
    asks = 0;
    CHECK_EQ(cw_key_send_id("N0CALL", 20, RADIO_CW), TXG_TX_OFF);
    CHECK_EQ(cw_key_send_id("N0CALL", 20, RADIO_USB), TXG_TX_OFF);
    CHECK_EQ(asks, 0);
    tx_guard_set_enabled(1);
    CHECK_EQ(cw_key_send_id("N0CALL", 20, RADIO_USB), TXG_NO_MODE);
    CHECK_EQ(cw_key_send_id("", 20, RADIO_CW), TXG_LOCKED);
    CHECK_EQ(cw_key_send_id(0, 20, RADIO_CW), TXG_LOCKED);
    CHECK_EQ(cw_key_send_id("N0CALL", 49, RADIO_CW), TXG_LOCKED);
    CHECK_EQ(cw_key_send_id("N0CALL", 5, RADIO_CW), TXG_LOCKED);
    CHECK_EQ(asks, 0);
    CHECK_EQ(cw_key_send_id("N0CALL", 20, RADIO_CW), TXG_OK);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_SWEEP_ID);
    CHECK_EQ(asked_s, CW_KEY_ASK_S);
    CHECK_EQ(cw_key_send("CQ", 20, RADIO_CW), TXG_LOCKED);    /* one waiting */
    CHECK_EQ(cw_key_take(TXG_SRC_SWEEP_ID), 1);
    cw_key_stop();
    /* the ID's text with CW's request (or anyone else's): dropped */
    CHECK_EQ(cw_key_send_id("N0CALL", 20, RADIO_CW), TXG_OK);
    CHECK_EQ(cw_key_take(TXG_SRC_CW), 0);
    CHECK_EQ(cw_key_take(TXG_SRC_SWEEP_ID), 0);
    CHECK_EQ(cw_key_send_id("N0CALL", 20, RADIO_CW), TXG_OK);
    CHECK_EQ(cw_key_take(TXG_SRC_SWEEP), 0);
    /* CW's text with the sweep ID's request: dropped */
    CHECK_EQ(cw_key_send("CQ", 20, RADIO_CW), TXG_OK);
    CHECK_EQ(cw_key_take(TXG_SRC_SWEEP_ID), 0);
    CHECK_EQ(cw_key_take(TXG_SRC_CW), 0);
    /* the ID's power: the sweep's, inside an open sweep only (at the
       operator's 1 %, so the sweep's 5 % is above Max TX Power) */
    tx_guard_set_ptt_lock(0);
    CHECK_EQ(tx_guard_set_max_power(1), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP_ID, 14150000u, RADIO_CW, 0), TXG_LOCKED);
    CHECK_EQ(tx_guard_sweep_begin(), TXG_OK);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_SWEEP_ID, 14150000u, RADIO_CW, 0), TXG_OK);
    tx_guard_keyed(1);
    CHECK(tx_guard_sweep_keyed());
    CHECK_EQ(tx_guard_sweep_drive(table), tx_guard_drive_of(table, 5));
    CHECK(tx_guard_drive_target(table, 100, -1) <= tx_guard_drive_of(table, 1));
    tx_guard_keyed(0);
    tx_guard_sweep_end();
    tx_guard_init();
    tx_guard_operator();                /* (a hand) */
}

/* The power ceiling holds for keyed CW as for every mode: its drive is
 * tx_drive_of()'s (radio.c, tools/test_tx_paths.py), which never goes
 * above the ceiling's point, at any RF POWER; the SHARC's level is CW's
 * own (FM_LEVEL), unchanged by the keying (timing() checks every run). */
static void ceiling(void)
{
    static const uint8_t table[8] = { 0x10, 0x20, 0x40, 0x60, 0x90, 0xB0, 0xE0, 0xF0 };
    int pct;

    tx_guard_init();
    tx_guard_operator();                /* (a hand) */
    /* the default, 100 % (Bruce, 2026-12-24): the table's 100 % point at most */
    CHECK_EQ(tx_guard_ceiling(), 100);
    for (pct = 0; pct <= 300; pct += 5)
        CHECK(tx_guard_drive_target(table, pct, -1) <= tx_guard_drive_of(table, 100));
    CHECK(tx_guard_drive_target(table, 100, 0x1FF) <= tx_guard_drive_of(table, 100));
    /* the operator's 1 %: the 1 % point at most */
    CHECK_EQ(tx_guard_set_max_power(1), 0);
    CHECK_EQ(tx_guard_ceiling(), 1);
    for (pct = 0; pct <= 100; pct += 5)
        CHECK(tx_guard_drive_target(table, pct, -1) <= tx_guard_drive_of(table, 1));
    CHECK(tx_guard_drive_target(table, 100, 0xFF) <= tx_guard_drive_of(table, 1));
}

int main(void)
{
    tx_guard_operator();                /* a hand on the radio since the start (tx_guard.h) */
    keyer_config(0x68040005);           /* the keyer's rise time 5 ms (upstream's default 4) */
#ifdef CW_FAKE_LIB
    printf("keyer: the test's stand-in (no host build of shackbox-modes)\n");
#else
    printf("keyer: shackbox-modes' own (its host build)\n");
#endif
    gate_off_steady();
    ramp_shape();
    sharc_guards();
    refusals();
    long_text();
    every_key_speed();
    start_speed();
    sweep_id();
    ceiling();
    tx_guard_init();
    tx_guard_operator();                /* (a hand) */
    tx_guard_set_enabled(1);
    {
        static const int wpm[] = { 6, 10, 13, 18, 20, 25, 30, 35, 40, 44, 48 };
        int i;

        for (i = 0; i < (int)(sizeof wpm / sizeof wpm[0]); i++)
            timing(wpm[i], 0);
        timing(20, CW_KEY_LEAD_MS - 20);   /* the radio task late, inside the lead */
        timing(40, CW_KEY_LEAD_MS - 20);
        timing(48, CW_KEY_LEAD_MS - 20);
    }
    stuck_key();
    return check_done("test_cw_key");
}
