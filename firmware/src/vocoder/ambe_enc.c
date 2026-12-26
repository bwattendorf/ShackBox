/*
 * AMBE+2 encoder: 160 samples -> 9 bytes (py/ambe_encoder.py encode_pcm with py/ambe_analysis.py, streaming).
 *
 * Frame k is analysed around input sample 160 k - 200. The pitch tracker looks two frames ahead (E(P) of frame
 * k + 2 reaches sample 160 k + 280), so frame k is encoded once frame k + 1 is in: one frame of delay.
 * Per frame: energy -> voice activity (speech or a silence frame); speech: the tracked pitch refined by a harmonic
 * fit, voicing per 500 Hz band and the harmonics' amplitudes; then the quantizer, which keeps a mirror of the
 * decoder's prediction.
 */
#include <stdlib.h>
#include <string.h>

#include "ambe.h"
#include "vmath.h"
#include "vsimd.h"
#include "ambe_tables.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define FS 8000
#define N AMBE_N
#define NW 256
#define NFFT 1024
#define NBINS (NFFT / 2 + 1)
#define REFINE_FITS 6        /* fit_error()s a step of ambe_enc_step(): some 100 000 cycles on the SHARC */
enum { ST_NONE, ST_TRACK, ST_REFINE, ST_SUBMULT, ST_SUBREFINE, ST_HARMONICS, ST_NOISE, ST_QUANTIZE, ST_PAIRS };
#define CENTER (-200)
#define PMIN 20
#define VOICED_ERR 0.8
#define VOICING_HYSTERESIS 2.0
#define REFINE_FMAX 3000
#define QUIET_FULL (-25.0)
#define QUIET_NONE (-42.0)
#define SUBMULT_MAXERR 1.0
#define HOLD_E 0.8
#define VOICE_MAX_E 0.85
#define VOICE_E_FULL 0.4
#define VOICE_E_NONE 0.8
#define LONG_P 95
#define LONG_MAX_E 0.3
#define SUBMULT_TOL 0.05
#define HALF_ODD_DB 6.0
#define OUT_GAIN 1.7
/* D-STAR's spectral amplitudes 3.7 dB lower than AMBE+2's (OUT_GAIN times 10^(3.7/20)). Measured 2026-12-24
   against a DVSI AMBE-3000R (ThumbDV, docs/PROVENANCE.md): the chip played our D-STAR frames of two speech
   files 4.28 and 3.18 dB louder than its own frames of the same speech, our DMR frames only 0.92 and 0.84 dB
   louder, and our decoder plays the chip's D-STAR frames within 0.2 dB of the chip. So the analysis is the
   same for both rates, but the chip turns the amplitudes of D-STAR's codebooks into more level than our
   D-STAR decoder does (2.40 and 1.47 dB more on our frames): the encoder sends them 3.7 dB lower, the mean of
   4.28 and 3.18, so a D-STAR radio hears us at the speech's own level. DMR (OUT_GAIN), the decoder and
   receive are unchanged. */
#define DSTAR_OUT_GAIN (OUT_GAIN * 1.531)
#define NI 301
#define NP 217               /* P_GRID: 20 .. 128 in steps of 0.5 */
#define PITCH_JUMP_COST 1.0
#define TRACK_PMAX 100
#define LOWBAND_MIN 0.03
/* voice activity */
#define VAD_MARGIN 15.0
#define VAD_MIN_DB 20.0
#define FLOOR_RISE 0.05
#define PEAK_DECAY 0.05
#define VAD_BELOW_PEAK 45.0

/* ---- constant tables, made once ---- */

#define NP4 ((NP + 3) & ~3)  /* a table read four at a time */
static float P_GRID[NP], LOG_P[NP4];
static int LO[NP], HI[NP];
static float WI2[NI], SUM_W4;
static float LPF[21];
static float WIN[NW], SUM_WIN2;
static int tables_ready;

/* The spectrum of the NW windowed samples x and 3 NW zeros after them, NFFT = 4 NW points in place of the general
   transform: with the samples in bit-reversed order the first two stages only copy each one four times over. */
static void fft_padded(const float *x, float *re, float *im)
{
    const int n = NFFT;
    for (int i = 0, j = 0; i < NW; i++) { /* j: i's bits the other way round, times 4 */
        re[j] = re[j + 1] = re[j + 2] = re[j + 3] = x[i];
        im[j] = im[j + 1] = im[j + 2] = im[j + 3] = 0;
        int bit = NFFT / 2;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
    }
    /* each stage's twiddle e^(-j 2 pi j / len) turned on by one step per j, not a sine per butterfly; four
       butterflies side by side */
    for (int len = 8; len <= n; len <<= 1) {
        float ang = -2 * M_PI / len, sr = vm_sin(ang), cr = vm_cos(ang), wr = 1, wi = 0;
        const int h = len / 2;
        for (int j = 0; j < h; j += 4) {
            float w4r[4], w4i[4];
            for (int q = 0; q < 4; q++) {
                w4r[q] = wr;
                w4i[q] = wi;
                float t = wr * cr - wi * sr;
                wi = wr * sr + wi * cr;
                wr = t;
            }
            const v4f vwr = v4_ld(w4r), vwi = v4_ld(w4i);
            for (int i = j; i < n; i += len) {
                float *r0 = re + i, *i0 = im + i, *r1 = r0 + h, *i1 = i0 + h;
                v4f xr = v4_ld(r1), xi = v4_ld(i1), ur = v4_ld(r0), ui = v4_ld(i0);
                v4f vr = v4_mls(v4_mul(xr, vwr), xi, vwi), vi = v4_mla(v4_mul(xr, vwi), xi, vwr);
                v4_st(r0, v4_add(ur, vr));
                v4_st(i0, v4_add(ui, vi));
                v4_st(r1, v4_sub(ur, vr));
                v4_st(i1, v4_sub(ui, vi));
            }
        }
    }
}

static float hamming(int i, int n)
{
    return 0.54 - 0.46 * vm_cos(2 * M_PI * i / (n - 1));
}

static void make_wt(void);

static void make_tables(void)
{
    for (int i = 0; i < NP; i++) {
        P_GRID[i] = PMIN + 0.5 * i;
        LOG_P[i] = vm_log(P_GRID[i]);
    }
    for (int j = 0; j < NP; j++) { /* searchsorted (left) of 0.8 P and 1.2 P */
        float a = 0.8 * P_GRID[j] - 1e-9, b = 1.2 * P_GRID[j] + 1e-9;
        int lo = 0, hi = 0;
        while (lo < NP && P_GRID[lo] < a) {
            lo++;
        }
        while (hi < NP && P_GRID[hi] < b) {
            hi++;
        }
        LO[j] = lo;
        HI[j] = hi;
    }
    float s2 = 0;
    for (int i = 0; i < NI; i++) {
        float w = hamming(i, NI);
        WI2[i] = w * w;
        s2 += w * w;
    }
    SUM_W4 = 0;
    for (int i = 0; i < NI; i++) {
        WI2[i] /= s2;
        SUM_W4 += WI2[i] * WI2[i];
    }
    float ls = 0;
    for (int t = -10; t <= 10; t++) {
        float x = 2.0 * 1000 / FS * t;
        float sinc = t == 0 ? 1.0 : vm_sin(M_PI * x) / (M_PI * x);
        LPF[t + 10] = sinc * hamming(t + 10, 21);
        ls += LPF[t + 10];
    }
    for (int i = 0; i < 21; i++) {
        LPF[i] /= ls;
    }
    SUM_WIN2 = 0;
    for (int i = 0; i < NW; i++) {
        WIN[i] = hamming(i, NW);
        SUM_WIN2 += WIN[i] * WIN[i];
    }
    make_wt();
    tables_ready = 1;
}

/* ---- the harmonic fit (c/analysis.c) ---- */

