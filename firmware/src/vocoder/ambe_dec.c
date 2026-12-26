/*
 * AMBE+2 decoder: 9 bytes -> 160 samples (py/ambe_decoder.py Decoder with its defaults: mbelib's parameter
 * decoding, full-strength spectral enhancement, voiced harmonics as sinusoids (phase-continuous below the 8th
 * harmonic, a fixed phase offset each), unvoiced bands as shaped noise, silence frames 12 dB down without touching
 * the prediction, tone frames, a 4th-order 120 Hz high-pass).
 * The noise comes from our own generator, so the output is not sample-exact against the Python.
 */
#include <string.h>

#include "ambe.h"
#include "vmath.h"
#include "vsimd.h"
#include "ambe_tables.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define N AMBE_N
#define GAIN 2.35
#define UV_GAIN 0.77
#define SILENCE_GAIN 0.25
#define INTERP_MAX 8

/* numpy default_rng(12345).uniform(-pi, pi, 58), [0] = 0 (py PHASE_DISP) */
static const float PHASE_DISP[58] = {
    0, -1.1513413075988739, 1.8684022723757732, 1.1074407575842988, -0.6841788717502677, -1.0504610719949992,
    0.61769211610616948, -1.9683071622563955, 1.0854582374791386, 2.7759292717339115, -1.5818188268589761,
    2.8204034578689541, 1.0507839081303949, -2.5390481536760139, -0.36543215499505832, 2.4283249506386113,
    1.2406369293099075, -1.0903031508716263, 1.46981399877098, -1.7584439353097627, -2.6289188530965482,
    -2.136938962232406, -1.0046801685133291, -0.21869786524853163, -1.4676199631095441, 1.9840816583527605,
    -1.9270881868457901, -2.3281144564190939, -2.5656460334963844, 0.6193210952172592, 2.228909121403631,
    0.63850509270728395, 2.7142629235622007, 1.4123429453412095, 2.265410739929778, 2.697608966674812,
    0.29019525366350374, 2.7499803038793873, -0.03149170125543499, -1.4214250158689081, -0.30298331668779266,
    1.0369701386166659, -1.0625436210002133, 2.5349762877002604, -1.5263479726369631, -1.0063882357533678,
    -1.5151687825230518, -0.90825655331515165, -3.110036400170558, 0.80804618192363042, -1.367329775294698,
    -2.7137850833993262, 0.73405811335010807, -2.0337017087298941, -1.2290640113355771, -0.37141912136370347,
    -2.1978435111206545, -1.7723052230410361};

/* dual tones: index 128..163 -> (higher, lower) Hz (py ambe_tone.DUAL) */
static const uint16_t DUAL[36][2] = {
    {1336, 941}, {1209, 697}, {1336, 697}, {1477, 697}, {1209, 770}, {1336, 770}, {1477, 770}, {1209, 852},
    {1336, 852}, {1477, 852}, {1633, 697}, {1633, 770}, {1633, 852}, {1633, 941}, {1209, 941}, {1477, 941},
    {1162, 820}, {1052, 606}, {1162, 606}, {1279, 606}, {1052, 672}, {1162, 672}, {1279, 672}, {1052, 743},
    {1162, 743}, {1279, 743}, {1430, 606}, {1430, 672}, {1430, 743}, {1430, 820}, {1052, 820}, {1279, 820},
    {440, 350}, {480, 440}, {620, 480}, {490, 350}};

/* ---- random numbers ---- */

static float rnd_uniform(ambe_decoder *d)
{
    uint32_t x = d->rng; /* xorshift32 */
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    d->rng = x;
    return (x >> 8) * (1.0 / 16777216.0);
}

static float rnd_phase(ambe_decoder *d)
{
    return rnd_uniform(d) * 2 * M_PI - M_PI;
}

/* a normal pair's radius from a uniform u */
static float normal_r(float u)
{
    return vm_sqrt(-2 * vm_log(u > 1e-12 ? u : 1e-12));
}

/* ---- tables, made once at the first decoder's start ---- */

