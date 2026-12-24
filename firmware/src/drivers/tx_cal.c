/* The transmitter's calibration math (tx_cal.h). */
#include <stdint.h>
#include "tx_cal.h"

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

/* The Po table's powers, mW. Stock's adjustment (service manual 5-4)
 * writes the 0 W point 0, and on this radio the 0.1 W point was never
 * calibrated either (HF and 50 MHz 0, VHF and UHF 1). Drawn as a point,
 * it made the line to 0.5 W start at 100 mW for FORL 0: at the 1 % point
 * (FORL 65 on 10 m, 34 on 2 m, 56 on 70 cm) Po read 0.30, 0.25 and 0.26 W
 * where the tinySA saw 0.15, 0.14 and 0.12 W (bench 2026-12-23).
 *
 * Under the first calibrated point the power is taken as FORL^1.5 from 0
 * instead: between the 1 % readings and the 0.5 W point the bench gives
 * exponents of 1.7 (HF), 1.2 (VHF) and 1.7 (UHF), and the table's own
 * points 1.3 .. 1.7 from 0.5 to 10 W. At the 1 % point that reads within
 * 1 dB of the tinySA on every band measured (test_tx_cal.c). From the
 * first calibrated point up the meter is the table's, as before. */
static const int po_mw[7] = { 0, 100, 500, 1000, 2500, 5000, 10000 };

/* @p mW at @f FORL, as FORL^1.5 from 0, at @forl */
static int po_curve(int p, int f, int forl)
{
    uint32_t s = isqrt(((uint64_t)forl << 16) / (uint64_t)f);  /* sqrt(forl / f) x 256 */

    return (int)((int64_t)p * forl * s / ((int64_t)f * 256));
}

int tx_cal_po_mw(const uint16_t *t, int forl)
{
    int a = 0, fa = 0;                  /* the last calibrated point under @forl: 0 is (FORL 0, 0 mW) */
    int b = 0, fb = 0;                  /* ... and the one before it */

    if (!t || t[6] == 0)
        return -1;
    if (forl <= 0)
        return 0;
    for (int k = 1; k < 7; k++) {
        if (t[k] <= TX_CAL_PO_FLOOR || t[k] <= fa)
            continue;                   /* not calibrated */
        if (forl <= t[k])
            return a == 0 ? po_curve(po_mw[k], t[k], forl)
                          : po_mw[a] + (po_mw[k] - po_mw[a]) * (forl - fa) / (t[k] - fa);
        b = a, fb = fa;
        a = k, fa = t[k];
    }
    if (a == 0)                         /* no calibrated point at all */
        return -1;
    if (b == 0)                         /* only one: its curve carried on */
        return po_curve(po_mw[a], fa, forl);
    return po_mw[a] + (po_mw[a] - po_mw[b]) * (forl - fa) / (fa - fb);
}
