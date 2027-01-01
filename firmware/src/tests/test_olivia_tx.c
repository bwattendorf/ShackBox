/* olivia_tx: Olivia transmit (app/olivia_tx.c) on the shared path
 * (app/gen_tx.c) on the PC: the band each mode takes (inside 300..2700
 * Hz, else refused), the refusals (Transmit OFF first, before anything is
 * kept, armed or asked; the bench lock; no touch; USB only; HF only; the
 * radio not ready; busy), the one way it asks (gen_tx: radio_tx_ask,
 * TXG_SRC_OLIVIA), the tones it makes (inside the page's band), how long
 * the longest line takes in the slowest mode (inside the ask), and how it
 * ends (done, Transmit OFF, STOP or the page closed, refused). With the
 * host build of shackbox-modes (SBX_MODES_HOST_LIB) its own transmitter,
 * and our receiver reading the line back from the frequency samples made
 * audio; without, a stand-in (OLIVIA_FAKE_LIB) for all but those checks.
 * Fixture calls: K1ABC, N0CALL. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "FreeRTOS.h"
#include "radio.h"
#include "tx_guard.h"
#include "modes.h"
#include "shackbox_olivia.h"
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

int radio_tx_audio_source(int src) { (void)src; return -1; }       /* compiled off */
int radio_tx_audio_feed(const int16_t *s, int n) { (void)s; (void)n; return -1; }
int play_ahead_ms(void) { return 0; }

#ifdef OLIVIA_FAKE_LIB
/* the stand-in: 0.6 s a character at the centre */
static struct {
    int centre, cfg_ok;
    long left, queued;
} fl;

int sbx_olivia_tx_config(int tones, int bw, int rate, int centre, int level)
{
    fl.cfg_ok = tones >= 2 && bw >= 125 && rate == 24000 && centre + bw / 2 <= 3900;
    fl.centre = centre;
    return fl.cfg_ok ? 0 : -1;
}
int sbx_olivia_tx_send(const char *text)
{
    long n = 0;

    if (!fl.cfg_ok)
        return -1;
    while (text[n])
        n++;
    fl.queued += n;
    return (int)n;
}
int sbx_olivia_tx_queued(void) { return (int)fl.queued; }
void sbx_olivia_tx_start(void) { fl.left = fl.queued * 24000 * 3 / 5; }
void sbx_olivia_tx_finish(void) { }
void sbx_olivia_tx_stop(void) { fl.left = 0, fl.queued = 0; }
int sbx_olivia_tx_active(void) { return fl.left > 0; }
int sbx_olivia_tx_freq(int16_t *out, int n)
{
    int k;

    for (k = 0; k < n && fl.left > 0; k++, fl.left--)
        out[k] = (int16_t)(fl.centre * 32768 / 4000);
    if (fl.left <= 0)
        fl.queued = 0;
    return k;
}
#endif

#include "tx_at_dial.h"
#include "../app/gen_tx.c"
#include "../app/olivia_tx.c"

/* olivia_rx.c's table, which olivia_tx.c uses (the receiver itself is
   the ft8 task's: not here) */
const struct olivia_mode olivia_modes[OLIVIA_MODES] = {
    { 8, 250 }, { 8, 500 }, { 16, 500 }, { 32, 1000 }, { 4, 250 }, { 16, 1000 },
};

#define HZ_14 14106000u

static void reset(void)
{
    memset(&g, 0, sizeof g);
    memset(&t, 0, sizeof t);
    memset(&radio_tx, 0, sizeof radio_tx);
    memset((void *)unlocked, 0, sizeof unlocked);
    memset((void *)armed, 0, sizeof armed);
    radio_want_tx = -1;
    radio_tx_hold = radio_tx_end = radio_tx_digital = 0;
    radio_hold = radio_held = radio_want_dsp_flash = 0;
    radio.rx = 1;
    dsp_from_sd = 1;
    asks = 0;
    asked_src = -1;
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    tx_guard_clock(0);
    CHECK_EQ(gen_tx_unlock(GEN_TX_OLIVIA, 1, 1), 0);
}

static void radio_takes(int keys)
{
    if (radio_want_tx > 0 && keys)
        radio_tx.on = 1;
    if (radio_want_tx == 0)
        radio_tx.on = 0;
    radio_want_tx = -1;
}