enum { M = 2 * N, K = M / 2 + 1 };              /* the noise's inverse DFT: 2N points */
static ambe_real CS[2 * M];                     /* cos, sin of 2 pi m / M, in pairs */
/* vm_sqrt(Ws[]): written by make_tables() before it is read (tables_ready, in .bss), so out of the 6 MB, as
   ambe_enc.c's D-STAR codebooks */
static ambe_real SQRT_WS[M] __attribute__((section(".highram"), aligned(4)));
static int tables_ready;

static void make_tables(void)
{
    for (int m = 0; m < M; m++) {
        CS[2 * m] = vm_cos(2 * M_PI * m / M);
        CS[2 * m + 1] = vm_sin(2 * M_PI * m / M);
        SQRT_WS[m] = vm_sqrt(Ws[m]);
    }
    tables_ready = 1;
}

/* 0, 1, 2, 3 */
#define RAMP v4_ld(RAMP4)
static const float RAMP4[4] = {0, 1, 2, 3};

/* ---- spectral amplitude enhancement (mbe_spectralAmpEnhance, full strength) ---- */

static void spectral_amp_enhance(ambe_parms *cur)
{
    int L = cur->L;
    ambe_real Rm0 = 0, Rm1 = 0, cw[60]; /* cw[l] = vm_cos(w0 l) */
    for (int l = 0; l <= L; l += 4) {
        v4f v = v4_mul(v4_dup(cur->w0), v4_add(v4_dup(l), RAMP));
        v4_cos(&v, 1);
        v4_st(&cw[l], v);
    }
    for (int l = 1; l <= L; l++) {
        ambe_real m2 = cur->Ml[l] * cur->Ml[l];
        Rm0 += m2;
        Rm1 += m2 * cw[l];
    }
    ambe_real R2m0 = Rm0 * Rm0, R2m1 = Rm1 * Rm1;
    ambe_real nw[58], s = 0;
    for (int l = 1; l <= L; l++) {
        ambe_real M = cur->Ml[l];
        nw[l] = M;
        if (M != 0 && 8 * l > L) {
            ambe_real w = vm_sqrt(M) * vm_pow(0.96 * M_PI * ((R2m0 + R2m1) - 2 * Rm0 * Rm1 * cw[l]) /
                                            (cur->w0 * Rm0 * (R2m0 - R2m1)), 0.25);
            if (w > 1.2) {
                nw[l] = 1.2 * M;
            } else if (w < 0.5) {
                nw[l] = 0.5 * M;
            } else {
                nw[l] = w * M;
            }
        }
        s += nw[l] * nw[l];
    }
    ambe_real g = s == 0 ? 1.0 : vm_sqrt(Rm0 / s);
    for (int l = 1; l <= L; l++) {
        cur->Ml[l] = nw[l] * g;
    }
}

/* ---- voiced synthesis (py synthesize, voiced_only, phase_interp, phase_disp) ---- */

/* out[n] += win[n] m cos(w (n + n0) + ph) for n = 0 .. N - 1 */
static void add_sinusoid(ambe_real *out, const float *win, ambe_real m, ambe_real w, int n0, ambe_real ph)
{
    const v4f vm = v4_dup(m), vw = v4_dup(w), vp = v4_dup(ph), eight = v4_dup(8);
    v4f n = v4_add(v4_dup(n0), RAMP), n4 = v4_add(n, v4_dup(4)); /* whole numbers: exact */
    for (int i = 0; i < N; i += 8) {
        v4f c[2] = {v4_add(v4_mul(vw, n), vp), v4_add(v4_mul(vw, n4), vp)};
        v4_cos(c, 2);
        v4_st(out + i, v4_mla(v4_ld(out + i), v4_mul(v4_ld(win + i), vm), c[0]));
        v4_st(out + i + 4, v4_mla(v4_ld(out + i + 4), v4_mul(v4_ld(win + i + 4), vm), c[1]));
        n = v4_add(n, eight);
        n4 = v4_add(n4, eight);
    }
}

