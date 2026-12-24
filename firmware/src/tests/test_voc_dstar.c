/* D-STAR's AMBE 3600x2400 (vocoder/ambe_parms.c ambe_dstar_decode_parms,
 * vocoder/ambe_enc.c with ambe_enc_init_dstar) against what a DVSI
 * AMBE-3000F chip (DVMEGA DVstick 33) did on 2026-12-23 (docs/PROVENANCE.md):
 * - the pitch codes: the chip's decoder plays b0 43 at 218.4 Hz, 48 at
 *   202.4 Hz and 85 at 116.2 Hz (its harmonics measured in its own output);
 * - L, the harmonics, follows from that pitch as AMBE+2's does;
 * - the spectral amplitudes' prediction from the frame before: the chip's
 *   decoder matched best with 0.79 times the previous frame (0.785-0.795),
 *   where AMBE+2 has 0.65; tested as the steady state of one frame
 *   repeated, whose shape is 1 / (1 - rho) times the frame's own residual;
 * - the encoder: a 200 Hz voice is sent as b0 48 or 49, the chip's codes
 *   nearest 200 Hz;
 * - the encoder's level (2026-12-24, an AMBE-3000R ThumbDV, the two Open
 *   Speech Repository files): the chip played our D-STAR frames 4.28 and
 *   3.18 dB louder than its own frames of the same speech (DMR's: 0.92 and
 *   0.84 dB), while our decoder played the chip's D-STAR frames within
 *   0.2 dB of the chip. Our own frames the chip played 2.40 and 1.47 dB
 *   louder than our decoder does, so the loop through our own decoder is
 *   checked with that offset added (test_encoder_level).
 * The frames here are made up (codes picked by hand, a synthetic voice). */
#include <math.h>
#include <string.h>
#include "host.h"
#include "ambe.h"

#define PI 3.14159265358979323846

static double f0_hz(const ambe_parms *p)
{
    return p->w0 * 8000.0 / (2 * PI);
}

static void frame_of(int b0, uint8_t d49[49])
{
    /* voiced in all four bands, a mid gain, codebook rows picked by hand */
    int b[9] = {b0, 15, 32, 100, 50, 3, 7, 9, 2};

    ambe_dstar_pack_b(b, d49);
}

static void test_pitch_codes(void)
{
    static const struct { int b0; double hz; } chip[] = {{43, 218.43}, {48, 202.35}, {85, 116.16}};

    for (unsigned i = 0; i < sizeof chip / sizeof chip[0]; i++) {
        ambe_parms cur, prev;
        uint8_t d49[49];

        ambe_parms_init(&cur);
        ambe_parms_init(&prev);
        frame_of(chip[i].b0, d49);
        CHECK_EQ(ambe_dstar_decode_parms(d49, &cur, &prev), 0);
        CHECK(fabs(f0_hz(&cur) / chip[i].hz - 1) < 0.005);
    }
}

/* L from the pitch as AMBE+2's table has it: floor(0.9254 floor(pi / w0 + 0.25)), 9..56 */
static void test_harmonics(void)
{
    for (int b0 = 0; b0 < 126; b0++) {
        ambe_parms cur, prev;
        uint8_t d49[49];

        ambe_parms_init(&cur);
        ambe_parms_init(&prev);
        frame_of(b0, d49);
        CHECK_EQ(ambe_dstar_decode_parms(d49, &cur, &prev), 0);
        int want = (int)(0.9254 * floor(PI / cur.w0 + 0.25));
        want = want < 9 ? 9 : want > 56 ? 56 : want;
        CHECK_EQ(cur.L, want);
    }
}

/* spread of log2 Ml about its mean */
static double spread(const ambe_parms *p)
{
    double m = 0, s = 0;

    for (int l = 1; l <= p->L; l++)
        m += p->log2Ml[l];
    m /= p->L;
    for (int l = 1; l <= p->L; l++)
        s += (p->log2Ml[l] - m) * (p->log2Ml[l] - m);
    return sqrt(s / p->L);
}

static void test_prediction(void)
{
    ambe_parms cur, prev;
    uint8_t d49[49];
    double first = 0;

    ambe_parms_init(&cur);
    ambe_parms_init(&prev);  /* log2 Ml all 0: the first frame's shape is its own residual */
    frame_of(60, d49);
    for (int k = 0; k < 60; k++) {
        CHECK_EQ(ambe_dstar_decode_parms(d49, &cur, &prev), 0);
        if (k == 0)
            first = spread(&cur);
        prev = cur;
    }
    CHECK(first > 0.1);
    double ratio = spread(&cur) / first;    /* 1 / (1 - rho) */
    CHECK(ratio > 4.6 && ratio < 4.95);
}

