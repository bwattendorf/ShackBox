/* tone_dsp: FM's tone squelch on the SHARC (src/dsp/tonesq.c, the 5C
 * word) on the host in float32, through the SHARC's own transmitter
 * (tx.c's FM, tx_frame) and receiver (nfm.c's discriminator, rx_nfm).
 *
 * Transmit: every one of the 50 CTCSS tones comes out of tx_frame at its
 * frequency (to 0.1 Hz) and the deviation asked (600 Hz FM, 350 Hz FM-N,
 * a set one; within 10 %), phase continuous; none on the ARM's sound (the
 * data modes), in a digital voice mode, or with the word saying none;
 * the 1750 Hz burst at its frequency and 3.5 kHz; DCS's stream read back.
 *
 * Receive: each of the 50 tones at 600 Hz deviation under a 1 kHz voice
 * tone at 3 kHz deviation, in noise (carrier to noise in 15 kHz from 25
 * down to 6 dB), found, and never another tone; 100.0 Hz never read as
 * 97.4 or 103.5; a tone half-way between two, the voice alone, a 300 Hz
 * voice tone and the noise alone never read as any tone; DCS 023 found
 * from our own transmitter's stream, and 047 inverted (the same stream),
 * not 025; the noise never a DCS code.
 *
 * The DCS words against the published code construction: the codes the
 * WAVECOM table pairs (normal / inverted: 023 / 047, 025 / 244 ...) are
 * the same 23-bit stream turned, as the construction in tonesq.c (12
 * data bits, the 100 marker, Golay 0xC75) must give; every word a
 * codeword (syndrome 0), minimum distance 7. */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include "../dsp/filt.c"
#include "../dsp/txlim.c"
#include "../dsp/txsrc.c"
#include "../dsp/cwkey.c"
#include "../dsp/fmath.c"
#include "../dsp/txeq.c"
#include "../dsp/tx.c"
#include "../dsp/tonesq.h"

/* tx.c's seams to armlink.c (the digital voice modes) */
void link_tx_start(void) {}
int link_tx_on;
float link_tx(float mic) { return 0.0f; }
float link_tx_audio(float mic) { return 0.0f; }

extern const struct rx_machine rx_nfm;  /* nfm.c, its own unit (Makefile) */

#define FSD 48000.0
#define SETTLE 9600                     /* 200 ms: the ramp and the filters */

static unsigned long long seed = 88172645463325252ull;

static double uni(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return ((seed >> 11) + 0.5) / 9007199254740992.0;
}

static double gauss(void)
{
    double a = uni(), b = uni();

    return sqrt(-2.0 * log(a)) * cos(2.0 * M_PI * b);
}

static int word_ctcss(int dhz, int rx)
{
    return (int)(0x5C000000u | TSQ_TX_CTCSS << 22 | (rx ? TSQ_RX_CTCSS : 0) | (unsigned)dhz);
}

static int word_dcs(int code, int inv, int rx, int tx)
{
    return (int)(0x5C000000u | (tx ? TSQ_TX_DCS << 22 : 0) | (rx ? TSQ_RX_DCS : 0) |
                 (inv ? 1u << 9 : 0) | (unsigned)code);
}

/* ------------------------------------------------------------ transmit */

static float tx_last_i, tx_last_q;

/* the transmitter's frequency (Hz from the carrier) for its next sample:
 * the true baseband is si - j sq (tx.c sends the conjugate) */
static double tx_freq(int mode, float mic)
{
    float si, sq;
    double d;

    tx_frame(1, mode, mic, &si, &sq);
    /* angle of z[n] conj(z[n-1]), z = si - j sq */
    d = atan2((double)(-sq) * tx_last_i - (double)si * (-tx_last_q),
              (double)si * tx_last_i + (double)sq * tx_last_q);
    tx_last_i = si;
    tx_last_q = sq;
    return d * FSD / (2.0 * M_PI);
}

