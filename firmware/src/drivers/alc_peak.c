/* The ALC's peak for the band and RF POWER (alc_peak.h): upstream's
 * radio.c alc_level (va3bpf/Open705 bf75c78, MIT), moved here unchanged
 * so the host tests can reach it. */
#include <stdint.h>
#include "alc_peak.h"
#include "tx_guard.h"

/* The ALC: SSB's and AM's peak in the transmit IF (our DSP's 6F word,
 * dsp/tx.c). Below the radio's ALC the RF follows the IF linearly, and
 * how much RF a level gives depends on the band far more than on RF
 * POWER, which only sets where the ALC holds it [HW, 2026-12-18, into a
 * dummy load at 10 %: an IF of 1024 / 32768 gave the same 0.34 W at 14.2
 * MHz at 10, 50 and 100 %; held at 1.2 .. 1.5 W at 10 %, 5.1 .. 5.5 W at
 * 50 %]. tx_p31 is that RF, mW at 1024, per band record, measured on the
 * user's radio at one frequency each (*) and the neighbours' between.
 * The peak for RF POWER P is then 1024 sqrt(P / p31), times ALC_INTO
 * (about 1.6 dB) so that speech's peaks just enter the ALC: its meter
 * moves a little, as stock's, and the radio's own loop sets the last dB. */
static const uint16_t tx_p31[29] = {
    400, 400 /* 1.9 */, 400, 550 /* 3.6 */, 450, 450, 400 /* 7.1 */,
    400, 440 /* 10.12 */, 400, 340 /* 14.2 */, 340, 240 /* 18.1 */, 150,
    100 /* 21.2 */, 100, 50 /* 24.9 */, 50, 390 /* 28.5 */, 300, 300,
    300, 300, 240 /* 50.2 */, 240, 120, 120, 120 /* 145 */, 110 /* 433.5 */,
};
#define ALC_INTO_X100 120

/* a square root, rounded down */
static uint32_t isqrt(uint64_t v)
{
    uint64_t r = 0, b = (uint64_t)1 << 62;

    while (b > v)
        b >>= 2;
    while (b) {
        if (v >= r + b) {
            v -= r + b;
            r = (r >> 1) + b;
        } else {
            r >>= 1;
        }
        b >>= 2;
    }
    return (uint32_t)r;
}

/* the peak, of 32768, for @band at @pct (RF POWER: 100 mW a percent, the
 * power table's points); within 256 .. 16384 */
int alc_level(int band, int pct)
{
    uint64_t mw = (uint64_t)(pct < 1 ? 1 : pct) * 100;
    int p31 = band >= 0 && band < 29 ? tx_p31[band] : 300;
    uint32_t l = isqrt(mw * 1024 * 1024 * ALC_INTO_X100 * ALC_INTO_X100 / (10000 * (uint64_t)p31));

    return l < 256 ? 256 : l > 16384 ? 16384 : (int)l;
}


/* ShackBox: RF POWER under Max TX Power first (tx_guard_power), as the
 * drive DAC is, so no RF POWER asks for a peak above the ceiling's */
int alc_peak(int band, int pct)
{
    return alc_level(band, tx_guard_power(pct));
}
