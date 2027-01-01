/* rtty_tx: RTTY transmit (app/rtty_tx.c) on the shared path (app/gen_tx.c)
 * on the PC: the refusals (Transmit OFF first, before anything is kept,
 * armed or asked; the bench lock; no touch; the radio not ready, stock's
 * DSP program included), the one way it asks (gen_tx: radio_tx_ask,
 * TXG_SRC_RTTY), the tones it makes (mark and space where the page says,
 * below the dial in LSB), how long a line takes, and how the transmission
 * ends: the text out, RTTY_TX_ASK_S + 1 at the latest, Transmit turned
 * OFF, the page closing, a refusal (the ask withdrawn). With the host
 * build of shackbox-modes (SBX_MODES_HOST_LIB) its own transmitter;
 * without, a stand-in (RTTY_FAKE_LIB) for all but the tones' check. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "FreeRTOS.h"
#include "radio.h"
#include "tx_guard.h"
#include "modes.h"
#include "shackbox_rtty.h"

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
    radio_want_tx = seconds;            /* as radio.c's: until the radio task takes it */
}

int radio_tx_audio_source(int src) { (void)src; return -1; }       /* compiled off */
int radio_tx_audio_feed(const int16_t *s, int n) { (void)s; (void)n; return -1; }
int play_ahead_ms(void) { return 0; }

#ifdef RTTY_FAKE_LIB
/* the stand-in: a character's 7.5 bits on mark, at 45.45 bd */
static struct {
    int queued, sent, on, cfg_ok;
    long left;
    int mark;
} fl;

int sbx_rtty_tx_config(int baud_code, int mark_hz, int shift_hz, int reverse)
{
    fl.cfg_ok = baud_code >= 0 && baud_code <= 3 && mark_hz >= 0 && mark_hz <= 3900 && shift_hz >= 20 &&
                shift_hz <= 1000;
    fl.mark = mark_hz;
    return fl.cfg_ok ? 0 : -1;
}

int sbx_rtty_tx_send(const char *text)
{
    int n = 0;

    while (text[n])
        n++;
    fl.queued += n;
    return n;
}

int sbx_rtty_tx_queued(void) { return fl.queued; }
void sbx_rtty_tx_keep_open(int on) { (void)on; }

void sbx_rtty_tx_start(void)
{
    fl.on = 1;
    fl.left = (long)fl.queued * 7 * 24000 / 45 + (long)fl.queued * 24000 / 90;
}

int sbx_rtty_tx_sample(int16_t mic, int16_t *out3)
{
    (void)mic;
    for (int k = 0; k < 3; k++)
        out3[k] = (int16_t)(fl.mark * 32768 / 4000);
    if (fl.left <= 0) {
        fl.queued = 0;
        return 0;
    }
    fl.left -= 3;
    return 1;
}

void sbx_rtty_tx_stop(void) { fl.left = 0, fl.queued = 0; }
#endif

#include "tx_at_dial.h"
#include "../app/gen_tx.c"
#include "../app/rtty_tx.c"

#define HZ_14 14080000u

/* everything idle, Transmit ON, RTTY unlocked (the console's, for the
 * bench), the panel touched just now */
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
    CHECK_EQ(gen_tx_unlock(GEN_TX_RTTY, 1, 1), 0);
}

/* radio.c's part: the ask taken (keyed, or refused), a stop taken */
static void radio_takes(int keys)
{
    if (radio_want_tx > 0 && keys)
        radio_tx.on = 1;
    if (radio_want_tx == 0)
        radio_tx.on = 0;
    radio_want_tx = -1;
}

/* #109 A8: the page's check (rtty_tx_mode_ok, asked before the
 * page takes a line) is the sender's: the radio modes it keys in are
 * the mode's own (USB, LSB), the radio's RTTY mode refused with TXG_NO_MODE,
 * nothing armed or asked */
static void page_modes(void)
{
    for (int m = 0; m < RADIO_MODES; m++)
        CHECK_EQ(rtty_tx_mode_ok(m), (rtty_mode.modes >> m) & 1);
    CHECK_EQ(rtty_tx_mode_ok(RADIO_USB), 1);
    CHECK_EQ(rtty_tx_mode_ok(RADIO_LSB), 1);
    CHECK_EQ(rtty_tx_mode_ok(RADIO_RTTY), 0);
    CHECK_EQ(rtty_tx_mode_ok(RADIO_RTTYR), 0);   /* RTTY-R: receive only, never transmits */
    reset();
    CHECK_EQ(gen_tx_unlock(GEN_TX_RTTY, 1, 1), 0);
    tx_guard_operator();
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_RTTY), TXG_NO_MODE);
    CHECK_EQ(gen_tx_armed(GEN_TX_RTTY), 0);
    /* and in RTTY-R the page refuses the same way, nothing armed or asked */
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_RTTYR), TXG_NO_MODE);
    CHECK_EQ(gen_tx_armed(GEN_TX_RTTY), 0);
    CHECK_EQ(asks, 0);
}