/* end a transmission: the ramp down, so the next starts afresh */
static void tx_end(void)
{
    float si, sq;
    int n;

    for (n = 0; n < 1000; n++)
        tx_frame(0, RX_FM, 0.0f, &si, &sq);
    tx_last_i = 1.0f;
    tx_last_q = 0.0f;
}

/* @secs of a transmission in @mode with silence on the microphone: the
 * frequency's zero crossings (interpolated) give its tone's frequency
 * into *hz, its RMS times sqrt 2 the peak deviation into *dev; also the
 * largest jump between two samples (a phase break shows as one) */
static void tx_measure(int mode, double secs, double *hz, double *dev, double *jump)
{
    int n, total = (int)(secs * FSD), crossings = 0;
    double prev = 0.0, first_t = 0.0, last_t = 0.0, sum2 = 0.0, f;

    *jump = 0.0;
    for (n = 0; n < SETTLE + total; n++) {
        f = tx_freq(mode, 0.0f);
        if (n < SETTLE) {
            prev = f;
            continue;
        }
        sum2 += f * f;
        if (fabs(f - prev) > *jump)
            *jump = fabs(f - prev);
        if (prev < 0.0 && f >= 0.0) {       /* upward: the time between the samples */
            double t = (n - 1) + (-prev) / (f - prev);

            if (crossings == 0)
                first_t = t;
            last_t = t;
            crossings++;
        }
        prev = f;
    }
    *hz = crossings > 1 ? (crossings - 1) * FSD / (last_t - first_t) : 0.0;
    *dev = sqrt(2.0 * sum2 / total);
    tx_end();
}

