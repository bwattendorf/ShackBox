/* The DSP's digital carrier gated by the ARM's words (src/dsp/tx.c, 74 00
 * 02 00; armlink.c's LINK_PLAY_ON): off from the key-up until a word says
 * on, a 1 ms ramp each way, off when words stop; and without the word
 * exactly as before. */
#include "host.h"
#include <math.h>
#include <stdio.h>
#include "../dsp/filt.c"
#include "../dsp/txlim.c"
#include "../dsp/txsrc.c"
#include "../dsp/cwkey.c"
#include "../dsp/fmath.c"
#include "../dsp/txeq.c"
#include "../dsp/tx.c"
#undef PI
#undef K_MAX
#define factor link_factor
#define design link_design
#define zero link_zero
#define wrap link_wrap
#define queue link_queue
#include "../dsp/armlink.c"

int link_rate_word = 0x73020602, link_play_word, link_out;
const struct rx_machine rx_ssb;
void rx_iq(const struct rx_frame *f, float *x, float *y) { *x = *y = 0.0f; }

#define N 9600
static float amp[N];

/* keyed; a sample word every other frame, on in frames @a..@b, none after @end */
static void run(int gate_on, int a, int b, int end)
{
    float i, q;

    tx_force(0);
    for (int t = 0; t < 2 * RAMP_N; t++)
        tx_frame(0, RX_DMR, 0.0f, &i, &q);
    tx_force(gate_on ? 0x74000200 : 0x74000000);
    for (int t = 0; t < N; t++) {
        link_play_word = t < end && !(t & 1) ? (1000 << 16 | LINK_PLAY_TX << 8 | (t >= a && t < b ? LINK_PLAY_ON : 0)) : 0;
        tx_frame(1, RX_DMR, 0.0f, &i, &q);
        amp[t] = sqrtf(i * i + q * q);
    }
}

int main(void)
{
    int up = 0, down = 0;

    run(0, 4000, 6000, N);
    for (int t = RAMP_N + 1; t < N; t++)
        CHECK(fabsf(amp[t] - FM_LEVEL) < 1e-3f);        /* the bit means nothing without the word */
    run(1, 4000, 6000, N);
    for (int t = 0; t < N; t++) {
        if (t < 4000 || t > 6000 + GATE_N)
            CHECK(amp[t] == 0.0f);
        else if (t >= 4000 + GATE_N && t < 6000)
            CHECK(fabsf(amp[t] - FM_LEVEL) < 1e-3f);
        up += t && amp[t] > amp[t - 1] + 1e-5f;
        down += t && amp[t] < amp[t - 1] - 1e-5f;
    }
    CHECK(up >= 40 && up <= GATE_N + 60 && down >= 40);
    for (int t = 4001; t < 4000 + GATE_N; t++)
        CHECK(amp[t] >= amp[t - 1] - 1e-4f);
    run(1, 0, N, 5000);                 /* the words stop: off by itself */
    CHECK(fabsf(amp[4999] - FM_LEVEL) < 1e-3f);
    for (int t = 5000 + GATE_N + 4; t < N; t++)
        CHECK(amp[t] == 0.0f);
    run(1, N, N, 0);                    /* no word ever: never */
    for (int t = 0; t < N; t++)
        CHECK(amp[t] == 0.0f);
    return check_done("test_dv_gate");
}
