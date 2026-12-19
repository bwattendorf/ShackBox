/* Network Terminal mode's microphone: see nt_mic.h */
#include "lib.h"
#include "hs_core.h"
#include "nt_mic.h"

/* the low-pass, Q15, summing to 32768 (unity at DC) */
static const int16_t fir[NT_FIR_N] = {
    47, 48, 42, 18, -40, -139, -268, -394, -463, -410, -174, 284, 959, 1800, 2710, 3561, 4221, 4582,
    4582, 4221, 3561, 2710, 1800, 959, 284, -174, -410, -463, -394, -268, -139, -40, 18, 42, 48, 47,
};

void nt_dec_init(struct nt_dec *d)
{
    memset(d, 0, sizeof *d);
}

int nt_dec_put(struct nt_dec *d, int16_t s, int16_t *out)
{
    int32_t acc = 0;
    int i, j;

    d->h[d->at] = s;
    d->at = d->at + 1 == NT_FIR_N ? 0 : d->at + 1;
    if (++d->k < NT_DECIM)
        return 0;
    d->k = 0;
    for (i = 0, j = d->at; i < NT_FIR_N; i++, j = j + 1 == NT_FIR_N ? 0 : j + 1)
        acc += (int32_t)fir[i] * d->h[j];       /* the oldest first: the taps are symmetric */
    acc = (acc >> 15) * NT_MIC_GAIN >> 8;
    *out = (int16_t)(acc > 32767 ? 32767 : acc < -32767 ? -32767 : acc);
    return 1;
}

void nt_enc_start(struct nt_enc *e, int codec, ambe_encoder *ae, struct c2enc *ce)
{
    memset(e, 0, sizeof *e);
    e->codec = codec;
    e->ae = ae;
    e->ce = ce;
    if (codec == HSC_C2)
        c2enc_init(ce);
    else if (codec == HSC_DSTAR)
        ambe_enc_init_dstar(ae);
    else
        ambe_enc_init(ae);
}

/* the frame in pcm through the encoder: its length or 0 */
static int encode(struct nt_enc *e, uint8_t out[9])
{
    e->n = 0;
    if (e->codec == HSC_C2) {
        float x[C2ENC_N];

        for (int h = 0; h < 2; h++) {
            for (int i = 0; i < C2ENC_N; i++)
                x[i] = (float)e->pcm[h * C2ENC_N + i];
            c2enc_sub(e->ce, x, h);
        }
        c2enc_frame(e->ce, out);
        return 8;
    }
    return ambe_enc_frame(e->ae, e->pcm, out) ? 9 : 0;
}

int nt_enc_put(struct nt_enc *e, int16_t s, uint8_t out[9])
{
    e->pcm[e->n++] = s;
    return e->n == AMBE_N ? encode(e, out) : 0;
}

int nt_enc_flush(struct nt_enc *e, uint8_t out[9])
{
    for (;;) {
        int r;

        if (e->n) {                     /* the last part frame, silence after it */
            while (e->n < AMBE_N)
                e->pcm[e->n++] = 0;
            if ((r = encode(e, out)) != 0)
                return r;
            continue;
        }
        if (e->codec == HSC_C2 || e->flushed >= AMBE_ENC_DELAY)
            return 0;
        e->flushed++;
        memset(e->pcm, 0, sizeof e->pcm);
        e->n = AMBE_N;
        if ((r = encode(e, out)) != 0)
            return r;
    }
}