static void test_tx(void)
{
    double hz, dev, jump, worst_hz = 0.0, worst_dev = 0.0;
    int t;

    tx_end();
    /* all 50 tones, FM: 600 Hz deviation by default */
    for (t = 0; t < TSQ_CTCSS_N; t++) {
        double want = tsq_ctcss_dhz[t] / 10.0;

        tsq_word(word_ctcss(tsq_ctcss_dhz[t], 0));
        tx_measure(RX_FM, 2.0, &hz, &dev, &jump);
        if (fabs(hz - want) > worst_hz)
            worst_hz = fabs(hz - want);
        if (fabs(dev - 600.0) > worst_dev)
            worst_dev = fabs(dev - 600.0);
        CHECK(fabs(hz - want) < 0.1);
        CHECK(fabs(dev - 600.0) < 60.0);
        /* phase continuous: no sample moves more than the sine's own
         * steepest step (2 pi f dev / 48000) allows, with margin */
        CHECK(jump < 2.0 * M_PI * want * 600.0 / FSD * 1.5 + 1.0);
    }
    printf("tx CTCSS, 50 tones: worst frequency error %.4f Hz, worst deviation error %.1f Hz of 600\n",
           worst_hz, worst_dev);
    /* FM-N: 350 Hz */
    tsq_word(word_ctcss(1000, 0));
    tx_measure(RX_FMN, 2.0, &hz, &dev, &jump);
    printf("tx CTCSS 100.0 Hz FM-N: %.3f Hz, %.1f Hz deviation\n", hz, dev);
    CHECK(fabs(hz - 100.0) < 0.1);
    CHECK(fabs(dev - 350.0) < 35.0);
    /* a set deviation: 30 x 25 Hz = 750 Hz */
    tsq_word(word_ctcss(885, 0) | 30 << 12);
    tx_measure(RX_FM, 2.0, &hz, &dev, &jump);
    printf("tx CTCSS 88.5 Hz at a set 750 Hz: %.3f Hz, %.1f Hz deviation\n", hz, dev);
    CHECK(fabs(hz - 88.5) < 0.1);
    CHECK(fabs(dev - 750.0) < 75.0);
    /* none: the word says none, out-of-range tones, the ARM's sound,
     * a digital voice mode, AM */
    tsq_word(0x5C000000);
    tx_measure(RX_FM, 0.5, &hz, &dev, &jump);
    CHECK(dev < 1.0);
    tsq_word(word_ctcss(4000, 0));      /* 400.0 Hz: not sub-audible */
    tx_measure(RX_FM, 0.5, &hz, &dev, &jump);
    CHECK(dev < 1.0);
    tsq_word(word_ctcss(500, 0));       /* 50.0 Hz */
    tx_measure(RX_FM, 0.5, &hz, &dev, &jump);
    CHECK(dev < 1.0);
    tsq_word(word_ctcss(1000, 0));
    tx_source(4);                       /* the ARM's sound: APRS, packet, the hotspot */
    tx_measure(RX_FM, 0.5, &hz, &dev, &jump);
    printf("tx CTCSS on the ARM's sound (data): %.2f Hz deviation\n", dev);
    CHECK(dev < 1.0);
    tx_source(0);
    /* the ARM's sound chosen during a transmission: the tone stops at
     * once (not only at the next transmission's start) */
    {
        double sum2 = 0.0, f;
        int n;

        tsq_word(word_ctcss(1000, 0));
        for (n = 0; n < SETTLE; n++)
            tx_freq(RX_FM, 0.0f);
        tx_source(4);
        for (n = 0; n < 2400; n++)          /* the FM path's low-pass settles: 50 ms */
            tx_freq(RX_FM, 0.0f);
        for (n = 0; n < 24000; n++) {
            f = tx_freq(RX_FM, 0.0f);
            sum2 += f * f;
        }
        printf("tx CTCSS after the ARM's sound chosen mid-transmission: %.2f Hz deviation\n",
               sqrt(2.0 * sum2 / 24000));
        CHECK(sqrt(2.0 * sum2 / 24000) < 1.0);
        tx_source(0);
        tx_end();
    }
    tx_measure(RX_DMR, 0.5, &hz, &dev, &jump);
    CHECK(dev < 1.0);
    /* the microphone again: the tone back */
    tx_measure(RX_FM, 0.5, &hz, &dev, &jump);
    CHECK(fabs(dev - 600.0) < 60.0);
    /* the 1750 Hz burst: 3.5 kHz (70 % of 5 kHz), alone */
    tsq_word(0x5C000000 | TSQ_BURST);
    tx_measure(RX_FM, 1.0, &hz, &dev, &jump);
    printf("tx burst: %.3f Hz, %.1f Hz deviation\n", hz, dev);
    CHECK(fabs(hz - 1750.0) < 0.1);
    CHECK(fabs(dev - 3500.0) < 350.0);
    tsq_word(0x5C000000 | TSQ_BURST);
    tx_measure(RX_FMN, 1.0, &hz, &dev, &jump);
    CHECK(fabs(dev - 1750.0) < 175.0);
    /* DCS's deviation: the NRZ's peaks about the deviation asked (its
     * RMS a little under it, the low-pass's rounding) */
    tsq_word(word_dcs(023, 0, 0, 1));
    tx_measure(RX_FM, 2.0, &hz, &dev, &jump);
    printf("tx DCS 023: %.1f Hz RMS x sqrt 2\n", dev);
    CHECK(dev > 600.0 && dev < 900.0);
    tsq_word(0x5C000000);
}

/* ------------------------------------------------------------- Golay */

static int rot(int w, int r)
{
    w &= 0x7FFFFF;
    return r ? ((w >> r) | (w << (23 - r))) & 0x7FFFFF : w;
}

/* @a's stream (normal or inverted) is @b's turned */
static int same_stream(int a, int ai, int b, int bi)
{
    int wa = tsq_dcs_word(a, ai), wb = tsq_dcs_word(b, bi), r;

    for (r = 0; r < 23; r++)
        if (rot(wa, r) == wb)
            return 1;
    return 0;
}

static int poly_rem(int v)
{
    int k;

    for (k = 22; k >= 11; k--)
        if ((v >> k) & 1)
            v ^= 0xC75 << (k - 11);
    return v;
}

