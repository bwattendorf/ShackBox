/* Network Terminal mode's microphone: see nt_mic.h */
#include "lib.h"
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
