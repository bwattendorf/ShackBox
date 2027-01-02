/* Where a program's transmission goes, asked before it (app/gen_tx.c
 * gen_tx_check and gen_tx_start, issue #284): with SPLIT, dTX or DUP on,
 * the transmit frequency is judged, not the dial, as radio.c tx_poll's
 * key-up judges it. Here with the real txfreq.c, duplex.c, radio_band.c and
 * tx_guard.c; radio.c's part (radio_tx_freq and tx_poll's checks of the
 * place, in their order) is played below. tools/test_tx_paths.py holds
 * radio_tx_freq() to radio.c's text; key_up() is a copy by hand, to be
 * kept the same as tx_poll's checks.
 *
 * Over every mode on gen_tx, every plan and licence class, dials and
 * transmit frequencies at and around the edges of the plans, of the classes
 * and of the US segments: a check that says yes where it said no before is
 * one the key-up says yes to as well; one that says no, the key-up refuses
 * too. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "FreeRTOS.h"
#include "duplex.h"
#include "modes.h"
#include "radio.h"
#include "radio_band.h"
#include "tx_guard.h"
#include "txfreq.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd = 1;
int remote_local(void) { return 1; }
int same_text(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}
static int asks;
void radio_tx_ask(int seconds, int src) { (void)src; asks++; radio_want_tx = seconds; }
int radio_tx_audio_source(int src) { (void)src; return 0; }
int radio_tx_audio_feed(const int16_t *s, int n) { (void)s; return n; }
int play_ahead_ms(void) { return 0; }

#include "../app/gen_tx.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

/* ---- radio.c, played: radio_tx_freq as it is, then tx_poll's checks of a
 * key-up asked for by @src */
int radio_tx_freq(int src, uint32_t *hz, struct duplex_tx *dup)
{
    struct duplex_tx own;
    struct duplex_tx *d = dup ? dup : &own;

    duplex_plan(src, radio.mode, radio.hz, radio.hz, d);
    if (txfreq_split() && txfreq_src_ok(src)) {
        d->tx_hz = radio.hz;
        d->dir = DUP_SIMPLEX;
        d->offset = 0;
        d->from_auto = 0;
        d->ok = 1;
    }
    return txfreq_plan(src, radio.mode, radio.hz, d->tx_hz, radio.rit, hz);
}

static int key_up(int src, int digital)
{
    struct duplex_tx dtx;
    uint32_t tx;
    int txf = radio_tx_freq(src, &tx, &dtx), tx_mode = txfreq_tx_mode(radio.mode, radio.hz, tx);

    if (txf != TXF_OK)
        return TXG_TX_FREQ;
    if (!radio_tx_path_at(tx))
        return TXG_OUT_OF_BAND;
    if (dtx.dir != DUP_SIMPLEX &&
        (!dtx.ok || radio_band_of(tx) != radio.band || tx_guard_freq(tx, radio.mode, digital) != TXG_OK))
        return TXG_OUT_OF_BAND;
    return tx_guard_may_key(src, tx, tx_mode, digital);
}