static void test_golay(void)
{
    /* WAVECOM's DCS table (Normal / Inverse pairs), published facts,
     * used here only as the reference the construction must meet */
    static const int pairs[][2] = {
        { 023, 047 }, { 025, 0244 }, { 026, 0464 }, { 031, 0627 }, { 032, 051 },
        { 036, 0172 }, { 043, 0445 }, { 053, 0452 }, { 054, 0413 }, { 065, 0271 },
        { 071, 0306 }, { 072, 0245 }, { 073, 0506 }, { 074, 0174 }, { 0114, 0712 },
        { 0115, 0152 }, { 0116, 0754 }, { 0122, 0225 }, { 0155, 0731 }, { 0662, 0466 },
    };
    int i, d, minw = 23, w, ok = 1;

    for (i = 0; i < (int)(sizeof pairs / sizeof pairs[0]); i++) {
        CHECK(same_stream(pairs[i][0], 0, pairs[i][1], 1));
        CHECK(same_stream(pairs[i][1], 0, pairs[i][0], 1));
        /* and not some other code's: 023 is not 025 */
        CHECK(!same_stream(pairs[i][0], 0, pairs[(i + 1) % 20][0], 0));
    }
    /* 023 is also 375 and 707 inverted, turned (crates/tonesq's sources,
     * docs/PROVENANCE.md) */
    CHECK(same_stream(023, 0, 0375, 1));
    CHECK(same_stream(023, 0, 0707, 1));
    /* every word a codeword, its data 100 + the code, LSB first */
    for (d = 0; d < 512; d++) {
        w = tsq_dcs_word(d, 0);
        if (poly_rem(w) != 0 || (w & 0xFFF) != (0x800 | d) || poly_rem(~w & 0x7FFFFF) != 0)
            ok = 0;
    }
    CHECK(ok);
    for (d = 1; d < 4096; d++) {        /* the Golay code's distance: 7 */
        int c = d | poly_rem(d << 11) << 12, n = 0;

        while (c) {
            c &= c - 1;
            n++;
        }
        if (n < minw)
            minw = n;
    }
    CHECK_EQ(minw, 7);
    printf("golay: %d published pairs the same stream inverted; distance %d\n",
           (int)(sizeof pairs / sizeof pairs[0]), minw);
}

/* ------------------------------------------------------------- receive */

static struct rx_setup fm_setup = { RX_FM, -7500.0f, 7500.0f, 0.0f, 0.0f, LP_SHARP };

/* noise sigma for a carrier @amp at @cnr_db over the noise in 15 kHz:
 * complex noise 2 sigma^2 over 48 kHz */
static double sigma_for(double amp, double cnr_db)
{
    return sqrt(amp * amp / pow(10.0, cnr_db / 10.0) / (2.0 * 15000.0 / FSD));
}

struct sig {
    double amp, sigma;                  /* carrier, noise */
    double tone_hz, tone_dev;           /* CTCSS (0 none) */
    double voice_hz, voice_dev;
    int dcs, dcs_inv;                   /* our transmitter's DCS stream, -1 none */
    double ph, tph, vph;
};

static struct rx_frame sig_frame(struct sig *s)
{
    struct rx_frame f = { 0, 0, 0, 0 };
    double i, q, dev = 0.0;

    if (s->tone_hz > 0.0)
        dev += s->tone_dev * sin(s->tph);
    if (s->voice_hz > 0.0)
        dev += s->voice_dev * sin(s->vph);
    if (s->dcs >= 0)
        dev += tx_freq(RX_FM, 0.0f);    /* our own transmitter's (tx.c) */
    s->tph += 2.0 * M_PI * s->tone_hz / FSD;
    s->vph += 2.0 * M_PI * s->voice_hz / FSD;
    s->ph += 2.0 * M_PI * dev / FSD;
    i = s->sigma * gauss() + s->amp * cos(s->ph);
    q = s->sigma * gauss() + s->amp * sin(s->ph);
    /* rx_iq takes I - jQ: Q of the opposite sign */
    f.i = (int)(i * 2147483647.0);
    f.q = (int)(-q * 2147483647.0);
    return f;
}