/* The Hamming window's transform without its linear phase, real and even: with m = n - (NW - 1) / 2,
   WIN = 0.54 + 0.46 cos(T m), T = 2 pi / (NW - 1), and the sum over m of cos(w m) is
   D(w) = sin(NW w / 2) / sin(w / 2), so A(w) = 0.54 D(w) + 0.23 (D(w - T) + D(w + T)).
   harmonic_fit() wants it only within half a harmonic, |w| < w0 / 2 <= pi / PMIN (25.6 bins): tabulated at
   start for WT_BINS bins, WT_RES points a bin, linearly between (a sine per bin each time was 60 % of the
   encoder's time on the SHARC). */
#define WT_RES 16
#define WT_BINS 28
#define WT_LEN (WT_BINS * WT_RES + 2)
/* WT[i] is at row i % WT_RES, column i / WT_RES, so that a band's bins (WT_RES points apart) lie side by side; WD
   what the next point has more. The columns past the end are 0. Written by make_tables() before they are read
   (tables_ready, in .bss), so out of the 6 MB, as D-STAR's codebooks below. */
#define WT_COLS (WT_BINS + 8)
static float WT[WT_RES][WT_COLS] __attribute__((section(".highram"), aligned(16)));
static float WD[WT_RES][WT_COLS] __attribute__((section(".highram"), aligned(16)));

static float dirichlet(float w)
{
    float sh = vm_sin(w / 2);
    return vm_fabs(sh) < 1e-6f ? (float)NW : vm_sin(NW / 2 * w) / sh;
}

static void make_wt(void)
{
    const float T = 2 * M_PI / (NW - 1);
    float last = 0;
    memset(WT, 0, sizeof(WT));
    memset(WD, 0, sizeof(WD));
    for (int i = 0; i < WT_LEN; i++) {
        float w = 2 * M_PI * i / (NFFT * WT_RES);
        float v = 0.54f * dirichlet(w) + 0.23f * (dirichlet(w - T) + dirichlet(w + T));
        if (i > 0) {
            WD[(i - 1) % WT_RES][(i - 1) / WT_RES] = v - last;
        }
        if (i < WT_LEN - 1) {
            WT[i % WT_RES][i / WT_RES] = v;
        }
        last = v;
    }
}

/* spectrum() leaves |S|^2 of bin k at fr[POWER_AT + k], for every bin a band can hold: L <= 0.9254 pi / w0 (and the
   searches stop at 3 kHz), so the last band ends by bin 508 (D-STAR code 2 and like it) */
#define POWER_AT NBINS
#define POWER_BINS (NFFT - POWER_AT)
#define FIT_BAND 64             /* a band's bins at most: NFFT / PMIN = 52, and the refinement's 3 % */
#define FIT_L 64                /* harmonics at most, a multiple of 4 */

/* The sums of the fit of the window's transform at l w0 (l = 1 .. L) to the spectrum over each harmonic's band
   (l - 0.5) w0 <= w_k < (l + 0.5) w0: s[l - 1] = {sum W Re S, sum W Im S, sum W^2, sum |S|^2}. W is real: spectrum()
   takes the window's linear phase out of S. The bands' ends are worked out four at a time first, by the NEON
   into memory: a float compared or moved to the ARM's registers costs it the wait for the whole pipeline. */
static void fit_sums(const ambe_encoder *e, float w0, int L, float s[][4])
{
    const float u = w0 * (NFFT / (2 * M_PI)); /* the harmonics' spacing, bins */
    static const float first[4] = {1, 2, 3, 4};
    int32_t k0s[FIT_L], k1s[FIT_L], ics[FIT_L];
    float fcs[FIT_L], gcs[FIT_L];
    const v4f one = v4_dup(1), vu = v4_dup(u), hu = v4_dup(0.5f * u);
    v4f vl = v4_ld(first);
    for (int l = 0; l < L; l += 4) {
        /* the band's bins k, lo <= k < hi; the window at k - c, WT_RES table points a bin: k WT_RES is whole, so the
           point between two table entries is the same on each side of c: fc below it, 1 - fc above */
        v4f c = v4_mul(vl, vu), lo = v4_sub(c, hu), hi = v4_add(c, hu), cr = v4_mul(c, v4_dup(WT_RES));
        v4f k0 = v4_trunc(lo), k1 = v4_trunc(hi), ic = v4_trunc(cr), fc = v4_sub(cr, ic);
        v4_sti(&k0s[l], v4_add(k0, v4_and(v4_gt(lo, k0), one)));
        v4_sti(&k1s[l], v4_add(k1, v4_and(v4_gt(hi, k1), one)));
        v4_sti(&ics[l], ic);
        v4_st(&fcs[l], fc);
        v4_st(&gcs[l], v4_sub(one, fc));
        vl = v4_add(vl, v4_dup(4));
    }
    for (int l = 0; l < L; l++) {
        const int k0 = k0s[l], k1 = k1s[l] < NBINS ? k1s[l] : NBINS, ic = ics[l], row = ic % WT_RES;
        const int below = ic / WT_RES - k0 + 1, n = k1 - k0; /* bins at or below c, bins */
        if (n <= 0 || n > FIT_BAND) {
            s[l][0] = s[l][1] = s[l][2] = s[l][3] = 0;
            continue;
        }
        /* the window over the band: below c the columns fall as k rises, above it they rise */
        float wbuf[FIT_BAND + 12], *w = wbuf + 4;
        v4f f = v4_dup(fcs[l]);
        const float *a = WT[row], *b = WD[row];
        for (int i = 0; i < below; i += 4) {
            v4_st(w + below - 4 - i, v4_rev(v4_mla(v4_ld(a + i), v4_ld(b + i), f)));
        }
        f = v4_dup(gcs[l]);
        a = WT[WT_RES - 1 - row];
        b = WD[WT_RES - 1 - row];
        for (int i = 0; i < n - below; i += 4) {
            v4_st(w + below + i, v4_mla(v4_ld(a + i), v4_ld(b + i), f));
        }
        /* the four sums, a bin at a time */
        v2f sum[2] = {v2_dup(0), v2_dup(0)};
        const float *re = e->fr + k0, *im = e->fi + k0, *pw = e->fr + POWER_AT + k0;
        int m = n;
        for (; m >= 4; m -= 4, w += 4, re += 4, im += 4, pw += 4) {
            v4f vw = v4_ld(w);
            v4_rows_add(sum, v4_mul(vw, v4_ld(re)), v4_mul(vw, v4_ld(im)), v4_mul(vw, vw), v4_ld(pw), 4);
        }
        if (m > 0) {
            v4f vw = v4_ld(w);
            v4_rows_add(sum, v4_mul(vw, v4_ld(re)), v4_mul(vw, v4_ld(im)), v4_mul(vw, vw), v4_ld(pw), m);
        }
        v2_st(&s[l][0], sum[0]);
        v2_st(&s[l][2], sum[1]);
    }
}

/* Least-squares fit of the window's transform to the harmonics: A_l = sum W S / sum W^2, the band's energy
   en_l = sum |S|^2 and the error en_l - |sum W S|^2 / sum W^2.
   A_re, A_im, err, en: L + 1 entries each, [0] = 0 */
static void harmonic_fit(const ambe_encoder *e, float w0, int L, float *A_re, float *A_im, float *err, float *en)
{
    float s[FIT_L][4]; /* nr, ni, ww, e */
    fit_sums(e, w0, L, s);
    A_re[0] = A_im[0] = err[0] = en[0] = 0;
    for (int l = 1; l <= L; l++) {
        const float *q = s[l - 1];
        if (q[2] <= 0) {
            A_re[l] = A_im[l] = err[l] = en[l] = 0;
            continue;
        }
        A_re[l] = q[0] / q[2];
        A_im[l] = q[1] / q[2];
        en[l] = q[3];
        err[l] = q[3] - (q[0] * q[0] + q[1] * q[1]) / q[2];
    }
}

/* ---- input access ---- */

/* input sample at absolute index a (0 before the start) */
static inline float xin(const ambe_encoder *e, long a)
{
    long i = a - (e->n_in - AMBE_ENC_HIST);
    return i < 0 || i >= AMBE_ENC_HIST ? 0.0 : e->x[i];
}


