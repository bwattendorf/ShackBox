/* hell_tx: FSK Hell transmit (app/hell_tx.c) on the shared path
 * (app/gen_tx.c) on the PC: the pair of tones for the HELL page's FSK and
 * FSK-R (Feld Hell refused: on-off keyed, AUDIO only), the refusals
 * (Transmit OFF first, before anything is kept, armed or asked; the bench
 * lock; no touch; the radio not ready), the one way it asks (gen_tx:
 * radio_tx_ask, TXG_SRC_HELL), the tones it makes (ink and blank where
 * the page has them, below the dial in LSB, ink only where the letters
 * are), how long a line takes, and how it ends. With the host build of
 * shackbox-modes (SBX_MODES_HOST_LIB) its own modulator; without, a
 * stand-in (HELL_FAKE_LIB) for all but the tones' checks. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "FreeRTOS.h"
#include "radio.h"
#include "tx_guard.h"
#include "modes.h"
#include "shackbox_fmhell.h"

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

#ifdef HELL_FAKE_LIB
/* the stand-in: 0.4 s a character on the blank tone */
static struct {
    int queued, centre, ink_low, cfg_ok;
    long left;
} fl;

int sbx_fmhell_tx_config(int shift_hz, int centre_hz)
{
    fl.cfg_ok = shift_hz >= 20 && shift_hz <= 1000;
    fl.centre = centre_hz;
    return fl.cfg_ok ? 0 : -1;
}
int sbx_fmhell_tx_polarity(int ink_low) { fl.ink_low = ink_low; return 0; }
int sbx_fmhell_tx_send(const char *text)
{
    int n = 0;

    while (text[n])
        n++;
    fl.queued += n;
    return n;
}
int sbx_fmhell_tx_queued(void) { return fl.queued; }
void sbx_fmhell_tx_start(void) { fl.left = (long)fl.queued * 24000 * 2 / 5; }
int sbx_fmhell_tx_sample(int16_t mic, int16_t *out3)
{
    int blank = fl.centre + (fl.ink_low ? 245 : -245) / 2;

    (void)mic;
    for (int k = 0; k < 3; k++)
        out3[k] = (int16_t)(blank * 32768 / 4000);
    if (fl.left <= 0) {
        fl.queued = 0;
        return 0;
    }
    fl.left -= 3;
    return 1;
}
void sbx_fmhell_tx_stop(void) { fl.left = 0, fl.queued = 0; }
#endif

#include "tx_at_dial.h"
#include "../app/gen_tx.c"
#include "../app/hell_tx.c"

#define HZ_14 14063000u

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
    CHECK_EQ(gen_tx_unlock(GEN_TX_FSKHELL, 1, 1), 0);
}

static void radio_takes(int keys)
{
    if (radio_want_tx > 0 && keys)
        radio_tx.on = 1;
    if (radio_want_tx == 0)
        radio_tx.on = 0;
    radio_want_tx = -1;
}

static void pairs(void)
{
    int c = 0, low = -1;

    CHECK_EQ(hell_tx_pair(HELL_FSK, 980, &c, &low), 0);     /* IZ8BLY's: ink 980, blank 1225 */
    CHECK_EQ(c, 1102);
    CHECK_EQ(low, 1);
    CHECK_EQ(hell_tx_pair(HELL_FSKR, 1225, &c, &low), 0);   /* ink high, blank 245 below */
    CHECK_EQ(c, 1102);
    CHECK_EQ(low, 0);
    CHECK_EQ(hell_tx_pair(HELL_FELD, 980, &c, &low), -1);
    CHECK_EQ(hell_tx_pair(HELL_OFF, 980, &c, &low), -1);
    CHECK_EQ(hell_tx_pair(HELL_FSK, HELL_TX_HIGH_HZ - HELL_FSK_SHIFT, &c, &low), 0);
    CHECK_EQ(hell_tx_pair(HELL_FSK, HELL_TX_HIGH_HZ - HELL_FSK_SHIFT + 1, &c, &low), -1);
    CHECK_EQ(hell_tx_pair(HELL_FSK, HELL_TX_LOW_HZ - 1, &c, &low), -1);
    CHECK_EQ(hell_tx_pair(HELL_FSKR, HELL_TX_LOW_HZ + HELL_FSK_SHIFT, &c, &low), 0);
    CHECK_EQ(hell_tx_pair(HELL_FSKR, HELL_TX_LOW_HZ + HELL_FSK_SHIFT - 1, &c, &low), -1);
    CHECK_EQ(hell_tx_pair(HELL_FSKR, HELL_TX_HIGH_HZ + 1, &c, &low), -1);
    /* every pair accepted is inside the band plan's SSB width */
    for (int m = HELL_FSK; m <= HELL_FSKR; m++)
        for (int tone = 0; tone < 4000; tone += 7)
            if (!hell_tx_pair(m, tone, &c, &low))
                CHECK(c - HELL_FSK_SHIFT / 2 >= HELL_TX_LOW_HZ - 1 && c + HELL_FSK_SHIFT / 2 <= HELL_TX_HIGH_HZ);
}