static void synth_voiced(ambe_decoder *d, ambe_parms *cur, ambe_parms *prev, ambe_real *out)
{
    int num_uv = 0;
    for (int l = 1; l <= cur->L; l++) {
        num_uv += cur->Vl[l] == 0;
    }
    ambe_real cw0 = cur->w0, pw0 = prev->w0;
    int maxl;
    if (cur->L > prev->L) {
        maxl = cur->L;
        for (int l = prev->L + 1; l <= maxl; l++) {
            prev->Ml[l] = 0;
            prev->Vl[l] = 1;
        }
    } else {
        maxl = prev->L;
        for (int l = cur->L + 1; l <= maxl; l++) {
            cur->Ml[l] = 0;
            cur->Vl[l] = 1;
        }
    }
    for (int l = 1; l <= 56; l++) {
        cur->PSIl[l] = prev->PSIl[l] + (pw0 + cw0) * (l * N / 2.0);
        if (l <= cur->L / 4) {
            cur->PHIl[l] = cur->PSIl[l];
        } else {
            cur->PHIl[l] = cur->PSIl[l] + num_uv * rnd_phase(d) / cur->L;
        }
        cur->PHIl[l] += PHASE_DISP[l];
    }
    for (int n = 0; n < N; n++) {
        out[n] = 0;
    }
    ambe_real frac[N]; /* n / N, for the harmonics that glide */
    int frac_ready = 0;
    for (int l = 1; l <= maxl; l++) {
        if (prev->Vl[l] && cur->Vl[l] && l < INTERP_MAX && vm_fabs(cw0 - pw0) < 0.1 * cw0) {
            ambe_real dphi = cur->PHIl[l] - prev->PHIl[l] - (pw0 + cw0) * l * N / 2;
            ambe_real dw = (dphi - 2 * M_PI * vm_floor((dphi + M_PI) / (2 * M_PI))) / N;
            ambe_real theta[N];
            for (int n = 0; n < N; n++) {
                theta[n] = prev->PHIl[l] + (pw0 * l + dw) * n + (cw0 - pw0) * l * n * n / (2.0 * N);
            }
            if (!frac_ready) {
                for (int n = 0; n < N; n++) {
                    frac[n] = (ambe_real)n / N;
                }
                frac_ready = 1;
            }
            const v4f m0 = v4_dup(prev->Ml[l]), dm = v4_dup(cur->Ml[l] - prev->Ml[l]);
            for (int n = 0; n < N; n += 8) {
                v4f c[2] = {v4_ld(theta + n), v4_ld(theta + n + 4)};
                v4_cos(c, 2);
                v4_st(out + n, v4_mla(v4_ld(out + n), v4_mla(m0, v4_ld(frac + n), dm), c[0]));
                v4_st(out + n + 4, v4_mla(v4_ld(out + n + 4), v4_mla(m0, v4_ld(frac + n + 4), dm), c[1]));
            }
            continue;
        }
        if (prev->Vl[l] && prev->Ml[l] != 0) { /* 0: a harmonic only the other frame has */
            add_sinusoid(out, &Ws[N], prev->Ml[l], pw0 * l, 0, prev->PHIl[l]);
        }
        if (cur->Vl[l] && cur->Ml[l] != 0) {
            add_sinusoid(out, &Ws[0], cur->Ml[l], cw0 * l, -N, cur->PHIl[l]);
        }
    }
}

/* ---- unvoiced synthesis (py NoiseSynth): white noise kept in the unvoiced bands, each with the power of a
   sinusoid of amplitude Ml, 2N samples a frame, cross-faded with vm_sqrt(Ws) ---- */

