/* Does something stand out of the noise: see chan_tone.h */
#include <string.h>
#include "chan_tone.h"

/* sin(2 pi k / 1024) in Q15, a quarter of the circle */
static const int16_t quarter[257] = {
    0, 201, 402, 603, 804, 1005, 1206, 1407, 1608, 1809, 2009, 2210, 2410, 2611, 2811, 3012,
    3212, 3412, 3612, 3811, 4011, 4210, 4410, 4609, 4808, 5007, 5205, 5404, 5602, 5800, 5998, 6195,
    6393, 6590, 6786, 6983, 7179, 7375, 7571, 7767, 7962, 8157, 8351, 8545, 8739, 8933, 9126, 9319,
    9512, 9704, 9896, 10087, 10278, 10469, 10659, 10849, 11039, 11228, 11417, 11605, 11793, 11980, 12167, 12353,
    12539, 12725, 12910, 13094, 13279, 13462, 13645, 13828, 14010, 14191, 14372, 14553, 14732, 14912, 15090, 15269,
    15446, 15623, 15800, 15976, 16151, 16325, 16499, 16673, 16846, 17018, 17189, 17360, 17530, 17700, 17869, 18037,
    18204, 18371, 18537, 18703, 18868, 19032, 19195, 19357, 19519, 19680, 19841, 20000, 20159, 20317, 20475, 20631,
    20787, 20942, 21096, 21250, 21403, 21554, 21705, 21856, 22005, 22154, 22301, 22448, 22594, 22739, 22884, 23027,
    23170, 23311, 23452, 23592, 23731, 23870, 24007, 24143, 24279, 24413, 24547, 24680, 24811, 24942, 25072, 25201,
    25329, 25456, 25582, 25708, 25832, 25955, 26077, 26198, 26319, 26438, 26556, 26674, 26790, 26905, 27019, 27133,
    27245, 27356, 27466, 27575, 27683, 27790, 27896, 28001, 28105, 28208, 28310, 28411, 28510, 28609, 28706, 28803,
    28898, 28992, 29085, 29177, 29268, 29358, 29447, 29534, 29621, 29706, 29791, 29874, 29956, 30037, 30117, 30195,
    30273, 30349, 30424, 30498, 30571, 30643, 30714, 30783, 30852, 30919, 30985, 31050, 31113, 31176, 31237, 31297,
    31356, 31414, 31470, 31526, 31580, 31633, 31685, 31736, 31785, 31833, 31880, 31926, 31971, 32014, 32057, 32098,
    32137, 32176, 32213, 32250, 32285, 32318, 32351, 32382, 32412, 32441, 32469, 32495, 32521, 32545, 32567, 32589,
    32609, 32628, 32646, 32663, 32678, 32692, 32705, 32717, 32728, 32737, 32745, 32752, 32757, 32761, 32765, 32766,
    32767,
};

static int32_t sin1024(int k)
{
    k &= 1023;
    return k <= 256 ? quarter[k] : k <= 512 ? quarter[512 - k] : k <= 768 ? -quarter[k - 512] : -quarter[1024 - k];
}

static int32_t mul15(int32_t a, int32_t b)
{
    return (int32_t)(((int64_t)a * b + (1 << 14)) >> 15);
}

/* in place, halved at each of the 9 stages */
static void transform(int32_t *re, int32_t *im)
{
    for (int i = 1, j = 0; i < CHAN_TONE_FFT; i++) {
        int bit = CHAN_TONE_FFT >> 1;

        for (; j & bit; bit >>= 1)
            j ^= bit;
        j |= bit;
        if (i < j) {
            int32_t a = re[i];

            re[i] = re[j];
            re[j] = a;                  /* im is all 0 here */
        }
    }
    for (int len = 2; len <= CHAN_TONE_FFT; len *= 2) {
        for (int k = 0; k < len / 2; k++) {
            int at = k * (1024 / len);
            int32_t c = sin1024(at + 256), s = -sin1024(at);

            for (int i = k; i < CHAN_TONE_FFT; i += len) {
                int j = i + len / 2;
                int32_t a = mul15(re[j], c) - mul15(im[j], s), b = mul15(re[j], s) + mul15(im[j], c);

                re[j] = (re[i] - a) >> 1;
                im[j] = (im[i] - b) >> 1;
                re[i] = (re[i] + a) >> 1;
                im[i] = (im[i] + b) >> 1;
            }
        }
    }
}

static void block(struct chan_tone *t)
{
    for (int i = 0; i < CHAN_TONE_FFT; i++) {
        int32_t w = sin1024(i);         /* sin^2: Hann; 12 bits more for the 9 the stages take */

        t->re[i] = (int32_t)(((int64_t)t->x[i] * mul15(w, w)) >> 3);
        t->im[i] = 0;
    }
    transform(t->re, t->im);
    for (int k = 0; k < CHAN_TONE_BINS; k++)
        t->p[k] += ((uint64_t)((int64_t)t->re[k] * t->re[k]) + (uint64_t)((int64_t)t->im[k] * t->im[k])) >> 4;
}

/* a frequency's step, the next whole one up or down */
static int bin(int hz, int up)
{
    int k = hz < 0 ? 0 : (hz * CHAN_TONE_FFT + (up ? CHAN_TONE_RATE - 1 : 0)) / CHAN_TONE_RATE;

    return k >= CHAN_TONE_BINS ? CHAN_TONE_BINS - 1 : k;
}

static int verdict(const struct chan_tone *t, int lo, int hi, int mid, int bw)
{
    int a = bin(mid - bw / 2, 0), b = bin(mid + bw / 2, 1);                     /* where we would be */
    int ra = bin(mid - bw / 2 - CHAN_TONE_ROUND, 1), rb = bin(mid + bw / 2 + CHAN_TONE_ROUND, 0);
    int fa = bin(lo, 1) + 2, fb = bin(hi, 0) - 2;                               /* the filter, clear of its slopes */
    uint64_t peak = 0, ref = 0;

    ra = ra > fa ? ra : fa;
    rb = rb < fb ? rb : fb;
    a = a > fa ? a : fa;
    b = b < fb ? b : fb;
    if (rb - ra < 8 || b < a)
        return -1;
    for (int k = a; k <= b; k++)
        if (t->p[k] > peak)
            peak = t->p[k];
    /* the lower third's top: the step with a third of them under it */
    for (int k = ra; k <= rb; k++) {
        int under = 0;

        for (int i = ra; i <= rb; i++)
            under += t->p[i] < t->p[k] || (t->p[i] == t->p[k] && i < k);
        if (under == (rb - ra + 1) / 3)
            ref = t->p[k];
    }
    if (!peak)
        return -1;                      /* silence: the squelch closed, or no sound at all */
    return peak / CHAN_TONE_RATIO > ref;
}

void chan_tone_reset(struct chan_tone *t)
{
    memset(t, 0, sizeof *t);
}

int chan_tone_put(struct chan_tone *t, const int16_t *s, int n, int lo, int hi, int mid, int bw)
{
    int r = -1;

    while (n-- > 0) {
        t->x[t->n++] = *s++;
        if (t->n < CHAN_TONE_FFT)
            continue;
        block(t);
        memmove(t->x, t->x + CHAN_TONE_FFT / 2, sizeof t->x / 2);
        t->n = CHAN_TONE_FFT / 2;
        if (++t->blocks < CHAN_TONE_N)
            continue;
        r = verdict(t, lo, hi, mid, bw);
        t->blocks = 0;
        memset(t->p, 0, sizeof t->p);
    }
    return r;
}
