/* Network Terminal mode's encoder: see nt_enc.h */
#include "lib.h"
#include "hs_core.h"
#include "nt_enc.h"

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