/* n input samples from absolute index a on */
static void xcopy(const ambe_encoder *e, long a, float *out, int n)
{
    long i = a - (e->n_in - AMBE_ENC_HIST);
    if (i >= 0 && i + n <= AMBE_ENC_HIST) {
        memcpy(out, &e->x[i], sizeof(float) * n);
        return;
    }
    for (int j = 0; j < n; j++) {
        out[j] = xin(e, a + j);
    }
}

/* the windowed spectrum of frame k (NW samples at CENTER, mean removed) */
static void spectrum(ambe_encoder *e, long k)
{
    float *r = e->fr, *m = e->fi;
    float s[NW], mean = 0;
    long a = N * k + CENTER - NW / 2;
    xcopy(e, a, s, NW);
    for (int i = 0; i < NW; i++) {
        mean += s[i];
    }
    mean /= NW;
    for (int i = 0; i < NW; i++) {
        s[i] = (s[i] - mean) * WIN[i];
    }
    fft_padded(s, r, m);
    /* times e^(j w (NW - 1) / 2): the window centred, its transform real; the phase turned on a bin at a time */
    float st = vm_sin(M_PI * (NW - 1) / NFFT), ct = vm_cos(M_PI * (NW - 1) / NFFT), c = 1, sn = 0;
    for (int i = 0; i < NBINS; i++) {
        float t0 = r[i] * c - m[i] * sn;
        m[i] = r[i] * sn + m[i] * c;
        r[i] = t0;
        float t = c * ct - sn * st;
        sn = c * st + sn * ct;
        c = t;
    }
    for (int i = 0; i < POWER_BINS; i++) {
        r[POWER_AT + i] = r[i] * r[i] + m[i] * m[i];
    }
}

static float frame_energy_db(const ambe_encoder *e, long k)
{
    float s[NW], mean = 0, p = 0;
    long a = N * k + CENTER - NW / 2;
    xcopy(e, a, s, NW);
    for (int i = 0; i < NW; i++) {
        mean += s[i];
    }
    mean /= NW;
    for (int i = 0; i < NW; i++) {
        p += (s[i] - mean) * (s[i] - mean) * WIN[i] * WIN[i];
    }
    return 10 * vm_log10(p / NW / (SUM_WIN2 / NW) + 1e-3);
}

/* ---- pitch tracker (py Analyzer.E, track) ---- */

static void compute_E(const ambe_encoder *e, long k, float *E)
{
    float xs[NI + 28] = {0}, s[NI + 7], sw[NI], num0 = 0, raw = 0;
    long a = N * k + CENTER - NI / 2;
    xcopy(e, a - 10, xs, NI + 20);      /* the input, 10 samples more each side for the low-pass */
    for (int i = 0; i < NI; i += 8) {   /* low-passed to 1 kHz */
        v4f v = v4_dup(0), w = v;
        for (int t = 0; t < 21; t++) {
            const v4f h = v4_dup(LPF[t]);
            v = v4_mla(v, h, v4_ld(xs + i + t));
            w = v4_mla(w, h, v4_ld(xs + i + t + 4));
        }
        v4_st(s + i, v);
        v4_st(s + i + 4, w);
    }
    for (int i = 0; i < NI; i++) {
        float x = xs[i + 10];
        sw[i] = s[i] * WI2[i];
        num0 += s[i] * s[i] * WI2[i];
        raw += x * x * WI2[i];
    }
    if (num0 < 1e-6 || num0 < LOWBAND_MIN * raw) {
        for (int i = 0; i < NP; i++) {
            E[i] = 1.0;
        }
        return;
    }
    float r[NI / 2 + 2]; /* 152 lags, 8 at a time */
    for (int t = 0; t <= NI / 2 + 1; t += 8) {
        v4f c = v4_dup(0), d = c;
        const float *q = sw + t;
        int i = 0;
        for (; i + t + 7 < NI; i++) {
            const v4f x = v4_dup(sw[i]);
            c = v4_mla(c, x, v4_ld(q + i));
            d = v4_mla(d, x, v4_ld(q + i + 4));
        }
        v4_st(r + t, c);
        v4_st(r + t + 4, d);
        for (; i + t < NI; i++) {       /* the last ones of the shorter lags */
            for (int m = 0; i + t + m < NI; m++) {
                r[t + m] += sw[i] * sw[i + t + m];
            }
        }
    }
    for (int i = 0; i < NP; i++) {
        float P = P_GRID[i], tot = 0;
        if (P > TRACK_PMAX) {
            E[i] = 1.0;
            continue;
        }
        const int p2 = 2 * PMIN + i;    /* 2 P: the lags P m are halves of a sample */
        for (int lag2 = p2; lag2 <= 2 * (NI / 2); lag2 += p2) {
            int t = lag2 >> 1;
            tot += lag2 & 1 ? r[t] * 0.5f + r[t + 1] * 0.5f : r[t];
        }
        tot = r[0] + 2 * tot;
        E[i] = (num0 - P * tot) / (num0 * (1 - P * SUM_W4));
    }
}

/* E[0..2] = E(P) of frames k .. k + 2, reusing what the last frame computed */
/* E of frames k, k + 1, k + 2 into E[0..2]: those E[] has already moved down, the others computed, one
   compute_E() a call (some 270 000 cycles on the SHARC; three after a pause in the speech). 1 when it did one,
   0 when all were there. e->E_need < 0: not yet moved for frame k. */
static int window_E_step(ambe_encoder *e, long k)
{
    if (e->E_need < 0) {
        long d = k - e->E_frame; /* frames on since: those still there move down (k only rises) */
        e->E_need = 0;
        for (int i = 0; i < 3; i++) {
            if (d >= 0 && d + i <= 2) {
                if (d > 0) {
                    memcpy(e->E[i], e->E[d + i], sizeof(e->E[i]));
                }
            } else {
                e->E_need |= 1 << i;
            }
        }
        e->E_frame = k;
    }
    for (int i = 0; i < 3; i++) {
        if (e->E_need & 1 << i) {
            compute_E(e, k + i, e->E[i]);
            e->E_need &= ~(1 << i);
            return 1;
        }
    }
    return 0;
}

static void best_from(const float *cost, int j, float *val, int *idx)
{
    float best = 0, lj = LOG_P[j];
    int bi = -1;
    for (int i = LO[j]; i < HI[j]; i++) {
        float r = cost[i] + PITCH_JUMP_COST * vm_fabs(LOG_P[i] - lj);
        if (bi < 0 || r < best) {
            best = r;
            bi = i;
        }
    }
    *val = best;
    if (idx) {
        *idx = bi;
    }
}

/* best_from() for every j, its value only: out[j] = the least over LO[j] <= i < HI[j] of
   cost[i] + a |LOG_P[i] - LOG_P[j]|. LOG_P rises with i, so it is the lesser of the least of cost[i] - a LOG_P[i]
   over [LO[j], j], plus a LOG_P[j], and of cost[i] + a LOG_P[i] over [j, HI[j]), less a LOG_P[j]: two sliding
   minimums (LO and HI rise with j), each index in and out of a queue once, not 0.4 P compared for each j. The
   queues compare the floats' bits as whole numbers (order()): the ARM waits for each comparison of floats. */
static inline int32_t order(int32_t bits) /* a float's bits -> a whole number that rises with it */
{
    return bits ^ ((bits >> 31) & 0x7FFFFFFF);
}

