/* PSK31 / PSK63 receive: see psk_dec.h. Each step as in the library's
 * crates/psk/src/rx.rs (the reference, with its tests); the maths from
 * vocoder/vmath.c, as the program has no libm: the local oscillator turns a
 * phasor (set again when the AFC moves it) instead of calling sin and cos
 * a sample, and atan2 is a polynomial good to 1e-5 rad. */
#include <stdint.h>
#include "psk_dec.h"
#include "vmath.h"

#define SPS      PSK_DEC_SPS
#define MF_N     (2 * SPS)
#define IMD_N    (16 * SPS)             /* an IMD block: 16 symbols */
#define TIMING_A (1.0f / 32)            /* each symbol's weight in the timing averages */
#define QUALITY_A (1.0f / 16)           /* .. in the phase quality */
#define AFC_FINE 0.03f                  /* AFC gains a symbol: fine (phase quality over FINE_Q), */
#define AFC_WIDE 0.08f                  /* wide (under it) */
#define FINE_Q   0.4f
#define WIDE_N   8.0f                   /* symbols the wide discriminator is averaged over */

/* G3PLX's Varicode (as published with PSK31; the ARRL's "PSK31 Spec",
 * checked against Wikipedia's "Varicode" table, which corrects the ARRL
 * page's layout slips at Z..` and p): the bits, the first sent the highest
 * set one */
static const uint16_t varicode[128] = {
    0x2AB, 0x2DB, 0x2ED, 0x377, 0x2EB, 0x35F, 0x2EF, 0x2FD,     /* NUL .. BEL */
    0x2FF, 0xEF, 0x1D, 0x36F, 0x2DD, 0x1F, 0x375, 0x3AB,        /* BS .. SI */
    0x2F7, 0x2F5, 0x3AD, 0x3AF, 0x35B, 0x36B, 0x36D, 0x357,     /* DLE .. ETB */
    0x37B, 0x37D, 0x3B7, 0x355, 0x35D, 0x3BB, 0x2FB, 0x37F,     /* CAN .. US */
    0x1, 0x1FF, 0x15F, 0x1F5, 0x1DB, 0x2D5, 0x2BB, 0x17F,       /* SP ! " # $ % & ' */
    0xFB, 0xF7, 0x16F, 0x1DF, 0x75, 0x35, 0x57, 0x1AF,          /* ( ) * + , - . / */
    0xB7, 0xBD, 0xED, 0xFF, 0x177, 0x15B, 0x16B, 0x1AD,         /* 0 .. 7 */
    0x1AB, 0x1B7, 0xF5, 0x1BD, 0x1ED, 0x55, 0x1D7, 0x2AF,       /* 8 9 : ; < = > ? */
    0x2BD, 0x7D, 0xEB, 0xAD, 0xB5, 0x77, 0xDB, 0xFD,            /* @ A .. G */
    0x155, 0x7F, 0x1FD, 0x17D, 0xD7, 0xBB, 0xDD, 0xAB,          /* H .. O */
    0xD5, 0x1DD, 0xAF, 0x6F, 0x6D, 0x157, 0x1B5, 0x15D,         /* P .. W */
    0x175, 0x17B, 0x2AD, 0x1F7, 0x1EF, 0x1FB, 0x2BF, 0x16D,     /* X Y Z [ \ ] ^ _ */
    0x2DF, 0xB, 0x5F, 0x2F, 0x2D, 0x3, 0x3D, 0x5B,              /* ` a .. g */
    0x2B, 0xD, 0x1EB, 0xBF, 0x1B, 0x3B, 0xF, 0x7,               /* h .. o */
    0x3F, 0x1BF, 0x15, 0x17, 0x5, 0x37, 0x7B, 0x6B,             /* p .. w */
    0xDF, 0x5D, 0x1D5, 0x2B7, 0x1BB, 0x2B5, 0x2D7, 0x3B5,       /* x y z { | } ~ DEL */
};

uint16_t psk_varicode(int c)
{
    return c >= 0 && c < 128 ? varicode[c] : 0;
}