/* each mode's band inside 300..2700 Hz, else refused */
static void bands(void)
{
    CHECK_EQ(olivia_tx_fits(0, 1500), 0);              /* 8/250: 1375..1625 */
    CHECK_EQ(olivia_tx_fits(0, 425), 0);
    CHECK_EQ(olivia_tx_fits(0, 424), -1);
    CHECK_EQ(olivia_tx_fits(0, 2575), 0);
    CHECK_EQ(olivia_tx_fits(0, 2576), -1);
    CHECK_EQ(olivia_tx_fits(3, 800), 0);               /* 32/1000: 300..1300 */
    CHECK_EQ(olivia_tx_fits(3, 799), -1);
    CHECK_EQ(olivia_tx_fits(3, 2200), 0);
    CHECK_EQ(olivia_tx_fits(3, 2201), -1);
    CHECK_EQ(olivia_tx_fits(-1, 1500), -1);
    CHECK_EQ(olivia_tx_fits(OLIVIA_MODES, 1500), -1);
    for (int m = 0; m < OLIVIA_MODES; m++)
        for (int c = 0; c < 4000; c += 5)
            if (!olivia_tx_fits(m, c))   /* the library's FREQ limit (3900 Hz) never reached */
                CHECK(c - olivia_modes[m].bw_hz / 2 >= OLIVIA_TX_LOW_HZ &&
                      c + olivia_modes[m].bw_hz / 2 <= OLIVIA_TX_HIGH_HZ && OLIVIA_TX_HIGH_HZ <= 3900);
}

/* #109 A4: a send the radio cannot make (not ready, out of the band
 * plan) is refused before arming, so the BBS's AUTO and the timed APRS
 * beacon stay armed */
static void others_kept(void)
{
    static const int kinds[] = { GEN_TX_BBS, GEN_TX_TBEACON };

    for (unsigned i = 0; i < 2; i++) {
        reset();
        CHECK_EQ(gen_tx_unlock(GEN_TX_OLIVIA, 1, 1), 0);
        CHECK_EQ(gen_tx_unlock(kinds[i], 1, 1), 0);
        tx_guard_operator();
        CHECK_EQ(gen_tx_arm(kinds[i]), TXG_OK);
        dsp_from_sd = 0;
        CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_USB), GEN_TX_NOT_READY);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        dsp_from_sd = 1;
        CHECK_EQ(olivia_tx_send("CQ", 0, 1500, 14400000u, RADIO_USB), TXG_OUT_OF_BAND);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        CHECK_EQ(gen_tx_armed(GEN_TX_OLIVIA), 0);
        CHECK_EQ(asks, 0);
    }
}

static void refusals(void)
{
    reset();
    tx_guard_set_enabled(0);
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_USB), TXG_TX_OFF);
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_FM), TXG_TX_OFF);    /* OFF first */
    gen_tx_unlock(GEN_TX_OLIVIA, 0, 1);
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_USB), TXG_TX_OFF);    /* though locked */
    tx_guard_set_enabled(1);
    CHECK_EQ(GEN_TX_BENCH_OLIVIA, 0);
    CHECK_EQ(olivia_tx_locked(), 1);
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(gen_tx_unlock(GEN_TX_OLIVIA, 1, 1), 0);
    CHECK_EQ(olivia_tx_locked(), 0);
    tx_guard_clock(GEN_TX_PRESS_MS + 1);
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_USB), TXG_NO_OPERATOR);
    tx_guard_operator();
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_LSB), TXG_NO_MODE);  /* USB only */
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_FM), TXG_NO_MODE);
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_CW), TXG_NO_MODE);
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, 50300000u, RADIO_USB), TXG_OUT_OF_BAND);
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, 14400000u, RADIO_USB), TXG_OUT_OF_BAND);    /* the band plan */
    CHECK_EQ(olivia_tx_send("CQ", 3, 2500, HZ_14, RADIO_USB), TXG_LOCKED);  /* 32/1000 over 2700 */
    CHECK_EQ(olivia_tx_send("CQ", 9, 1500, HZ_14, RADIO_USB), TXG_LOCKED);  /* no such mode */
    CHECK_EQ(olivia_tx_send("", 0, 1500, HZ_14, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(olivia_tx_send(0, 0, 1500, HZ_14, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(olivia_tx_send("CQ\nDE", 0, 1500, HZ_14, RADIO_USB), TXG_LOCKED);   /* not printable */
    {
        char longer[OLIVIA_TX_TEXT + 1];

        memset(longer, 'E', OLIVIA_TX_TEXT);
        longer[OLIVIA_TX_TEXT] = 0;
        CHECK_EQ(olivia_tx_send(longer, 0, 1500, HZ_14, RADIO_USB), TXG_LOCKED);
    }
    radio_tx.on = 1;
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_USB), GEN_TX_BUSY);
    radio_tx.on = 0;
    dsp_from_sd = 0;                    /* stock's DSP program: no digital modulator */
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_USB), GEN_TX_NOT_READY);
    dsp_from_sd = 1;
    radio_want_dsp_flash = 1;
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_USB), GEN_TX_NOT_READY);
    radio_want_dsp_flash = 0;
    CHECK_EQ(asks, 0);
    CHECK_EQ(radio_tx_digital, 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_OLIVIA), 0);
    CHECK_EQ(olivia_tx_on_air(), 0);
    /* asked once, Olivia's own */
    CHECK_EQ(olivia_tx_send("CQ CQ DE K1ABC", 0, 1500, HZ_14, RADIO_USB), TXG_OK);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_OLIVIA);
    CHECK_EQ(asked_s, OLIVIA_TX_ASK_S);
    CHECK_EQ(radio_tx_digital, 1);
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_USB), GEN_TX_BUSY);
    CHECK_EQ(asks, 1);
    sbx_olivia_tx_stop();
}

