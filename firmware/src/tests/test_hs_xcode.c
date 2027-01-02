/* hs_xcode.c: the hotspot's transcoder (docs/HOTSPOT.md "Transcoding").
 *
 * A made-up voice of our own (a pulse train at a known pitch through three
 * formant resonators, a different vowel each 400 ms, short pauses) is
 * encoded in codec A with the radio's own encoder, transcoded A -> B,
 * and decoded with B's own decoder. For each of the twelve pairs of
 * AMBE+2, D-STAR's AMBE, IMBE and Codec 2: a frame out for each frame in
 * (the look-ahead flushed at the end), still speech-like (its level, its
 * spectral envelope closer to the same vowel's than to the next vowel's,
 * its pitch), silence stays near silence. Then lost frames; the memory
 * lent and given back, and refused when the heap is short; the CPU guard;
 * and calls end to end through the router: P25 RF -> DMR net, D-STAR RF ->
 * YSF net, M17 RF -> DMR net, DMR RF -> DExtra, D-STAR RF -> M17 (the
 * tap, the ring, the relay, the network's packets read back by each
 * protocol's parser), DMR net -> D-STAR RF and M17 net -> P25 RF (hs_air,
 * the feed's frames). Same-codec pairs stay untouched (reframed).
 * The host's time per frame for each pair is printed (not the radio's).
 * Call signs and IDs are placeholders (N0CALL the handheld, W1BAW the
 * hotspot). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "host.h"
#include "lib.h"
#include "call_rx.h"
#include "tx_guard.h"
#include "ambe.h"
#include "imbe.h"
#include "c2dec.h"
#include "c2enc.h"
#include "hs_core.h"
#include "hs_frame.h"
#include "nt_tx.h"
#include "hs_relay.h"
#include "hs_air.h"
#include "hs_xcode.h"
#include "hs_fm.h"
#include "hbp.h"
#include "ysfnet.h"
#include "m17net.h"
#include "dextra.h"

#define RATE    8000
#define SEG     3200                    /* 400 ms a vowel */
#define VOICED  2560                    /* of it voiced; the rest a pause */
#define NSEG    8
#define TAIL    3200                    /* 400 ms of silence at the end */
#define NS      (NSEG * SEG + TAIL)
#define NF      (NS / 160)
#define FMAX    (NF + 8)

static const char *const cname[5] = { "?", "AMBE+2", "D-STAR", "IMBE", "Codec 2" };

/* ------------------------------------------------------------ the voice */
static const double formants[4][3] = {
    { 730, 1090, 2440 }, { 270, 2290, 3010 }, { 530, 1840, 2480 }, { 300, 870, 2240 },
};

static double seg_f0(int s)
{
    return 100.0 + 25.0 * (s % 4);
}

static int16_t voice[NS];
static double vd[NS];

static void make_voice(void)
{
    double ph = 0, st[3][2] = { { 0 } };

    for (int i = 0; i < NS; i++) {
        int s = i / SEG, k = i % SEG;
        double x = 0, env;

        if (s < NSEG) {
            ph += seg_f0(s) / RATE;
            if (ph >= 1) {
                ph -= 1;
                x = 1;                  /* a glottal pulse */
            }
        }
        /* three resonators in cascade, the segment's vowel */
        for (int f = 0; f < 3; f++) {
            double fr = formants[s < NSEG ? s % 4 : 0][f], bw = 60 + 40 * f;
            double r = exp(-M_PI * bw / RATE), c = 2 * r * cos(2 * M_PI * fr / RATE);
            double y = (1 - r) * x + c * st[f][0] - r * r * st[f][1];

            st[f][1] = st[f][0];
            st[f][0] = y;
            x = y;
        }
        env = s >= NSEG || k >= VOICED ? 0 : k < 160 ? k / 160.0 : k > VOICED - 160 ? (VOICED - k) / 160.0 : 1;
        vd[i] = x * env;
    }
    {   /* each vowel to about -20 dB of full scale */
        for (int s = 0; s < NSEG; s++) {
            double e = 0;

            for (int i = s * SEG; i < s * SEG + VOICED; i++)
                e += vd[i] * vd[i];
            e = sqrt(e / VOICED);
            for (int i = s * SEG; i < (s + 1) * SEG; i++)
                vd[i] *= 3000.0 / e;
        }
        for (int i = 0; i < NS; i++)
            voice[i] = (int16_t)fmax(-32000, fmin(32000, i < NSEG * SEG ? vd[i] : 0));
    }
}

/* ------------------------------------------------------------ each codec, the radio's own */
static ambe_encoder ae;
static imbe_encoder ie;
static struct c2enc ce;
static ambe_decoder ad;
static imbe_decoder id_;
static c2dec_t cd;

/* @n samples into frames of @codec (the look-ahead flushed): how many */
static int encode_all(int codec, const int16_t *x, int n, uint8_t (*f)[HS_XC_MAX])
{
    int nf = 0, delay = codec == HSC_C2 ? 0 : 1;
    int16_t z[160];

    memset(z, 0, sizeof z);
    if (codec == HSC_C2)
        c2enc_init(&ce);
    else if (codec == HSC_IMBE)
        imbe_enc_init(&ie);
    else if (codec == HSC_DSTAR)
        ambe_enc_init_dstar(&ae);
    else
        ambe_enc_init(&ae);
    for (int k = 0; k < n / 160 + delay; k++) {
        const int16_t *p = k < n / 160 ? x + k * 160 : z;
        int got;

        if (codec == HSC_C2) {
            float v[80];

            for (int h = 0; h < 2; h++) {
                for (int i = 0; i < 80; i++)
                    v[i] = p[h * 80 + i];
                c2enc_sub(&ce, v, h);
            }
            c2enc_frame(&ce, f[nf]);
            got = 1;
        } else if (codec == HSC_IMBE) {
            got = imbe_enc_frame18(&ie, p, f[nf]);
        } else {
            got = ambe_enc_frame(&ae, p, f[nf]);
        }
        nf += got;
    }
    return nf;
}

static void decode_all(int codec, uint8_t (*f)[HS_XC_MAX], int nf, int16_t *out)
{
    ambe_dec_init(&ad);
    imbe_dec_init(&id_);
    c2dec_init(&cd);
    for (int k = 0; k < nf; k++) {
        if (codec == HSC_C2)
            c2dec_decode(&cd, f[k], out + k * 160);
        else if (codec == HSC_IMBE)
            imbe_dec_frame(&id_, f[k], out + k * 160);
        else if (codec == HSC_DSTAR)
            ambe_dec_frame_dstar(&ad, f[k], out + k * 160);
        else
            ambe_dec_frame(&ad, f[k], out + k * 160);
    }
}

/* ------------------------------------------------------------ how speech-like */
static double rms(const int16_t *x, int n)
{
    double e = 0;

    for (int i = 0; i < n; i++)
        e += (double)x[i] * x[i];
    return n > 0 ? sqrt(e / n) : 0;
}

/* the delay (samples, 0 .. 8 frames) that best lines @y's 10 ms energy up with @x's */
static int delay_of(const int16_t *x, const int16_t *y, int n)
{
    int best = 0;
    double bc = -2;

    for (int d = 0; d <= 8 * 160; d += 20) {
        double sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0;
        int m = 0;

        for (int i = 0; i + d + 80 <= n; i += 80) {
            double a = rms(x + i, 80), b = rms(y + i + d, 80);

            sx += a; sy += b; sxx += a * a; syy += b * b; sxy += a * b;
            m++;
        }
        {
            double c = (sxy - sx * sy / m) / sqrt((sxx - sx * sx / m) * (syy - sy * sy / m) + 1e-9);

            if (c > bc) {
                bc = c;
                best = d;
            }
        }
    }
    return best;
}

#define NB 14                           /* bands of 200 Hz, 300 .. 3100 Hz */

/* the log energy in NB bands of @n samples at @x (256-point Hann windows, step 128) */
static void envelope(const int16_t *x, int n, double band[NB])
{
    static double cs[256][128], sn[256][128];
    static int ready;

    if (!ready) {
        for (int i = 0; i < 256; i++)
            for (int k = 0; k < 128; k++) {
                cs[i][k] = cos(2 * M_PI * i * k / 256) * (0.5 - 0.5 * cos(2 * M_PI * i / 256));
                sn[i][k] = sin(2 * M_PI * i * k / 256) * (0.5 - 0.5 * cos(2 * M_PI * i / 256));
            }
        ready = 1;
    }
    for (int b = 0; b < NB; b++)
        band[b] = 1e-3;
    for (int s = 0; s + 256 <= n; s += 128)
        for (int k = 10; k < 100; k++) {        /* 31.25 Hz bins: 312 .. 3094 Hz */
            double re = 0, im = 0;
            int b = (int)((k * 31.25 - 300) / 200);

            for (int i = 0; i < 256; i++) {
                re += x[s + i] * cs[i][k];
                im += x[s + i] * sn[i][k];
            }
            if (b >= 0 && b < NB)
                band[b] += re * re + im * im;
        }
    {   /* in dB-like units, the valleys 30 dB below the top at most */
        double top = -1e9;

        for (int b = 0; b < NB; b++) {
            band[b] = log10(band[b]);
            if (band[b] > top)
                top = band[b];
        }
        for (int b = 0; b < NB; b++)
            if (band[b] < top - 3)
                band[b] = top - 3;
    }
}

static double corr(const double *a, const double *b, int n)
{
    double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;

    for (int i = 0; i < n; i++) {
        sa += a[i]; sb += b[i]; saa += a[i] * a[i]; sbb += b[i] * b[i]; sab += a[i] * b[i];
    }
    return (sab - sa * sb / n) / sqrt((saa - sa * sa / n) * (sbb - sb * sb / n) + 1e-12);
}

