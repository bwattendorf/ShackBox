/* 16 to 8 kHz: see dig_half.h */
#include <string.h>
#include "dig_half.h"

#define MID (DIG_HALF_LEN / 2)

/* the odd taps out from the middle (1, 3, .. 21 away); the middle is 0.5
 * and the even ones are 0, as in any half-band filter */
static const int16_t tap[MID / 2 + 1] = {
    10351, -3245, 1719, -1016, 609, -355, 196, -100, 45, -16, 3,
};

void dig_half_reset(struct dig_half *h)
{
    memset(h, 0, sizeof *h);
}

int dig_half_put(struct dig_half *h, int16_t s, int16_t *out)
{
    const int16_t *w;
    int32_t acc;

    h->x[h->i] = h->x[h->i + DIG_HALF_LEN] = s;
    w = h->x + h->i + 1;                /* the last DIG_HALF_LEN, oldest first */
    h->i = h->i + 1 == DIG_HALF_LEN ? 0 : h->i + 1;
    h->odd = !h->odd;
    if (h->odd)
        return 0;
    acc = (int32_t)w[MID] * (1 << 14);  /* 0.5 in Q15; not << (a negative sample: undefined) */
    for (int k = 0; k <= MID / 2; k++)
        acc += tap[k] * ((int32_t)w[MID - 1 - 2 * k] + w[MID + 1 + 2 * k]);
    acc = (acc + (1 << 14)) >> 15;
    *out = (int16_t)(acc > 32767 ? 32767 : acc < -32768 ? -32768 : acc);
    return 1;
}