/* @secs of @s through FM's receiver; the first time (ms) the reading's
 * CTCSS index is @want + 1 (-1 never); *wrong the readings of another
 * tone (any, when @want is -1) */
static int rx_run(struct sig *s, double secs, int want, int *wrong)
{
    int n, total = (int)(secs * FSD), at = -1, r;

    *wrong = 0;
    rx_nfm.reset(&fm_setup);
    for (n = 0; n < total; n++) {
        struct rx_frame f = sig_frame(s);

        rx_nfm.frame(&f);
        if (n % 480)
            continue;                   /* read as the ARM polls, about every 10 ms */
        r = tsq_reading();
        if ((r & 0x3F) && (r & 0x3F) != want + 1)
            (*wrong)++;
        if (at < 0 && (r & 0x3F) == want + 1 && want >= 0)
            at = n / 48;
    }
    return at;
}

static void test_rx_ctcss(void)
{
    static const double cnrs[] = { 25.0, 15.0, 10.0, 6.0, 3.0, 0.0 };   /* the last two printed only */
    int c, t, wrong, at;

    tsq_word(word_ctcss(1000, 1));
    for (c = 0; c < (int)(sizeof cnrs / sizeof cnrs[0]); c++) {
        int found = 0, slowest = 0, wrongs = 0;

        for (t = 0; t < TSQ_CTCSS_N; t++) {
            struct sig s = { 0.01, 0.0, 0.0, 600.0, 1000.0, 3000.0, -1, 0, 0.0, 0.0, 0.0 };

            s.sigma = sigma_for(s.amp, cnrs[c]);
            s.tone_hz = tsq_ctcss_dhz[t] / 10.0;
            s.tph = uni() * 2.0 * M_PI;
            at = rx_run(&s, 1.0, t, &wrong);
            if (at >= 0)
                found++;
            if (at > slowest)
                slowest = at;
            wrongs += wrong;
            if (cnrs[c] >= 15.0)
                CHECK(at >= 0 && at <= 400);    /* found within 400 ms */
            if (cnrs[c] >= 6.0)
                CHECK_EQ(wrong, 0);             /* and never another tone */
        }
        printf("rx CTCSS under 1 kHz voice at 3 kHz, C/N %.0f dB in 15 kHz: %d of 50 found within 1 s, "
               "slowest %d ms, %d wrong readings\n", cnrs[c], found, slowest, wrongs);
        if (cnrs[c] >= 10.0)
            CHECK_EQ(found, 50);
    }
    /* 100.0 Hz is never 97.4 or 103.5, for 3 s */
    {
        struct sig s = { 0.01, 0.0, 100.0, 600.0, 1000.0, 3000.0, -1, 0, 0.0, 0.0, 0.0 };

        s.sigma = sigma_for(s.amp, 15.0);
        at = rx_run(&s, 3.0, 12, &wrong);
        CHECK(at >= 0);
        CHECK_EQ(wrong, 0);
    }
    /* nothing: half-way between 100.0 and 103.5 (1.75 Hz from each),
     * the voice alone, a 300 Hz voice tone at 3 kHz, and the noise
     * alone (no carrier), 10 s each */
    {
        struct sig mid = { 0.01, 0.0, 101.75, 600.0, 1000.0, 3000.0, -1, 0, 0.0, 0.0, 0.0 };
        struct sig voice = { 0.01, 0.0, 0.0, 0.0, 1000.0, 3000.0, -1, 0, 0.0, 0.0, 0.0 };
        struct sig v300 = { 0.01, 0.0, 0.0, 0.0, 300.0, 3000.0, -1, 0, 0.0, 0.0, 0.0 };
        struct sig noise = { 0.0, 0.003, 0.0, 0.0, 0.0, 0.0, -1, 0, 0.0, 0.0, 0.0 };

        mid.sigma = voice.sigma = v300.sigma = sigma_for(0.01, 15.0);
        rx_run(&mid, 10.0, -1, &wrong);
        printf("rx CTCSS half-way between two tones: %d readings\n", wrong);
        CHECK_EQ(wrong, 0);
        rx_run(&voice, 10.0, -1, &wrong);
        CHECK_EQ(wrong, 0);
        rx_run(&v300, 10.0, -1, &wrong);
        CHECK_EQ(wrong, 0);
        rx_run(&noise, 20.0, -1, &wrong);
        printf("rx CTCSS on noise alone, 20 s: %d readings\n", wrong);
        CHECK_EQ(wrong, 0);
    }
    /* the decoder off: no reading at all */
    tsq_word(word_ctcss(1000, 0));
    CHECK_EQ(tsq_reading(), 0);
}