static void best_all(const float *cost, float *out)
{
    union {
        float f[NP + 3];
        int32_t i[NP + 3];
    } g;
    int32_t o[NP]; /* order() of g */
    uint8_t q[NP], at[NP + 3]; /* NP < 256 */
    const v4f a = v4_dup(PITCH_JUMP_COST);
    int h = 0, t = 0;
    for (int j = 0; j < NP; j += 4) {
        v4_st(&g.f[j], v4_sub(v4_ld(cost + j), v4_mul(a, v4_ld(LOG_P + j))));
    }
    for (int j = 0; j < NP; j++) {
        const int32_t oj = order(g.i[j]);
        const int lo = LO[j];
        o[j] = oj;
        while (t > h && o[q[t - 1]] >= oj) {
            t--;
        }
        q[t++] = j;
        while (q[h] < lo) {
            h++;
        }
        at[j] = q[h];
    }
    for (int j = 0; j < NP; j++) {
        out[j] = g.f[at[j]] + PITCH_JUMP_COST * LOG_P[j];
    }
    h = t = 0;
    for (int j = 0; j < NP; j += 4) {
        v4_st(&g.f[j], v4_add(v4_ld(cost + j), v4_mul(a, v4_ld(LOG_P + j))));
    }
    for (int j = NP - 1; j >= 0; j--) {
        const int32_t oj = order(g.i[j]);
        const int hi = HI[j];
        o[j] = oj;
        while (t > h && o[q[t - 1]] >= oj) {
            t--;
        }
        q[t++] = j;
        while (q[h] >= hi) {
            h++;
        }
        at[j] = q[h];
    }
    for (int j = 0; j < NP; j += 4) {
        const float r4[4] = {g.f[at[j]], g.f[at[j + 1]], g.f[at[j + 2]], g.f[at[j + 3]]};
        v4f r = v4_sub(v4_ld(r4), v4_mul(a, v4_ld(LOG_P + j))), was = v4_ld(out + j);
        v4_st(out + j, v4_sel(v4_gt(was, r), r, was));
    }
}

static float track(ambe_encoder *e)
{
    const float *E0 = e->E[0], *E1 = e->E[1], *E2 = e->E[2];
    const float a = PITCH_JUMP_COST;
    int i1 = e->hist_i[0], i2 = e->hist_i[1];
    float e1 = e->hist_e[0], e2 = e->hist_e[1];
    (void)i2;
    float cB;
    int iB;
    best_from(E0, i1, &cB, &iB);
    float ceB = cB + e1 + e2;
    float c12[NP4], ceF[NP4];
    best_all(E2, c12);
    for (int j = 0; j < NP; j++) {
        c12[j] += E1[j];
    }
    best_all(c12, ceF);
    for (int i = 0; i < NP; i++) {
        ceF[i] += E0[i];
    }
    int iF = 0;
    for (int i = 1; i < NP; i++) {
        if (ceF[i] < ceF[iF]) {
            iF = i;
        }
    }
    float cF = ceF[iF];
    for (int d = (int)(P_GRID[iF] / PMIN); d > 1; d--) {
        float target = P_GRID[iF] / d;
        int near = (int)(2 * (target - PMIN)); /* the grid has a point each 0.5 */
        int j = near > 1 ? near - 1 : 0;
        for (int i = j + 1; i < NP && i <= near + 2; i++) {
            if (vm_fabs(P_GRID[i] - target) < vm_fabs(P_GRID[j] - target)) {
                j = i;
            }
        }
        float c = ceF[j];
        float r = c / (cF > 1e-9 ? cF : 1e-9);
        if ((c <= 0.85 && r <= 1.7) || (c <= 0.4 && r <= 3.5) || (c <= 0.05 && r <= 5.0)) {
            iF = j;
            break;
        }
    }
    int i = (ceB <= 0.48 || ceB <= ceF[iF] + a * vm_fabs(LOG_P[iF] - LOG_P[i1])) ? iB : iF;
    e->hist_i[1] = i1;
    e->hist_e[1] = e1;
    e->hist_i[0] = i;
    e->hist_e[0] = E0[i];
    e->track_e = E0[i];
    return P_GRID[i];
}

/* ---- pitch refinement (py Analyzer.refine, pitch) ---- */

static float fit_error(const ambe_encoder *enc, float q)
{
    int L = (int)(REFINE_FMAX / ((float)FS / q));
    if (L < 1) {
        L = 1;
    }
    float s[FIT_L][4], se = 0, sn = 0; /* as harmonic_fit(), the errors and energies only */
    fit_sums(enc, 2 * M_PI / q, L, s);
    for (int l = 0; l < L; l++) {
        if (s[l][2] <= 0) {
            continue;
        }
        se += s[l][3] - (s[l][0] * s[l][0] + s[l][1] * s[l][1]) / s[l][2];
        sn += s[l][3];
    }
    return se / (sn > 1e-9 ? sn : 1e-9);
}

/* tuple min of (e, q) */
static void tmin(float *e, float *q, float e2, float q2)
{
    if (e2 < *e || (e2 == *e && q2 < *q)) {
        *e = e2;
        *q = q2;
    }
}

/* refine() of the reference in steps (ambe_enc_step): a few fits a call, each fit_error() a harmonic fit
   over the whole band. The search: 13 periods across p +- 3 %, then 4 halvings of a step either side of the
   best, then a parabola through the best and its two neighbours. Done: rf.e the error, rf.q the period. */
static void refine_start(ambe_encoder *e, float p)
{
    e->rf.ph = 0;
    e->rf.i = 0;
    e->rf.p = p;
}

static int refine_run(ambe_encoder *e, int n)
{
    const float span = 0.03;
    struct ambe_refine *r = &e->rf;
    for (; n > 0; n--) {
        if (r->ph == 0) {
            float qi = r->p * (1 - span) + (2 * r->p * span) * r->i / 12;
            float ei = fit_error(e, qi);
            if (r->i == 0) {
                r->e = ei;
                r->q = qi;
            } else {
                tmin(&r->e, &r->q, ei, qi);
            }
            if (++r->i == 13) {
                r->ph = 1;
                r->i = 0;
                r->step = 0.0025 * r->p;
            }
        } else if (r->ph == 1) {
            if (!(r->i & 1)) {
                r->q0 = r->q;
                r->em = fit_error(e, r->q0 - r->step);
            } else {
                float ep = fit_error(e, r->q0 + r->step);
                tmin(&r->e, &r->q, r->em, r->q0 - r->step);
                tmin(&r->e, &r->q, ep, r->q0 + r->step);
                r->step /= 2;
            }
            if (++r->i == 8) {
                r->ph = 2;
            }
        } else if (r->ph == 2) {
            r->el = fit_error(e, r->q - r->step);
            r->ph = 3;
        } else {
            float el = r->el, er = fit_error(e, r->q + r->step), e0 = r->e;
            float den = el - 2 * e0 + er;
            if (den > 0) {
                float t = 0.5 * (el - er) / den;
                r->q += r->step * (t > 1 ? 1 : t < -1 ? -1 : t);
            }
            float m = e0 < el ? e0 : el;
            r->e = m < er ? m : er;
            return 1;
        }
    }
    return 0;
}

/* the end of the reference's pitch(): the second harmonic taken for the pitch when the odd harmonics are weak;
   the pitch held while the track is poor */
static float pitch_end(ambe_encoder *e, float w0)
{
    if (4 * M_PI / w0 <= TRACK_PMAX) {
        /* the second harmonic taken for the pitch: w0 / 2 when its odd harmonics have energy */
        float h = w0 / 2;
        int n = (int)(2000 / (FS * h / (2 * M_PI)));
        float ar[64], ai[64], er[64], en[64];
        harmonic_fit(e, h, n, ar, ai, er, en);
        float odd = 0, even = 0;
        for (int l = 1; l <= n; l++) {
            float f = l * FS * h / (2 * M_PI);
            float p2 = f >= 400 ? ar[l] * ar[l] + ai[l] * ai[l] : 0;
            if (l & 1) {
                odd += p2;
            } else {
                even += p2;
            }
        }
        int near = e->have_last && vm_fabs(vm_log(h / e->last_w0)) < vm_fabs(vm_log(w0 / e->last_w0));
        if (near && even > 0 && odd > even * vm_pow(10, -HALF_ODD_DB / 10)) {
            w0 = h;
        }
    }
    if (e->track_e > HOLD_E && e->have_last) {
        w0 = e->last_w0;
    }
    e->prev_p = 2 * M_PI / w0;
    e->last_w0 = w0;
    e->have_last = 1;
    return w0;
}

/* ---- the rate: AMBE+2 3600x2450 (DMR) or D-STAR's AMBE 3600x2400 (ambe_enc_init_dstar()) ---- */

/* What differs between the two for the encoder (OpenDMR vocoder 70e99dd): the pitch codes, L, the voicing
   patterns, the codebooks; set for the frame being encoded (one encoder runs at a time). D-STAR's codebooks are
   Q12 tables (ambe_dstar_tables.c): in floats here, made once (dstar_tables()). */