static void synth_noise(ambe_decoder *d, const ambe_parms *p, ambe_real *out)
{
    /* K normal pairs a frame, two uniforms each; only those of the bins used are worked out */
    ambe_real xr[K + 3], xi[K + 3], ur[K], *sr = xr, *si = xi;
    uint8_t used[M / 2] = {0};
    for (int k = 0; k < K; k++) {
        ur[k] = rnd_uniform(d);
        xi[k] = rnd_uniform(d);
    }
    int any = 0, kn = 1;
    ambe_real wk = 1 * 2 * M_PI / M; /* bin kn's frequency; the bands rise with l and meet: each bin seen once */
    for (int l = 1; l <= p->L; l++) {
        if (p->Vl[l] || p->Ml[l] == 0) {
            continue;
        }
        ambe_real lo = (l - 0.5) * p->w0, hi = (l + 0.5) * p->w0, e = 0;
        while (kn < M / 2 && wk < lo) {
            kn++;
            wk = kn * 2 * M_PI / M;
        }
        int k0 = kn;
        while (kn < M / 2 && wk < hi) {
            kn++;
            wk = kn * 2 * M_PI / M;
        }
        if (kn == k0) {
            continue;
        }
        for (int k = k0; k < kn; k++) {
            xi[k] = 2 * M_PI * xi[k]; /* the angle */
        }
        for (int k = k0; k < kn; k += 4) {
            v4f a = v4_ld(&xi[k]), cs[2] = {v4_add(a, v4_dup(0.5f * VM_PI)), a};
            float c[4], s[4];
            v4_sin(cs, 2);
            v4_st(c, cs[0]);
            v4_st(s, cs[1]);
            for (int i = 0; i < 4 && k + i < kn; i++) {
                float r = normal_r(ur[k + i]);
                xr[k + i] = r * c[i];
                xi[k + i] = r * s[i];
            }
        }
        for (int k = k0; k < kn; k++) {
            e += xr[k] * xr[k] + xi[k] * xi[k];
        }
        if (e == 0) {
            continue;
        }
        ambe_real g = vm_sqrt((p->Ml[l] * p->Ml[l] / 2) * M * M / 2 / e) * UV_GAIN;
        for (int k = k0; k < kn; k++) {
            sr[k] = xr[k] * g;
            si[k] = xi[k] * g;
            used[k] = 1;
        }
        any = 1;
    }
    ambe_real u[M];
    for (int n = 0; n < M; n++) {
        u[n] = 0;
    }
    if (any) {
        /* irfft: u[n] = 2 / M sum_k Re(S_k e^(i 2 pi k n / M)), S_0 = S_(M/2) = 0 here */
        for (int k = 1; k < M / 2; k++) {
            if (!used[k]) {
                continue;
            }
            const float sw[4] = {sr[k], -si[k], sr[k], -si[k]};
            const v4f w = v4_ld(sw);
            int idx = 0; /* k n mod M, twice: CS's pairs */
            const int step = 2 * k, wrap = 2 * M;
            for (int n = 0; n < M; n += 4) {
                const float *q[4];
                for (int i = 0; i < 4; i++) {
                    q[i] = &CS[idx];
                    idx += step;
                    if (idx >= wrap) {
                        idx -= wrap;
                    }
                }
                v4_st(u + n, v4_add(v4_ld(u + n), v4_pairs(q[0], q[1], q[2], q[3], w)));
            }
        }
        for (int n = 0; n < M; n++) {
            u[n] *= 2.0 / M;
        }
    }
    for (int n = 0; n < N; n += 4) {
        v4f a = v4_mul(v4_ld(&SQRT_WS[N + n]), v4_ld(&d->noise_tail[n]));
        v4_st(out + n, v4_add(v4_ld(out + n), v4_mla(a, v4_ld(&SQRT_WS[n]), v4_ld(u + n))));
        v4_st(&d->noise_tail[n], v4_ld(u + N + n));
    }
}

/* ---- tones (py ambe_tone) ---- */