/* the pitch (Hz) of @n samples at @x: the normalised autocorrelation's
 * shortest lag within 15 % of its peak (no subharmonic), 70 .. 250 Hz */
static double pitch(const int16_t *x, int n)
{
    double c[RATE / 70 + 1], best = 0;

    for (int l = RATE / 250; l <= RATE / 70; l++) {
        double s = 0, e0 = 0, e1 = 0;

        for (int i = 0; i + l < n; i++) {
            s += (double)x[i] * x[i + l];
            e0 += (double)x[i] * x[i];
            e1 += (double)x[i + l] * x[i + l];
        }
        c[l] = s / sqrt(e0 * e1 + 1);
        if (c[l] > best)
            best = c[l];
    }
    for (int l = RATE / 250 + 1; l < RATE / 70; l++)
        if (c[l] >= best * 0.85 && c[l] >= c[l - 1] && c[l] >= c[l + 1])
            return (double)RATE / l;
    return 0;
}

struct quality {
    double level;                       /* voiced level out / in */
    double same, cross;                 /* envelope correlation: the same vowel, the next vowel */
    int pitch_ok, pitch_n;              /* segments whose pitch is within 10 % */
    double quiet;                       /* the tail's level / the voiced level, out */
    int delay;                          /* samples */
};

static void judge(const int16_t *in, const int16_t *out, int n_out, struct quality *q)
{
    double li = 0, lo = 0;

    memset(q, 0, sizeof *q);
    q->delay = delay_of(in, out, NS < n_out ? NS : n_out);
    for (int s = 0; s < NSEG; s++) {
        int a = s * SEG + 400, len = VOICED - 800;      /* the vowel's middle */
        const int16_t *o = out + a + q->delay;
        double ei[NB], eo[NB], en[NB];
        double pi, po;

        if (a + q->delay + len > n_out)
            break;
        li += rms(in + a, len);
        lo += rms(o, len);
        envelope(in + a, len, ei);
        envelope(o, len, eo);
        envelope(in + ((s + 1) % NSEG) * SEG + 400, len, en);
        q->same += corr(ei, eo, NB) / NSEG;
        q->cross += corr(en, eo, NB) / NSEG;
        pi = pitch(in + a, 800);
        po = pitch(o, 800);
        q->pitch_n++;
        q->pitch_ok += fabs(po / pi - 1) < 0.10;
        if (getenv("XC_DEBUG")) {
            printf("  seg %d pitch in %.1f out %.1f; bands", s, pi, po);
            for (int b = 0; b < NB; b++)
                printf(" %.1f/%.1f", ei[b], eo[b]);
            printf("\n");
        }
    }
    q->level = lo / (li + 1e-9);
    q->quiet = rms(out + NSEG * SEG + 1600 + q->delay, 1600 - q->delay / 2) / (lo / NSEG + 1e-9);
}

static void check_quality(const char *what, const struct quality *q)
{
    CHECK(q->level > 0.25 && q->level < 4);
    CHECK(q->same > 0.6);
    CHECK(q->same > q->cross + 0.1);    /* closer to its own vowel than to another */
    CHECK(q->pitch_ok * 4 >= q->pitch_n * 3);
    CHECK(q->quiet < 0.15);
    CHECK(q->delay <= 6 * 160);
    printf("%-26s level %.2f, envelope %.2f (other vowel %.2f), pitch %d/%d, silence %.3f, delay %d ms\n", what,
           q->level, q->same, q->cross, q->pitch_ok, q->pitch_n, q->quiet, q->delay / 8);
}

/* ------------------------------------------------------------ memory and clock */
static size_t heap_left = 1 << 30, lent_now, lent_peak;
static int allocs, frees;

struct blk { size_t n; uint64_t pad; };

static void *t_alloc(size_t n)
{
    struct blk *b;

    if (n > heap_left)
        return 0;
    if (!(b = malloc(sizeof *b + n)))
        return 0;
    b->n = n;
    heap_left -= n;
    lent_now += n;
    if (lent_now > lent_peak)
        lent_peak = lent_now;
    allocs++;
    memset(b + 1, 0xA5, n);             /* nothing may rely on zeroed memory */
    return b + 1;
}

static void t_release(void *p)
{
    struct blk *b = (struct blk *)p - 1;

    heap_left += b->n;
    lent_now -= b->n;
    frees++;
    free(b);
}

static uint32_t fake_us, fake_step;

static uint32_t t_fake_us(void)
{
    fake_us += fake_step;               /* each look moves on: a frame costs one step */
    return fake_us;
}

static uint32_t t_real_us(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000000u + t.tv_nsec / 1000);
}

static const struct hs_xc_env env = { t_alloc, t_release, 0, 0 };
static const struct hs_xc_env env_clock = { t_alloc, t_release, t_fake_us, 1 };
static const struct hs_xc_env env_real = { t_alloc, t_release, t_real_us, 1 };
/* the radio's: 6 counts a microsecond, wrapping at 2^32 */
static const struct hs_xc_env env_ticks = { t_alloc, t_release, t_fake_us, 6 };

/* ------------------------------------------------------------ the pairs */
static uint8_t fa[FMAX][HS_XC_MAX], fb[FMAX][HS_XC_MAX];
static int16_t pcm_out[FMAX * 160];

static void pairs(void)
{
    for (int from = HSC_AMBE2; from <= HSC_C2; from++) {
        int na = encode_all(from, voice, NS, fa);

        CHECK_EQ(na, NF);               /* every codec: a frame each 20 ms */
        for (int to = HSC_AMBE2; to <= HSC_C2; to++) {
            struct hs_xc *x;
            struct quality q;
            char what[40];
            int nb = 0, r;

            if (to == from) {
                CHECK_EQ((int)hs_xc_size(from, to), 0);         /* same codec: never transcoded */
                continue;
            }
            x = t_alloc(hs_xc_size(from, to));
            CHECK_EQ(hs_xc_init(x, from, to), HSX_OK);
            for (int k = 0; k < na; k++) {
                r = hs_xc_frame(x, fa[k], hs_xc_bytes(from), fb[nb]);
                CHECK(r == 0 || r == hs_xc_bytes(to));
                nb += r > 0;
            }
            while ((r = hs_xc_flush(x, fb[nb])) > 0) {
                CHECK_EQ(r, hs_xc_bytes(to));
                nb++;
            }
            CHECK_EQ(nb, na);           /* a frame out for each in, the look-ahead flushed */
            CHECK_EQ((int)x->in, na);
            CHECK_EQ((int)x->out, nb);
            t_release(x);
            decode_all(to, fb, nb, pcm_out);
            format(what, sizeof what, "%s -> %s", cname[from], cname[to]);
            judge(voice, pcm_out, nb * 160, &q);
            check_quality(what, &q);
        }
    }
    /* one codec alone, for comparison (what the transcoded pairs lose) */
    for (int c = HSC_AMBE2; c <= HSC_C2; c++) {
        struct quality q;
        char what[40];
        int n = encode_all(c, voice, NS, fa);

        decode_all(c, fa, n, pcm_out);
        format(what, sizeof what, "%s alone", cname[c]);
        judge(voice, pcm_out, n * 160, &q);
        check_quality(what, &q);
    }
}

/* ------------------------------------------------------------ lost frames */
static void lost(void)
{
    int na = encode_all(HSC_AMBE2, voice, NS, fa), nb = 0, r;
    struct hs_xc *x = t_alloc(hs_xc_size(HSC_AMBE2, HSC_C2));
    int lostk[] = { 22, 26, 27, 28, 29, 30 };   /* in a vowel (frames 20..35): one alone, then five in a row */

    hs_xc_init(x, HSC_AMBE2, HSC_C2);
    for (int k = 0; k < na; k++) {
        int gone = 0;

        for (unsigned i = 0; i < sizeof lostk / sizeof lostk[0]; i++)
            gone |= k == lostk[i];
        r = hs_xc_frame(x, gone ? 0 : fa[k], gone ? 0 : 9, fb[nb]);
        nb += r > 0;
    }
    CHECK_EQ(nb, na);                   /* the count holds: a lost frame still gives one */
    CHECK_EQ((int)x->lost, 6);
    t_release(x);
    decode_all(HSC_C2, fb, nb, pcm_out);
    {   /* five lost in a row: the first two fade, the rest silent; the sound back after */
        double before = rms(pcm_out + 25 * 160, 160), late = rms(pcm_out + 30 * 160, 160),
               after = rms(pcm_out + 33 * 160, 160);

        CHECK(late < before * 0.2);
        CHECK(after > late * 3);
    }
    /* a frame too short is lost too */
    x = t_alloc(hs_xc_size(HSC_IMBE, HSC_AMBE2));
    hs_xc_init(x, HSC_IMBE, HSC_AMBE2);
    hs_xc_frame(x, fa[0], 9, fb[0]);
    CHECK_EQ((int)x->lost, 1);
    t_release(x);
}

