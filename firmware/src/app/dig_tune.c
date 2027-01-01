/* Tuning from the waterfall: see dig_tune.h */
#include "dig_tune.h"

const int dig_shift_hz[DIG_SHIFTS] = { 170, 200, 425, 850 };
const char *const dig_baud_name[DIG_BAUDS] = { "45.45", "50", "75" };

int dig_floor10(const int16_t *db, int lo, int hi)
{
    int32_t sum = 0;

    if (hi <= lo)
        return 0;
    for (int k = lo; k < hi; k++)
        sum += db[k];
    return (int)(sum / (hi - lo));
}

int dig_peak(const int16_t *db, int lo, int hi)
{
    int best = lo;

    for (int k = lo + 1; k < hi; k++)
        if (db[k] > db[best])
            best = k;
    return best;
}

int dig_snap(const int16_t *db, int bins, int bin, int reach, int floor10, int min10)
{
    int lo = bin - reach, hi = bin + reach + 1, p;

    if (lo < 0)
        lo = 0;
    if (hi > bins)
        hi = bins;
    if (lo >= hi)
        return bin;
    p = dig_peak(db, lo, hi);
    return db[p] - floor10 >= min10 ? p : bin;
}

int dig_auto_row(struct dig_auto *a, const int16_t *db, int bins, int floor10, int pitch_bin)
{
    int lo = DIG_HZ_BIN(DIG_CW_MIN), hi = DIG_HZ_BIN(DIG_CW_MAX) + 1, p, d;

    if (hi > bins)
        hi = bins;
    if (lo >= hi)
        return -1;
    p = dig_peak(db, lo, hi);
    if (db[p] - floor10 < DIG_AUTO_MIN10)
        return -1;                      /* key up, or nothing: as it was */
    d = p - a->cand;
    if (a->count && d >= -1 && d <= 1)
        a->count++;
    else {
        a->cand = p;
        a->count = 1;
    }
    if (a->count < DIG_AUTO_ROWS)
        return -1;
    d = a->cand - pitch_bin;
    return d >= DIG_AUTO_MOVE || d <= -DIG_AUTO_MOVE ? a->cand : -1;
}

int dig_quiet_row(struct dig_quiet *q, const int16_t *x, int n, uint32_t heard)
{
    int live = 0;

    if (heard != q->heard)              /* some came in: anything but one value in them? */
        for (int i = 1; i < n && !live; i++)
            live = x[i] != x[0];
    q->heard = heard;
    if (live)
        q->rows = 0;
    else if (q->rows < DIG_QUIET_ROWS)
        q->rows++;
    return live;
}

int dig_quiet_long(const struct dig_quiet *q)
{
    return q->rows >= DIG_QUIET_ROWS;
}

int dig_cw_pitch(int hz)
{
    return hz < DIG_CW_MIN ? DIG_CW_MIN : hz > DIG_CW_MAX ? DIG_CW_MAX : hz;
}

int dig_space_hz(int mark, int shift, int reverse)
{
    return reverse ? mark - shift : mark + shift;
}

int dig_rtty_mark(int mark, int shift, int reverse)
{
    int lo = reverse ? DIG_RTTY_LO + shift : DIG_RTTY_LO;
    /* sbx_rtty_rx_init takes mark + shift to 200 Hz under Nyquist, either way */
    int hi = reverse ? DIG_RATE / 2 - 200 - shift : DIG_RTTY_HI - shift;

    if (hi > DIG_RTTY_HI)
        hi = DIG_RTTY_HI;
    return mark < lo ? lo : mark > hi ? hi : mark;
}
