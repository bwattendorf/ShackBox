/* psk_tx: the PSK31/63 TX line (app/psk_tx.c) on the shared path's AUDIO
 * carrier (app/gen_tx.c) on the PC: every refusal (Transmit OFF first,
 * the line's own checks, the bench lock, no touch, the radio mode, the
 * ARM's sound compiled off) with nothing asked and the modulator's queue
 * dropped; one OK = one line (asked once, 30 s, TXG_SRC_PSK; disarmed
 * after); the page closing stops it. With the host build of
 * shackbox-modes (SBX_MODES_HOST_LIB) its own modulator: the signal's
 * energy at the page's carrier, and the longest 48-character line of
 * PSK31 out (lead, reversals, text, tail) well inside the 30 s radio.c
 * gives; without, a stand-in (PSK_FAKE_LIB) for the rest. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "FreeRTOS.h"
#include "radio.h"
#include "tx_guard.h"
#include "modes.h"
#include "shackbox_psk.h"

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

#ifdef PSK_FAKE_LIB
static long fk_left;
static int fk_queued;
int sbx_psk_tx_config(int mode, int rate_hz, int freq_hz, int level)
{
    (void)rate_hz; (void)freq_hz; (void)level;
    return mode == SBX_PSK31 || mode == SBX_PSK63 ? 0 : -1;
}
int sbx_psk_tx_send(const char *text) { fk_queued += (int)strlen(text); return fk_queued; }
int sbx_psk_tx_queued(void) { return fk_queued; }
void sbx_psk_tx_start(void) { fk_left = 12000L * 3 + fk_queued * 12000L / 4; }
void sbx_psk_tx_finish(void) {}
void sbx_psk_tx_stop(void) { fk_left = 0; fk_queued = 0; }
int sbx_psk_tx_active(void) { return fk_left > 0; }
int sbx_psk_tx_audio(int16_t *out, int n)
{
    int k = 0;

    for (; k < n && fk_left > 0; k++, fk_left--)
        out[k] = (int16_t)(10000 * sin(2 * M_PI * 1000 * (double)fk_left / 12000));
    if (fk_left <= 0)
        fk_queued = 0;
    return k;
}
#endif

#include "tx_at_dial.h"
#include "../app/gen_tx.c"
#include "../app/psk_tx.c"

#define HZ_20 14070000u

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
    sbx_psk_tx_stop();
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

static void unlock_psk(void)
{
    CHECK_EQ(gen_tx_unlock(GEN_TX_PSK, 1, 1), 0);
    tx_guard_operator();                /* the OK: a touch just now */
}

/* nothing asked, nothing armed, nothing left in the modulator */
static void nothing_left(void)
{
    CHECK_EQ(asks, 0);
    CHECK_EQ(radio_want_tx, -1);
    CHECK(!gen_tx_armed(GEN_TX_PSK));
    CHECK(!psk_tx_on_air());
    CHECK(gen_tx_now() == 0);
    CHECK_EQ(sbx_psk_tx_active(), 0);
}