static void rules(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_OLIVIA];

    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_OLIVIA));
    CHECK(r->key_s > OLIVIA_TX_ASK_S && r->key_s <= OLIVIA_TX_ASK_S + 1);
    CHECK(OLIVIA_TX_ASK_S <= tx_guard_ask_max(TXG_SRC_OLIVIA));
    CHECK(OLIVIA_TX_ASK_S > TX_GUARD_ASK_MAX_S);
    CHECK(r->per_hour > 0);
}

/* the voc task's part: the samples, kept (Q15 of 4000 Hz), their count */
#define KEEP_N (24000L * 45)
static int16_t kept[KEEP_N];

static long run_out(long *lo, long *hi)
{
    const struct dv_mode *m;
    int16_t out[LINK_TX_PER];
    long n = 0;

    *lo = 1L << 30;
    *hi = -(1L << 30);
    radio_takes(1);
    gen_tx_poll();
    m = gen_tx_voc_mode();
    CHECK(m != 0);
    if (!m)
        return 0;
    m->tx_start();
    radio_tx_hold = 1;                  /* the voc task: sending */
    gen_tx_poll();
    while (n < KEEP_N - LINK_TX_PER) {
        int r = m->tx_sample(0, out);

        for (int k = 0; k < LINK_TX_PER; k++) {
            long mhz = (long)out[k] * 4000000L / 32768;

            kept[n + k] = out[k];
            if (r) {
                *lo = mhz < *lo ? mhz : *lo;
                *hi = mhz > *hi ? mhz : *hi;
            }
        }
        n += LINK_TX_PER;
        if (!r)
            break;
    }
    return n;
}

static long sent(const char *text, int mode_i, int centre, long *lo, long *hi)
{
    long n;

    reset();
    CHECK_EQ(olivia_tx_send(text, mode_i, centre, HZ_14, RADIO_USB), TXG_OK);
    n = run_out(lo, hi);
    radio_tx_hold = 0;
    gen_tx_poll();
    radio_takes(0);
    gen_tx_poll();
    olivia_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
    CHECK_EQ(olivia_tx_on_air(), 0);
    CHECK_EQ(olivia_tx_refused(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_OLIVIA), 0);  /* one OK, one line */
    CHECK_EQ(asks, 1);
    sbx_olivia_tx_stop();
    return n;
}

#ifndef OLIVIA_FAKE_LIB
/* 1: @s has @w in it */
static int has(const char *s, const char *w)
{
    for (; *s; s++) {
        int i = 0;

        while (w[i] && s[i] == w[i])
            i++;
        if (!w[i])
            return 1;
    }
    return 0;
}

/* the frequency samples made audio (a tone at that frequency, 24 kHz),
   taken to 12 kHz and read back by our receiver: the line comes out */