/* #109 A4: a send the radio cannot make (not ready, out of the band
 * plan) is refused before arming, so the BBS's AUTO and the timed APRS
 * beacon stay armed */
static void others_kept(void)
{
    static const int kinds[] = { GEN_TX_BBS, GEN_TX_TBEACON };

    for (unsigned i = 0; i < 2; i++) {
        reset();
        CHECK_EQ(gen_tx_unlock(GEN_TX_FSKHELL, 1, 1), 0);
        CHECK_EQ(gen_tx_unlock(kinds[i], 1, 1), 0);
        tx_guard_operator();
        CHECK_EQ(gen_tx_arm(kinds[i]), TXG_OK);
        dsp_from_sd = 0;
        CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, HZ_14, RADIO_USB), GEN_TX_NOT_READY);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        dsp_from_sd = 1;
        CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, 14400000u, RADIO_USB), TXG_OUT_OF_BAND);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        CHECK_EQ(gen_tx_armed(GEN_TX_FSKHELL), 0);
        CHECK_EQ(asks, 0);
    }
}

static void refusals(void)
{
    reset();
    tx_guard_set_enabled(0);
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, HZ_14, RADIO_USB), TXG_TX_OFF);
    CHECK_EQ(hell_tx_send("CQ", HELL_FELD, 980, HZ_14, RADIO_FM), TXG_TX_OFF);    /* OFF first */
    gen_tx_unlock(GEN_TX_FSKHELL, 0, 1);
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, HZ_14, RADIO_USB), TXG_TX_OFF);    /* though locked */
    tx_guard_set_enabled(1);
    CHECK_EQ(GEN_TX_BENCH_FSKHELL, 0);
    CHECK_EQ(hell_tx_locked(), 1);
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, HZ_14, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(gen_tx_unlock(GEN_TX_FSKHELL, 1, 1), 0);
    tx_guard_clock(GEN_TX_PRESS_MS + 1);
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, HZ_14, RADIO_USB), TXG_NO_OPERATOR);
    tx_guard_operator();
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, HZ_14, RADIO_FM), TXG_NO_MODE);
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, HZ_14, RADIO_CW), TXG_NO_MODE);
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, 50300000u, RADIO_USB), TXG_OUT_OF_BAND);
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, 14400000u, RADIO_USB), TXG_OUT_OF_BAND);    /* the band plan */
    CHECK_EQ(hell_tx_send("CQ", HELL_FELD, 980, HZ_14, RADIO_USB), TXG_LOCKED);  /* Feld: AUDIO only */
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 2600, HZ_14, RADIO_USB), TXG_LOCKED);  /* blank over 2700 */
    CHECK_EQ(hell_tx_send("", HELL_FSK, 980, HZ_14, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(hell_tx_send(0, HELL_FSK, 980, HZ_14, RADIO_USB), TXG_LOCKED);
    {
        char longer[HELL_TX_TEXT + 1];

        memset(longer, 'E', HELL_TX_TEXT);
        longer[HELL_TX_TEXT] = 0;
        CHECK_EQ(hell_tx_send(longer, HELL_FSK, 980, HZ_14, RADIO_USB), TXG_LOCKED);
    }
    radio_tx.on = 1;
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, HZ_14, RADIO_USB), GEN_TX_BUSY);
    radio_tx.on = 0;
    dsp_from_sd = 0;                    /* stock's DSP program: no digital modulator */
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, HZ_14, RADIO_USB), GEN_TX_NOT_READY);
    dsp_from_sd = 1;
    radio_want_dsp_flash = 1;
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, HZ_14, RADIO_USB), GEN_TX_NOT_READY);
    radio_want_dsp_flash = 0;
    CHECK_EQ(asks, 0);
    CHECK_EQ(radio_tx_digital, 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_FSKHELL), 0);
    CHECK_EQ(hell_tx_on_air(), 0);
    /* asked once, FSK Hell's own */
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, HZ_14, RADIO_USB), TXG_OK);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_HELL);
    CHECK_EQ(asked_s, HELL_TX_ASK_S);
    CHECK_EQ(radio_tx_digital, 1);
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, HZ_14, RADIO_USB), GEN_TX_BUSY);
    CHECK_EQ(asks, 1);
    sbx_fmhell_tx_stop();
}

