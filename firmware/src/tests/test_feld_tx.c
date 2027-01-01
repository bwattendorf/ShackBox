/* feld_tx: the Feld Hell TX line (app/feld_tx.c) on the shared path's
 * AUDIO carrier (app/gen_tx.c) on the PC: every refusal (Transmit OFF
 * first, the line's own checks, the bench lock, no touch, the radio mode,
 * the ARM's sound compiled off) with nothing asked and the transmitter's
 * queue dropped; one OK = one line (asked once, 30 s, TXG_SRC_FELD;
 * disarmed after); the page closing and Transmit OFF stop it. With the
 * host build of shackbox-modes (SBX_MODES_HOST_LIB) its own transmitter:
 * the keyed tone at the page's tone, nothing a few kHz away (the 24 to
 * 12 kHz pairing folds nothing in), the peak at FELD_TX_LEVEL, and the
 * longest 48-character line well inside the 30 s radio.c gives; without
 * it, a stand-in (FELD_FAKE_LIB) for the rest. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "FreeRTOS.h"
#include "radio.h"
#include "tx_guard.h"
#include "modes.h"
#include "shackbox_hell.h"
#include "feld_tx.h"                    /* FELD_TX_LIB_PEAK, for the stand-in */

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
    radio_want_tx = seconds;
}

/* the ARM's sound: refused unless the test turns it on (as
 * TX_AUDIO_ARM_ENABLED 0 does in the firmware) */
static int audio_enabled, audio_src = RADIO_TX_AUDIO_AUTO;
static long fed;
static int ahead_ms;
#define FED_MAX (48000L * 32)
static int16_t fed_buf[FED_MAX];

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
    for (int i = 0; i < n; i++)
        if (fed + i < FED_MAX)
            fed_buf[fed + i] = s[i];
    fed += n;
    ahead_ms += n / 48;
    return n;
}

int play_ahead_ms(void) { return ahead_ms; }

#ifdef FELD_FAKE_LIB
/* a stand-in: 0.4 s of 980 Hz a character, at the library's peak */
static long fk_left;
static int fk_queued, fk_running;
int sbx_hell_tx_config(int tone_hz) { return fk_running || tone_hz < 300 || tone_hz > 3000 ? -1 : 0; }
int sbx_hell_tx_send(const char *text) { int n = (int)strlen(text); fk_queued += n; return n; }
int sbx_hell_tx_queued(void) { return fk_queued; }
void sbx_hell_tx_start(void) { fk_running = 1; fk_left = 24000L * 2 / 5 * fk_queued + 800; }
void sbx_hell_tx_stop(void) { fk_left = 0; fk_queued = 0; fk_running = 0; }
int sbx_hell_tx_audio(int16_t *out, int n)
{
    int k = 0;

    for (; k < n && fk_left > 0; k++, fk_left--)
        out[k] = (int16_t)(FELD_TX_LIB_PEAK * sin(2 * M_PI * 980 * (double)fk_left / 24000));
    if (fk_left <= 0)
        fk_queued = fk_running = 0;
    return k;
}
#endif

#include "tx_at_dial.h"
#include "../app/gen_tx.c"
#include "../app/feld_tx.c"

#define HZ_20 14063000u                 /* 20 m, where Feld Hell is heard */

static void radio_takes(int keys)
{
    if (radio_want_tx > 0 && keys)
        radio_tx.on = 1;
    if (radio_want_tx == 0)
        radio_tx.on = 0;
    radio_want_tx = -1;
}

static void reset(void)
{
    sbx_hell_tx_stop();
    memset(&g, 0, sizeof g);
    memset(&radio_tx, 0, sizeof radio_tx);
    memset((void *)unlocked, 0, sizeof unlocked);
    memset((void *)armed, 0, sizeof armed);
    sending = 0;
    radio_want_tx = -1;
    radio_tx_hold = radio_tx_end = radio_tx_digital = 0;
    radio_hold = radio_held = radio_want_dsp_flash = 0;
    radio.rx = 1;
    radio.hz = HZ_20;
    radio.mode = RADIO_USB;
    dsp_from_sd = 1;
    asks = 0;
    asked_src = -1;
    audio_enabled = 0;
    audio_src = RADIO_TX_AUDIO_AUTO;
    fed = 0;
    ahead_ms = 0;
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    tx_guard_clock(0);
}