/* #109 A4: a send the radio cannot make (not ready, out of the band
 * plan) is refused before arming, so the BBS's AUTO and the timed APRS
 * beacon stay armed */
static void others_kept(void)
{
    static const int kinds[] = { GEN_TX_BBS, GEN_TX_TBEACON };

    for (unsigned i = 0; i < 2; i++) {
        reset();
        CHECK_EQ(gen_tx_unlock(GEN_TX_RTTY, 1, 1), 0);
        CHECK_EQ(gen_tx_unlock(kinds[i], 1, 1), 0);
        tx_guard_operator();
        CHECK_EQ(gen_tx_arm(kinds[i]), TXG_OK);
        dsp_from_sd = 0;
        CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_USB), GEN_TX_NOT_READY);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        dsp_from_sd = 1;
        CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, 14400000u, RADIO_USB), TXG_OUT_OF_BAND);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        CHECK_EQ(gen_tx_armed(GEN_TX_RTTY), 0);
        CHECK_EQ(asks, 0);
    }
}

/* Refused, and why, nothing asked for, kept or armed */
static void refusals(void)
{
    reset();
    tx_guard_set_enabled(0);
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_USB), TXG_TX_OFF);
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_CW), TXG_TX_OFF);     /* OFF first */
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, 50300000u, RADIO_USB), TXG_TX_OFF);
    gen_tx_unlock(GEN_TX_RTTY, 0, 1);
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_USB), TXG_TX_OFF);    /* OFF first, though locked */
    tx_guard_set_enabled(1);
    /* the bench switch: GEN_TX_BENCH_RTTY 0 */
    CHECK_EQ(GEN_TX_BENCH_RTTY, 0);
    CHECK_EQ(rtty_tx_locked(), 1);
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(gen_tx_unlock(GEN_TX_RTTY, 1, 1), 0);
    CHECK_EQ(rtty_tx_locked(), 0);
    /* no hand on the panel just now (console-injected input is not one) */
    tx_guard_clock(GEN_TX_PRESS_MS + 1);
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_USB), TXG_NO_OPERATOR);
    tx_guard_operator();
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_CW), TXG_NO_MODE);
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_FM), TXG_NO_MODE);
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, 50300000u, RADIO_USB), TXG_OUT_OF_BAND);
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, RTTY_TX_HF_TOP, RADIO_LSB), TXG_OUT_OF_BAND);
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, 14400000u, RADIO_USB), TXG_OUT_OF_BAND);  /* the band plan */
    CHECK_EQ(rtty_tx_send("", 0, 2125, 170, 0, HZ_14, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(rtty_tx_send(0, 0, 2125, 170, 0, HZ_14, RADIO_USB), TXG_LOCKED);
    {
        char longer[RTTY_TX_TEXT + 1];

        memset(longer, 'E', RTTY_TX_TEXT);
        longer[RTTY_TX_TEXT] = 0;
        CHECK_EQ(rtty_tx_send(longer, 0, 2125, 170, 0, HZ_14, RADIO_USB), TXG_LOCKED);
        longer[RTTY_TX_TEXT - 1] = 0;
        CHECK_EQ(rtty_tx_send(longer + 1, 9, 2125, 170, 0, HZ_14, RADIO_USB), TXG_LOCKED);  /* no such baud */
        CHECK_EQ(rtty_tx_send(longer + 1, 0, 4000, 170, 0, HZ_14, RADIO_USB), TXG_LOCKED); /* the library's limits */
        CHECK_EQ(rtty_tx_send(longer + 1, 0, 2125, 10, 0, HZ_14, RADIO_USB), TXG_LOCKED);
    }
    radio_tx_digital = 1;               /* the modulator someone else's */
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_USB), GEN_TX_BUSY);
    radio_tx_digital = 0;
    radio_tx.on = 1;                    /* the PTT, say */
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_USB), GEN_TX_BUSY);
    radio_tx.on = 0;
    /* stock's DSP program running (from flash): it has no digital
       modulator, so keyed it would send the microphone's USB */
    dsp_from_sd = 0;
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_USB), GEN_TX_NOT_READY);
    dsp_from_sd = 1;
    radio_hold = 1;                     /* an FPGA on trial: the radio task held */
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_USB), GEN_TX_NOT_READY);
    radio_hold = 0;
    radio.rx = 0;                       /* starting */
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_USB), GEN_TX_NOT_READY);
    radio.rx = 1;
    CHECK_EQ(asks, 0);
    CHECK_EQ(radio_tx_digital, 0);
    CHECK(gen_tx_voc_mode() == 0);
    CHECK_EQ(rtty_tx_on_air(), 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_RTTY), 0);
    /* asked: once, RTTY's own, the digital modulator; not twice */
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_USB), TXG_OK);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_RTTY);
    CHECK_EQ(asked_s, RTTY_TX_ASK_S);
    CHECK_EQ(radio_tx_digital, 1);
    CHECK(gen_tx_now() == &rtty_mode);
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_USB), GEN_TX_BUSY);
    CHECK_EQ(asks, 1);
    sbx_rtty_tx_stop();
}