int psk_varicode_char(uint32_t code)
{
    if (code == 0 || code >= 1u << 10)
        return -1;
    for (int i = 0; i < 128; i++)
        if (varicode[i] == code)
            return i;
    return -1;
}

/* atan2, |error| < 1e-5 rad: a minimax odd polynomial on [0, 1] */
static float atan2_(float y, float x)
{
    float ax = vm_fabs(x), ay = vm_fabs(y), a, s, r;

    if (ax == 0 && ay == 0)
        return 0;
    a = ax > ay ? ay / ax : ax / ay;
    s = a * a;
    r = ((((((-0.0040540580f * s + 0.0218612288f) * s - 0.0559098861f) * s + 0.0964200441f) * s
           - 0.1390853351f) * s + 0.1994653599f) * s - 0.3332985605f) * s * a + a;
    if (ay > ax)
        r = VM_PI / 2 - r;
    if (x < 0)
        r = VM_PI - r;
    return y < 0 ? -r : r;
}

/* the local oscillator's step for d->freq */
static void lo_step(struct psk_dec *d, float *ci, float *cq)
{
    float a = -2 * VM_PI * d->freq / d->rate;

    *ci = vm_cos(a);
    *cq = vm_sin(a);
}

int psk_dec_init(struct psk_dec *d, int rate, int mode, int freq_hz)
{
    float fc, m, sum;

    if ((rate != 8000 && rate != 12000 && rate != 16000) ||
        (mode != PSK_DEC_31 && mode != PSK_DEC_63 && mode != PSK_DEC_125) ||
        freq_hz < 100 || freq_hz > rate / 2 - 100)
        return -1;
    *d = (struct psk_dec){ 0 };
    d->mode = mode;
    d->rate = (float)rate;
    d->baud = mode == PSK_DEC_125 ? 125.0f : mode == PSK_DEC_63 ? 62.5f : 31.25f;
    d->dec = (int)(d->rate / (SPS * d->baud));
    d->ntaps = 8 * d->dec + 1;
    /* Blackman-windowed sinc, cut-off at half the decimated rate */
    fc = 0.5f / (float)d->dec;
    m = (float)(d->ntaps - 1) / 2;
    sum = 0;
    for (int i = 0; i < d->ntaps; i++) {
        float x = (float)i - m;
        float sinc = x == 0 ? 2 * fc : vm_sin(2 * VM_PI * fc * x) / (VM_PI * x);
        float w = 0.42f - 0.5f * vm_cos(2 * VM_PI * (float)i / (float)(d->ntaps - 1)) +
                  0.08f * vm_cos(4 * VM_PI * (float)i / (float)(d->ntaps - 1));

        d->taps[i] = sinc * w;
        sum += d->taps[i];
    }
    for (int i = 0; i < d->ntaps; i++)
        d->taps[i] /= sum;
    /* the matched filter: the cosine pulse, two symbols */
    sum = 0;
    for (int i = 0; i < MF_N; i++) {
        float s = vm_sin(VM_PI * ((float)i + 0.5f) / MF_N);

        d->mf[i] = s * s;
        sum += d->mf[i];
    }
    for (int i = 0; i < MF_N; i++)
        d->mf[i] /= sum;
    d->tuned = d->freq = (float)freq_hz;
    d->lo_i = 1;                        /* the oscillator's phasor: 1 + 0j */
    d->afc = 1;
    d->afc_range = 0.8f * d->baud;
    d->next = SPS;
    d->squelch = PSK_DEC_SQUELCH / 100.0f;
    return 0;
}

void psk_dec_set_freq(struct psk_dec *d, int freq_hz)
{
    if (freq_hz >= 100 && freq_hz <= (int)d->rate / 2 - 100)
        d->tuned = d->freq = (float)freq_hz;
}

void psk_dec_set_afc(struct psk_dec *d, int on)
{
    d->afc = on != 0;
    if (!on)
        d->freq = d->tuned;
}

int psk_dec_recentre(struct psk_dec *d)
{
    if (!d->afc || !d->open || d->freq == d->tuned)
        return 0;
    d->tuned = d->freq;
    return 1;
}