typedef struct {
    int nb0;                    /* voiced pitch codes 0 .. nb0 - 1 */
    int nvuv;                   /* voicing codes */
    int ndg;                    /* gain codes */
    const float *dg;
    const float (*prba24)[3];
    const float (*prba58)[4];
    const float (*hoc[4])[4];
    int hoc_n[4];               /* the codes searched */
    int hoc_step[4];            /* code c is row c x step (D-STAR's b8: 3 bits, the table's even rows) */
} rate_t;

/* Made by dstar_tables() before the first D-STAR encoder reads them
 * (ambe_enc_init_dstar, dstar_ready: in .bss, 0 at every start), so they
 * need not be cleared: out of the 6 MB's .bss (9472 bytes) into RAM no one
 * else uses while the program runs, as imbe_dec.c's scratch is
 * (rtos/app.ld): the biggest in .highram, the other three in .lowram */
static float DSTAR_PRBA24[512][3] __attribute__((section(".highram"), aligned(4)));
static float DSTAR_DG[64] __attribute__((section(".lowram"), aligned(4)));
static float DSTAR_PRBA58[128][4] __attribute__((section(".lowram"), aligned(4)));
static float DSTAR_HOC[4][16][4] __attribute__((section(".lowram"), aligned(4)));
static int dstar_ready;

static const rate_t RATE_DMR = {120, 32, 32, AmbeDg, AmbePRBA24, AmbePRBA58,
                                {AmbeHOCb5, AmbeHOCb6, AmbeHOCb7, AmbeHOCb8}, {32, 16, 16, 8}, {1, 1, 1, 1}};
static const rate_t RATE_DSTAR = {126, 16, 64, DSTAR_DG, DSTAR_PRBA24, DSTAR_PRBA58,
                                  {DSTAR_HOC[0], DSTAR_HOC[1], DSTAR_HOC[2], DSTAR_HOC[3]}, {16, 16, 16, 8},
                                  {1, 1, 1, 2}};
static const rate_t *rate = &RATE_DMR;
static int dstar_rate;          /* rate == &RATE_DSTAR */

static void dstar_tables(void)
{
    static const short (*const hoc[4])[4] = {DstarHOCb5Q12, DstarHOCb6Q12, DstarHOCb7Q12, DstarHOCb8Q12};

    for (int c = 0; c < 64; c++) {
        DSTAR_DG[c] = DstarDgQ12[c] / 4096.0f;
    }
    for (int c = 0; c < 512; c++) {
        for (int i = 0; i < 3; i++) {
            DSTAR_PRBA24[c][i] = DstarPRBA24Q12[c][i] / 4096.0f;
        }
    }
    for (int c = 0; c < 128; c++) {
        for (int i = 0; i < 4; i++) {
            DSTAR_PRBA58[c][i] = DstarPRBA58Q12[c][i] / 4096.0f;
        }
    }
    for (int t = 0; t < 4; t++) {
        for (int c = 0; c < 16; c++) {
            for (int i = 0; i < 4; i++) {
                DSTAR_HOC[t][c][i] = hoc[t][c][i] / 4096.0f;
            }
        }
    }
    dstar_ready = 1;
}

static float f0_of(int b0) /* cycles a sample */
{
    return dstar_rate ? (float)DstarW0Q32[b0] * (1.0f / 4294967296.0f) : AmbeW0table[b0];
}

static int L_of(int b0)
{
    return dstar_rate ? DstarLtable[b0] : AmbeLtable[b0];
}

static int vuv(int c, int j) /* voicing code c's decision for band j (0 .. 7) */
{
    j = j > 7 ? 7 : j;
    return dstar_rate ? (c >> (3 - (j >> 1))) & 1 : AmbeVuv[c][j];
}

/* ---- harmonics: voicing and amplitudes (py Analyzer.harmonics) ---- */

