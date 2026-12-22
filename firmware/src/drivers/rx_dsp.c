/* The SHARC's receive options' words: see rx_dsp.h */
#include "rx_dsp.h"

volatile int rx_dsp_deemph50 = -1;

uint32_t rx_dsp_deemph_word(int us50)
{
    return RX_DSP_WORD << 24 | RX_DSP_DEEMPH << 16 | (us50 ? 1u : 0u);
}

int rx_dsp_words(const struct rx_dsp *want, struct rx_dsp *sent, int resend, uint32_t *out)
{
    int n = 0;

    if (want->deemph50 >= 0 && (resend || want->deemph50 != sent->deemph50)) {
        out[n++] = rx_dsp_deemph_word(want->deemph50);
        sent->deemph50 = want->deemph50;
    }
    return n;
}
