/* Does something stand out of the noise in the receive sound? The other
 * half of chan_listen.h, for the modes whose sound goes to a modem (ARDOP,
 * XARA): a steady carrier, CW far under what the S-meter shows, a strong
 * voice, a narrow data signal. Their level alone says nothing when they
 * were there before we came. Pure, integers only (tests/test_chan_listen.c).
 *
 * 12 kHz samples; the power in 23.4 Hz steps (a 512 point transform under a
 * Hann window, half overlapped) summed over CHAN_TONE_N of them, half a
 * second. The strongest step where we would transmit, against the lower
 * third of the steps round it that are inside the receive filter: noise is
 * even, so CHAN_TONE_RATIO over it is no noise (not once in the half hour
 * of made-up noise of the test; a real filter is less flat). A steady carrier 9.5 dB under the noise in 2.4 kHz is found
 * in every half second, one 11 dB under it in nine of ten.
 *
 * It can not tell a signal as wide and even as the filter from noise, and
 * a birdie of the radio's own, or a buzz from the mains, is a signal to it.
 * NOT YET CHECKED ON A RADIO. */
#ifndef CHAN_TONE_H
#define CHAN_TONE_H

#include <stdint.h>

#define CHAN_TONE_RATE  12000
#define CHAN_TONE_FFT   512
#define CHAN_TONE_N     24              /* transforms summed: 6400 samples, 0.53 s */
#define CHAN_TONE_BINS  150             /* to 3.5 kHz */
#define CHAN_TONE_RATIO 6               /* 7.8 dB */
#define CHAN_TONE_ROUND 600             /* Hz: the noise is taken from this far on either side of us */

struct chan_tone {
    int16_t x[CHAN_TONE_FFT];
    int n, blocks;
    uint64_t p[CHAN_TONE_BINS];
    int32_t re[CHAN_TONE_FFT], im[CHAN_TONE_FFT];       /* the transform's own: not on a stack */
};

void chan_tone_reset(struct chan_tone *t);
/* @n samples; @lo..@hi the receive filter's edges, Hz; we would send @bw Hz
 * round @mid. 1 somebody, 0 nobody, in the half second that just ended;
 * -1 not ended yet (@n under CHAN_TONE_FFT / 2), or nothing can be said:
 * silence, or too little of the filter to compare with */
int chan_tone_put(struct chan_tone *t, const int16_t *s, int n, int lo, int hi, int mid, int bw);

#endif