/* ------------------------------------------------------------ the memory and the guard */
static void memory(void)
{
    struct hs_xslot s;
    uint8_t out[HS_XC_MAX];
    size_t need = hs_xc_size(HSC_DSTAR, HSC_AMBE2);

    CHECK(need > sizeof(ambe_encoder));
    CHECK_EQ((int)hs_xc_size(HSC_DSTAR, 9), 0);
    hs_xslot_init(&s);
    lent_now = 0;
    allocs = frees = 0;
    heap_left = need - 1;               /* short by a byte: refused, nothing lent */
    CHECK_EQ(hs_xslot_start(&s, &env, HSC_DSTAR, HSC_AMBE2, 1), HSX_MEM);
    CHECK(s.x == 0);
    CHECK_EQ((int)lent_now, 0);
    CHECK_EQ(hs_xslot_frame(&s, &env, fa[0], 9, out), -1);     /* no transcoder: nothing */
    heap_left = need;                   /* exactly enough */
    CHECK_EQ(hs_xslot_start(&s, &env, HSC_DSTAR, HSC_AMBE2, 2), HSX_OK);
    CHECK_EQ((int)lent_now, (int)need);
    CHECK_EQ((int)s.lent, (int)need);
    hs_xslot_stop(&s, &env);
    CHECK_EQ((int)lent_now, 0);
    CHECK_EQ(allocs, frees);
    CHECK_EQ(hs_xslot_start(&s, &env, HSC_C2, HSC_C2, 3), HSX_PAIR);
    CHECK_EQ((int)lent_now, 0);
    heap_left = 1 << 30;
    /* each pair's state is the sum of its decoder and encoder, no more */
    for (int a = HSC_AMBE2; a <= HSC_C2; a++)
        for (int b = HSC_AMBE2; b <= HSC_C2; b++)
            if (a != b)
                CHECK(hs_xc_size(a, b) <= sizeof(struct hs_xc) + 8 + hs_xc_dec_size(a) + hs_xc_enc_size(b) &&
                      hs_xc_size(a, b) >= hs_xc_dec_size(a) + hs_xc_enc_size(b));
    printf("lent for a call: D-STAR -> AMBE+2 %u bytes, AMBE+2 -> Codec 2 %u, Codec 2 -> IMBE %u\n",
           (unsigned)need, (unsigned)hs_xc_size(HSC_AMBE2, HSC_C2), (unsigned)hs_xc_size(HSC_C2, HSC_IMBE));
}

static void guard(void)
{
    struct hs_xslot s;
    uint8_t out[HS_XC_MAX];
    int k, r = 0;

    encode_all(HSC_AMBE2, voice, NS, fa);
    /* one frame over the hard limit: stopped at once, memory back */
    hs_xslot_init(&s);
    hs_xslot_start(&s, &env_clock, HSC_AMBE2, HSC_DSTAR, 1);
    fake_step = HS_XC_HARD_US + 1;
    CHECK_EQ(hs_xslot_frame(&s, &env_clock, fa[0], 9, out), -1);
    CHECK_EQ(s.why, HSX_SLOW);
    CHECK(s.x == 0);
    CHECK_EQ((int)lent_now, 0);
    /* on average over the budget: stopped once the window is full */
    hs_xslot_start(&s, &env_clock, HSC_AMBE2, HSC_DSTAR, 2);
    fake_step = HS_XC_AVG_US + 500;
    for (k = 0; k < 20 && (r = hs_xslot_frame(&s, &env_clock, fa[k], 9, out)) >= 0; k++)
        ;
    CHECK_EQ(r, -1);
    CHECK_EQ(k, HS_XC_AVG_N - 1);       /* the 8th frame */
    CHECK_EQ((int)lent_now, 0);
    /* under it: never stopped */
    hs_xslot_start(&s, &env_clock, HSC_AMBE2, HSC_DSTAR, 3);
    fake_step = HS_XC_AVG_US - 500;
    for (k = 0; k < 100 && hs_xslot_frame(&s, &env_clock, fa[k], 9, out) >= 0; k++)
        ;
    CHECK_EQ(k, 100);
    CHECK_EQ((int)s.x->us_max, HS_XC_AVG_US - 500);
    hs_xslot_stop(&s, &env_clock);
    CHECK_EQ((int)lent_now, 0);
    /* a counter in ticks wrapping at 2^32 mid-frame: the frame's own time,
       not a wrap of 715 s taken as too slow */
    hs_xslot_start(&s, &env_ticks, HSC_AMBE2, HSC_DSTAR, 4);
    fake_step = 6 * 5000;               /* 5 ms a frame */
    fake_us = 0xFFFFFFFFu - 1000 - fake_step;   /* the clock's first read 1000 before the wrap, its second after */
    CHECK(hs_xslot_frame(&s, &env_ticks, fa[0], 9, out) >= 0);
    CHECK(fake_us < fake_step);         /* frame 0 did straddle the wrap */
    CHECK(s.x != 0);                    /* not stopped as too slow */
    CHECK_EQ(s.x ? (int)s.x->us_max : -1, 5000);
    for (k = 1; k < 40 && hs_xslot_frame(&s, &env_ticks, fa[k], 9, out) >= 0; k++)
        ;
    CHECK_EQ(k, 40);
    CHECK_EQ(s.x ? (int)s.x->us_max : -1, 5000);
    if (!s.x)
        hs_xslot_start(&s, &env_ticks, HSC_AMBE2, HSC_DSTAR, 5);
    fake_step = 6 * (HS_XC_HARD_US + 1);        /* and still stopped when it is slow */
    CHECK_EQ(hs_xslot_frame(&s, &env_ticks, fa[40], 9, out), -1);
    CHECK_EQ(s.why, HSX_SLOW);
    CHECK_EQ((int)lent_now, 0);
    fake_step = 0;
    CHECK_STR(hs_xc_err_text(HSX_SLOW), "transcoding too slow");
    CHECK_STR(hs_why_text(HSW_XC_SLOW), "transcoding too slow");
    CHECK_STR(hs_air_why_text(HSA_XC_MEM), "no memory to transcode");
}

/* ------------------------------------------------------------ RF -> network, end to end */
static struct hs_rf_ring ring;
static struct hs_relay rl;
static struct hs_floor fl;
static struct hs_xtap tap;
static uint8_t net_f[FMAX * 2][9];
static int net_n, net_pk, net_last;
static char net_src[16];
static uint32_t net_sid, net_dst;
static int net_kind;                    /* HSN_* to read */

static void collect(void *arg, const uint8_t *p, int n)
{
    (void)arg;
    net_pk++;
    if (net_kind == HSN_DMR) {
        struct hbp_dmrd d;
        uint32_t v, s = 0, t = 0;
        uint8_t f[3][9];
        int g = 0;

        if (hbp_parse(p, n, 317642401, &v, &d) != HBP_DMRD)
            return;
        net_sid = d.src;
        net_dst = d.dst;
        if (hs_dmr_rx(d.burst, d.frame_type, d.dtype, f, &s, &t, &g) == HSD_VOICE)
            for (int j = 0; j < 3 && net_n < FMAX * 2; j++)
                memcpy(net_f[net_n++], f[j], 9);
    } else if (net_kind == HSN_YSF) {
        char room[YSFN_CALL + 1], src[11];
        struct ysfn_data d;
        uint8_t v[5][9];
        int h = 0, t = 0, k;

        if (ysfn_parse(p, n, room, &d) != YSFN_DATA)
            return;
        format(net_src, sizeof net_src, "%s", d.src);
        k = hs_ysf_rx(hs_ysf_rx_get(), d.frame, v, src, &h, &t);
        for (int j = 0; j < k && net_n < FMAX * 2; j++)
            memcpy(net_f[net_n++], v[j], 9);
    } else if (net_kind == HSN_M17) {
        struct m17n_stream s;

        if (m17n_parse(p, n, &s) != M17N_STREAM)
            return;
        hs_m17_src(s.lich, net_src);
        for (int j = 0; j < 2 && net_n < FMAX * 2; j++)
            memcpy(net_f[net_n++], s.payload + 8 * j, 8);
        net_last += s.last;
    } else {
        char call8[DEXTRA_CALL_LEN + 1];
        struct dsvt v;
        enum dextra_kind k;

        dextra_call8("W1BAW", call8);
        k = dextra_parse(p, n, call8, 'C', &v);
        if (k == DX_HEADER) {
            memcpy(net_src, v.hdr + 27, 8);
            net_src[8] = 0;
        } else if (k == DX_VOICE && net_n < FMAX * 2) {
            memcpy(net_f[net_n++], v.ambe, 9);
            net_last += v.last;
        }
    }
}

static uint32_t t_now;

/* the tap's put: into the ring, and the ring at once into the relay */
static int tap_put(void *arg, int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n)
{
    const struct hs_cfg *c = arg;
    struct hs_rf_ev e;
    struct nt_tx_ctx me;

    memset(&me, 0, sizeof me);
    me.net = c->net;
    format(me.call, sizeof me.call, "%s", "W1BAW");
    format(me.ref, sizeof me.ref, "%s", "XRF012");
    me.mod = 'C';
    me.src = 3176424;
    me.dst = 91;
    me.rptr = 317642401;
    me.slot = 2;
    me.cc = 1;
    hs_rf_put(&ring, type, a, src, dst, d, n);
    while (hs_rf_get(&ring, &e))
        hs_relay_event(&rl, &e, c, 1, &fl, t_now, &me, 0x1234, collect, 0);
    return 1;
}

static struct hs_cfg cfg_rf(int net, int mode, int xcode)
{
    struct hs_cfg c;

    memset(&c, 0, sizeof c);
    c.on = 1;
    c.net = (uint8_t)net;
    c.rf_modes = (uint8_t)HSM_BIT(mode);
    c.relay = 1;
    c.xcode = (uint8_t)xcode;
    return c;
}

/* an RF call heard in @mode (call_rx.h @call_mode) with @nf frames of
 * @codec, through the tap with @e, to network @net */
