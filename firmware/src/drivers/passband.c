/* SSB RX HPF / LPF on the receive passband: see passband.h */
#include "passband.h"

static int hpf_ok(int hpf)
{
    return hpf >= 0 && hpf <= PASSBAND_HPF_MAX && hpf % PASSBAND_STEP == 0;
}

static int lpf_ok(int lpf)
{
    return lpf == 0 || (lpf >= PASSBAND_LPF_MIN && lpf <= PASSBAND_LPF_MAX && lpf % PASSBAND_STEP == 0);
}

int passband_hpf_step(int hpf, int lpf, int dir)
{
    if (!hpf_ok(hpf))
        hpf = 0;
    if (!lpf_ok(lpf))
        lpf = 0;
    hpf += dir > 0 ? PASSBAND_STEP : dir < 0 ? -PASSBAND_STEP : 0;
    if (hpf < 0)
        hpf = 0;
    if (hpf > PASSBAND_HPF_MAX)
        hpf = PASSBAND_HPF_MAX;
    if (lpf && hpf > lpf - PASSBAND_STEP)
        hpf = lpf - PASSBAND_STEP;
    return hpf;
}

int passband_lpf_step(int lpf, int hpf, int dir)
{
    int low;

    if (!lpf_ok(lpf))
        lpf = 0;
    if (!hpf_ok(hpf))
        hpf = 0;
    low = hpf + PASSBAND_STEP > PASSBAND_LPF_MIN ? hpf + PASSBAND_STEP : PASSBAND_LPF_MIN;
    if (!lpf)                           /* OFF is above the top */
        lpf = PASSBAND_LPF_MAX + PASSBAND_STEP;
    lpf += dir > 0 ? PASSBAND_STEP : dir < 0 ? -PASSBAND_STEP : 0;
    if (lpf < low)
        lpf = low;
    return lpf > PASSBAND_LPF_MAX ? 0 : lpf;
}

int passband_hpf_hz(uint8_t code)
{
    int hz = code * PASSBAND_STEP;

    return hpf_ok(hz) ? hz : 0;
}

int passband_lpf_hz(uint8_t code)
{
    int hz = code * PASSBAND_STEP;

    return lpf_ok(hz) ? hz : 0;
}

uint32_t passband_word(uint32_t w, int hpf, int lpf)
{
    int l, lo, hi;                      /* lo in 12.5 Hz, hi in 25 Hz */

    if (w >> 24 != 0x20)
        return w;
    l = (int)((w >> 16) & 3) << 8 | (int)((w >> 8) & 0xFF);
    lo = l - 0x280;
    hi = (int)(w & 0xFF);
    if (hpf > 0 && hpf * 2 / 25 > lo)
        lo = hpf * 2 / 25;
    if (lpf > 0 && lpf / 25 < hi)
        hi = lpf / 25;
    /* at least PASSBAND_MIN_W: 2 hi * 12.5 >= lo * 12.5 + MIN_W */
    if (2 * hi < lo + PASSBAND_MIN_W * 2 / 25)
        hi = (lo + PASSBAND_MIN_W * 2 / 25 + 1) / 2;
    if (hi > 0xFF)
        hi = 0xFF;
    if (lo < -0x280)
        lo = -0x280;
    if (lo > 0x17F)
        lo = 0x17F;
    l = lo + 0x280;
    return (w & 0xFFFC0000u) | (uint32_t)(l >> 8) << 16 | (uint32_t)(l & 0xFF) << 8 | (uint32_t)hi;
}

int passband_edges(uint32_t w, int *lo, int *hi)
{
    if (w >> 24 == 0x20) {
        int l = (int)((w >> 16) & 3) << 8 | (int)((w >> 8) & 0xFF);

        *lo = (l - 0x280) * 25 / 2;
        *hi = (int)(w & 0xFF) * 25;
        return 1;
    }
    if (w >> 24 == 0x21) {
        int c = (int)((w >> 8) & 0xFFF), ww = (int)(w & 0xFF);
        int centre = c * 5 / 8, width = c ? ww * 50 : (ww - 9) * 500;

        *lo = centre - width / 2;
        *hi = centre + width / 2;
        return 1;
    }
    return 0;
}