/* RTTY's rules in tx_guard: automatic, a key-down limit within the
 * request's 30 s, tries and an hourly budget */
static void rules(void)
{
    static const uint8_t table[8] = { 0x10, 0x20, 0x40, 0x60, 0x90, 0xB0, 0xE0, 0xF0 };
    const struct tx_guard_rule *r = &tx_guard_rules[TXG_SRC_RTTY];

    CHECK(TXG_SRC_AUTOMATIC(TXG_SRC_RTTY));
    CHECK(r->key_s > RTTY_TX_ASK_S && r->key_s <= RTTY_TX_ASK_S + 1);
    CHECK(RTTY_TX_ASK_S <= tx_guard_ask_max(TXG_SRC_RTTY));
    CHECK(r->per_hour > 0);
    tx_guard_init();
    CHECK_EQ(tx_guard_ceiling(), 100);  /* the default, 100 % (Bruce, 2026-12-24) */
    CHECK(tx_guard_drive_target(table, 300, -1) <= tx_guard_drive_of(table, 100));
    CHECK_EQ(tx_guard_set_max_power(1), 0);
    CHECK_EQ(tx_guard_ceiling(), 1);    /* the operator's 1 %: as every mode, the drive */
    CHECK(tx_guard_drive_target(table, 100, -1) <= tx_guard_drive_of(table, 1));
}

/* The voc task's part, as voc_cmd.c runs it: gen_tx's mode while keyed,
 * tx_start, then samples until the transmitter says it is done. The
 * frequencies (Hz) kept in a histogram; the samples sent returned. */
static long hist[8001];

static long run_out(int lsb)
{
    const struct dv_mode *m;
    int16_t out[LINK_TX_PER];
    long n = 0;

    radio_takes(1);                     /* keyed */
    gen_tx_poll();
    m = gen_tx_voc_mode();
    memset(hist, 0, sizeof hist);
    CHECK(m != 0);
    if (!m)
        return 0;
    m->tx_start();
    while (n < 24000L * 40) {
        int r = m->tx_sample(0, out);

        for (int k = 0; k < LINK_TX_PER; k++) {
            int hz = (int)((long)out[k] * 4000 / 32768);

            if (lsb)
                CHECK(out[k] <= 0);
            if (hz >= -4000 && hz <= 4000)
                hist[hz + 4000]++;
        }
        n += LINK_TX_PER;
        if (!r)
            break;
    }
    return n;
}

/* the share of samples within 3 Hz of @hz */
static double near(int hz)
{
    long in = 0, all = 0;

    for (int k = 0; k <= 8000; k++) {
        all += hist[k];
        if (abs(k - 4000 - hz) <= 3)
            in += hist[k];
    }
    return all ? (double)in / (double)all : 0.0;
}

static void tones(int mode, int reverse)
{
    int lsb = mode == RADIO_LSB, sign = lsb ? -1 : 1;
    const char *text = "RYRYRY CQ CQ DE TEST";
    long n;
    double s_ms, want_ms = (double)(strlen(text) + 2) * 7.5 * 22.0;   /* the line and CR LF */

    /* a line refused before the voc task ran it: not sent with the next */
    reset();
    CHECK_EQ(rtty_tx_send("RYRYRYRYRYRYRYRYRYRYRYRYRYRYRYRY", 0, 2125, 170, reverse, HZ_14, mode), TXG_OK);
    host_rtos_ticks += GEN_TX_REFUSED_MS + 1;
    radio_takes(0);                     /* radio.c refused it */
    gen_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_REFUSED);
    rtty_tx_poll();
    CHECK_EQ(rtty_tx_on_air(), 0);
    reset();
    CHECK_EQ(rtty_tx_send(text, 0, 2125, 170, reverse, HZ_14, mode), TXG_OK);
    n = run_out(lsb);
    s_ms = (double)n / 24.0;
    printf("%s%s, 45.45 bd: %.0f ms for %d characters (%.0f ms at 7.5 bits each)", lsb ? "LSB" : "USB",
           reverse ? " reversed" : "", s_ms, (int)strlen(text) + 2, want_ms);
    CHECK(s_ms >= want_ms * 0.9);
    CHECK(s_ms <= want_ms * 1.1);       /* this line alone */
    CHECK(s_ms < RTTY_TX_ASK_S * 1000.0);