static void unlock_feld(void)
{
    CHECK_EQ(gen_tx_unlock(GEN_TX_FELD, 1, 1), 0);
    tx_guard_operator();                /* the OK: a touch just now */
}

/* nothing asked, nothing armed, nothing left in the transmitter */
static void nothing_left(void)
{
    CHECK_EQ(asks, 0);
    CHECK_EQ(radio_want_tx, -1);
    CHECK(!gen_tx_armed(GEN_TX_FELD));
    CHECK(!feld_tx_on_air());
    CHECK(gen_tx_now() == 0);
    CHECK_EQ(sbx_hell_tx_queued(), 0);
}

/* #109 A4: a send the radio cannot make (not ready, out of the band
 * plan, the sound compiled off) is refused before arming, so the BBS's AUTO and the timed APRS
 * beacon stay armed */
static void others_kept(void)
{
    static const int kinds[] = { GEN_TX_BBS, GEN_TX_TBEACON };

    for (unsigned i = 0; i < 2; i++) {
        reset();
        CHECK_EQ(gen_tx_unlock(GEN_TX_FELD, 1, 1), 0);
        CHECK_EQ(gen_tx_unlock(kinds[i], 1, 1), 0);
        tx_guard_operator();
        CHECK_EQ(gen_tx_arm(kinds[i]), TXG_OK);
        audio_enabled = 1;
        dsp_from_sd = 0;
        CHECK_EQ(feld_tx_send("CQ", 980, HZ_20, RADIO_USB), GEN_TX_NOT_READY);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        dsp_from_sd = 1;
        CHECK_EQ(feld_tx_send("CQ", 980, 14400000u, RADIO_USB), TXG_OUT_OF_BAND);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        audio_enabled = 0;
        CHECK_EQ(feld_tx_send("CQ", 980, HZ_20, RADIO_USB), GEN_TX_NO_SOUND);    /* compiled off */
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        CHECK_EQ(gen_tx_armed(GEN_TX_FELD), 0);
        CHECK_EQ(asks, 0);
    }
}