static void tone_frame(ambe_decoder *d, const ambe_real *freqs, int nf, ambe_real a, ambe_real *out)
{
    ambe_real f[8], a0[8], ph[8];
    int n = 0;
    for (int i = 0; i < nf; i++) { /* the new ones, then the old ones that stop */
        f[n] = freqs[i];
        a0[n] = 0;
        ph[n] = 0;
        for (int j = 0; j < d->ntones; j++) {
            if (d->tone_f[j] == freqs[i]) {
                a0[n] = d->tone_level[j];
                ph[n] = d->tone_phase[j];
            }
        }
        n++;
    }
    int nnew = n;
    for (int j = 0; j < d->ntones; j++) {
        int found = 0;
        for (int i = 0; i < nf; i++) {
            found |= d->tone_f[j] == freqs[i];
        }
        if (!found) {
            f[n] = d->tone_f[j];
            a0[n] = d->tone_level[j];
            ph[n] = d->tone_phase[j];
            n++;
        }
    }
    d->ntones = 0;
    for (int i = 0; i < n; i++) {
        ambe_real a1 = i < nnew ? a : 0;
        ambe_real w = 2 * M_PI * f[i] / 8000;
        for (int k = 0; k < N; k++) {
            out[k] += (a0[i] + (a1 - a0[i]) * k / N) * vm_cos(ph[i] + w * k);
        }
        if (a1 != 0 && d->ntones < 4) {
            d->tone_f[d->ntones] = f[i];
            d->tone_phase[d->ntones] = vm_fmod(ph[i] + w * N, 2 * M_PI);
            d->tone_level[d->ntones] = a1;
            d->ntones++;
        }
    }
}

static void tone_off(ambe_decoder *d, ambe_real *out)
{
    if (d->ntones) {
        tone_frame(d, NULL, 0, 0, out);
    }
}

/* tone frame: the index (majority of 4 copies) and the amplitude -> frequencies; -1 if not a tone */
static int tone_parse(const uint8_t d49[49], ambe_real *freqs, ambe_real *peak)
{
    int amp = 0, c[4] = {0};
    for (int i = 6; i < 12; i++) {
        amp = (amp << 1) | d49[i];
    }
    amp = (amp << 1) | d49[44];
    for (int k = 0; k < 4; k++) {
        for (int i = 0; i < 8; i++) {
            c[k] = (c[k] << 1) | d49[12 + 8 * k + i];
        }
    }
    int idx = c[0], best = 0;
    for (int k = 0; k < 4; k++) { /* max(copies, key=copies.count): the first of the most frequent */
        int cnt = 0;
        for (int j = 0; j < 4; j++) {
            cnt += c[j] == c[k];
        }
        if (cnt > best) {
            best = cnt;
            idx = c[k];
        }
    }
    *peak = 32767 * vm_pow(10, 0.711 * (amp - 127) / 20);
    if (idx == 255) {
        return 0;
    }
    if (idx >= 5 && idx <= 122) {
        freqs[0] = 31.25 * idx;
        return 1;
    }
    if (idx >= 128 && idx <= 163) {
        freqs[0] = DUAL[idx - 128][0];
        freqs[1] = DUAL[idx - 128][1];
        return 2;
    }
    return -1;
}

/* ---- high-pass: 4th-order Butterworth at 120 Hz, two RBJ sections ---- */

static void highpass(ambe_decoder *d, ambe_real *x)
{
    static const float Q[2] = {0.5412, 1.3066};
    for (int s = 0; s < 2; s++) {
        float w = 2 * M_PI * 120 / 8000, alpha = vm_sin(w) / (2 * Q[s]), c = vm_cos(w), a0 = 1 + alpha;
        float b0 = (1 + c) / 2 / a0, b1 = -(1 + c) / a0, b2 = b0, a1 = -2 * c / a0, a2 = (1 - alpha) / a0;
        ambe_real *st = d->hp[s], x1 = st[0], x2 = st[1], y1 = st[2], y2 = st[3];
        for (int n = 0; n < N; n++) {
            ambe_real v = x[n];
            ambe_real o = b0 * v + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
            x2 = x1;
            x1 = v;
            y2 = y1;
            y1 = o;
            x[n] = o;
        }
        st[0] = x1;
        st[1] = x2;
        st[2] = y1;
        st[3] = y2;
    }
}

static void reset_voice(ambe_decoder *d)
{
    ambe_parms_init(&d->cur);
    ambe_parms_init(&d->prev);
    ambe_parms_init(&d->prev_enh);
    memset(d->noise_tail, 0, sizeof(d->noise_tail));
}