/* DCS: @secs of our own transmitter's stream; the first time (ms) the
 * reading says the asked code is there (-1 never) */
static int rx_dcs(int code, int inv, int target, int target_inv, double cnr, double secs)
{
    struct sig s = { 0.01, 0.0, 0.0, 0.0, 1000.0, 3000.0, 0, 0, 0.0, 0.0, 0.0 };
    int n, total = (int)(secs * FSD), at = -1;

    s.sigma = sigma_for(s.amp, cnr);
    s.dcs = code;
    tx_end();
    tsq_word(word_dcs(code, inv, 0, 1));
    tx_freq(RX_FM, 0.0f);               /* the transmission starts with this stream */
    tsq_word(word_dcs(target, target_inv, 1, 1));       /* then what the receiver looks for */
    rx_nfm.reset(&fm_setup);
    for (n = 0; n < total; n++) {
        struct rx_frame f = sig_frame(&s);

        rx_nfm.frame(&f);
        if (n % 480 == 0 && at < 0 && (tsq_reading() & (1 << 13)))
            at = n / 48;
    }
    tx_end();
    return at;
}

static void test_rx_dcs(void)
{
    int at, n, wrong = 0;

    at = rx_dcs(023, 0, 023, 0, 20.0, 2.0);
    printf("rx DCS 023 (our stream, 1 kHz voice, C/N 20 dB): found after %d ms\n", at);
    CHECK(at >= 0 && at <= 700);
    at = rx_dcs(023, 0, 047, 1, 20.0, 2.0);
    printf("rx DCS 023 read as 047 inverted (the same stream): %d ms\n", at);
    CHECK(at >= 0 && at <= 700);
    CHECK_EQ(rx_dcs(023, 0, 025, 0, 20.0, 2.0), -1);
    CHECK_EQ(rx_dcs(023, 0, 023, 1, 20.0, 2.0), -1);    /* the wrong polarity */
    at = rx_dcs(0754, 1, 0754, 1, 12.0, 2.0);
    printf("rx DCS 754 inverted, C/N 12 dB: %d ms\n", at);
    CHECK(at >= 0);
    /* the noise alone, 20 s: never 023 */
    {
        struct sig s = { 0.0, 0.003, 0.0, 0.0, 0.0, 0.0, -1, 0, 0.0, 0.0, 0.0 };

        tsq_word(word_dcs(023, 0, 1, 0));
        rx_nfm.reset(&fm_setup);
        for (n = 0; n < (int)(20.0 * FSD); n++) {
            struct rx_frame f = sig_frame(&s);

            rx_nfm.frame(&f);
            if (n % 480 == 0 && (tsq_reading() & (1 << 13)))
                wrong++;
        }
        printf("rx DCS on noise alone, 20 s: %d readings\n", wrong);
        CHECK_EQ(wrong, 0);
    }
    tsq_word(0x5C000000);
    CHECK_EQ(tsq_reading(), 0);
}

int main(void)
{
    test_golay();
    test_tx();
    test_rx_ctcss();
    test_rx_dcs();
    return check_done("test_tone_dsp");
}