static void rf_call(struct hs_cfg *c, const struct hs_xc_env *e, int call_mode, const char *src_call,
                    uint8_t (*f)[HS_XC_MAX], int nf, int codec)
{
    uint32_t want = hs_xtap_want(c, 1);

    net_n = net_pk = net_last = 0;
    net_src[0] = 0;
    net_sid = net_dst = 0;
    net_kind = c->net;
    hs_ysf_rx_reset(hs_ysf_rx_get());
    hs_floor_init(&fl, 3000);
    hs_relay_init(&rl);
    t_now += 10000;
    hs_xtap_event(&tap, e, want, t_now, HSE_BEGIN, call_mode, 0, 0, 0, 0, tap_put, c);
    hs_xtap_event(&tap, e, want, t_now, HSE_IDS, CALL_GROUP, 3100001, 3100, 0, 0, tap_put, c);
    if (src_call)
        hs_xtap_event(&tap, e, want, t_now, HSE_TEXT, CALL_T_SRC, 0, 0, (const uint8_t *)src_call,
                      (int)strlen(src_call), tap_put, c);
    for (int k = 0; k < nf; k++) {
        uint8_t b[HS_XC_MAX];
        int n = hs_xc_bytes(codec);

        memcpy(b, f[k], HS_XC_MAX);
        if (codec == HSC_C2) {          /* as M17's receiver gives them: 8 bytes, 1 to play */
            b[8] = 1;
            n = 9;
        }
        t_now += 20;
        hs_xtap_event(&tap, e, want, t_now, HSE_FRAME, codec, 0, 0, b, n, tap_put, c);
    }
    hs_xtap_event(&tap, e, want, t_now, HSE_END, 0, 0, 0, 0, 0, tap_put, c);
}

static void heard_ok(const char *what, int codec, int nf)
{
    struct quality q;

    CHECK(net_n >= nf && net_n <= nf + 2);      /* DMR pads its last burst to 3 frames, M17 to 2 */
    for (int k = 0; k < net_n && k < FMAX; k++)
        memcpy(fb[k], net_f[k], 9);
    decode_all(codec, fb, net_n < FMAX ? net_n : FMAX, pcm_out);
    judge(voice, pcm_out, (net_n < FMAX ? net_n : FMAX) * 160, &q);
    check_quality(what, &q);
}

static void rf_to_net(void)
{
    struct hs_cfg c;
    int n;

    hs_rf_ring_init(&ring);
    hs_xtap_init(&tap);
    lent_now = 0;
    allocs = frees = 0;
    /* P25 RF -> DMR net: IMBE transcoded to AMBE+2; our ID and SETUP's TG */
    n = encode_all(HSC_IMBE, voice, NS, fa);
    c = cfg_rf(HSN_DMR, HSM_P25, 1);
    rf_call(&c, &env, CALL_P25, 0, fa, n, HSC_IMBE);
    CHECK_EQ(rl.why, HSW_OK);
    CHECK_EQ(rl.xcoded, 1);
    CHECK_EQ(rl.to_mode, HSM_DMR);
    CHECK_EQ(net_sid, 3176424);
    CHECK_EQ(net_dst, 91);
    heard_ok("P25 RF -> DMR net", HSC_AMBE2, n);
    CHECK_EQ((int)lent_now, 0);         /* given back at the call's end */
    CHECK(lent_peak >= hs_xc_size(HSC_IMBE, HSC_AMBE2));
    CHECK_EQ(allocs, frees);
    /* ... and with XCODE off: refused as before, nothing lent */
    c.xcode = 0;
    allocs = 0;
    rf_call(&c, &env, CALL_P25, 0, fa, n, HSC_IMBE);
    CHECK_EQ(rl.why, HSW_CODEC);
    CHECK_EQ(net_pk, 0);
    CHECK_EQ(allocs, 0);

    /* D-STAR RF -> YSF net: our call (cross-mode rule) */
    n = encode_all(HSC_DSTAR, voice, NS, fa);
    c = cfg_rf(HSN_YSF, HSM_DSTAR, 1);
    rf_call(&c, &env, CALL_DSTAR, "N0CALL  ", fa, n, HSC_DSTAR);
    CHECK_EQ(rl.why, HSW_OK);
    CHECK_STR(net_src, "W1BAW");
    heard_ok("D-STAR RF -> YSF net", HSC_AMBE2, n);
    CHECK_EQ((int)lent_now, 0);

    /* D-STAR RF -> M17 net: the handheld's call */
    c = cfg_rf(HSN_M17, HSM_DSTAR, 1);
    rf_call(&c, &env, CALL_DSTAR, "N0CALL  ", fa, n, HSC_DSTAR);
    CHECK_EQ(rl.why, HSW_OK);
    CHECK_STR(net_src, "N0CALL");
    CHECK_EQ(net_last, 1);
    heard_ok("D-STAR RF -> M17 net", HSC_C2, n);

    /* M17 RF -> DMR net */
    n = encode_all(HSC_C2, voice, NS, fa);
    c = cfg_rf(HSN_DMR, HSM_M17, 1);
    rf_call(&c, &env, CALL_M17, "N0CALL", fa, n, HSC_C2);
    CHECK_EQ(rl.why, HSW_OK);
    CHECK_EQ(net_sid, 3176424);
    heard_ok("M17 RF -> DMR net", HSC_AMBE2, n);

    /* DMR RF -> DExtra: no call sign from DMR, so ours as MY */
    n = encode_all(HSC_AMBE2, voice, NS, fa);
    c = cfg_rf(HSN_DEXTRA, HSM_DMR, 1);
    rf_call(&c, &env, CALL_DMR, 0, fa, n, HSC_AMBE2);
    CHECK_EQ(rl.why, HSW_OK);
    CHECK(!memcmp(net_src, "W1BAW  ", 7));
    CHECK_EQ(net_last, 1);
    heard_ok("DMR RF -> DExtra net", HSC_DSTAR, n);

    /* same codec, XCODE on: reframed, the frames untouched, nothing lent */
    c = cfg_rf(HSN_YSF, HSM_DMR, 1);
    allocs = 0;
    rf_call(&c, &env, CALL_DMR, 0, fa, 10, HSC_AMBE2);
    CHECK_EQ(rl.why, HSW_OK);
    CHECK_EQ(rl.xcoded, 0);
    CHECK_EQ(allocs, 0);
    CHECK(net_n >= 10);
    for (int k = 0; k < 10; k++)
        CHECK(!memcmp(net_f[k], fa[k], 9));

    /* the heap short: the tap says so, the relay refuses, nothing sent */
    n = encode_all(HSC_IMBE, voice, NS, fa);
    c = cfg_rf(HSN_DMR, HSM_P25, 1);
    heap_left = 1000;
    rf_call(&c, &env, CALL_P25, 0, fa, n, HSC_IMBE);
    heap_left = 1 << 30;
    CHECK_EQ(rl.why, HSW_XC_MEM);
    CHECK_EQ(net_pk, 0);
    CHECK_EQ(rl.state, HSRL_IDLE);      /* the END after it closed the refused call */
    CHECK_EQ((int)lent_now, 0);

    /* too slow mid-call: what was sent ends cleanly, the rest dropped */
    fake_step = 1;
    {
        uint32_t want = hs_xtap_want(&c, 1);
        int pk_then;

        net_n = net_pk = 0;
        net_kind = HSN_DMR;
        hs_floor_init(&fl, 3000);
        hs_relay_init(&rl);
        hs_xtap_event(&tap, &env_clock, want, t_now, HSE_BEGIN, CALL_P25, 0, 0, 0, 0, tap_put, &c);
        for (int k = 0; k < 30; k++)
            hs_xtap_event(&tap, &env_clock, want, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[k], 18, tap_put, &c);
        CHECK_EQ(rl.state, HSRL_SENDING);
        fake_step = HS_XC_HARD_US + 1;
        hs_xtap_event(&tap, &env_clock, want, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[30], 18, tap_put, &c);
        CHECK_EQ(rl.state, HSRL_REFUSED);
        CHECK_EQ(rl.why, HSW_XC_SLOW);
        CHECK_EQ((int)lent_now, 0);
        pk_then = net_pk;
        for (int k = 31; k < 40; k++)
            hs_xtap_event(&tap, &env_clock, want, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[k], 18, tap_put, &c);
        CHECK_EQ(net_pk, pk_then);      /* nothing more of it */
        hs_xtap_event(&tap, &env_clock, want, t_now, HSE_END, 0, 0, 0, 0, 0, tap_put, &c);
        fake_step = 0;
    }
    /* a call lost with no end: the tick gives its transcoder back */
    {
        uint32_t want = hs_xtap_want(&c, 1);

        hs_xtap_event(&tap, &env, want, t_now, HSE_BEGIN, CALL_P25, 0, 0, 0, 0, tap_put, &c);
        hs_xtap_event(&tap, &env, want, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[0], 18, tap_put, &c);
        CHECK((int)lent_now > 0);
        hs_xtap_tick(&tap, &env, t_now + HS_FLOOR_LOST_MS - 1);
        CHECK((int)lent_now > 0);
        hs_xtap_tick(&tap, &env, t_now + HS_FLOOR_LOST_MS);
        CHECK_EQ((int)lent_now, 0);
    }
    /* XCODE needs everything else the tap's word says: off, RELAY, link */
    c = cfg_rf(HSN_DMR, HSM_P25, 1);
    CHECK(hs_xtap_want(&c, 1) == (HS_XTAP_ON | HSC_AMBE2 | (uint32_t)HSM_BIT(HSM_P25) << 8));
    CHECK(hs_xtap_want(&c, 0) == HS_XTAP_ON);   /* not linked: no new call transcoded, one on goes on */
    CHECK_EQ((int)(hs_xtap_want(&c, 0) & 0xFFFF), 0);
    c.off_freq = 1;                     /* the radio off FREQ: the same */
    CHECK(hs_xtap_want(&c, 1) == HS_XTAP_ON);
    c.off_freq = 0;
    c.relay = 0;
    CHECK_EQ((int)hs_xtap_want(&c, 1), 0);
    c.relay = 1;
    c.xcode = 2;                        /* only exactly 1 */
    CHECK_EQ((int)hs_xtap_want(&c, 1), 0);
}