/* ---- the modes on gen_tx, as the pages and the apps have them */
static int a_freq(int16_t mic, int16_t *out) { (void)mic; (void)out; return 0; }
static int a_audio(int16_t *out, int n) { (void)out; (void)n; return 0; }
static int a_live(void) { return 1; }
#define B(m) (1u << RADIO_##m)
#define F .carrier = GEN_TX_FREQ, .freq = a_freq
#define A .carrier = GEN_TX_AUDIO, .audio = a_audio
#define P .carrier = GEN_TX_PC, .live = a_live
static const struct gen_tx_mode on_gen_tx[] = {
    { .name = "FT8", .kind = GEN_TX_FT8, .src = TXG_SRC_FT8, F, .modes = B(USB), .ask_s = 15 },
    { .name = "FT4", .kind = GEN_TX_FT4, .src = TXG_SRC_FT4, F, .modes = B(USB), .ask_s = 8 },
    { .name = "JT65", .kind = GEN_TX_JT65, .src = TXG_SRC_JT65, F, .modes = B(USB), .ask_s = 50 },
    { .name = "JT9", .kind = GEN_TX_JT9, .src = TXG_SRC_JT9, F, .modes = B(USB), .ask_s = 52 },
    { .name = "JS8", .kind = GEN_TX_JS8, .src = TXG_SRC_JS8, F, .modes = B(USB), .ask_s = 30 },
    { .name = "WSPR", .kind = GEN_TX_WSPR, .src = TXG_SRC_WSPR, F, .modes = B(USB), .ask_s = 116 },
    { .name = "RTTY", .kind = GEN_TX_RTTY, .src = TXG_SRC_RTTY, F, .modes = B(USB) | B(LSB), .ask_s = 30 },
    { .name = "FSK Hell", .kind = GEN_TX_FSKHELL, .src = TXG_SRC_HELL, F, .modes = B(USB) | B(LSB), .ask_s = 30 },
    { .name = "Olivia", .kind = GEN_TX_OLIVIA, .src = TXG_SRC_OLIVIA, F, .modes = B(USB), .ask_s = 40 },
    { .name = "SSTV", .kind = GEN_TX_SSTV, .src = TXG_SRC_SSTV, F, .modes = B(USB), .ask_s = 120 },
    { .name = "DTMF", .kind = GEN_TX_DTMF, .src = TXG_SRC_DTMF, F, .modes = B(FM), .ask_s = 30 },
    { .name = "PSK", .kind = GEN_TX_PSK, .src = TXG_SRC_PSK, A, .modes = B(USB) | B(LSB), .ask_s = 30 },
    { .name = "Feld Hell", .kind = GEN_TX_FELD, .src = TXG_SRC_FELD, A, .modes = B(USB) | B(LSB), .ask_s = 30 },
    { .name = "voice memory", .kind = GEN_TX_VMEM, .src = TXG_SRC_VMEM, A,
      .modes = B(USB) | B(LSB) | B(AM) | B(FM), .ask_s = 30 },
    { .name = "ARDOP", .kind = GEN_TX_ARDOP, .src = TXG_SRC_ARDOP, A, .modes = B(USB) | B(LSB), .ask_s = 30 },
    { .name = "PC TX", .kind = GEN_TX_USBAUDIO, .src = TXG_SRC_USBAUDIO, P, .modes = B(USB) | B(LSB), .ask_s = 30 },
    { .name = "APRS", .kind = GEN_TX_APRS, .src = TXG_SRC_BEACON, F, .modes = B(FM), .ask_s = 5 },
    { .name = "packet", .kind = GEN_TX_BBS, .src = TXG_SRC_BBS, F, .modes = B(FM), .ask_s = 10 },
};
#define N_ON (int)(sizeof on_gen_tx / sizeof on_gen_tx[0])

/* a fresh start in @plan (TXG_REGION_*) with @cls: Transmit ON, nothing
 * held, a hand on the radio, nothing sent yet */
static void fresh(int plan, int cls)
{
    tx_guard_init();
    if (plan == TXG_REGION_JP)
        tx_guard_set_radio_jp();
    else
        tx_guard_set_region(plan, 1);
    tx_guard_set_class(cls);
    tx_guard_set_enabled(1);
    tx_guard_set_max_power(100);
    tx_guard_ptt(0);
    for (int i = 0; i < TXG_KEY_OPEN_POLLS; i++)
        tx_guard_key(0);
    tx_guard_operator();
    tx_guard_clock(0);
}

static void dial(uint32_t hz, int mode)
{
    radio.hz = hz;
    radio.mode = mode;
    radio.band = radio_band_of(hz);
    radio.rx = 1;
}

/* gen_tx_start @m from rest, and back to rest: its answer */
static int start(const struct gen_tx_mode *m)
{
    int why, was = asks;

    memset((void *)armed, 0, sizeof armed);
    armed[m->kind] = 1;
    why = gen_tx_start(m, radio.hz, radio.mode);
    CHECK_EQ(asks - was, why == TXG_OK);
    memset(&g, 0, sizeof g);
    armed[m->kind] = 0;
    radio_tx_digital = 0;
    radio_want_tx = -1;
    return why;
}

/* the answer before #284: the dial judged */
static int on_dial(const struct gen_tx_mode *m)
{
    int dig = m->carrier == GEN_TX_FREQ, why = tx_guard_freq_src(m->src, radio.hz, radio.mode, dig);

    return why != TXG_OK ? why : tx_guard_seg_why(m->src, radio.hz, radio.mode, dig);
}

static const struct gen_tx_mode *mode_named(const char *name)
{
    for (int i = 0; i < N_ON; i++)
        if (same_text(on_gen_tx[i].name, name))
            return &on_gen_tx[i];
    return 0;
}