static int read_back(long n, int tones, int bw, int centre, char *got, int size)
{
    static int16_t a[64];
    double ph = 0;
    int k = 0, len = 0;

    if (sbx_rxmode_claim(SBX_RXMODE_OLIVIA) || sbx_olivia_rx_init(tones, bw, centre))
        return -1;
    for (long i = 0; i < n + 24000L * 6; i += 2) {     /* and 3 s of silence after, two blocks */
        double f = i < n ? kept[i] * 4000.0 / 32768.0 : 0;

        ph += 2 * M_PI * f / 24000.0;
        if (i + 1 < n)
            ph += 2 * M_PI * (kept[i + 1] * 4000.0 / 32768.0) / 24000.0;
        a[k++] = i < n ? (int16_t)(8000 * sin(ph)) : 0;
        if (k == 64) {
            sbx_olivia_rx_push(a, k);
            k = 0;
            len += sbx_olivia_rx_read(got + len, size - 1 - len);
        }
    }
    got[len] = 0;
    sbx_rxmode_release(SBX_RXMODE_OLIVIA);
    return len;
}
#endif

static void tones(void)
{
    char longest[OLIVIA_TX_TEXT];
    long n, lo, hi;

    for (int m = 0; m < OLIVIA_MODES; m++) {
        const struct olivia_mode *om = &olivia_modes[m];

        n = sent("CQ CQ DE K1ABC K1ABC", m, 1500, &lo, &hi);
        printf("Olivia %d/%d, 20 characters: %.1f s, %.1f..%.1f Hz\n", om->tones, om->bw_hz, n / 24000.0,
               lo / 1000.0, hi / 1000.0);
#ifndef OLIVIA_FAKE_LIB
        /* inside the page's band, within a tone spacing of its edges */
        CHECK(lo >= (1500 - om->bw_hz / 2) * 1000L - 1000 && hi <= (1500 + om->bw_hz / 2) * 1000L + 1000);
        CHECK(hi - lo > (long)om->bw_hz * 1000L * (om->tones - 2) / om->tones);
        {
            char got[128];
            int len = read_back(n, om->tones, om->bw_hz, 1500, got, sizeof got);

            printf("  read back: \"%s\"\n", len > 0 ? got : "");
            CHECK(len > 0 && has(got, "CQ CQ DE K1ABC K1ABC"));
        }
#endif
    }
    /* the longest line in the slowest mode (8/250) inside the ask */
    memset(longest, 'M', OLIVIA_TX_TEXT - 1);
    longest[OLIVIA_TX_TEXT - 1] = 0;
    n = sent(longest, 0, 1500, &lo, &hi);
    printf("Olivia 8/250, %d characters: %.1f s (asks %d s)\n", OLIVIA_TX_TEXT - 1, n / 24000.0, OLIVIA_TX_ASK_S);
    CHECK(n / 24000.0 < OLIVIA_TX_ASK_S - 1);
#ifndef OLIVIA_FAKE_LIB
    CHECK(n / 24000.0 > 32.0);          /* 16 blocks of 2.048 s at least */
#endif
}

static void ending(void)
{
    /* Transmit OFF while sending */
    reset();
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_USB), TXG_OK);
    radio_takes(1);
    gen_tx_poll();
    radio_tx_hold = 1;
    tx_guard_set_enabled(0);
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    olivia_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    CHECK_EQ(olivia_tx_on_air(), 0);
    tx_guard_set_enabled(1);
    radio_tx_hold = 0;
    sbx_olivia_tx_stop();
    /* STOP, or the page closed, while sending */
    reset();
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_USB), TXG_OK);
    radio_takes(1);
    gen_tx_poll();
    olivia_tx_stop();
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    olivia_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    CHECK_EQ(radio_tx_digital, 0);
    CHECK_EQ(olivia_tx_on_air(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_OLIVIA), 0);
    tx_guard_clock(5000);               /* past TXG_SRC_OLIVIA's gap */
    tx_guard_operator();
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_USB), TXG_OK);    /* the next still goes */
    sbx_olivia_tx_stop();
    /* refused by radio.c: given up after 500 ms, the ask withdrawn */
    reset();
    CHECK_EQ(olivia_tx_send("CQ", 0, 1500, HZ_14, RADIO_USB), TXG_OK);
    host_rtos_ticks += GEN_TX_REFUSED_MS + 1;
    gen_tx_poll();
    olivia_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_REFUSED);
    CHECK(radio_want_tx <= 0);
    CHECK_EQ(olivia_tx_on_air(), 0);
    sbx_olivia_tx_stop();
}

int main(void)
{
#ifdef OLIVIA_FAKE_LIB
    printf("transmitter: the test's stand-in (no host build of shackbox-modes)\n");
#else
    printf("transmitter and receiver: shackbox-modes' own (its host build)\n");
#endif
    bands();
    refusals();
    others_kept();
    rules();
    tones();
    ending();
    return check_done("test_olivia_tx");
}