static void test_encoder_pitch(void)
{
    static ambe_encoder e;
    enum { NF = 30 };
    int16_t in[AMBE_N];
    uint8_t out[9];
    double ph = 0;
    int got = 0, near = 0;

    ambe_enc_init_dstar(&e);
    for (int k = 0; k < NF; k++) {
        for (int i = 0; i < AMBE_N; i++) {
            double v = 0;

            ph += 2 * PI * 200.0 / 8000;
            for (int h = 1; h <= 18; h++)
                v += sin(h * ph) / h;
            in[i] = (int16_t)(6000 * v);
        }
        if (ambe_enc_frame(&e, in, out) && k >= 10) {
            uint8_t d49[49];
            int b[9];

            CHECK_EQ(ambe_dstar_decode_frame(out, d49), 0);
            ambe_dstar_unpack_b(d49, b);
            got++;
            near += b[0] == 48 || b[0] == 49;
        }
    }
    CHECK(got >= 15);
    CHECK_EQ(near, got);
}

/* A voice-like signal: a pitch gliding 60..180 Hz, two formants (700, 1200 Hz) and a floor */
static void voice(int k, double amp, double *ph, int16_t in[AMBE_N])
{
    for (int i = 0; i < AMBE_N; i++) {
        double f0 = 120 + 60 * sin(2 * PI * (k * AMBE_N + i) / 8000.0 * 1.5), v = 0;

        *ph += 2 * PI * f0 / 8000;
        for (int h = 1; h * f0 < 3600; h++) {
            double f = h * f0;

            v += sin(h * *ph) / h * (exp(-pow((f - 700) / 600, 2)) + 0.5 * exp(-pow((f - 1200) / 500, 2)) + 0.1);
        }
        in[i] = (int16_t)(amp * v);
    }
}

/* our encoder into our decoder, D-STAR's or DMR's: the output's level over the input's, dB (steady frames) */
static double loop_db(int dstar, double amp)
{
    static ambe_encoder e;
    static ambe_decoder d;
    enum { NF = 150, FIRST = 20, LAST = NF - 10 };
    double ph = 0, ein = 0, eout = 0;
    int out = 0;

    if (dstar)
        ambe_enc_init_dstar(&e);
    else
        ambe_enc_init(&e);
    ambe_dec_init(&d);
    for (int k = 0; k < NF; k++) {
        int16_t in[AMBE_N], pcm[AMBE_N];
        uint8_t f[9];

        voice(k, amp, &ph, in);
        if (k >= FIRST && k < LAST)
            for (int i = 0; i < AMBE_N; i++)
                ein += (double)in[i] * in[i];
        if (!ambe_enc_frame(&e, in, f))
            continue;
        if (dstar)
            ambe_dec_frame_dstar(&d, f, pcm);
        else
            ambe_dec_frame(&d, f, pcm);
        if (out >= FIRST && out < LAST)   /* output frame n is input frame n (the encoder's look-ahead aside) */
            for (int i = 0; i < AMBE_N; i++)
                eout += (double)pcm[i] * pcm[i];
        out++;
    }
    return 10 * log10(eout / ein);
}

/* D-STAR's transmit level as the chip would play it: within 1.5 dB of the input. Our decoder plays our own
   D-STAR frames CHIP_OVER_OURS dB quieter than the chip (measured, above), so that is added to our loop.
   DMR's loop stays where it was: 1.70 dB over the input at both levels on this signal before the D-STAR
   change (and 0.92 / 0.84 dB through the chip on speech). */
#define CHIP_OVER_OURS 1.9   /* dB: the mean of 2.40 and 1.47 */
static void test_encoder_level(void)
{
    static const double amps[] = {2000, 8000};

    for (unsigned i = 0; i < sizeof amps / sizeof amps[0]; i++) {
        double ds = loop_db(1, amps[i]), dm = loop_db(0, amps[i]);

        CHECK(fabs(ds + CHIP_OVER_OURS) < 1.5);
        CHECK(fabs(dm - 1.70) < 0.15);
    }
}

int main(void)
{
    test_pitch_codes();
    test_harmonics();
    test_prediction();
    test_encoder_pitch();
    test_encoder_level();
    return check_done("voc_dstar");
}