static void refusals(void)
{
    char long_line[FELD_TX_TEXT + 1];

    /* Transmit OFF: first, even before the line's own checks */
    reset();
    unlock_feld();
    audio_enabled = 1;
    tx_guard_set_enabled(0);
    CHECK_EQ(feld_tx_send("", 9, HZ_20, RADIO_USB), TXG_TX_OFF);
    CHECK_EQ(feld_tx_send("CQ", 980, HZ_20, RADIO_USB), TXG_TX_OFF);
    nothing_left();

    /* the line: empty, too long, the tone out of the library's range */
    reset();
    unlock_feld();
    audio_enabled = 1;
    memset(long_line, 'A', sizeof long_line);
    long_line[FELD_TX_TEXT] = 0;
    CHECK_EQ(feld_tx_send("", 980, HZ_20, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(feld_tx_send(0, 980, HZ_20, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(feld_tx_send(long_line, 980, HZ_20, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(feld_tx_send("CQ", FELD_TX_TONE_MIN - 1, HZ_20, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(feld_tx_send("CQ", FELD_TX_TONE_MAX + 1, HZ_20, RADIO_USB), TXG_LOCKED);
    nothing_left();

    /* the bench lock (GEN_TX_BENCH_FELD 0): nothing until unlocked */
    reset();
    audio_enabled = 1;
    CHECK_EQ(GEN_TX_BENCH_FELD, 0);
    CHECK(feld_tx_locked());
    CHECK_EQ(feld_tx_send("CQ", 980, HZ_20, RADIO_USB), TXG_LOCKED);
    nothing_left();

    /* no touch on the panel just now */
    reset();
    unlock_feld();
    audio_enabled = 1;
    tx_guard_clock(GEN_TX_PRESS_MS + 1000);
    CHECK_EQ(feld_tx_send("CQ", 980, HZ_20, RADIO_USB), TXG_NO_OPERATOR);
    nothing_left();

    /* FM, AM and CW: no */
    reset();
    unlock_feld();
    audio_enabled = 1;
    CHECK_EQ(feld_tx_send("CQ", 980, 145500000u, RADIO_FM), TXG_NO_MODE);
    nothing_left();
    reset();
    unlock_feld();
    audio_enabled = 1;
    CHECK_EQ(feld_tx_send("CQ", 980, HZ_20, RADIO_AM), TXG_NO_MODE);
    CHECK_EQ(feld_tx_send("CQ", 980, HZ_20, RADIO_CW), TXG_NO_MODE);
    nothing_left();

    /* outside the band plan: 14.400 MHz */
    reset();
    unlock_feld();
    audio_enabled = 1;
    CHECK_EQ(feld_tx_send("CQ", 980, 14400000u, RADIO_USB), TXG_OUT_OF_BAND);
    nothing_left();

    /* something else on the air: refused, the other left alone */
    reset();
    unlock_feld();
    audio_enabled = 1;
    radio_tx.on = 1;
    CHECK_EQ(feld_tx_send("CQ", 980, HZ_20, RADIO_USB), GEN_TX_BUSY);
    nothing_left();

    /* as the firmware is built: the ARM's sound compiled off */
    reset();
    unlock_feld();
    CHECK_EQ(feld_tx_send("CQ CQ", 980, HZ_20, RADIO_USB), GEN_TX_NO_SOUND);
    nothing_left();
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_AUTO);
}

/* one OK, one line: to its end with radio.c played by the test */
static long run_line(const char *text, int tone, int radio_mode, long *on_ms)
{
    long i;

    reset();
    unlock_feld();
    audio_enabled = 1;
    radio.mode = radio_mode;
    CHECK_EQ(feld_tx_send(text, tone, HZ_20, radio_mode), TXG_OK);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_s, FELD_TX_ASK_S);
    CHECK_EQ(asked_src, TXG_SRC_FELD);
    CHECK(feld_tx_on_air());
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_ARM);
    /* a second OK while it sends: refused, the first goes on */
    CHECK_EQ(feld_tx_send("NO", tone, HZ_20, radio_mode), GEN_TX_BUSY);
    CHECK_EQ(asks, 1);
    radio_takes(1);
    for (i = 0; i < 4000 && gen_tx_state() != GEN_TX_ENDING; i++) {
        host_rtos_ticks += 10;
        gen_tx_poll();
        feld_tx_poll();
        ahead_ms = ahead_ms > 10 ? ahead_ms - 10 : 0;
    }
    *on_ms = i * 10;
    CHECK_EQ(gen_tx_state(), GEN_TX_ENDING);
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    feld_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
    CHECK(!feld_tx_on_air());
    CHECK(!gen_tx_armed(GEN_TX_FELD));  /* one OK, one line */
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_AUTO);
    CHECK_EQ(asks, 1);
    for (i = 0; i < 300; i++) {         /* nothing more by itself */
        host_rtos_ticks += 10;
        gen_tx_poll();
        feld_tx_poll();
    }
    CHECK_EQ(asks, 1);
    return fed;
}

/* the level of @hz in fed_buf[a..b) (48 kHz), Goertzel, as an amplitude */
static double level_at(long a, long b, double hz)
{
    double w = 2 * M_PI * hz / 48000, c = 2 * cos(w), s1 = 0, s2 = 0;

    for (long i = a; i < b; i++) {
        double s0 = fed_buf[i] + c * s1 - s2;

        s2 = s1;
        s1 = s0;
    }
    return sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) / (double)(b - a) * 2;
}

static void one_line(void)
{
    long n, on_ms, lead, peak = 0;

    n = run_line("CQ CQ DE K1ABC K1ABC K", 980, RADIO_USB, &on_ms);
    for (lead = 0; lead < n && fed_buf[lead] == 0; lead++)
        ;
    CHECK(lead >= FELD_TX_LEAD_MS * 48 - 48);
    CHECK(on_ms < (FELD_TX_ASK_S - 2) * 1000L);
    for (long i = 0; i < n; i++)
        if (abs(fed_buf[i]) > peak)
            peak = abs(fed_buf[i]);
    printf("Feld Hell: %ld samples (%.2f s), lead %.0f ms, peak %ld\n", n, n / 48000.0, lead / 48.0, peak);
    CHECK(peak <= FELD_TX_LEVEL + 600);
    CHECK(peak >= FELD_TX_LEVEL * 8 / 10);
#ifndef FELD_FAKE_LIB
    /* the keyed tone: its energy at 980 Hz; 2 kHz and more away, and at
     * the 24 to 12 kHz pairing's fold (12000 - 980), 50 dB down */
    {
        long a = lead, b = n;
        double at = level_at(a, b, 980), far = 0;
        static const double off[] = { 3000, 4000, 5000, 11020, 13020 };

        for (int k = 0; k < (int)(sizeof off / sizeof off[0]); k++) {
            double l = level_at(a, b, off[k]);

            if (l > far)
                far = l;
        }
        printf("Feld Hell: %.0f at 980 Hz, %.2f at most 2 kHz and more away (%.1f dB)\n", at, far,
               20 * log10(far / at));
        CHECK(at > FELD_TX_LEVEL / 20);
        CHECK(far < at / 316);          /* 50 dB down */
    }
#endif
    /* LSB too, and another tone */
    run_line("TEST", 1500, RADIO_LSB, &on_ms);
    CHECK(on_ms < 10000);
}

#ifndef FELD_FAKE_LIB
/* The longest line there is: 48 of each printable character, from the
 * first lead sample to the last tail sample: inside the 30 s radio.c
 * gives with room for the T/R and the SHARC's fade */
static void longest_line(void)
{
    char line[FELD_TX_TEXT];
    int16_t b[600];
    long worst = 0;
    int worst_c = 0;

    for (int c = ' '; c < 127; c++) {
        long n = 0;
        int k;

        memset(line, c, FELD_TX_TEXT - 1);
        line[FELD_TX_TEXT - 1] = 0;
        sbx_hell_tx_stop();
        CHECK_EQ(sbx_hell_tx_config(980), 0);
        sbx_hell_tx_send(line);
        sbx_hell_tx_start();
        do {
            k = audio(b, 300);
            n += k;
        } while (k == 300 && n < 12000L * 60);
        sbx_hell_tx_stop();
        if (n > worst) {
            worst = n;
            worst_c = c;
        }
    }
    worst += (long)(FELD_TX_LEAD_MS + FELD_TX_TAIL_MS) * 12;
    printf("Feld Hell: the longest line (48 x '%c') %.2f s\n", worst_c, worst / 12000.0);
    CHECK(worst > 12000L * 15);         /* 2.5 characters a second: about 19 s */
    CHECK(worst < 12000L * (FELD_TX_ASK_S - 3));
}
#endif

/* the page closed while it sends: stopped at the next poll; Transmit OFF
 * too */
static void stopped(void)
{
    reset();
    unlock_feld();
    audio_enabled = 1;
    CHECK_EQ(feld_tx_send("CQ CQ CQ", 980, HZ_20, RADIO_USB), TXG_OK);
    radio_takes(1);
    host_rtos_ticks += 10;
    gen_tx_poll();
    feld_tx_stop();
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    feld_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    CHECK(!feld_tx_on_air());
    CHECK_EQ(asks, 1);

    reset();
    unlock_feld();
    audio_enabled = 1;
    CHECK_EQ(feld_tx_send("CQ CQ CQ", 980, HZ_20, RADIO_USB), TXG_OK);
    radio_takes(1);
    tx_guard_set_enabled(0);
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    feld_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    CHECK(!feld_tx_on_air());
}

/* #284: SPLIT on, a Technician on 10 m: what counts is where the line goes
 * out, not the dial. Data is allowed to 28.300 MHz, and above it is voice */
static void split(void)
{
    reset();
    unlock_feld();
    audio_enabled = 1;
    tx_guard_set_class(TXG_CLASS_TECH);
    radio.hz = 28350000u;
    test_split_hz = 28120000u;          /* listening among the voices: it goes */
    CHECK_EQ(feld_tx_send("CQ", 980, radio.hz, RADIO_USB), TXG_OK);
    CHECK_EQ(asks, 1);
    feld_tx_stop();
    gen_tx_poll();
    reset();
    unlock_feld();
    audio_enabled = 1;
    tx_guard_set_class(TXG_CLASS_TECH);
    radio.hz = 28120000u;
    test_split_hz = 28350000u;          /* ... and the other way round: refused at once, nothing armed */
    CHECK_EQ(feld_tx_send("CQ", 980, radio.hz, RADIO_USB), TXG_CLASS);
    nothing_left();
    test_split_hz = 0;
}

int main(void)
{
    refusals();
    others_kept();
    one_line();
#ifndef FELD_FAKE_LIB
    longest_line();
#endif
    stopped();
    split();
    return check_done("test_feld_tx");
}