/* ---- the report's two: a Technician, 10 m */
static void the_bug(void)
{
    static const char *const pages[] = { "PSK", "Feld Hell", "FSK Hell", "RTTY", "FT8", "Olivia" };

    for (unsigned i = 0; i < sizeof pages / sizeof pages[0]; i++) {
        const struct gen_tx_mode *m = mode_named(pages[i]);

        fresh(TXG_REGION_US, TXG_CLASS_TECH);
        txfreq_set_split(1);
        /* data on the dial's side only: nothing would go out, and it says so before arming */
        dial(MHZ(28.120), RADIO_USB);
        txfreq_set_split_hz(MHZ(28.350));
        CHECK_EQ(gen_tx_check(m, radio.hz, radio.mode), TXG_CLASS);
        CHECK_EQ(start(m), TXG_CLASS);
        CHECK_EQ(key_up(m->src, m->carrier == GEN_TX_FREQ), TXG_CLASS);
        /* listening among the voices, sending data where a Technician may */
        dial(MHZ(28.350), RADIO_USB);
        txfreq_set_split_hz(MHZ(28.120));
        CHECK_EQ(gen_tx_check(m, radio.hz, radio.mode), TXG_OK);
        CHECK_EQ(start(m), TXG_OK);
        CHECK_EQ(key_up(m->src, m->carrier == GEN_TX_FREQ), TXG_OK);
        /* SPLIT off: the dial */
        txfreq_set_split(0);
        CHECK_EQ(gen_tx_check(m, radio.hz, radio.mode), TXG_CLASS);
        dial(MHZ(28.120), RADIO_USB);
        CHECK_EQ(gen_tx_check(m, radio.hz, radio.mode), TXG_OK);
        /* dTX over the class's edge, 28.300 */
        dial(MHZ(28.294), RADIO_USB);
        txfreq_set_dtx(1);
        radio.rit = 9990;
        CHECK_EQ(gen_tx_check(m, radio.hz, radio.mode), TXG_CLASS);
        CHECK_EQ(start(m), TXG_CLASS);
        txfreq_set_dtx(0);
        CHECK_EQ(gen_tx_check(m, radio.hz, radio.mode), TXG_OK);
        radio.rit = 0;
    }
    /* no frequency to be had: said so, as the key-up */
    fresh(TXG_REGION_US, TXG_CLASS_NONE);
    txfreq_init();
    dial(MHZ(14.070), RADIO_USB);
    txfreq_set_split(1);
    CHECK_EQ(gen_tx_check(mode_named("PSK"), radio.hz, radio.mode), TXG_TX_FREQ);       /* not set */
    txfreq_set_split_hz(MHZ(7.070));
    CHECK_EQ(gen_tx_check(mode_named("PSK"), radio.hz, radio.mode), TXG_TX_FREQ);       /* another band */
    CHECK_EQ(start(mode_named("PSK")), TXG_TX_FREQ);
    CHECK_EQ(key_up(TXG_SRC_PSK, 0), TXG_TX_FREQ);
    /* WSPR never uses SPLIT: on the dial */
    dial(MHZ(14.0956), RADIO_USB);
    CHECK_EQ(gen_tx_check(mode_named("WSPR"), radio.hz, radio.mode), TXG_OK);
    /* a voice memory through a repeater: its input out of the plan */
    txfreq_set_split(0);
    dial(MHZ(147.990), RADIO_FM);
    duplex_set(DUP_PLUS);
    CHECK_EQ(gen_tx_check(mode_named("voice memory"), radio.hz, radio.mode), TXG_OUT_OF_BAND);
    duplex_set(DUP_MINUS);
    CHECK_EQ(gen_tx_check(mode_named("voice memory"), radio.hz, radio.mode), TXG_OK);
    duplex_clear();
}

/* ---- everywhere */
static const double at[] = {            /* MHz, by band, rising */
    1.799, 1.800, 1.803, 1.809, 1.9, 1.997, 2.0,
    3.499, 3.500, 3.503, 3.528, 3.597, 3.601, 3.650, 3.703, 3.797, 3.803, 3.997, 4.0,
    7.0, 7.003, 7.028, 7.1, 7.122, 7.126, 7.175, 7.197, 7.203, 7.297, 7.3,
    10.099, 10.103, 10.147, 10.15,
    14.0, 14.003, 14.028, 14.147, 14.151, 14.178, 14.2, 14.228, 14.347, 14.35,
    18.068, 18.071, 18.107, 18.111, 18.165, 18.168,
    21.0, 21.003, 21.028, 21.197, 21.201, 21.228, 21.278, 21.447, 21.45,
    24.89, 24.893, 24.927, 24.931, 24.987, 24.99,
    27.999, 28.003, 28.120, 28.297, 28.3, 28.303, 28.350, 28.497, 28.503, 29.6, 29.697, 29.7,
    50.0, 50.003, 50.05, 50.097, 50.103, 50.3, 51.999, 52.01, 53.997,
    70.2, 70.3,
    143.99, 144.003, 144.05, 144.103, 144.39, 145.0, 145.92, 146.01, 147.4, 147.99, 148.0,
    222.5,
    429.99, 430.01, 432.1, 435.5, 439.99, 440.01, 442.5, 449.99,
};
#define N_AT (int)(sizeof at / sizeof at[0])

static long looked, new_yes, new_no, own_no, wrong;