void psk_dec_set_squelch(struct psk_dec *d, int percent)
{
    d->squelch = (float)(percent < 0 ? 0 : percent > 100 ? 100 : percent) / 100;
}

int psk_dec_freq_centihz(const struct psk_dec *d)
{
    return (int)(d->freq * 100 + 0.5f);
}

int psk_dec_quality(const struct psk_dec *d)
{
    return d->quality > 0 ? (int)(d->quality * 100 + 0.5f) : 0;
}

int psk_dec_imd(const struct psk_dec *d, int *db10)
{
    if (db10 && d->imd_state != PSK_IMD_NONE)
        *db10 = (int)(d->imd_db * 10);
    return d->imd_state;
}

/* the IMD block: Hann-windowed DFT of the wide baseband at k/32 of its
 * rate (k = +-1 the idle tones, +-3 the third-order products, +2 noise) */
static void imd_step(struct psk_dec *d, float xi, float xq)
{
    static const int k[5] = { -3, -1, 1, 3, 2 };
    float s = vm_sin(VM_PI * (float)d->imd_n / IMD_N), w = s * s;

    for (int j = 0; j < 5; j++) {
        float a = -2 * VM_PI * (float)((k[j] * d->imd_n) & 31) / 32;
        float c = vm_cos(a), sn = vm_sin(a);

        d->imd_i[j] += w * (xi * c - xq * sn);
        d->imd_q[j] += w * (xi * sn + xq * c);
    }
    if (++d->imd_n < IMD_N)
        return;
    {
        float p[5], tones, third, noise;

        for (int j = 0; j < 5; j++)
            p[j] = d->imd_i[j] * d->imd_i[j] + d->imd_q[j] * d->imd_q[j];
        tones = p[1] + p[2];
        third = p[0] + p[3];
        noise = 2 * p[4];
        if (d->zeros > IMD_N / SPS && d->open && tones > 0) {
            float r = third > tones * 1e-6f ? third / tones : 1e-6f;

            d->imd_db = 10 * vm_log10(r);
            d->imd_state = third < 2 * noise ? PSK_IMD_NOISE : PSK_IMD_READ;
        }
    }
    d->imd_n = 0;
    for (int j = 0; j < 5; j++)
        d->imd_i[j] = d->imd_q[j] = 0;
}

static void symbol(struct psk_dec *d, float yi, float yq, void (*out)(int, void *), void *ctx)
{
    float di = yi * d->prev_i + yq * d->prev_q, dq = yq * d->prev_i - yi * d->prev_q;
    float dp = di * di + dq * dq, c2 = dp > 0 ? (di * di - dq * dq) / dp : 0;
    int bit = di >= 0;

    d->prev_i = yi;
    d->prev_q = yq;
    d->quality += (c2 - d->quality) * QUALITY_A;
    d->wacc_i += (d->facc_i - d->wacc_i) / WIDE_N;
    d->wacc_q += (d->facc_q - d->wacc_q) / WIDE_N;
    d->wmag += (d->fmag - d->wmag) / WIDE_N;
    if (d->afc) {
        if (d->quality > FINE_Q) {
            /* fine: the phase change doubled (the keying gone) is the
             * offset's turn in a symbol; still half the baud rate off too,
             * so only once the phase is clean */
            float fine = atan2_(2 * di * dq, di * di - dq * dq) * d->baud / (4 * VM_PI);

            d->freq += AFC_FINE * fine;
        } else if (d->wmag > 0) {
            /* wide: the square's turn on the wide signal, averaged and
             * weighted by how steady (squared: noise counts for little) */
            float coh = vm_sqrt(d->wacc_i * d->wacc_i + d->wacc_q * d->wacc_q) / d->wmag;
            float wide = atan2_(d->wacc_q, d->wacc_i) * (d->rate / (float)d->dec) / (4 * VM_PI);

            if (coh > 1)
                coh = 1;
            d->freq += AFC_WIDE * coh * coh * wide;
        }
        if (d->freq < d->tuned - d->afc_range)
            d->freq = d->tuned - d->afc_range;
        if (d->freq > d->tuned + d->afc_range)
            d->freq = d->tuned + d->afc_range;
    }
    d->facc_i = d->facc_q = d->fmag = 0;
    d->open = d->quality > d->squelch;
    d->zeros = bit ? 0 : d->zeros + (d->zeros < 0xFFFFFFFFu);
    if (!d->open) {
        d->reg = 0;
        return;
    }
    d->reg = d->reg << 1 | (uint32_t)bit;
    if ((d->reg & 3) == 0) {
        int c = psk_varicode_char(d->reg >> 2);

        d->reg = 0;
        if (c >= 0 && out)
            out(c, ctx);
    } else if (d->reg >= 1u << 12) {
        d->reg = 0;                     /* too long for a character */
    }
}

