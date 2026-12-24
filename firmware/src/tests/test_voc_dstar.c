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
 *   nearest 200 Hz.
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

int main(void)
{
    test_pitch_codes();
    test_harmonics();
    test_prediction();
    test_encoder_pitch();
    return check_done("voc_dstar");
}