static int nearest_b0(float w0)
{
    float f = w0 / (2 * M_PI), lw = vm_log(f), bd = 0;
    /* the codes' pitch falls as they rise: the first at or below f, by halving; the nearest is it or one beside */
    int lo = 0, hi = rate->nb0;
    while (lo < hi) {
        int m = (lo + hi) / 2;
        if (f0_of(m) > f) {
            lo = m + 1;
        } else {
            hi = m;
        }
    }
    int first = lo > 2 ? lo - 2 : 0, best = first;
    for (int i = first; i < rate->nb0 && i <= lo + 1; i++) {
        float d = vm_fabs(vm_log(f0_of(i)) - lw);
        if (i == first || d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

/* -> b0 of w0 and L; voiced[1..L], log2a[1..L], en[1..L] */
static int harmonics(ambe_encoder *e, float w0, float level, float track_e,
                     int *voiced, float *log2a, float *en)
{
    int b0 = nearest_b0(w0);
    w0 = 2 * M_PI * f0_of(b0);
    int L = L_of(b0);
    float ar[64], ai[64], err[64];
    harmonic_fit(e, w0, L, ar, ai, err, en);
    float e_b[9] = {0}, n_b[9] = {0};
    int band[64];
    for (int l = 1; l <= L; l++) {
        band[l] = (int)(l * w0 / (2 * M_PI) * 16);
        if (band[l] > 8) {
            band[l] = 8;
        }
        e_b[band[l]] += err[l];
        n_b[band[l]] += en[l];
    }
    float quiet = (level - QUIET_NONE) / (QUIET_FULL - QUIET_NONE);
    quiet = quiet < 0 ? 0 : quiet > 1 ? 1 : quiet;
    if (track_e > (2 * M_PI / w0 >= LONG_P ? LONG_MAX_E : VOICE_MAX_E)) {
        quiet = 0;
    }
    float r = (VOICE_E_NONE - track_e) / (VOICE_E_NONE - VOICE_E_FULL);
    quiet *= r < 0 ? 0 : r > 1 ? 1 : r;
    int vb[8];
    for (int b = 0; b < 8; b++) {
        float thr = VOICED_ERR * quiet * (e->prev_bands[b] ? VOICING_HYSTERESIS : 1 / VOICING_HYSTERESIS);
        vb[b] = e_b[b] < thr * n_b[b];
        e->prev_bands[b] = vb[b];
    }
    for (int l = 1; l <= L; l++) {
        voiced[l] = vb[band[l] < 7 ? band[l] : 7] && en[l] > 0;
        float a = voiced[l] ? 2 * vm_sqrt(ar[l] * ar[l] + ai[l] * ai[l]) / (dstar_rate ? DSTAR_OUT_GAIN : OUT_GAIN)
                            : vm_sqrt(4 * en[l] / (NFFT * SUM_WIN2)) / (dstar_rate ? DSTAR_OUT_GAIN : OUT_GAIN);
        log2a[l] = vm_log2(a > 1e-3 ? a : 1e-3);
    }
    return b0;
}

static void noise_amplitudes(const ambe_encoder *e, float *log2a)
{
    float ar[16], ai[16], err[16], en[16];
    harmonic_fit(e, 2 * M_PI / 32, 14, ar, ai, err, en);
    for (int l = 1; l <= 14; l++) {
        float a = vm_sqrt(4 * en[l] / (NFFT * SUM_WIN2)) / OUT_GAIN;
        log2a[l] = vm_log2(a > 1e-3 ? a : 1e-3);
    }
}

/* ---- quantizer (py Quantizer) ---- */

static const float *hoc_table(int i, int c)
{
    return rate->hoc[i][c * rate->hoc_step[i]];
}

/* C(k) = 1/J sum_j x(j) cos(pi k (j - 0.5) / J), k = 0..J-1 and under AMBE_KMAX (the quantizer takes no more) */
static void dct(const float *x, int J, float *C)
{
    for (int k = 0; k < J && k < AMBE_KMAX; k++) {
        const float *cs = ambe_dct_cos(J, k);
        float s = 0;
        for (int j = 0; j < J; j++) {
            s += x[j] * cs[j];
        }
        C[k] = s / J;
    }
}

/* the decoder's residual T(1..L) = A24 G(2..4) + A58 G(5..8) + sum_i H_i HOC_i, every column centred (mean over
   l taken out, as the decoder takes out the mean of T) */
static void recon_matrices(int L, float A24[][4], float A58[][4], float H[4][57][4], int *hn)
{
    float CR[8][8];
    for (int i = 1; i <= 8; i++) {
        for (int m = 1; m <= 8; m++) {
            CR[i - 1][m - 1] = (m == 1 ? 1 : 2) * ambe_cos8[m - 1][i - 1];
        }
    }
    const float rc = 1 / (2 * vm_sqrt(2.0));
    float Cg[8][8];
    for (int i = 0; i < 4; i++) {
        for (int m = 0; m < 8; m++) {
            Cg[2 * i][m] = 0.5 * CR[2 * i][m] + 0.5 * CR[2 * i + 1][m];
            Cg[2 * i + 1][m] = rc * CR[2 * i][m] - rc * CR[2 * i + 1][m];
        }
    }
    float A[57][8];
    memset(A, 0, sizeof(A));
    memset(H, 0, sizeof(float) * 4 * 57 * 4);
    int s = 0;
    for (int i = 0; i < 4; i++) {
        int J = AmbeLmprbl[L][i];
        int n = (J < 6 ? J : 6) - 2;
        hn[i] = n > 0 ? n : 0;
        for (int jj = 1; jj <= J; jj++) {
            float idct[AMBE_KMAX];
            for (int k = 1; k <= J && k <= AMBE_KMAX; k++) {
                idct[k - 1] = (k == 1 ? 1 : 2) * ambe_dct_cos(J, k - 1)[jj - 1];
            }
            for (int m = 0; m < 8; m++) {
                A[s + jj - 1][m] += idct[0] * Cg[2 * i][m] + (J >= 2 ? idct[1] * Cg[2 * i + 1][m] : 0);
            }
            for (int c = 0; c < n; c++) {
                H[i][s + jj - 1][c] = idct[2 + c];
            }
        }
        s += J;
    }
    for (int l = 0; l < L; l++) {
        for (int c = 0; c < 3; c++) {
            A24[l][c] = A[l][1 + c];
        }
        A24[l][3] = 0;
        for (int c = 0; c < 4; c++) {
            A58[l][c] = A[l][4 + c];
        }
    }
    /* centre the columns */
    for (int c = 0; c < 4; c++) {
        float m24 = 0, m58 = 0, mh[4] = {0};
        for (int l = 0; l < L; l++) {
            if (c < 3) {
                m24 += A24[l][c];
            }
            m58 += A58[l][c];
            for (int i = 0; i < 4; i++) {
                mh[i] += H[i][l][c];
            }
        }
        for (int l = 0; l < L; l++) {
            if (c < 3) {
                A24[l][c] -= m24 / L;
            }
            A58[l][c] -= m58 / L;
            for (int i = 0; i < 4; i++) {
                H[i][l][c] -= mh[i] / L;
            }
        }
    }
}

/* indices of the k smallest of v[0..n), ascending */
static int smallest(const float *v, int n, int k, int *out)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        if (m < k || v[i] < v[out[m - 1]]) {
            int p = m < k ? m++ : k - 1;
            while (p > 0 && v[out[p - 1]] > v[i]) {
                out[p] = out[p - 1];
                p--;
            }
            out[p] = i;
        }
    }
    return m;
}

/* Gram matrix G = X' W X and b = X' W t of the n columns X[.][c] (3: the fourth is 0), W the weights or NULL (1) */
static void gram(const float *w, float X[][4], int n, const float *t, int L, float G[4][4], float *bv)
{
    v4f g0 = v4_dup(0), g1 = g0, g2 = g0, g3 = g0, b = g0;
    for (int l = 0; l < L; l++) {
        const v4f x = v4_ld(X[l]), wx = w ? v4_mul(v4_dup(w[l]), x) : x;
        float c[4];
        v4_st(c, wx);
        g0 = v4_mla(g0, v4_dup(c[0]), x);
        g1 = v4_mla(g1, v4_dup(c[1]), x);
        g2 = v4_mla(g2, v4_dup(c[2]), x);
        g3 = v4_mla(g3, v4_dup(c[3]), x);
        b = v4_mla(b, wx, v4_dup(t[l]));
    }
    v4_st(G[0], g0);
    v4_st(G[1], g1);
    v4_st(G[2], g2);
    v4_st(G[3], g3);
    for (int c = 0; c < 4; c++) {
        for (int d = 0; d < c; d++) {
            G[c][d] = G[d][c];
        }
    }
    float b4[4];
    v4_st(b4, b);
    for (int c = 0; c < n; c++) {
        bv[c] = b4[c];
    }
}

/* v' G v - 2 bv' v for v of n = 3 or 4: written out (the same sums in the same order as a loop), as the
   quantizer takes it some 800 times a frame */
static float quad(float G[4][4], const float *bv, const float *v, int n)
{
    float v0 = v[0], v1 = v[1], v2 = v[2];
    if (n == 3) {
        return v0 * (G[0][0] * v0 + G[0][1] * v1 + G[0][2] * v2 - 2 * bv[0]) +
               v1 * (G[1][0] * v0 + G[1][1] * v1 + G[1][2] * v2 - 2 * bv[1]) +
               v2 * (G[2][0] * v0 + G[2][1] * v1 + G[2][2] * v2 - 2 * bv[2]);
    }
    float v3 = v[3];
    return v0 * (G[0][0] * v0 + G[0][1] * v1 + G[0][2] * v2 + G[0][3] * v3 - 2 * bv[0]) +
           v1 * (G[1][0] * v0 + G[1][1] * v1 + G[1][2] * v2 + G[1][3] * v3 - 2 * bv[1]) +
           v2 * (G[2][0] * v0 + G[2][1] * v1 + G[2][2] * v2 + G[2][3] * v3 - 2 * bv[2]) +
           v3 * (G[3][0] * v0 + G[3][1] * v1 + G[3][2] * v2 + G[3][3] * v3 - 2 * bv[3]);
}

/* quad() of each of a codebook's cnt entries (a multiple of 4; n = 3 or 4 floats each), four at a time */
static void quad_all(float G[4][4], const float *bv, const float *tab, int n, int cnt, float *out)
{
    v4f g[4][4], b2[4];
    for (int c = 0; c < n; c++) {
        for (int d = 0; d < n; d++) {
            g[c][d] = v4_dup(G[c][d]);
        }
        b2[c] = v4_dup(2 * bv[c]);
    }
    for (int i = 0; i < cnt; i += 4, tab += 4 * n) {
        v4f v[4], s = v4_dup(0);
        if (n == 3) {
            v4_ld3(tab, v);
        } else {
            v4_ld4(tab, v);
        }
        for (int c = 0; c < n; c++) {
            v4f q = v4_mla(v4_mla(v4_mul(g[c][0], v[0]), g[c][1], v[1]), g[c][2], v[2]);
            if (n == 4) {
                q = v4_mla(q, g[c][3], v[3]);
            }
            q = v4_mul(v[c], v4_sub(q, b2[c]));
            s = c ? v4_add(s, q) : q;
        }
        v4_st(out + i, s);
    }
}

/* PRBA and HOC by the weighted error of the reconstructed residual (py Quantizer._weighted): sum_l w_l (T_l - r_l)^2
   with the means taken out, w_l = (M_l / max M)^0.5. b3 among its 32 best unweighted entries, b4 among its 16 best,
   every pair; then each block's HOC given the rest. The errors are quadratic forms in the 3 or 4 codebook values. */
/* weighted() in two steps (ambe_enc_step), its state here: the matrices, the weights and the target, and the
   candidates the first step picks */
static float A24[57][4], A58[57][4], H[4][57][4];
static int recon_L, recon_hn[4]; /* the L they were made for (0: none yet) */
static struct {
    int b[9], L, silence, hn[4], c3[32], c4[16];
    float r[58], w[57], rc[57], target[57];
    ambe_parms keep;
} Q;

static void weighted_a(int *b, const float *r, const float *log2ml, int L)
{
    float *w = Q.w, *rc = Q.rc, *target = Q.target;
    int *hn = Q.hn, *c3 = Q.c3, *c4 = Q.c4;
    if (L != recon_L) { /* they hang on L only: kept from the last frame when it had as many harmonics */
        recon_matrices(L, A24, A58, H, recon_hn);
        recon_L = L;
    }
    memcpy(hn, recon_hn, sizeof(recon_hn));
    float mx = log2ml[1], rm = 0; /* vm_pow(2, y) is vm_exp2(y): vm_log2(2) is 1 */
    for (int l = 1; l <= L; l++) {
        mx = log2ml[l] > mx ? log2ml[l] : mx;
        rm += r[l];
    }
    rm /= L;
    for (int l = 0; l < L; l++) {
        w[l] = vm_exp2(0.5 * (log2ml[l + 1] - mx));
        rc[l] = r[l + 1] - rm;
        target[l] = rc[l];
    }
    for (int i = 0; i < 4; i++) {
        const float *h = hoc_table(i, b[5 + i]);
        for (int l = 0; l < L; l++) {
            target[l] -= H[i][l][0] * h[0] + H[i][l][1] * h[1] + H[i][l][2] * h[2] + H[i][l][3] * h[3];
        }
    }
    /* candidates: the best unweighted entries */
    float G[4][4], g[4], e24[512], e58[128];
    gram(NULL, A24, 3, target, L, G, g);
    quad_all(G, g, rate->prba24[0], 3, 512, e24);
    gram(NULL, A58, 4, target, L, G, g);
    quad_all(G, g, rate->prba58[0], 4, 128, e58);
    smallest(e24, 512, 32, c3);
    smallest(e58, 128, 16, c4);
}

static void weighted_b(int *b, int L)
{
    const float *w = Q.w, *rc = Q.rc, *target = Q.target;
    const int *hn = Q.hn, *c3 = Q.c3, *c4 = Q.c4;
    /* every pair, weighted: |t - A24 v - A58 u|^2_w = const + q(v) + q(u) + 2 v' (A24' W A58) u */
    float Gv[4][4], gv[4], Gu[4][4], gu[4], X[4][4] = {{0}};
    gram(w, A24, 3, target, L, Gv, gv);
    gram(w, A58, 4, target, L, Gu, gu);
    for (int c = 0; c < 3; c++) {
        for (int d = 0; d < 4; d++) {
            float s = 0;
            for (int l = 0; l < L; l++) {
                s += w[l] * A24[l][c] * A58[l][d];
            }
            X[c][d] = s;
        }
    }
    float qu[16];
    for (int j = 0; j < 16; j++) {
        qu[j] = quad(Gu, gu, rate->prba58[c4[j]], 4);
    }
    float best = 0;
    int have = 0, b3 = 0, b4 = 0;
    for (int a = 0; a < 32; a++) {
        const float *v = rate->prba24[c3[a]];
        float qv = quad(Gv, gv, v, 3), xv[4];
        for (int d = 0; d < 4; d++) {
            xv[d] = 2 * (X[0][d] * v[0] + X[1][d] * v[1] + X[2][d] * v[2]);
        }
        float bj = 0;
        int jbest = -1;
        for (int j = 0; j < 16; j++) {
            const float *u = rate->prba58[c4[j]];
            float s = qv + qu[j] + xv[0] * u[0] + xv[1] * u[1] + xv[2] * u[2] + xv[3] * u[3];
            if (jbest < 0 || s < bj) {
                bj = s;
                jbest = j;
            }
        }
        if (!have || bj < best) {
            best = bj;
            b3 = c3[a];
            b4 = c4[jbest];
            have = 1;
        }
    }
    b[3] = b3;
    b[4] = b4;
    /* each block's HOC given the rest */
    float base[57];
    for (int l = 0; l < L; l++) {
        const float *v = rate->prba24[b3], *u = rate->prba58[b4];
        base[l] = rc[l] - (A24[l][0] * v[0] + A24[l][1] * v[1] + A24[l][2] * v[2]) -
                  (A58[l][0] * u[0] + A58[l][1] * u[1] + A58[l][2] * u[2] + A58[l][3] * u[3]);
    }
    for (int i = 0; i < 4; i++) {
        if (hn[i] == 0) {
            continue;
        }
        float rest[57];
        for (int l = 0; l < L; l++) {
            rest[l] = base[l];
        }
        for (int m = 0; m < 4; m++) {
            if (m == i) {
                continue;
            }
            const float *h = hoc_table(m, b[5 + m]);
            for (int l = 0; l < L; l++) {
                rest[l] -= H[m][l][0] * h[0] + H[m][l][1] * h[1] + H[m][l][2] * h[2] + H[m][l][3] * h[3];
            }
        }
        float Gh[4][4], gh[4], bv = 0;
        gram(w, H[i], 4, rest, L, Gh, gh);
        int bc = -1;
        for (int c = 0; c < rate->hoc_n[i]; c++) {
            float q = quad(Gh, gh, hoc_table(i, c), 4);
            if (bc < 0 || q < bv) {
                bv = q;
                bc = c;
            }
        }
        b[5 + i] = bc;
    }
}

/* b0 given (or 124 for silence); voiced, log2ml, weight for harmonics 1..L -> 49 bits; updates the mirror */
static void quantize_a(ambe_encoder *e, int b0, const int *vl, const float *log2ml, const float *weight)
{
    int *b = Q.b;
    memset(Q.b, 0, sizeof(Q.b));
    int silence = b0 == 124;
    int L;
    float f0 = 0;
    b[0] = b0;
    if (silence) {
        b[1] = 16;
        L = 14;
    } else {
        f0 = f0_of(b0);
        L = L_of(b0);
        /* each code's cost: the weights of the harmonics it has the other way, summed for four codes at a time */
        uint32_t vm[8][32]; /* band j, code c: all ones when voiced */
        float s[32] = {0}, best = 0;
        const int nc = rate->nvuv; /* 16 or 32 */
        for (int j = 0; j < 8; j++) {
            for (int c = 0; c < nc; c++) {
                vm[j][c] = vuv(c, j) ? 0xFFFFFFFFu : 0;
            }
        }
        for (int l = 1; l <= L; l++) {
            int j = (int)(l * 16.0 * f0);
            const uint32_t *m = vm[j > 7 ? 7 : j];
            const v4m have = v4_dupmask(vl[l] ? 0xFFFFFFFFu : 0);
            const v4f wl = v4_dup(weight[l]);
            for (int c = 0; c < nc; c += 4) {
                v4_st(s + c, v4_add(v4_ld(s + c), v4_and(v4_xor(v4_ldmask(m + c), have), wl)));
            }
        }
        for (int c = 0; c < nc; c++) {
            if (c == 0 || s[c] < best) {
                best = s[c];
                b[1] = c;
            }
        }
    }
    ambe_parms *prev = &e->qprev;
    float mean = 0;
    for (int l = 1; l <= L; l++) {
        mean += log2ml[l];
    }
    float gamma = mean / L + 0.5 * vm_log2((float)L);
    float bd = 0;
    for (int c = 0; c < rate->ndg; c++) {
        float d = vm_fabs(rate->dg[c] - (gamma - 0.5 * prev->gamma));
        if (c == 0 || d < bd) {
            bd = d;
            b[2] = c;
        }
    }
    /* prediction (eq. 40-43) and the residual */
    float lm[58];
    for (int l = 0; l < 58; l++) {
        lm[l] = prev->log2Ml[l];
    }
    for (int l = prev->L + 1; l <= L; l++) {
        lm[l] = lm[prev->L];
    }
    lm[0] = lm[1];
    float *r = Q.r;
    for (int l = 1; l <= L; l++) {
        float fl = ((float)prev->L / L) * l;
        int ki = (int)fl;
        float dd = fl - ki;
        r[l] = log2ml[l] - (dstar_rate ? AMBE_DSTAR_RHO : AMBE_RHO) * ((1 - dd) * lm[ki] + dd * lm[ki + 1]);
    }
    /* the HOC of each block's DCT as a start (the targets of weighted(), which picks b3, b4 and then the HOC) */
    float C[4][17], bv = 0;
    int s = 1;
    for (int i = 0; i < 4; i++) {
        int J = AmbeLmprbl[L][i];
        dct(&r[s], J, C[i]);
        s += J;
    }
    for (int i = 0; i < 4; i++) {
        int J = AmbeLmprbl[L][i];
        int n = (J < 6 ? J : 6) - 2;
        if (n <= 0) {
            continue;
        }
        for (int c = 0; c < rate->hoc_n[i]; c++) {
            const float *h = hoc_table(i, c);
            float d = 0;
            for (int t = 0; t < n; t++) {
                d += (h[t] - C[i][2 + t]) * (h[t] - C[i][2 + t]);
            }
            if (c == 0 || d < bv) {
                bv = d;
                b[5 + i] = c;
            }
        }
    }
    weighted_a(b, r, log2ml, L);
    Q.L = L;
    Q.silence = silence;
}

static void quantize_b(ambe_encoder *e, uint8_t d49[49])
{
    ambe_parms *prev = &e->qprev;
    weighted_b(Q.b, Q.L);
    ambe_parms keep = *prev;
    if (dstar_rate) {
        ambe_dstar_pack_b(Q.b, d49);
        ambe_dstar_decode_parms(d49, &e->qcur, prev);
    } else {
        ambe_pack_b(Q.b, d49);
        ambe_decode_parms(d49, &e->qcur, prev);
    }
    *prev = Q.silence ? keep : e->qcur;
}

/* ---- the stream ---- */

void ambe_enc_init(ambe_encoder *e)
{
    if (!tables_ready) {
        make_tables();
    }
    memset(e, 0, sizeof(*e));
    e->E_frame = -100;
    int i100 = 0;
    for (int i = 1; i < NP; i++) {
        if (vm_fabs(P_GRID[i] - 100) < vm_fabs(P_GRID[i100] - 100)) {
            i100 = i;
        }
    }
    e->hist_i[0] = e->hist_i[1] = i100;
    ambe_parms_init(&e->qcur);
    ambe_parms_init(&e->qprev);
}

/* The input's DC taken out (a microphone's bias, 2500 on the DM-32: with the click at the start of a transmission it
   threw the pitch tracker off to P = 20 and every band went unvoiced; DVSI's encoder high-passes its input too):
   y = x - x1 + (1 - 1/128) y1, about 10 Hz, in integers so that all three encoders agree (py dc_block()) */
#define DC_POLE 32512 /* (1 - 1/128) in Q15 */

static int16_t dc_block(ambe_encoder *e, int16_t x)
{
    e->dc_y = ((int64_t)(x - e->dc_x) << 15) + ((e->dc_y * DC_POLE) >> 15);
    e->dc_x = x;
    int64_t y = e->dc_y >> 15;
    return (int16_t)(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
}

void ambe_enc_init_dstar(ambe_encoder *e)
{
    if (!dstar_ready) {
        dstar_tables();
    }
    ambe_enc_init(e);
    e->dstar = 1;
}

/* D-STAR's silence frame (JARL STD 7.0 6.6), as sent */
static const uint8_t DSTAR_SILENCE[9] = {0x9E, 0x8D, 0x32, 0x88, 0x26, 0x1A, 0x3F, 0x61, 0xE8};

int ambe_enc_put(ambe_encoder *e, const int16_t in[AMBE_N])
{
    while (e->st) { /* the last frame not finished: finish it, its bits lost */
        uint8_t lost[9];
        ambe_enc_step(e, lost);
    }
    memmove(e->x, e->x + N, sizeof(float) * (AMBE_ENC_HIST - N));
    if (e->n_in == 0) {
        e->dc_x = in[0]; /* the DC there from the start: no step into the blocker */
    }
    for (int i = 0; i < N; i++) {
        e->x[AMBE_ENC_HIST - N + i] = dc_block(e, in[i]);
    }
    e->n_in += N;
    long k = e->n_in / N - 1 - AMBE_ENC_DELAY;
    if (k < 0) {
        return 0;
    }
    /* voice activity (py vad, peak_level) */
    float edb = frame_energy_db(e, k);
    if (!e->have_level) {
        e->floor_db = e->peak_db = edb;
        e->have_level = 1;
    } else {
        e->floor_db = edb < e->floor_db + FLOOR_RISE ? edb : e->floor_db + FLOOR_RISE;
        e->peak_db = edb > e->peak_db - PEAK_DECAY ? edb : e->peak_db - PEAK_DECAY;
    }
    float thr = e->floor_db + VAD_MARGIN;
    thr = e->peak_db - VAD_BELOW_PEAK > thr ? e->peak_db - VAD_BELOW_PEAK : thr;
    thr = VAD_MIN_DB > thr ? VAD_MIN_DB : thr;
    int raw = edb > thr;
    e->speech = raw || e->last_raw;
    e->last_raw = raw;
    e->level = edb - e->peak_db;
    e->fk = k;
    spectrum(e, k);
    e->st = e->speech ? ST_TRACK : ST_NOISE;
    e->E_need = -1;
    return 1;
}

int ambe_enc_step(ambe_encoder *e, uint8_t out9[9])
{
    uint8_t d49[49];

    rate = e->dstar ? &RATE_DSTAR : &RATE_DMR;
    dstar_rate = e->dstar;
    switch (e->st) {
    case ST_TRACK:
        if (window_E_step(e, e->fk)) {
            return 0;
        }
        refine_start(e, track(e));
        e->st = ST_REFINE;
        return 0;
    case ST_REFINE:
        if (!refine_run(e, REFINE_FITS)) {
            return 0;
        }
        e->err = e->rf.e;
        e->w0 = 2 * M_PI / e->rf.q;
        e->m = e->err < SUBMULT_MAXERR ? 3 : 1; /* periodic: a sub-multiple tried; SUBMULT_MAX_E is off */
        e->st = ST_SUBMULT;
        return 0;
    case ST_SUBMULT: /* the period divided by 3, else by 2, refined: taken if it fits about as well */
        for (; e->m >= 2; e->m--) {
            float pm = 2 * M_PI / e->w0 / e->m;
            if (pm >= PMIN) {
                refine_start(e, pm);
                e->st = ST_SUBREFINE;
                return 0;
            }
        }
        e->st = ST_HARMONICS;
        return 0;
    case ST_SUBREFINE:
        if (!refine_run(e, REFINE_FITS)) {
            return 0;
        }
        if (e->rf.e < e->err + SUBMULT_TOL) {
            e->err = e->rf.e;
            e->w0 = 2 * M_PI / e->rf.q;
            e->st = ST_HARMONICS;
        } else {
            e->m--;
            e->st = ST_SUBMULT;
        }
        return 0;
    case ST_HARMONICS:
        e->b0 = harmonics(e, pitch_end(e, e->w0), e->level, e->track_e, e->voiced, e->log2a, e->en);
        e->st = ST_QUANTIZE;
        return 0;
    case ST_QUANTIZE:
        quantize_a(e, e->b0, e->voiced, e->log2a, e->en);
        e->st = ST_PAIRS;
        return 0;
    case ST_PAIRS:
        quantize_b(e, d49);
        break;
    case ST_NOISE:
        if (e->dstar) { /* no silence code in D-STAR's AMBE: its standard silence frame (the mirror decodes it) */
            memcpy(out9, DSTAR_SILENCE, 9);
            ambe_dstar_decode_frame(out9, d49);
            ambe_dstar_decode_parms(d49, &e->qcur, &e->qprev);
            e->qprev = e->qcur;
            e->st = ST_NONE;
            return 1;
        }
        noise_amplitudes(e, e->log2a);
        quantize_a(e, 124, NULL, e->log2a, NULL);
        e->st = ST_PAIRS;
        return 0;
    default:
        return -1;
    }
    if (e->dstar) {
        ambe_dstar_encode_frame(d49, out9);
    } else {
        ambe_encode_frame(d49, out9);
    }
    e->st = ST_NONE;
    return 1;
}

int ambe_enc_frame(ambe_encoder *e, const int16_t in[AMBE_N], uint8_t out9[9])
{
    if (!ambe_enc_put(e, in)) {
        return 0;
    }
    while (ambe_enc_step(e, out9) != 1) {
    }
    return 1;
}