/* ------------------------------------------------------------ network -> RF, end to end */
static int asks, ask_s, keyed = -1;
static int key_asks;                    /* asks to key (not the let-go ones) */
static int room_ok = 1;
static struct hs_xair air_xl;
static const struct hs_xc_env *air_env = &env;

static int t_ask(int s, int src, uint32_t hz, int mode)
{
    (void)hz;
    (void)mode;
    asks++;
    key_asks += s > 0;
    ask_s = s;
    (void)src;
    return 1;
}

static int t_keyed(void)
{
    return keyed;
}

static int t_tx_on(void)
{
    return 1;
}

static const struct hs_air_ops ops = { t_ask, t_keyed, t_tx_on };

/* hotspot.c's xc_take (the hotspot task, before the ask): the counting heap */
static int takes;

static void *t_xc_take(int from, int to)
{
    takes++;
    return room_ok ? t_alloc(hs_xc_size(from, to)) : 0;
}

/* hotspot.c's hook: the same call, the test's clock */
static int t_air_xc(struct hs_air *a, const uint8_t *in, int n, uint8_t *out)
{
    return hs_xc_air(&air_xl, air_env, a, in, n, out);
}

static struct hs_air air;

static void air_setup(struct hs_cfg *c, struct hs_air_radio *rd, int net, int rf_mode, int xcode)
{
    memset(c, 0, sizeof *c);
    c->on = 1;
    c->net = (uint8_t)net;
    c->rf_modes = HSM_ALL;
    c->rf_tx = 1;
    c->rf_tx_mode = (uint8_t)rf_mode;
    c->tx_unlocked = 1;
    c->xcode = (uint8_t)xcode;
    memset(rd, 0, sizeof *rd);
    rd->mode = rf_mode;
    rd->hz = 438500000u;
    rd->chan = 2;                       /* CHAN_L_FREE */
}

/* as hotspot_open: the hooks, then init (which keeps them) */
static void air_open(void)
{
    air.xc = t_air_xc;
    air.xc_take = t_xc_take;
    air.xc_give = t_release;
    hs_air_init(&air);
    hs_xair_init(&air_xl);
}

/* a network call on @net, its @nf frames of @ncodec, on the air in @rf_mode */
static int net_call(int net, int rf_mode, int xcode, uint8_t (*f)[HS_XC_MAX], int nf, int ncodec)
{
    struct hs_cfg c;
    struct hs_air_radio rd;
    struct hs_air_me me = { "W1BAW", 1, 438500000u, 120 };
    struct hs_air_call k = { "N0CALL", "", 3100001, 3100, 0 };
    int got = 0, why, rcodec = hs_codec_of(rf_mode);

    air_setup(&c, &rd, net, rf_mode, xcode);
    asks = 0;
    keyed = -1;
    hs_floor_init(&fl, 3000);
    air_open();
    t_now += 10000;
    why = hs_air_begin(&air, &c, &rd, &me, &fl, &k, &ops, t_now);
    if (why != HSA_OK)
        return -why;
    keyed = TXG_SRC_HOTSPOT;            /* tx_guard keyed it */
    hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now);
    CHECK_EQ(air.state, HSA_ON);
    for (int i = 0; i < nf; i++) {
        uint8_t o[HS_AIR_FRAME];

        t_now += 20;
        hs_air_frame(&air, f[i], &fl, t_now);
        if (hs_air_take(&air, rcodec, o) && got < FMAX)
            memcpy(fb[got++], o, HS_XC_MAX < HS_AIR_FRAME ? HS_XC_MAX : HS_AIR_FRAME);
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now);
        if (air.state != HSA_ON)
            break;
    }
    hs_air_end(&air);
    for (int i = 0; i < 5; i++) {
        uint8_t o[HS_AIR_FRAME];

        if (hs_air_take(&air, rcodec, o) && got < FMAX)
            memcpy(fb[got++], o, HS_XC_MAX);
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now += 20);
    }
    keyed = -1;                         /* radio.c let go */
    hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now += 20);
    CHECK_EQ(air.state, HSA_IDLE);
    hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now += 5);    /* the next tick: the memory back */
    CHECK(air.xc_mem == 0);
    return got;
}

static void net_to_rf(void)
{
    int n, got;
    struct quality q;

    lent_now = 0;
    /* DMR net -> D-STAR RF: every frame out, D-STAR AMBE, speech-like */
    n = encode_all(HSC_AMBE2, voice, NS, fa);
    got = net_call(HSN_DMR, HSM_DSTAR, 1, fa, n, HSC_AMBE2);
    CHECK_EQ(got, n);                   /* the look-ahead flushed before letting go */
    CHECK_EQ(air.why, HSA_SENT);
    CHECK_EQ(air.state, HSA_IDLE);
    CHECK_EQ((int)air.xcoded, 1);
    decode_all(HSC_DSTAR, fb, got, pcm_out);
    judge(voice, pcm_out, got * 160, &q);
    check_quality("DMR net -> D-STAR RF", &q);
    CHECK_EQ((int)lent_now, 0);
    /* M17 net -> P25 RF (IMBE, 18 bytes, through the feed's wider frame) */
    n = encode_all(HSC_C2, voice, NS, fa);
    got = net_call(HSN_M17, HSM_P25, 1, fa, n, HSC_C2);
    CHECK_EQ(got, n);
    decode_all(HSC_IMBE, fb, got, pcm_out);
    judge(voice, pcm_out, got * 160, &q);
    check_quality("M17 net -> P25 RF", &q);
    /* DExtra net -> YSF RF */
    n = encode_all(HSC_DSTAR, voice, NS, fa);
    got = net_call(HSN_DEXTRA, HSM_YSF, 1, fa, n, HSC_DSTAR);
    CHECK_EQ(got, n);
    decode_all(HSC_AMBE2, fb, got, pcm_out);
    judge(voice, pcm_out, got * 160, &q);
    check_quality("DExtra net -> YSF RF", &q);
    /* XCODE off: refused by the route, never asked */
    n = encode_all(HSC_AMBE2, voice, NS, fa);
    CHECK_EQ(net_call(HSN_DMR, HSM_DSTAR, 0, fa, n, HSC_AMBE2), -HSA_ROUTE);
    CHECK_EQ(air.route_why, HSW_CODEC);
    CHECK_EQ(asks, 0);
    /* no memory before keying: refused, never asked */
    room_ok = 0;
    CHECK_EQ(net_call(HSN_DMR, HSM_DSTAR, 1, fa, n, HSC_AMBE2), -HSA_XC_MEM);
    CHECK_EQ(asks, 0);
    room_ok = 1;
    /* the heap a byte short of the transcoder: the allocation itself fails
       in hs_air_begin, so the radio is never asked (it was asked, then let
       go, when the memory was taken at the first frame after keying) */
    heap_left = hs_xc_size(HSC_AMBE2, HSC_DSTAR) - 1;
    lent_now = 0;
    takes = 0;
    CHECK_EQ(net_call(HSN_DMR, HSM_DSTAR, 1, fa, n, HSC_AMBE2), -HSA_XC_MEM);
    CHECK_EQ(asks, 0);
    CHECK_EQ(takes, 1);
    CHECK_EQ((int)lent_now, 0);
    CHECK_EQ(air.why, HSA_XC_MEM);
    CHECK_EQ((int)air.xc_refused, 1);
    heap_left = 1 << 30;
    /* back-to-back calls with room for one transcoder: the last call's block
       (not given back yet: the call just ended) goes back first, so the next
       is not refused */
    {
        struct hs_cfg c;
        struct hs_air_radio rd;
        struct hs_air_me me = { "W1BAW", 1, 438500000u, 120 };
        struct hs_air_call k = { "N0CALL", "", 3100001, 3100, 0 };
        uint8_t o[HS_AIR_FRAME];
        size_t one = hs_xc_size(HSC_AMBE2, HSC_DSTAR);

        air_setup(&c, &rd, HSN_DMR, HSM_DSTAR, 1);
        hs_floor_init(&fl, 3000);
        air_open();
        lent_now = 0;
        heap_left = one;
        key_asks = 0;
        CHECK_EQ(hs_air_begin(&air, &c, &rd, &me, &fl, &k, &ops, t_now += 10000), HSA_OK);
        CHECK_EQ((int)lent_now, (int)one);          /* taken before the ask */
        CHECK_EQ(key_asks, 1);
        keyed = TXG_SRC_HOTSPOT;
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now);
        for (int i = 0; i < 5; i++) {
            hs_air_frame(&air, fa[i], &fl, t_now += 20);
            hs_air_take(&air, HSC_DSTAR, o);
        }
        hs_air_end(&air);
        for (int i = 0; i < 4; i++) {
            hs_air_take(&air, HSC_DSTAR, o);
            hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now += 20);
        }
        keyed = -1;
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now += 20);
        CHECK_EQ(air.state, HSA_IDLE);
        CHECK((int)lent_now == (int)one);           /* not back yet */
        CHECK_EQ(hs_air_begin(&air, &c, &rd, &me, &fl, &k, &ops, t_now += 20), HSA_OK);
        CHECK_EQ((int)lent_now, (int)one);          /* the old one back, the new one taken */
        CHECK_EQ(key_asks, 2);
        /* the second call, its first frame: set up afresh in the new block */
        keyed = TXG_SRC_HOTSPOT;
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now);
        hs_air_frame(&air, fa[0], &fl, t_now += 20);
        hs_air_take(&air, HSC_DSTAR, o);
        CHECK_EQ((int)air_xl.id, (int)air.calls);
        CHECK_EQ((int)air_xl.calls, 2);
        /* over; the voc task still inside its take: not given back under it */
        keyed = -1;
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now += 20);
        CHECK_EQ(air.state, HSA_IDLE);
        air.voc_in = 1;
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now += 5);
        CHECK(air.xc_mem != 0);
        CHECK_EQ(hs_air_take(&air, HSC_DSTAR, o), 0);       /* and the voc task finds it over */
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now += 5);
        CHECK(air.xc_mem == 0);
        CHECK_EQ((int)lent_now, 0);
        /* #107: the next call begins while the voc task is still inside the
           last call's take (its memory not back yet): the same codecs, so
           that memory is used again, not "no memory to transcode" */
        heap_left = one;                /* room for one block only */
        CHECK_EQ(hs_air_begin(&air, &c, &rd, &me, &fl, &k, &ops, t_now += 10000), HSA_OK);
        keyed = TXG_SRC_HOTSPOT;
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now);
        hs_air_frame(&air, fa[0], &fl, t_now += 20);
        hs_air_take(&air, HSC_DSTAR, o);
        keyed = -1;
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now += 20);
        CHECK_EQ(air.state, HSA_IDLE);
        air.voc_in = 1;                 /* still inside its take */
        {
            void *held = air.xc_mem;
            uint32_t calls = air.calls;

            CHECK(held != 0);
            CHECK_EQ(hs_air_begin(&air, &c, &rd, &me, &fl, &k, &ops, t_now += 20), HSA_OK);
            CHECK(air.xc_mem == held);  /* the same block */
            CHECK_EQ((int)lent_now, (int)one);  /* not a second one */
            CHECK_EQ(air.calls, calls + 1);
            air.voc_in = 0;
            keyed = TXG_SRC_HOTSPOT;
            hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now);
            hs_air_frame(&air, fa[0], &fl, t_now += 20);
            hs_air_take(&air, HSC_DSTAR, o);
            CHECK_EQ((int)air_xl.id, (int)air.calls);  /* set up afresh for the new call */
        }
        keyed = -1;
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now += 20);
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now += 20);
        CHECK(air.xc_mem == 0);
        CHECK_EQ((int)lent_now, 0);
        CHECK_EQ(key_asks, 4);           /* both calls asked to key */
        /* the floor refused after the memory was taken: back at once */
        hs_floor_init(&fl, 3000);
        CHECK(hs_floor_take(&fl, HS_SIDE_RF, t_now));
        heap_left = 1 << 30;
        CHECK_EQ(hs_air_begin(&air, &c, &rd, &me, &fl, &k, &ops, t_now += 20), HSA_FLOOR);
        CHECK(air.xc_mem == 0);
        CHECK_EQ((int)lent_now, 0);
        CHECK_EQ(key_asks, 4);           /* the two calls above asked; the refused one did not */
    }
    /* a network codec with a longer frame than the ring's (none exists:
       P25 has no network) is taken as lost, never read past the ring's 9 */
    {
        struct hs_air a2;
        struct hs_xair l2;
        uint8_t o[HS_XC_MAX];

        memset(&a2, 0, sizeof a2);
        hs_xair_init(&l2);
        a2.xc_mem = t_alloc(hs_xc_size(HSC_IMBE, HSC_DSTAR));
        a2.net_codec = HSC_IMBE;
        a2.codec = HSC_DSTAR;
        a2.calls = 1;
        CHECK(hs_xc_air(&l2, &env, &a2, fa[0], HS_AIR_NET_FRAME, o) >= 0);
        CHECK_EQ((int)((struct hs_xc *)a2.xc_mem)->lost, 1);
        CHECK_EQ(hs_xc_air(&l2, &env, &a2, fa[0], HS_AIR_NET_FRAME, o) >= 0, 1);
        CHECK_EQ((int)((struct hs_xc *)a2.xc_mem)->lost, 2);
        t_release(a2.xc_mem);
        a2.xc_mem = 0;
        CHECK_EQ(hs_xc_air(&l2, &env, &a2, fa[0], 9, o), -HSA_XC_MEM);     /* no memory lent */
    }
    /* too slow on the air: let go */
    air_env = &env_clock;
    fake_step = HS_XC_HARD_US + 1;
    n = encode_all(HSC_AMBE2, voice, NS, fa);
    got = net_call(HSN_DMR, HSM_DSTAR, 1, fa, n, HSC_AMBE2);
    CHECK_EQ(got, 0);
    CHECK_EQ(air.why, HSA_XC_SLOW);
    CHECK_EQ(air.state, HSA_IDLE);
    CHECK_EQ((int)lent_now, 0);
    fake_step = 0;
    air_env = &env;
    /* same codec: no transcoder, the frames as they came */
    takes = 0;
    got = net_call(HSN_DMR, HSM_YSF, 1, fa, 12, HSC_AMBE2);
    CHECK_EQ(got, 12);
    CHECK_EQ(takes, 0);
    CHECK_EQ((int)air.xcoded, 0);
    for (int k = 0; k < 12; k++)
        CHECK(!memcmp(fb[k], fa[k], 9));
}