static void refusals(void)
{
    char long_line[PSK_TX_TEXT + 1];

    /* Transmit OFF: first, even before the line's own checks */
    reset();
    unlock_psk();
    audio_enabled = 1;
    tx_guard_set_enabled(0);
    CHECK_EQ(psk_tx_send("", 9, 0, HZ_20, RADIO_USB), TXG_TX_OFF);
    CHECK_EQ(psk_tx_send("CQ", SBX_PSK31, 1000, HZ_20, RADIO_USB), TXG_TX_OFF);
    nothing_left();

    /* the line: empty, too long, a bad mode or carrier */
    reset();
    unlock_psk();
    audio_enabled = 1;
    memset(long_line, 'A', sizeof long_line);
    long_line[PSK_TX_TEXT] = 0;
    CHECK_EQ(psk_tx_send("", SBX_PSK31, 1000, HZ_20, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(psk_tx_send(0, SBX_PSK31, 1000, HZ_20, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(psk_tx_send(long_line, SBX_PSK31, 1000, HZ_20, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(psk_tx_send("CQ", 2, 1000, HZ_20, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(psk_tx_send("CQ", SBX_PSK31, 150, HZ_20, RADIO_USB), TXG_LOCKED);
    CHECK_EQ(psk_tx_send("CQ", SBX_PSK31, 3100, HZ_20, RADIO_USB), TXG_LOCKED);
    nothing_left();

    /* the bench lock (GEN_TX_BENCH_PSK 0): nothing until unlocked */
    reset();
    audio_enabled = 1;
    CHECK_EQ(GEN_TX_BENCH_PSK, 0);
    CHECK_EQ(psk_tx_send("CQ", SBX_PSK31, 1000, HZ_20, RADIO_USB), TXG_LOCKED);
    nothing_left();

    /* no touch on the panel just now */
    reset();
    unlock_psk();
    audio_enabled = 1;
    tx_guard_clock(GEN_TX_PRESS_MS + 1000);
    CHECK_EQ(psk_tx_send("CQ", SBX_PSK31, 1000, HZ_20, RADIO_USB), TXG_NO_OPERATOR);
    nothing_left();

    /* FM and CW: no */
    reset();
    unlock_psk();
    audio_enabled = 1;
    CHECK_EQ(psk_tx_send("CQ", SBX_PSK31, 1000, 145500000u, RADIO_FM), TXG_NO_MODE);
    nothing_left();
    reset();
    unlock_psk();
    audio_enabled = 1;
    CHECK_EQ(psk_tx_send("CQ", SBX_PSK31, 1000, HZ_20, RADIO_CW), TXG_NO_MODE);
    nothing_left();

    /* as the firmware is built: the ARM's sound compiled off */
    reset();
    unlock_psk();
    CHECK_EQ(psk_tx_send("CQ CQ", SBX_PSK31, 1000, HZ_20, RADIO_USB), GEN_TX_NO_SOUND);
    nothing_left();
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_AUTO);
}

/* #109 A4: a line that cannot be sent leaves another mode armed: the
 * BBS's AUTO and the timed APRS beacon stay armed when PSK is refused
 * for the sound compiled off (TX_AUDIO_ARM_ENABLED 0), the radio's mode
 * or no touch */
static void others_kept(void)
{
    static const int kinds[] = { GEN_TX_BBS, GEN_TX_TBEACON };

    for (unsigned i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        reset();
        unlock_psk();
        CHECK_EQ(gen_tx_unlock(kinds[i], 1, 1), 0);
        tx_guard_operator();
        CHECK_EQ(gen_tx_arm(kinds[i]), TXG_OK);
        CHECK_EQ(psk_tx_send("CQ CQ", SBX_PSK31, 1000, HZ_20, RADIO_USB), GEN_TX_NO_SOUND);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        nothing_left();
        audio_enabled = 1;
        CHECK_EQ(psk_tx_send("CQ", SBX_PSK31, 1000, 145500000u, RADIO_FM), TXG_NO_MODE);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        tx_guard_clock(GEN_TX_PRESS_MS + 1000);
        CHECK_EQ(psk_tx_send("CQ", SBX_PSK31, 1000, HZ_20, RADIO_USB), TXG_NO_OPERATOR);
        CHECK_EQ(gen_tx_armed(kinds[i]), 1);
        nothing_left();
        /* one that can go: PSK armed, the other disarmed, as before */
        tx_guard_operator();
        CHECK_EQ(psk_tx_send("CQ", SBX_PSK31, 1000, HZ_20, RADIO_USB), TXG_OK);
        CHECK_EQ(gen_tx_armed(kinds[i]), 0);
        CHECK_EQ(asks, 1);
        psk_tx_stop();
        gen_tx_poll();
    }
}

/* #284: SPLIT on, a Technician on 10 m: what counts is where the line goes
 * out, not the dial. Data is allowed to 28.300 MHz, and above it is voice */
static void split(void)
{
    reset();
    unlock_psk();
    audio_enabled = 1;
    tx_guard_set_class(TXG_CLASS_TECH);
    radio.hz = 28350000u;
    test_split_hz = 28120000u;          /* listening among the voices: it goes */
    CHECK_EQ(psk_tx_send("CQ", SBX_PSK31, 1000, radio.hz, RADIO_USB), TXG_OK);
    CHECK_EQ(asks, 1);
    psk_tx_stop();
    gen_tx_poll();
    reset();
    unlock_psk();
    audio_enabled = 1;
    tx_guard_set_class(TXG_CLASS_TECH);
    radio.hz = 28120000u;
    test_split_hz = 28350000u;          /* ... and the other way round: refused at once, nothing armed */
    CHECK_EQ(psk_tx_send("CQ", SBX_PSK31, 1000, radio.hz, RADIO_USB), TXG_CLASS);
    nothing_left();
    test_split_hz = 0;
}

/* 60 m in Canada's plan (#299): the line goes out where the whole of it is
 * inside, its tone at 300..2700 Hz; refused at once otherwise, nothing armed.
 * On 20 m the same tones are as they were */
static void sixty(void)
{
    static const struct { uint32_t hz; int tone, want; } t[] = {
        { 5357000u, 1000, TXG_OK }, { 5357000u, 300, TXG_OK }, { 5357000u, 2700, TXG_OK },
        { 5357000u, 299, TXG_OUT_OF_BAND }, { 5357000u, 2701, TXG_OUT_OF_BAND }, { 5357000u, 3000, TXG_OUT_OF_BAND },
        { 5363670u, 2700, TXG_OK }, { 5363680u, 1000, TXG_OUT_OF_BAND }, { 5340000u, 1000, TXG_OUT_OF_BAND },
        { HZ_20, 3000, TXG_OK }, { HZ_20, 200, TXG_OK },
    };

    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        reset();
        tx_guard_set_enabled(0);
        CHECK_EQ(tx_guard_set_region(TXG_REGION_CA, 1), 0);
        tx_guard_set_enabled(1);
        tx_guard_set_ssb_edges(300, 2700);
        unlock_psk();
        audio_enabled = 1;
        radio.hz = t[i].hz;
        CHECK_EQ(psk_tx_send("CQ", SBX_PSK31, t[i].tone, t[i].hz, RADIO_USB), t[i].want);
        CHECK_EQ(asks, t[i].want == TXG_OK);
        if (t[i].want != TXG_OK) {
            nothing_left();
            continue;
        }
        psk_tx_stop();
        gen_tx_poll();
    }
    reset();
}

/* one OK, one line: to its end with radio.c played by the test */
static long run_line(const char *text, int m, int hz, int radio_mode, long *on_ms)
{
    long i;

    reset();
    unlock_psk();
    audio_enabled = 1;
    radio.mode = radio_mode;
    CHECK_EQ(psk_tx_send(text, m, hz, HZ_20, radio_mode), TXG_OK);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_s, PSK_TX_ASK_S);
    CHECK_EQ(asked_src, TXG_SRC_PSK);
    CHECK(psk_tx_on_air());
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_ARM);
    /* a second OK while it sends: refused, the first goes on */
    CHECK_EQ(psk_tx_send("NO", m, hz, HZ_20, radio_mode), GEN_TX_BUSY);
    CHECK_EQ(asks, 1);
    radio_takes(1);
    for (i = 0; i < 4000 && gen_tx_state() != GEN_TX_ENDING; i++) {
        host_rtos_ticks += 10;
        gen_tx_poll();
        psk_tx_poll();
        ahead_ms = ahead_ms > 10 ? ahead_ms - 10 : 0;
    }
    *on_ms = i * 10;
    CHECK_EQ(gen_tx_state(), GEN_TX_ENDING);
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    psk_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_DONE);
    CHECK(!psk_tx_on_air());
    CHECK(!gen_tx_armed(GEN_TX_PSK));   /* one OK, one line */
    CHECK_EQ(audio_src, RADIO_TX_AUDIO_AUTO);
    CHECK_EQ(asks, 1);
    for (i = 0; i < 300; i++) {         /* nothing more by itself */
        host_rtos_ticks += 10;
        gen_tx_poll();
        psk_tx_poll();
    }
    CHECK_EQ(asks, 1);
    return fed;
}

/* the level of @hz in fed_buf[a..b) (48 kHz), Goertzel, as an rms */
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
    long n, on_ms, lead;

    n = run_line("CQ CQ DE K1ABC K1ABC PSE K", SBX_PSK31, 1000, RADIO_USB, &on_ms);
    for (lead = 0; lead < n && fed_buf[lead] == 0; lead++)
        ;
    CHECK(lead >= PSK_TX_LEAD_MS * 48 - 48);
    CHECK(on_ms < (PSK_TX_ASK_S - 2) * 1000L);
    printf("PSK31: %ld samples (%.2f s), lead %.0f ms\n", n, n / 48000.0, lead / 48.0);
#ifndef PSK_FAKE_LIB
    /* the reversals at the start: their energy at 1000 +- 15.6 Hz, none
     * 500 Hz away; the level about PSK_TX_LEVEL's */
    {
        long a = lead + 48000L / 2, b = a + 48000L / 2;
        double at = level_at(a, b, 1000 - 15.625) + level_at(a, b, 1000 + 15.625);
        double off = level_at(a, b, 1500) + level_at(a, b, 500);

        printf("PSK31 reversals: %.0f at the carrier, %.1f 500 Hz off\n", at, off);
        CHECK(at > PSK_TX_LEVEL / 4);
        CHECK(off < at / 300);          /* 50 dB down */
        for (long i = 0; i < n; i++)
            if (abs(fed_buf[i]) > PSK_TX_LEVEL + 800) {
                CHECK(abs(fed_buf[i]) <= PSK_TX_LEVEL + 800);
                break;
            }
    }
#endif
    /* LSB too, and PSK63 */
    run_line("TEST", SBX_PSK63, 1500, RADIO_LSB, &on_ms);
    CHECK(on_ms < 10000);
}

#ifndef PSK_FAKE_LIB
/* The longest line there is: 48 of the printable character with the
 * longest Varicode, and the line end, in PSK31, from the first lead
 * sample to the last tail sample: inside the 30 s radio.c gives with
 * room for the T/R and the SHARC's fade */
static void longest_line(void)
{
    char line[PSK_TX_TEXT];
    int16_t b[600];
    long worst = 0;
    int worst_c = 0;

    for (int c = ' '; c < 127; c++) {
        long n = 0;
        int k;

        memset(line, c, PSK_TX_TEXT - 1);
        line[PSK_TX_TEXT - 1] = 0;
        CHECK_EQ(sbx_psk_tx_config(SBX_PSK31, GEN_TX_RATE, 1000, PSK_TX_LEVEL), 0);
        sbx_psk_tx_send(line);
        sbx_psk_tx_send("\n");
        sbx_psk_tx_start();
        sbx_psk_tx_finish();
        do {
            k = sbx_psk_tx_audio(b, 600);
            n += k;
        } while (k == 600 && n < 12000L * 60);
        sbx_psk_tx_stop();
        if (n > worst) {
            worst = n;
            worst_c = c;
        }
    }
    worst += (long)(PSK_TX_LEAD_MS + PSK_TX_TAIL_MS) * 12;
    printf("PSK31: the longest line (48 x '%c') %.2f s\n", worst_c, worst / 12000.0);
    CHECK(worst < 12000L * (PSK_TX_ASK_S - 3));
}
#endif

/* the page closed while it sends: stopped at the next poll */
static void page_closed(void)
{
    reset();
    unlock_psk();
    audio_enabled = 1;
    CHECK_EQ(psk_tx_send("CQ CQ CQ", SBX_PSK31, 1000, HZ_20, RADIO_USB), TXG_OK);
    radio_takes(1);
    host_rtos_ticks += 10;
    gen_tx_poll();
    psk_tx_stop();
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    psk_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
    CHECK(!psk_tx_on_air());
    CHECK_EQ(asks, 1);

    /* the page closed and the transmission over before psk_tx_poll ran
     * again (the page polls it, and it is gone): not still "sending", and
     * the next OK (the page open again) is taken */
    reset();
    unlock_psk();
    audio_enabled = 1;
    CHECK_EQ(psk_tx_send("CQ CQ CQ", SBX_PSK31, 1000, HZ_20, RADIO_USB), TXG_OK);
    radio_takes(1);
    host_rtos_ticks += 10;
    gen_tx_poll();
    psk_tx_stop();                      /* the page closed: no psk_tx_poll after this */
    gen_tx_poll();
    radio_takes(0);
    gen_tx_poll();
    CHECK(gen_tx_now() == 0);
    CHECK(!psk_tx_on_air());
    tx_guard_clock(10000);              /* past TXG_SRC_PSK's gap */
    tx_guard_operator();
    CHECK_EQ(psk_tx_send("TEST", SBX_PSK31, 1000, HZ_20, RADIO_USB), TXG_OK);
    CHECK_EQ(asks, 2);

    /* Transmit OFF while it sends: stopped too */
    reset();
    unlock_psk();
    audio_enabled = 1;
    CHECK_EQ(psk_tx_send("CQ CQ CQ", SBX_PSK31, 1000, HZ_20, RADIO_USB), TXG_OK);
    radio_takes(1);
    tx_guard_set_enabled(0);
    gen_tx_poll();
    CHECK_EQ(radio_want_tx, 0);
    radio_takes(0);
    gen_tx_poll();
    psk_tx_poll();
    CHECK_EQ(gen_tx_result(), GEN_TX_STOPPED);
}

int main(void)
{
    refusals();
    others_kept();
    split();
    sixty();
    one_line();
#ifndef PSK_FAKE_LIB
    longest_line();
#endif
    page_closed();
    return check_done("test_psk_tx");
}