#ifndef RTTY_FAKE_LIB
    {
        double m = near(sign * 2125), s = near(sign * (reverse ? 2125 - 170 : 2295));

        printf("; mark %.0f %%, space %.0f %% of the samples within 3 Hz\n", 100 * m, 100 * s);
        CHECK(m > 0.2 && s > 0.2);
        CHECK(m + s > 0.95);            /* nothing much anywhere else */
    }
#else
    printf("\n");
    CHECK(near(sign * 2125) > 0.95);
#endif
    sbx_rtty_tx_stop();
}

/* keyed, as radio.c and the voc task go: the line asked for, on the air */
static void keyed(void)
{
    reset();
    host_rtos_ticks = 1000;
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_USB), TXG_OK);
    radio_takes(1);
    host_rtos_ticks += 100;
    gen_tx_poll();
    CHECK_EQ(gen_tx_state(), GEN_TX_ON);
}

/* how it ends, as radio.c and the voc task go */
static void ending(void)
{
    /* the text out: the voc task lets go of the hold, gen_tx ends it */
    keyed();
    radio_tx_hold = 1;
    host_rtos_ticks += 1000;
    gen_tx_poll();
    rtty_tx_poll();
    CHECK_EQ(radio_want_tx, -1);        /* sending: nothing asked of radio.c */
    CHECK_EQ(rtty_tx_on_air(), 1);
    radio_tx_hold = 0;
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);         /* out: ended */
    radio_takes(0);
    gen_tx_poll();
    rtty_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
    CHECK_EQ(rtty_tx_on_air(), 0);
    CHECK_EQ(radio_tx_digital, 0);
    CHECK(gen_tx_voc_mode() == 0);
    CHECK_EQ(gen_tx_armed(GEN_TX_RTTY), 0);     /* one OK, one line */
    CHECK_EQ(asks, 1);
    sbx_rtty_tx_stop();
    /* never let go by the voc task: ended at RTTY_TX_ASK_S + 1 */
    keyed();
    radio_tx_hold = 1;
    host_rtos_ticks += RTTY_TX_ASK_S * 1000;
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, -1);
    host_rtos_ticks += 1001;
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    rtty_tx_poll();
    CHECK_EQ(radio_tx_digital, 0);
    CHECK_EQ(rtty_tx_on_air(), 0);
    sbx_rtty_tx_stop();
    /* Transmit turned OFF while sending: ended at once */
    keyed();
    radio_tx_hold = 1;
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, -1);
    tx_guard_set_enabled(0);
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    rtty_tx_poll();
    CHECK_EQ(rtty_tx_on_air(), 0);
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    tx_guard_set_enabled(1);
    sbx_rtty_tx_stop();
    /* refused by radio.c (tx_guard): never on, given up after GEN_TX_REFUSED_MS */
    reset();
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_USB), TXG_OK);
    host_rtos_ticks += 400;
    gen_tx_poll();
    rtty_tx_poll();
    CHECK_EQ(rtty_tx_on_air(), 1);
    host_rtos_ticks += GEN_TX_REFUSED_MS - 400 + 1;
    gen_tx_poll();
    rtty_tx_poll();
    CHECK_EQ(rtty_tx_on_air(), 0);
    CHECK_EQ(radio_tx_digital, 0);
    /* the ask never taken (the radio task held: an FPGA on trial) is
       withdrawn, so it can not key the radio later without the modulator
       (the microphone's SSB for 30 s) */
    CHECK(radio_want_tx <= 0);
    radio_want_tx = -1;
    tx_guard_operator();
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_USB), TXG_OK);    /* free again */
    /* the page closed while sending: ended at gen_tx's next poll, the
       modulator given back */
    radio_takes(1);
    gen_tx_poll();
    rtty_tx_stop();
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    CHECK_EQ(radio_tx_digital, 0);
    CHECK(gen_tx_voc_mode() == 0);
    /* the page's poll not run since (closed): the next line still goes */
    tx_guard_operator();
    CHECK_EQ(rtty_tx_send("CQ", 0, 2125, 170, 0, HZ_14, RADIO_USB), TXG_OK);
    CHECK_EQ(asks, 3);
    radio_want_tx = 30;
    memset(&g, 0, sizeof g);
    memset(&t, 0, sizeof t);
    rtty_tx_stop();                     /* not ours: left alone */
    CHECK_EQ(radio_want_tx, 30);
    sbx_rtty_tx_stop();
}

int main(void)
{
#ifdef RTTY_FAKE_LIB
    printf("transmitter: the test's stand-in (no host build of shackbox-modes)\n");
#else
    printf("transmitter: shackbox-modes' own (its host build)\n");
#endif
    refusals();
    others_kept();
    page_modes();
    rules();
    tones(RADIO_USB, 0);
    tones(RADIO_LSB, 0);
    tones(RADIO_USB, 1);
    ending();
    return check_done("test_rtty_tx");
}