/* ------------------------------------------------------------ XCODE turned off during a call */
static void xcode_off_midcall(void)
{
    /* network -> RF: let go at the next poll, as for RF TX off */
    {
        struct hs_cfg c;
        struct hs_air_radio rd;
        struct hs_air_me me = { "W1BAW", 1, 438500000u, 120 };
        struct hs_air_call k = { "N0CALL", "", 3100001, 3100, 0 };
        uint8_t o[HS_AIR_FRAME];

        encode_all(HSC_AMBE2, voice, NS, fa);
        air_setup(&c, &rd, HSN_DMR, HSM_DSTAR, 1);
        hs_floor_init(&fl, 3000);
        air_open();
        lent_now = 0;
        CHECK_EQ(hs_air_begin(&air, &c, &rd, &me, &fl, &k, &ops, t_now += 10000), HSA_OK);
        keyed = TXG_SRC_HOTSPOT;
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now);
        for (int i = 0; i < 5; i++) {
            hs_air_frame(&air, fa[i], &fl, t_now += 20);
            hs_air_take(&air, HSC_DSTAR, o);
            hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now);
        }
        CHECK_EQ(air.state, HSA_ON);
        c.xcode = 0;
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now += 20);
        CHECK_EQ(air.state, HSA_ENDING);
        CHECK_EQ(air.why, HSA_STOPPED);
        CHECK_EQ(ask_s, 0);
        keyed = -1;
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now += 20);
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now += 5);
        CHECK_EQ(air.state, HSA_IDLE);
        CHECK_EQ((int)lent_now, 0);
        /* a same-codec call goes on whatever XCODE says */
        air_setup(&c, &rd, HSN_DMR, HSM_YSF, 1);
        CHECK_EQ(hs_air_begin(&air, &c, &rd, &me, &fl, &k, &ops, t_now += 10000), HSA_OK);
        keyed = TXG_SRC_HOTSPOT;
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now);
        hs_air_frame(&air, fa[0], &fl, t_now += 20);
        c.xcode = 0;
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now);
        CHECK_EQ(air.state, HSA_ON);
        keyed = -1;
        hs_air_poll(&air, &c, &rd, &me, &fl, &ops, t_now += 20);
    }
    /* RF -> network: the tap stops at the next frame, its memory back; the
       relay ends what it sent and says why */
    {
        struct hs_cfg c = cfg_rf(HSN_DMR, HSM_P25, 1);
        uint32_t want = hs_xtap_want(&c, 1);
        int n = encode_all(HSC_IMBE, voice, NS, fa), pk;

        hs_rf_ring_init(&ring);
        hs_xtap_init(&tap);
        hs_floor_init(&fl, 3000);
        hs_relay_init(&rl);
        net_kind = HSN_DMR;
        net_n = net_pk = 0;
        lent_now = 0;
        hs_xtap_event(&tap, &env, want, t_now += 10000, HSE_BEGIN, CALL_P25, 0, 0, 0, 0, tap_put, &c);
        for (int k = 0; k < 20 && k < n; k++)
            hs_xtap_event(&tap, &env, want, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[k], 18, tap_put, &c);
        CHECK_EQ(rl.state, HSRL_SENDING);
        CHECK((int)lent_now > 0);
        c.xcode = 0;                    /* turned off: the hotspot task's next word */
        want = hs_xtap_want(&c, 1);
        hs_xtap_event(&tap, &env, want, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[20], 18, tap_put, &c);
        CHECK_EQ((int)lent_now, 0);
        CHECK_EQ(rl.state, HSRL_REFUSED);
        CHECK_EQ(rl.why, HSW_CODEC);
        pk = net_pk;
        for (int k = 21; k < 30; k++)
            hs_xtap_event(&tap, &env, want, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[k], 18, tap_put, &c);
        CHECK_EQ(net_pk, pk);
        hs_xtap_event(&tap, &env, want, t_now, HSE_END, 0, 0, 0, 0, 0, tap_put, &c);
    }
}


/* ------------------------------------------------------------ calls the relay refuses, encrypted calls */
static void tap_reset(void)
{
    hs_rf_ring_init(&ring);
    hs_xtap_init(&tap);
    hs_relay_init(&rl);
    hs_floor_init(&fl, 3000);
    net_kind = HSN_DMR;
    net_n = net_pk = 0;
    lent_now = 0;
}