void passband_rf(int lo, int hi, int lower, int bfo, int *rf_lo, int *rf_hi)
{
    if (lower) {
        *rf_lo = bfo - hi;
        *rf_hi = bfo - lo;
    } else {
        *rf_lo = lo - bfo;
        *rf_hi = hi - bfo;
    }
}

int passband_tbw_wide_hz(int tbw)
{
    return tbw == PASSBAND_TBW_4K ? 4000 : tbw == PASSBAND_TBW_5K ? 5000 : 0;
}

uint32_t passband_tbw_word(uint32_t w, int tbw)
{
    static const uint8_t byte[5] = { 0x13, 0x19, 0x1C, 0x20, 0x21 };

    if (tbw < PASSBAND_TBW_WIDE || tbw > PASSBAND_TBW_5K)
        tbw = PASSBAND_TBW_MID;
    return (w & 0xFFFFFF00u) | byte[tbw];
}

void passband_tbw_edges(uint32_t w, int *lo, int *hi)
{
    static const int lo_hz[4] = { 100, 200, 300, 500 }, hi_hz[4] = { 2500, 2700, 2800, 2900 };
    int b = (int)(w & 0xFF);

    if (b == 0x20 || b == 0x21) {
        *lo = 100;
        *hi = b == 0x20 ? 4000 : 5000;
        return;
    }
    if ((b & 0xF0) != 0x10)
        b = 0x19;                       /* MID, as tx.c */
    *lo = lo_hz[(b >> 2) & 3];
    *hi = hi_hz[b & 3];
}

uint32_t passband_shift_word(uint32_t w, int shift)
{
    if (w >> 24 == 0x20) {
        int l = (int)((w >> 16) & 3) << 8 | (int)((w >> 8) & 0xFF);
        int lo = (l - 0x280) * 25 / 2, hi = (int)(w & 0xFF) * 25;   /* Hz */

        if (lo + shift < 0)
            shift = lo < 0 ? 0 : -lo;
        if (hi + shift > 0xFF * 25)
            shift = hi > 0xFF * 25 ? 0 : 0xFF * 25 - hi;
        shift -= shift % 25;            /* whole steps of both fields */
        l += shift * 2 / 25;
        hi = (int)(w & 0xFF) + shift / 25;
        return (w & 0xFFFC0000u) | (uint32_t)(l >> 8) << 16 | (uint32_t)(l & 0xFF) << 8 | (uint32_t)hi;
    }
    if (w >> 24 == 0x21 && ((w >> 8) & 0xFFF)) {
        int c = (int)((w >> 8) & 0xFFF), half = (int)(w & 0xFF) * 50 / 2;
        int centre = c * 5 / 8;

        /* the centre in 0.625 Hz: 8 units are 5 Hz */
        if (centre + shift < half)
            shift = centre < half ? 0 : half - centre;
        c += shift * 8 / 5;
        if (c > 0xFFF)
            c = 0xFFF;
        if (c < 1)
            c = 1;
        return (w & 0xFF0000FFu) | (uint32_t)c << 8;
    }
    return w;
}

int passband_shift_ok(int shift)
{
    return !(shift % PASSBAND_SHIFT_STEP) && shift <= PASSBAND_SHIFT_MAX && shift >= -PASSBAND_SHIFT_MAX;
}

int passband_shift_step(int shift, int dir)
{
    if (!passband_shift_ok(shift))
        shift = 0;
    shift += dir * PASSBAND_SHIFT_STEP;
    if (shift > PASSBAND_SHIFT_MAX)
        shift = PASSBAND_SHIFT_MAX;
    if (shift < -PASSBAND_SHIFT_MAX)
        shift = -PASSBAND_SHIFT_MAX;
    return shift;
}

uint32_t passband_shape_word(int shape)
{
    return 0x70000000u | (shape == PASSBAND_SOFT ? PASSBAND_SOFT : PASSBAND_SHARP);
}