void ambe_dec_init(ambe_decoder *d)
{
    if (!tables_ready) {
        make_tables();
    }
    memset(d, 0, sizeof(*d));
    d->rng = 0x12345678;
    reset_voice(d);
}

/* A frame that is not a tone into out: AMBE+2's 49 bits, or D-STAR's (dstar: its parameters, no silence frames);
   errs: the bits the frame layer corrected. Returns the frame's kind (ambe_dec_frame()) */
static int voice_frame(ambe_decoder *d, const uint8_t d49[49], int errs, int dstar, ambe_real *out)
{
    ambe_parms *cur = &d->cur, *prev = &d->prev;
    int b0 = (d49[0] << 6) | (d49[1] << 5) | (d49[2] << 4) | (d49[3] << 3) | (d49[37] << 2) | (d49[38] << 1) |
             d49[39];
    int silence = !dstar && (b0 == 124 || b0 == 125);
    static ambe_parms keep;
    if (silence) {
        keep = *prev;
    }
    int bad = dstar ? ambe_dstar_decode_parms(d49, cur, prev) : ambe_decode_parms(d49, cur, prev);
    if (bad == 2) { /* erasure (b0 120..123): a lost frame a repeater or the network filled in; as DVSI, the last
                       frame again (mbelib mutes it: a 60 ms gap and the voice starting again from nothing) */
        *cur = *prev;
        cur->repeat++;
        bad = 0;
    } else if (bad == 3) {
        cur->repeat = 0;
    } else if (errs > 3) {
        *cur = *prev;
        cur->repeat++;
    } else {
        cur->repeat = 0;
    }
    if (bad == 0 && cur->repeat <= 3) {
        *prev = silence ? keep : *cur;
        if (silence) {
            for (int l = 0; l < 58; l++) {
                cur->Ml[l] *= SILENCE_GAIN;
            }
        }
        spectral_amp_enhance(cur);
        synth_voiced(d, cur, &d->prev_enh, out);
        synth_noise(d, cur, out);
        d->prev_enh = *cur;
        for (int n = 0; n < N; n++) {
            out[n] *= GAIN;
        }
        tone_off(d, out);
        return cur->repeat ? 'R' : 'V';
    }
    reset_voice(d);
    tone_off(d, out);
    return bad == 2 ? 'E' : bad == 3 ? 'T' : 'M';
}

/* the frame's sound through the high-pass, to 16 bits */
static void finish(ambe_decoder *d, ambe_real *out, int16_t pcm[AMBE_N])
{
    highpass(d, out);
    for (int n = 0; n < N; n++) {
        ambe_real v = out[n];
        pcm[n] = (int16_t)(v > 32760 ? 32760 : v < -32760 ? -32760 : v);
    }
}

int ambe_dec_frame(ambe_decoder *d, const uint8_t in9[9], int16_t pcm[AMBE_N])
{
    uint8_t d49[49];
    int errs = ambe_decode_frame(in9, d49);
    ambe_real out[N];
    int kind;
    for (int n = 0; n < N; n++) {
        out[n] = 0;
    }
    ambe_real freqs[2], peak;
    int nf = -1;
    if (d49[0] & d49[1] & d49[2] & d49[3] & d49[4] & d49[5]) {
        nf = tone_parse(d49, freqs, &peak);
    }
    if (nf >= 0 && errs <= 3) {
        reset_voice(d);
        tone_frame(d, freqs, nf, peak, out);
        kind = 'T';
    } else {
        kind = voice_frame(d, d49, errs, 0, out);
    }
    finish(d, out, pcm);
    return kind;
}

int ambe_dec_frame_dstar(ambe_decoder *d, const uint8_t in9[9], int16_t pcm[AMBE_N])
{
    uint8_t d49[49];
    int errs = ambe_dstar_decode_frame(in9, d49);
    ambe_real out[N];
    for (int n = 0; n < N; n++) {
        out[n] = 0;
    }
    int kind = voice_frame(d, d49, errs, 1, out);
    finish(d, out, pcm);
    return kind;
}