static void refused_and_crypt(void)
{
    struct hs_cfg c = cfg_rf(HSN_DMR, HSM_P25, 1);
    struct nt_tx_ctx me;
    uint32_t want, full = hs_xtap_want(&c, 1);
    int pk;

    encode_all(HSC_IMBE, voice, NS, fa);
    memset(&me, 0, sizeof me);
    me.net = HSN_DMR;
    format(me.call, sizeof me.call, "%s", "W1BAW");
    me.src = 3176424;
    me.dst = 91;
    /* the word as the hotspot publishes it: the codec only for a call the
       relay would send */
    tap_reset();
    CHECK(hs_relay_xc_want(full, &me, &fl, t_now += 10000) == full);
    CHECK(hs_relay_xc_want(0, &me, &fl, t_now) == 0);
    me.dst = 0;                         /* no talk group of ours: DMR would refuse (HSW_NO_ID) */
    CHECK(hs_relay_xc_want(full, &me, &fl, t_now) == HS_XTAP_ON);
    me.dst = 91;
    me.call[0] = 0;                     /* no call of ours */
    CHECK(hs_relay_xc_want(full, &me, &fl, t_now) == HS_XTAP_ON);
    format(me.call, sizeof me.call, "%s", "W1BAW");
    CHECK(hs_floor_take(&fl, HS_SIDE_NET, t_now));      /* the network's call (or the hotspot keying) */
    want = hs_relay_xc_want(full, &me, &fl, t_now);
    CHECK(want == HS_XTAP_ON);
    /* ... so the tap lends nothing for an RF call then */
    hs_xtap_event(&tap, &env, want, t_now, HSE_BEGIN, CALL_P25, 0, 0, 0, 0, tap_put, &c);
    for (int k = 0; k < 5; k++)
        hs_xtap_event(&tap, &env, want, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[k], 18, tap_put, &c);
    CHECK_EQ((int)lent_now, 0);
    CHECK_EQ(rl.state, HSRL_REFUSED);
    CHECK_EQ(net_pk, 0);
    hs_xtap_event(&tap, &env, want, t_now, HSE_END, 0, 0, 0, 0, 0, tap_put, &c);
    hs_floor_end(&fl, HS_SIDE_NET, t_now);
    CHECK(hs_relay_xc_want(full, &me, &fl, t_now + 3000) == full);     /* its hang time over */
    /* the network took the floor after the word was published: lent at the
       first frame, the relay refuses at the one it gets, the hotspot tells
       the tap (stop_id), its memory back at the next frame (or tick) */
    tap_reset();
    hs_xtap_event(&tap, &env, full, t_now += 10000, HSE_BEGIN, CALL_P25, 0, 0, 0, 0, tap_put, &c);
    CHECK_EQ(rl.tap_id, tap.ids);       /* the tap's number reached the relay */
    CHECK(tap.ids != 0);
    CHECK_EQ((int)lent_now, 0);
    CHECK(hs_floor_take(&fl, HS_SIDE_NET, t_now));
    CHECK_EQ(hs_relay_tap_stop(&rl), 0u);
    hs_xtap_event(&tap, &env, full, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[0], 18, tap_put, &c);
    CHECK((int)lent_now > 0);
    hs_xtap_event(&tap, &env, full, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[1], 18, tap_put, &c);
    CHECK_EQ(rl.state, HSRL_REFUSED);
    CHECK_EQ(rl.why, HSW_FLOOR);
    tap.stop_id = hs_relay_tap_stop(&rl);       /* hotspot.c's rf_side */
    CHECK_EQ(tap.stop_id, tap.ids);
    hs_xtap_event(&tap, &env, full, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[2], 18, tap_put, &c);
    CHECK_EQ((int)lent_now, 0);
    CHECK_EQ(net_pk, 0);
    hs_xtap_event(&tap, &env, full, t_now, HSE_END, 0, 0, 0, 0, 0, tap_put, &c);
    /* ... and by the voc task's tick when no frame comes */
    tap_reset();
    hs_xtap_event(&tap, &env, full, t_now += 10000, HSE_BEGIN, CALL_P25, 0, 0, 0, 0, tap_put, &c);
    hs_xtap_event(&tap, &env, full, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[0], 18, tap_put, &c);
    CHECK((int)lent_now > 0);
    tap.stop_id = tap.ids;
    hs_xtap_tick(&tap, &env, t_now + 5);
    CHECK_EQ((int)lent_now, 0);
    /* the next call (a new number) is not stopped by the old word */
    hs_xtap_event(&tap, &env, full, t_now += 100, HSE_END, 0, 0, 0, 0, 0, tap_put, &c);
    hs_xtap_event(&tap, &env, full, t_now += 100, HSE_BEGIN, CALL_P25, 0, 0, 0, 0, tap_put, &c);
    hs_xtap_event(&tap, &env, full, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[0], 18, tap_put, &c);
    hs_xtap_event(&tap, &env, full, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[1], 18, tap_put, &c);
    CHECK((int)lent_now > 0);           /* (the encoder's look-ahead: out from the second) */
    CHECK_EQ(rl.state, HSRL_SENDING);
    hs_xtap_event(&tap, &env, full, t_now, HSE_END, 0, 0, 0, 0, 0, tap_put, &c);
    CHECK_EQ((int)lent_now, 0);
    /* encrypted, found out during the call (P25: the LDU2's encryption
       sync, told at the next LDU1's IDs): stopped, memory back, the network
       call ended, why said, nothing more sent */
    tap_reset();
    hs_xtap_event(&tap, &env, full, t_now += 10000, HSE_BEGIN, CALL_P25, 0, 0, 0, 0, tap_put, &c);
    for (int k = 0; k < 10; k++)
        hs_xtap_event(&tap, &env, full, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[k], 18, tap_put, &c);
    CHECK_EQ(rl.state, HSRL_SENDING);
    hs_xtap_event(&tap, &env, full, t_now, HSE_IDS, CALL_GROUP | CALL_CRYPT, 3100001, 3100, 0, 0, tap_put, &c);
    CHECK_EQ((int)lent_now, 0);
    CHECK_EQ(rl.state, HSRL_REFUSED);
    CHECK_EQ(rl.why, HSW_CRYPT);
    CHECK_STR(hs_why_text(HSW_CRYPT), "encrypted: not transcoded");
    pk = net_pk;
    for (int k = 10; k < 20; k++)
        hs_xtap_event(&tap, &env, full, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[k], 18, tap_put, &c);
    CHECK_EQ(net_pk, pk);
    hs_xtap_event(&tap, &env, full, t_now, HSE_END, 0, 0, 0, 0, 0, tap_put, &c);
    /* encrypted from the start: nothing sent */
    tap_reset();
    hs_xtap_event(&tap, &env, full, t_now += 10000, HSE_BEGIN, CALL_P25, 0, 0, 0, 0, tap_put, &c);
    hs_xtap_event(&tap, &env, full, t_now, HSE_IDS, CALL_GROUP | CALL_CRYPT, 0, 3100, 0, 0, tap_put, &c);
    CHECK_EQ((int)lent_now, 0);
    for (int k = 0; k < 10; k++)
        hs_xtap_event(&tap, &env, full, t_now += 20, HSE_FRAME, HSC_IMBE, 0, 0, fa[k], 18, tap_put, &c);
    CHECK_EQ(net_pk, 0);
    CHECK_EQ(rl.state, HSRL_REFUSED);
    CHECK_EQ(rl.why, HSW_CRYPT);
    hs_xtap_event(&tap, &env, full, t_now, HSE_END, 0, 0, 0, 0, 0, tap_put, &c);
    /* the relay alone (no tap): an encrypted call it would transcode is refused */
    {
        struct hs_rf_ev e;

        tap_reset();
        memset(&e, 0, sizeof e);
        e.type = HSE_BEGIN;
        e.a = CALL_P25;
        hs_relay_event(&rl, &e, &c, 1, &fl, t_now += 10000, &me, 1, collect, 0);
        e.type = HSE_IDS;
        e.a = CALL_GROUP | CALL_CRYPT;
        hs_relay_event(&rl, &e, &c, 1, &fl, t_now, &me, 1, collect, 0);
        e.type = HSE_FRAME;
        e.a = HSC_AMBE2;
        e.n = 9;
        hs_relay_event(&rl, &e, &c, 1, &fl, t_now, &me, 1, collect, 0);
        CHECK_EQ(rl.state, HSRL_REFUSED);
        CHECK_EQ(rl.why, HSW_CRYPT);
        CHECK_EQ(net_pk, 0);
    }
}

/* ------------------------------------------------------------ the host's time per pair */
static void host_cpu(void)
{
    printf("host time per 20 ms frame (decode + encode; NOT the radio's):\n");
    for (int from = HSC_AMBE2; from <= HSC_C2; from++)
        for (int to = HSC_AMBE2; to <= HSC_C2; to++) {
            struct hs_xc_bench b;

            if (from == to)
                continue;
            hs_xc_bench_pair(&env_real, from, to, 250, &b);
            CHECK_EQ(b.why, HSX_OK);
            CHECK_EQ(b.frames, 250);
            CHECK(b.out >= 249);
            printf("  %-7s -> %-7s %6.1f us a frame (most %u)\n", cname[from], cname[to],
                   (double)b.total_us / b.frames, (unsigned)b.max_us);
        }
    CHECK_EQ((int)lent_now, 0);
    {   /* the bench refused without the room */
        struct hs_xc_bench b;

        heap_left = 100;
        hs_xc_bench_pair(&env, HSC_AMBE2, HSC_C2, 10, &b);
        CHECK_EQ(b.why, HSX_MEM);
        heap_left = 1 << 30;
        hs_xc_bench_pair(&env, HSC_C2, HSC_C2, 10, &b);
        CHECK_EQ(b.why, HSX_PAIR);
    }
}