static void sym_clock(struct psk_dec *d, float yi, float yq, void (*out)(int, void *), void *ctx)
{
    d->energy[d->ph] += (yi * yi + yq * yq - d->energy[d->ph]) * TIMING_A;
    if (--d->next <= 0) {
        int best = 0, diff;

        for (int k = 1; k < SPS; k++)
            if (d->energy[k] > d->energy[best])
                best = k;
        diff = (best + SPS - d->ph) % SPS;
        if (diff > SPS / 2)
            diff -= SPS;
        d->next = SPS + (diff > 0) - (diff < 0);
        symbol(d, yi, yq, out, ctx);
    }
    d->ph = (d->ph + 1) % SPS;
}

static void decimated(struct psk_dec *d, float xi, float xq, void (*out)(int, void *), void *ctx)
{
    float zi = xi * xi - xq * xq, zq = 2 * xi * xq, yi = 0, yq = 0;

    imd_step(d, xi, xq);
    d->facc_i += zi * d->zp_i + zq * d->zp_q;
    d->facc_q += zq * d->zp_i - zi * d->zp_q;
    d->fmag += (xi * xi + xq * xq) * vm_sqrt(d->zp_i * d->zp_i + d->zp_q * d->zp_q);
    d->zp_i = zi;
    d->zp_q = zq;
    d->mi[d->mpos] = d->mi[d->mpos + MF_N] = xi;
    d->mq[d->mpos] = d->mq[d->mpos + MF_N] = xq;
    d->mpos = (d->mpos + 1) % MF_N;
    for (int k = 0; k < MF_N; k++) {
        yi += d->mf[k] * d->mi[d->mpos + k];
        yq += d->mf[k] * d->mq[d->mpos + k];
    }
    sym_clock(d, yi, yq, out, ctx);
}

void psk_dec_push(struct psk_dec *d, const int16_t *x, int n, void (*out)(int c, void *ctx), void *ctx)
{
    /* the oscillator: a phasor (c, s) turned by (si, sq) each sample, set
     * again from the frequency at each push and kept to length 1 */
    float ci = d->lo_i, cq = d->lo_q, si, sq;
    float set_for = d->freq;

    lo_step(d, &si, &sq);
    for (int j = 0; j < n; j++) {
        float v = (float)x[j] * (1.0f / 32768), i = v * ci, q = v * cq, t;
        int nt = d->ntaps;

        d->bi[d->bpos] = d->bi[d->bpos + nt] = i;
        d->bq[d->bpos] = d->bq[d->bpos + nt] = q;
        d->bpos = (d->bpos + 1) % nt;
        t = ci * si - cq * sq;
        cq = ci * sq + cq * si;
        ci = t;
        if (++d->bcnt == d->dec) {
            float yi = 0, yq = 0, g;

            d->bcnt = 0;
            for (int k = 0; k < nt; k++) {
                yi += d->taps[k] * d->bi[d->bpos + k];
                yq += d->taps[k] * d->bq[d->bpos + k];
            }
            decimated(d, yi, yq, out, ctx);
            g = 1.5f - 0.5f * (ci * ci + cq * cq);   /* back to length 1 */
            ci *= g;
            cq *= g;
            if (d->freq != set_for) {
                set_for = d->freq;
                lo_step(d, &si, &sq);
            }
        }
    }
    d->lo_i = ci;
    d->lo_q = cq;
}
