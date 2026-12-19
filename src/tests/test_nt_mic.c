/* nt_mic.c, nt_enc.c: the microphone's 48 kHz down to 8 kHz (the low-pass's gain
 * and its stopband), and a made-up voice through each network's encoder
 * (AMBE+2, D-STAR's AMBE, Codec 2 3200) and back through the radio's own
 * decoder: a frame each 20 ms, the talk's last frames out at the end, the
 * sound back at about its level, silence back as near silence. */
#include <math.h>
#include <stdio.h>
#include "host.h"
#include "hs_core.h"
#include "c2dec.h"
#include "../app/nt_mic.c"
#include "../app/nt_enc.c"

#define SECS  1
#define N8    (8000 * SECS)

static ambe_encoder ae;
static struct c2enc ce;
static ambe_decoder ad;
static c2dec_t cd;
static int16_t voice8[N8];

static double tone_rms(double hz, double amp)
{
    struct nt_dec d;
    double sum = 0;
    int n = 0;

    nt_dec_init(&d);
    for (int i = 0; i < 48000 / 4; i++) {
        int16_t o;

        if (nt_dec_put(&d, (int16_t)(amp * sin(2 * M_PI * hz * i / 48000.0)), &o) && i > 480) {
            sum += (double)o * o;
            n++;
        }
    }
    return sqrt(sum / n);
}

static void decim(void)
{
    struct nt_dec d;
    int16_t o;
    int outs = 0;

    nt_dec_init(&d);
    for (int i = 0; i < 6000; i++)
        outs += nt_dec_put(&d, 0, &o);
    CHECK_EQ(outs, 1000);                         /* one in six */
    CHECK(fabs(tone_rms(1000, 10000) / (10000 / sqrt(2)) - 1) < 0.06);   /* passband: unity */
    CHECK(fabs(tone_rms(300, 10000) / (10000 / sqrt(2)) - 1) < 0.06);
    CHECK(tone_rms(6000, 10000) < 10000 / sqrt(2) * 0.001);              /* aliases to 2 kHz: -60 dB */
    CHECK(tone_rms(7000, 10000) < 10000 / sqrt(2) * 0.01);
    CHECK(tone_rms(5000, 10000) < 10000 / sqrt(2) * 0.06);
    /* full scale does not wrap */
    nt_dec_init(&d);
    for (int i = 0; i < 600; i++)
        if (nt_dec_put(&d, 32767, &o) && i >= NT_FIR_N)     /* past the filling */
            CHECK(o > 30000);
}

/* a voice-like sound: 140 Hz harmonics shaped by two formants, at 8 kHz */
static void make_voice(void)
{
    for (int i = 0; i < N8; i++) {
        double t = i / 8000.0, s = 0;

        for (int k = 1; k * 140 < 3600; k++) {
            double f = k * 140, a = 1.0 / (1 + pow((f - 600) / 200, 2)) + 0.5 / (1 + pow((f - 1700) / 300, 2));

            s += a * sin(2 * M_PI * f * t + k);
        }
        voice8[i] = (int16_t)(4000 * s);
    }
}

static double rms(const int16_t *x, int n)
{
    double s = 0;

    for (int i = 0; i < n; i++)
        s += (double)x[i] * x[i];
    return sqrt(s / n);
}

/* @in (or silence) through the encoder, each frame back through the
 * decoder: the frames made, and the decoded sound's level from 0.2 s */
static int round_trip(int codec, int silent, double *level)
{
    struct nt_enc e;
    static int16_t outp[N8 + 4 * AMBE_N];
    uint8_t f[9];
    int nf = 0, r, n_out = 0;

    nt_enc_start(&e, codec, &ae, &ce);
    ambe_dec_init(&ad);
    c2dec_init(&cd);
    for (int i = 0; i <= N8; i++) {
        r = i < N8 ? nt_enc_put(&e, silent ? 0 : voice8[i], f) : 0;
        while (r || (i == N8 && (r = nt_enc_flush(&e, f)) != 0)) {
            CHECK_EQ(r, codec == HSC_C2 ? 8 : 9);
            if (codec == HSC_C2)
                c2dec_decode(&cd, f, outp + n_out);
            else if (codec == HSC_DSTAR)
                ambe_dec_frame_dstar(&ad, f, outp + n_out);
            else
                ambe_dec_frame(&ad, f, outp + n_out);
            n_out += AMBE_N;
            nf++;
            r = 0;
            if (i < N8)
                break;
        }
    }
    *level = rms(outp + 1600, n_out - 1600 - AMBE_N);
    return nf;
}

static void codecs(void)
{
    static const int cs[] = { HSC_AMBE2, HSC_DSTAR, HSC_C2 };
    double in = rms(voice8, N8);

    for (int k = 0; k < 3; k++) {
        double lv, quiet;
        int nf = round_trip(cs[k], 0, &lv);

        CHECK_EQ(nf, N8 / AMBE_N);              /* a frame each 20 ms, the last ones flushed */
        CHECK(lv > in * 0.25);
        CHECK(lv < in * 4);
        CHECK_EQ(round_trip(cs[k], 1, &quiet), N8 / AMBE_N);
        CHECK(quiet < lv * 0.1);
        if (lv <= in * 0.25 || lv >= in * 4 || quiet >= lv * 0.1)
            printf("codec %d: in %.0f, back %.0f, silence back %.0f\n", cs[k], in, lv, quiet);
    }
    /* a part frame at the end: padded, flushed */
    {
        struct nt_enc e;
        uint8_t f[9];
        int got = 0;

        nt_enc_start(&e, HSC_AMBE2, &ae, &ce);
        for (int i = 0; i < AMBE_N + 10; i++)
            got += nt_enc_put(&e, voice8[i], f) != 0;
        CHECK_EQ(got, 0);                       /* AMBE's look-ahead: none yet */
        while (nt_enc_flush(&e, f))
            got++;
        CHECK_EQ(got, 2);
        CHECK_EQ(nt_enc_flush(&e, f), 0);
        nt_enc_start(&e, HSC_C2, &ae, &ce);
        got = 0;
        for (int i = 0; i < AMBE_N + 10; i++)
            got += nt_enc_put(&e, voice8[i], f) != 0;
        CHECK_EQ(got, 1);                       /* Codec 2: no look-ahead */
        while (nt_enc_flush(&e, f))
            got++;
        CHECK_EQ(got, 2);
    }
}

int main(void)
{
    decim();
    make_voice();
    codecs();
    return check_done("test_nt_mic");
}