/* a DMR call's first frame comes when it has said that it is clear, which
 * can be seconds after its begin; and it can stop saying so in the middle.
 * It is converted from its first frame on and again after a break, as
 * another call to the network; a transcoder is lent only while frames come */
static void frames_wait(void)
{
    static const int wait[] = { 0, 1200, 1600, 2000, 5000, -1 }, quiet[] = { 0, 1400, 2000, 6000 };
    struct hs_cfg c = cfg_rf(HSN_DEXTRA, HSM_DMR, 1);
    uint32_t want = hs_xtap_want(&c, 1);
    int n = encode_all(HSC_AMBE2, voice, NS, fa);

    n = n > 200 ? 200 : n;
    for (unsigned w = 0; w < sizeof wait / sizeof wait[0]; w++)
        for (unsigned q = 0; q < sizeof quiet / sizeof quiet[0]; q++) {
            int from = wait[w] < 0 ? 12000 : wait[w], sent = 0;

            tap_reset();
            net_kind = HSN_DEXTRA;
            net_n = net_pk = net_last = 0;
            lent_now = 0;
            t_now += 20000;
            hs_xtap_event(&tap, &env, want, t_now, HSE_BEGIN, CALL_DMR, 0, 0, 0, 0, tap_put, &c);
            hs_xtap_event(&tap, &env, want, t_now, HSE_IDS, CALL_GROUP, 3100001, 3100, 0, 0, tap_put, &c);
            for (int t = 0; t < from; t += 20) {
                t_now += 20;
                hs_xtap_tick(&tap, &env, t_now);
                CHECK_EQ((int)lent_now, 0);     /* nothing held for a call that may never be clear */
                CHECK_EQ(hs_relay_tick(&rl, &fl, t_now, 1, collect, 0), 0);
            }
            CHECK_EQ(net_pk, 0);
            CHECK_EQ(hs_floor_owner(&fl, t_now), HS_SIDE_NONE);
            for (int k = 0; k < n && wait[w] >= 0; k++) {
                if (k == n / 2) {
                    int ended = 0;

                    for (int t = 0; t < quiet[q]; t += 20) {
                        t_now += 20;
                        hs_xtap_tick(&tap, &env, t_now);
                        ended += hs_relay_tick(&rl, &fl, t_now, 1, collect, 0);
                    }
                    CHECK_EQ(ended, quiet[q] >= HS_FLOOR_LOST_MS);
                    CHECK_EQ(net_last, ended);
                    CHECK_EQ((int)lent_now == 0, ended);
                    CHECK_EQ(rl.state, ended ? HSRL_HEARD : HSRL_SENDING);
                }
                t_now += 20;
                hs_xtap_event(&tap, &env, want, t_now, HSE_FRAME, HSC_AMBE2, 0, 0, fa[k], 9, tap_put, &c);
                hs_xtap_tick(&tap, &env, t_now);
                hs_relay_tick(&rl, &fl, t_now, 1, collect, 0);
                CHECK((int)lent_now > 0);
                sent++;
            }
            hs_xtap_event(&tap, &env, want, t_now += 20, HSE_END, 0, 0, 0, 0, 0, tap_put, &c);
            CHECK_EQ((int)lent_now, 0);
            CHECK_EQ(rl.state, HSRL_IDLE);
            CHECK(net_n >= sent - 1 && net_n <= sent + 1);     /* (the encoder's look-ahead, once a break) */
            CHECK_EQ(net_last, !sent ? 0 : quiet[q] >= HS_FLOOR_LOST_MS ? 2 : 1);
            if (q == 0 || q == 2)
                printf("  first frame after %d ms, a break of %d ms: %d of %d frames converted\n", wait[w], quiet[q], net_n, sent);
        }
    /* no memory at that first frame: said then, and nothing sent */
    tap_reset();
    net_n = net_pk = 0;
    hs_xtap_event(&tap, &env, want, t_now += 20000, HSE_BEGIN, CALL_DMR, 0, 0, 0, 0, tap_put, &c);
    CHECK_EQ(rl.state, HSRL_HEARD);
    heap_left = 1000;
    hs_xtap_event(&tap, &env, want, t_now += 1600, HSE_FRAME, HSC_AMBE2, 0, 0, fa[0], 9, tap_put, &c);
    heap_left = 1 << 30;
    CHECK_EQ(rl.state, HSRL_REFUSED);
    CHECK_EQ(rl.why, HSW_XC_MEM);
    CHECK_EQ(net_pk, 0);
    hs_xtap_event(&tap, &env, want, t_now += 20, HSE_END, 0, 0, 0, 0, 0, tap_put, &c);
    CHECK_EQ((int)lent_now, 0);
}

/* ------------------------------------------------------------ plain FM -> network (hs_fm.h) */
static struct hs_fm fmh;
static const struct hs_xc_env *fm_env;
static uint32_t fm_want;

static int fm_put(void *arg, int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n)
{
    hs_xtap_event(&tap, fm_env, fm_want, t_now, type, a, src, dst, d, n, tap_put, arg);
    return 1;
}

/* a talk of the made-up voice with a 100 Hz tone under it (as CTCSS), the
 * receiver's 16 kHz in blocks as they come, to network @net */
static void fm_call(struct hs_cfg *c, const struct hs_xc_env *e, int net)
{
    long at = 0;
    int last = 0;

    memset(c, 0, sizeof *c);
    c->on = 1;
    c->net = (uint8_t)net;
    c->rf_modes = (uint8_t)HSM_BIT(HSM_FM);
    c->relay = 1;
    c->xcode = 1;
    fm_env = e;
    net_kind = net;
    net_n = net_pk = net_last = 0;
    net_src[0] = 0;
    net_sid = net_dst = 0;
    hs_ysf_rx_reset(hs_ysf_rx_get());
    hs_floor_init(&fl, 3000);
    hs_relay_init(&rl);
    hs_fm_init(&fmh);
    hs_xtap_init(&tap);
    t_now += 10000;
    for (int ms = 0; ms < NS / 8 + 1500; ms += 5) {
        int open = ms >= 200 && ms < 200 + 200 + NS / 8;

        t_now += 5;
        for (int i = 0; i < 80; i++, at++) {
            long k = at / 2 - 8 * 400;          /* the voice from 200 ms after it opened */
            double x = 0;

            if (k >= 0 && k < NS - 1)
                x = at & 1 ? (voice[k] + voice[k + 1]) / 2.0 : voice[k];
            hs_fm_sample(&fmh, open ? (int16_t)lround(x + 1500 * sin(2 * M_PI * 100 * (double)at / 16000)) : 0);
        }
        fm_want = hs_xtap_want(c, 1);
        hs_fm_run(&fmh, 1, open, t_now, fm_put, c);
        hs_xtap_tick(&tap, e, t_now);
        last = fmh.state;
    }
    CHECK_EQ(last, HFS_IDLE);
}

static void fm_to_net(void)
{
    static const struct { int net, codec; const char *what; } t[] = {
        { HSN_DMR, HSC_AMBE2, "FM -> DMR net" }, { HSN_YSF, HSC_AMBE2, "FM -> YSF net" },
        { HSN_M17, HSC_C2, "FM -> M17 net" }, { HSN_DEXTRA, HSC_DSTAR, "FM -> DExtra net" },
    };
    static const struct hs_xc_env env = { t_alloc, t_release, 0, 0 };
    static struct hs_xc_env none;
    struct hs_cfg c;

    for (unsigned i = 0; i < sizeof t / sizeof *t; i++) {
        int skip;

        fm_call(&c, &env, t[i].net);
        CHECK_EQ(rl.why, HSW_OK);
        CHECK_EQ(rl.sent, 1);
        CHECK_EQ(rl.c.mode, HSM_FM);
        CHECK_EQ(fmh.calls, 1);
        CHECK_EQ(fmh.lost, 0);
        CHECK_EQ(tap.slot.lent, 0);             /* its memory back */
        /* the frames before the voice (200 ms after the opening, 60 of them
           the opening's, and what was kept from before), then the voice's:
           the best cut within two frames is judged */
        skip = net_n - NF;
        printf("%s: %d frames, %d more than the voice\n", t[i].what, net_n, skip);
        CHECK(skip >= 8 && skip <= 36);
        if (skip >= 8) {
            int at = (int)((200 + HS_FM_PRE / 16 - HS_FM_OPEN_MS) / 20);

            memmove(net_f, net_f + at, (size_t)(net_n - at) * sizeof net_f[0]);
            net_n = NF;
            heard_ok(t[i].what, t[i].codec, NF);
        }
        if (t[i].net == HSN_DMR) {              /* the operator's own ID, SETUP's talk group */
            CHECK_EQ(net_sid, 3176424);
            CHECK_EQ(net_dst, 91);
        }
        if (t[i].net == HSN_YSF)
            CHECK(!strncmp(net_src, "W1BAW", 5));
        if (t[i].net == HSN_M17 || t[i].net == HSN_DEXTRA) {
            CHECK(!strncmp(net_src, "W1BAW", 5));
            CHECK_EQ(net_last, 1);              /* ended there */
        }
    }
    /* no memory for the encoder: said, nothing sent */
    none.alloc = 0;
    fm_call(&c, &none, HSN_DMR);
    CHECK_EQ(rl.why, HSW_XC_MEM);
    CHECK_EQ(net_pk, 0);
}

int main(void)
{
    make_voice();
    fm_to_net();
    pairs();
    lost();
    memory();
    guard();
    rf_to_net();
    net_to_rf();
    xcode_off_midcall();
    refused_and_crypt();
    frames_wait();
    host_cpu();
    return check_done("test_hs_xcode");
}