static void rules(void)
{
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_HELL];

    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_HELL));
    CHECK(r->key_s > HELL_TX_ASK_S && r->key_s <= HELL_TX_ASK_S + 1);
    CHECK(HELL_TX_ASK_S <= tx_guard_ask_max(TXG_SRC_HELL));
    CHECK(r->per_hour > 0);
}

/* the voc task's part; the frequencies (Hz x 2, for the half Hz) kept */
static long hist[16001];

static long run_out(int lsb)
{
    const struct dv_mode *m;
    int16_t out[LINK_TX_PER];
    long n = 0;

    radio_takes(1);
    gen_tx_poll();
    m = gen_tx_voc_mode();
    memset(hist, 0, sizeof hist);
    CHECK(m != 0);
    if (!m)
        return 0;
    m->tx_start();
    radio_tx_hold = 1;                  /* the voc task: sending */
    gen_tx_poll();
    while (n < 24000L * 40) {
        int r = m->tx_sample(0, out);

        for (int k = 0; k < LINK_TX_PER; k++) {
            long h2 = (long)out[k] * 8000 / 32768;

            if (lsb)
                CHECK(out[k] <= 0);
            if (h2 >= -8000 && h2 <= 8000)
                hist[h2 + 8000]++;
        }
        n += LINK_TX_PER;
        if (!r)
            break;
    }
    return n;
}

/* the share of samples within 3 Hz of @hz */
__attribute__((unused)) static double near(int hz)
{
    long in = 0, all = 0;

    for (int k = 0; k <= 16000; k++) {
        all += hist[k];
        if (labs((long)(k - 8000) - 2L * hz) <= 6)
            in += hist[k];
    }
    return all ? (double)in / (double)all : 0.0;
}

/* the share of samples from @lo to @hi Hz, 3 Hz either side */
__attribute__((unused)) static double between(int lo, int hi)
{
    long in = 0, all = 0;

    for (int k = 0; k <= 16000; k++) {
        all += hist[k];
        if (k - 8000 >= 2 * lo - 6 && k - 8000 <= 2 * hi + 6)
            in += hist[k];
    }
    return all ? (double)in / (double)all : 0.0;
}

static long sent(const char *text, int mode, int tone, int radio_mode)
{
    long n;

    reset();
    CHECK_EQ(hell_tx_send(text, mode, tone, HZ_14, radio_mode), TXG_OK);
    n = run_out(radio_mode == RADIO_LSB);
    radio_tx_hold = 0;
    gen_tx_poll();
    radio_takes(0);
    gen_tx_poll();
    hell_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
    CHECK_EQ(hell_tx_on_air(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_FSKHELL), 0);  /* one OK, one line */
    CHECK_EQ(asks, 1);
    sbx_fmhell_tx_stop();
    return n;
}

