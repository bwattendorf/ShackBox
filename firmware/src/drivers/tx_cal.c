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

/* The bench's corrections to the factory drive table, per band record:
 * point @point (0..6: MIN 1 5 10 25 50 100 %) @down drive steps lower.
 * The factory adjusts one HF table for 160 .. 10 m (service manual 5-4),
 * so a band whose output differs gets its own step here; steps, not
 * drive values, so another radio's table moves the same way. Only cuts,
 * only where the bench measured more than the point's power at the
 * factory's drive (2026-12-23, tinySA through the 49.7 dB attenuator,
 * FM carrier, fixed2 FPGA, 12 V supply):
 *
 * - 160 m (record 1, 1.6-2.0 MHz), 100 %: 11.09 W at the factory's cc
 *   (FORL 842), 0.45 dB over 10 W. 14 steps (cc -> be on this radio)
 *   reach 10 W or less on both readings of the curve between the bench's
 *   points (test_tx_cal.c drive_160m). The bench's 1 % reading there,
 *   0.248 W at drive 28, is over its 0.1 W too, but no drive under 28 was
 *   measured: the session measures it before any cut (BENCH_TINYSA.md).
 *
 * Not here: 80 m (5.48 W) and 12 m (4.20 W) are under 10 W at the
 * factory's highest drive, and no higher drive was measured, so nothing
 * shows one is safe; the other bands' ~1 dB under the 25/50/100 % points
 * waits for the session's padded tinySA check (the radio's own FORL put
 * them near the factory's power). */
static const struct { int8_t band; uint8_t point, down; } trims[] = {
    { 1, 6, 14 },                       /* 160 m, 100 %: 11.09 W at the factory's drive */
};

const uint8_t *tx_cal_drive_table(int band, const uint8_t *t, uint8_t out[8])
{
    if (!t)
        return 0;
    for (int k = 0; k < 8; k++)
        out[k] = t[k];
    for (unsigned i = 0; i < sizeof trims / sizeof trims[0]; i++)
        if (trims[i].band == band && band >= 0 && trims[i].point < 7)
            out[trims[i].point] = t[trims[i].point] > trims[i].down ? (uint8_t)(t[trims[i].point] - trims[i].down) : 0;
    for (int k = 1; k < 7; k++)         /* in order: never under the point before (nor over its own) */
        if (out[k] < out[k - 1])
            out[k] = out[k - 1] < t[k] ? out[k - 1] : t[k];
    return out;
}