static void tell(const struct gen_tx_mode *m, int was, int now, int key)
{
    if (wrong++ < 12)
        printf("%s, mode %d, %s plan, class %d, dial %lu, split %d %lu, dTX %d %d, DUP %d: on the dial \"%s\", now \"%s\", the key-up \"%s\"\n",
               m->name, radio.mode, tx_guard_region_name(tx_guard_region()), tx_guard_class(), (unsigned long)radio.hz,
               txfreq_split(), (unsigned long)txfreq_split_hz(), txfreq_dtx(), radio.rit, duplex_get(),
               gen_tx_why_text(was), gen_tx_why_text(now), gen_tx_why_text(key));
}

static void one(const struct gen_tx_mode *m, int plan, int cls)
{
    int dig = m->carrier == GEN_TX_FREQ, was = on_dial(m), now = gen_tx_check(m, radio.hz, radio.mode), key;

    if (start(m) != now)
        tell(m, was, now, -1);
    key = key_up(m->src, dig);
    looked++;
    if (was != TXG_OK && now == TXG_OK) {
        new_yes++;
        if (key != TXG_OK)
            tell(m, was, now, key);
    }
    if (was == TXG_OK && now != TXG_OK)
        new_no++;
    if (now != TXG_OK && key == TXG_OK)
        tell(m, was, now, key);         /* a legal transmission refused */
    if (now == TXG_OK && key != TXG_OK) {
        /* only an unattended source's own rules (where it may answer by itself), and only on the dial */
        own_no++;
        if (was != TXG_OK || txfreq_src_ok(m->src))
            tell(m, was, now, key);
    }
    if (key == TXG_OK)
        fresh(plan, cls);               /* as if it had not been granted: the next is the first again */
}

static void everywhere(void)
{
    static const int plans[] = { TXG_REGION_US, TXG_REGION_CA, TXG_REGION_UK, TXG_REGION_EU, TXG_REGION_NARROW, TXG_REGION_JP };
    static const int dtx[] = { 0, 3000, -3000, 9990, -9990 };

    for (unsigned p = 0; p < sizeof plans / sizeof plans[0]; p++)
        for (int cls = 0; cls < (plans[p] == TXG_REGION_US ? TXG_CLASS_N : 1); cls++)
            for (int i = 0; i < N_ON; i++)
                for (int mode = 0; mode < 16; mode++) {
                    const struct gen_tx_mode *m = &on_gen_tx[i];

                    if (!(m->modes & 1u << mode))
                        continue;
                    fresh(plans[p], cls);
                    txfreq_init();
                    radio.rit = 0;
                    for (int d = 0; d < N_AT; d++) {
                        dial(MHZ(at[d]), mode);
                        for (int k = d - 11 < 0 ? 0 : d - 11; k < N_AT && k < d + 12; k++) {    /* SPLIT, its own band and the next */
                            txfreq_set_split(1);
                            txfreq_set_split_hz(MHZ(at[k]));
                            one(m, plans[p], cls);
                            if (k % 4)
                                continue;
                            txfreq_set_dtx(1);          /* ... and dTX on it */
                            radio.rit = d & 1 ? 3000 : -3000;
                            one(m, plans[p], cls);
                            txfreq_set_dtx(0);
                        }
                        txfreq_set_split(0);
                        for (unsigned x = 0; x < sizeof dtx / sizeof dtx[0]; x++) {
                            radio.rit = dtx[x];
                            txfreq_set_dtx(1);
                            one(m, plans[p], cls);
                            txfreq_set_dtx(0);          /* RIT alone: the receiver's only */
                            one(m, plans[p], cls);
                        }
                        radio.rit = 0;
                        if (mode == RADIO_FM)
                            for (int dir = DUP_MINUS; dir <= DUP_PLUS; dir++) {
                                duplex_set(dir);
                                one(m, plans[p], cls);
                                duplex_clear();
                            }
                        /* a satellite's pair: the other band, the same and the other sideband */
                        if (at[d] >= 144.0) {
                            txfreq_set_xband(TXF_XB_ON);
                            txfreq_set_split(1);
                            for (int s = 0; s < 3; s++) {
                                txfreq_set_split_mode(s == 0 ? -1 : s == 1 ? RADIO_LSB : RADIO_USB);
                                for (int k = 0; k < N_AT; k++)
                                    if (at[k] >= 144.0 && (at[k] > 400) != (at[d] > 400)) {
                                        txfreq_set_split_hz(MHZ(at[k]));
                                        one(m, plans[p], cls);
                                    }
                            }
                            txfreq_init();
                        }
                    }
                }
    printf("looked at %ld: %ld now yes (the key-up yes to all), %ld now no, %ld refused by an unattended source's own rules\n",
           looked, new_yes, new_no, own_no);
    CHECK_EQ(wrong, 0);
    CHECK(new_yes > 1000);
    CHECK(new_no > 1000);
}

int main(void)
{
    memset((void *)unlocked, 1, sizeof unlocked);       /* the locks are not what is looked at */
    host_rtos_ticks = 1000;
    the_bug();
    everywhere();
    return check_done("test_gen_tx_split");
}