static void tones(void)
{
    long n;
    double s_ms;
    char longest[HELL_TX_TEXT];

    n = sent("CQ CQ DE N0CALL", HELL_FSK, 980, RADIO_USB);
    s_ms = n / 24.0;
    printf("FSK Hell, 15 characters: %.0f ms (%.0f at 2.5 a second)", s_ms, 15 * 400.0);
    CHECK(s_ms > 15 * 400.0 * 0.9 && s_ms < 15 * 400.0 * 1.25);
#ifndef HELL_FAKE_LIB
    {
        double ink = near(980), blank = near(1225);

        printf("; ink %.0f %%, blank %.0f %% of the samples within 3 Hz\n", 100 * ink, 100 * blank);
        CHECK(ink > 0.05 && blank > 0.3);
        CHECK(ink + blank > 0.75);      /* the rest the glides between them (the modulator's edges) */
        CHECK(between(980, 1225) > 0.999);      /* nothing outside the pair */
    }
    /* FSK-R: ink high, blank below */
    sent("CQ CQ DE N0CALL", HELL_FSKR, 1225, RADIO_USB);
    CHECK(near(1225) > 0.05 && near(980) > 0.3 && near(1225) + near(980) > 0.75);
    CHECK(between(980, 1225) > 0.999);
    CHECK(near(1225) < near(980));      /* more blank than ink, as with FSK */
    /* LSB: below the dial, the same pair as audio */
    sent("CQ CQ DE N0CALL", HELL_FSK, 980, RADIO_LSB);
    CHECK(near(-980) > 0.05 && near(-1225) > 0.3 && near(-980) + near(-1225) > 0.75);
    CHECK(between(-1225, -980) > 0.999);
    /* spaces: no ink at all */
    sent("    ", HELL_FSK, 980, RADIO_USB);
    CHECK(near(980) < 0.01 && near(1225) > 0.95);
#else
    printf("\n");
#endif
    /* the longest line inside the ask */
    memset(longest, 'M', HELL_TX_TEXT - 1);
    longest[HELL_TX_TEXT - 1] = 0;
    n = sent(longest, HELL_FSK, 980, RADIO_USB);
    printf("FSK Hell, %d characters: %.1f s\n", HELL_TX_TEXT - 1, n / 24000.0);
    CHECK(n / 24000.0 < HELL_TX_ASK_S - 2);
}

static void ending(void)
{
    /* Transmit OFF while sending */
    reset();
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, HZ_14, RADIO_USB), TXG_OK);
    radio_takes(1);
    gen_tx_poll();
    radio_tx_hold = 1;
    tx_guard_set_enabled(0);
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    hell_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    CHECK_EQ(hell_tx_on_air(), 0);
    tx_guard_set_enabled(1);
    radio_tx_hold = 0;
    sbx_fmhell_tx_stop();
    /* the page closed while sending */
    reset();
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, HZ_14, RADIO_USB), TXG_OK);
    radio_takes(1);
    gen_tx_poll();
    hell_tx_stop();
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    CHECK_EQ(radio_tx_digital, 0);
    tx_guard_operator();
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, HZ_14, RADIO_USB), TXG_OK);    /* the next still goes */
    sbx_fmhell_tx_stop();
    /* refused by radio.c: given up after 500 ms, the ask withdrawn */
    reset();
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, HZ_14, RADIO_USB), TXG_OK);
    host_rtos_ticks += GEN_TX_REFUSED_MS + 1;
    gen_tx_poll();
    hell_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_REFUSED);
    CHECK(radio_want_tx <= 0);
    CHECK_EQ(hell_tx_on_air(), 0);
    sbx_fmhell_tx_stop();
}

/* #284: SPLIT on, a Technician on 10 m: what counts is where the line goes
 * out, not the dial. Data is allowed to 28.300 MHz, and above it is voice */
static void split(void)
{
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_FSKHELL, 1, 1), 0);
    tx_guard_operator();
    tx_guard_set_class(TXG_CLASS_TECH);
    radio.hz = 28350000u;
    radio.mode = RADIO_USB;
    test_split_hz = 28120000u;          /* listening among the voices: it goes */
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, radio.hz, RADIO_USB), TXG_OK);
    CHECK_EQ(asks, 1);
    hell_tx_stop();
    gen_tx_poll();
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_FSKHELL, 1, 1), 0);
    tx_guard_operator();
    tx_guard_set_class(TXG_CLASS_TECH);
    radio.hz = 28120000u;
    test_split_hz = 28350000u;          /* ... and the other way round: refused at once, nothing armed */
    CHECK_EQ(hell_tx_send("CQ", HELL_FSK, 980, radio.hz, RADIO_USB), TXG_CLASS);
    CHECK_EQ(asks, 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_FSKHELL), 0);
    test_split_hz = 0;
}

int main(void)
{
#ifdef HELL_FAKE_LIB
    printf("modulator: the test's stand-in (no host build of shackbox-modes)\n");
#else
    printf("modulator: shackbox-modes' own (its host build)\n");
#endif
    pairs();
    refusals();
    others_kept();
    rules();
    tones();
    ending();
    split();
    return check_done("test_hell_tx");
}
