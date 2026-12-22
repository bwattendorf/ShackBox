/* The 800 MHz receive-only option's state, tune gate and image/product
 * check: see rx800.h. No hardware here, so it runs under the host tests
 * (tests/test_rx800.c); radio_band.c calls the gate, radio.c tunes. */
#include "rx800.h"

/* OFF at power-on. A plain int, written by one task (the gui task, from
 * SET > Function) and read by the RSPI3 task (radio_can_tune, the 800 MHz
 * watch in radio_poll); a single aligned word, as other flags here. */
static volatile int enabled;

int rx800_enabled(void)
{
    return enabled;
}

void rx800_set_enabled(int on)
{
    enabled = on ? 1 : 0;
}

int rx800_on_of(int saved)
{
    return saved == RX800_ON;
}

void rx800_load(int saved)
{
    enabled = rx800_on_of(saved);
}

int rx800_saved(void)
{
    return enabled ? RX800_ON : 0;
}

/* -------------------------------------------------- the products heard */

/* n*RF = m*LO + k*IF, m 1..3, n 1..2, k -2..+2 but 0; the wanted signal
 * (m 2, n 1, k -1) left out. docs/RX800.md has the table they give. */
const struct rx800_product rx800_products[] = {
    { 1, 1, -2 }, { 1, 1, -1 }, { 1, 1, 1 }, { 1, 1, 2 },
    { 2, 1, -2 },               { 2, 1, 1 }, { 2, 1, 2 },
    { 3, 1, -2 }, { 3, 1, -1 }, { 3, 1, 1 }, { 3, 1, 2 },
    { 1, 2, -2 }, { 1, 2, -1 }, { 1, 2, 1 }, { 1, 2, 2 },
    { 2, 2, -2 }, { 2, 2, -1 }, { 2, 2, 1 }, { 2, 2, 2 },
    { 3, 2, -2 }, { 3, 2, -1 }, { 3, 2, 1 }, { 3, 2, 2 },
};
const int rx800_n_products = (int)(sizeof rx800_products / sizeof rx800_products[0]);

/* floor and ceiling of @a / @d for @d > 0, either sign of @a */
static int64_t floor_div(int64_t a, int64_t d)
{
    int64_t q = a / d;

    return q * d > a ? q - 1 : q;
}

static int64_t ceil_div(int64_t a, int64_t d)
{
    int64_t q = a / d;

    return q * d < a ? q + 1 : q;
}

void rx800_product_range(int i, uint32_t f_lo, uint32_t f_hi, int64_t *lo, int64_t *hi)
{
    const struct rx800_product *p = &rx800_products[i];
    /* twice the LO at each end of the window: 2*LO = f + IF, and the
     * tuning error moves the received frequency, so 2*LO, by up to ERR */
    int64_t lo2 = (int64_t)f_lo + RX800_IF_HZ - RX800_ERR_HZ;
    int64_t hi2 = (int64_t)f_hi + RX800_IF_HZ + RX800_ERR_HZ;
    int64_t off = (int64_t)p->k * RX800_IF_HZ;

    /* n*RF = m*LO + k*IF +- the passband: in half-Hz (m*LO = m*(2*LO)/2) */
    *lo = floor_div(p->m * lo2 + 2 * (off - (int64_t)RX800_HALF_HZ), 2 * (int64_t)p->n);
    *hi = ceil_div(p->m * hi2 + 2 * (off + (int64_t)RX800_HALF_HZ), 2 * (int64_t)p->n);
}

int rx800_guarded(int64_t lo, int64_t hi)
{
    static const int64_t seg[2][2] = {
        { (int64_t)RX800_CELL1_LO_HZ - RX800_GUARD_HZ, (int64_t)RX800_CELL1_HI_HZ + RX800_GUARD_HZ },
        { (int64_t)RX800_CELL2_LO_HZ - RX800_GUARD_HZ, (int64_t)RX800_CELL2_HI_HZ + RX800_GUARD_HZ },
    };

    for (int s = 0; s < 2; s++)
        if (lo <= seg[s][1] && hi >= seg[s][0])
            return 1;
    return 0;
}

int rx800_window_clear(uint32_t f_lo, uint32_t f_hi)
{
    int64_t margin = (int64_t)RX800_HALF_HZ + RX800_ERR_HZ;

    if (f_lo > f_hi)
        return 0;
    /* the wanted window itself */
    if (rx800_guarded((int64_t)f_lo - margin, (int64_t)f_hi + margin))
        return 0;
    for (int i = 0; i < rx800_n_products; i++) {
        int64_t lo, hi;

        rx800_product_range(i, f_lo, f_hi, &lo, &hi);
        if (rx800_guarded(lo, hi))
            return 0;
    }
    return 1;
}

/* ------------------------------------------------------------ the gate */

int rx800_tune_ok(uint32_t hz, int in_band, int lo_bad)
{
    uint32_t half = (uint32_t)RX800_SCOPE_MIN_KHZ * 500u;

    if (rx800_cellular(hz))             /* the hard block, before anything else */
        return 0;
    if (in_band)                        /* the normal band table, unchanged */
        return 1;
    /* above it: only when the operator has turned it on, the LO is locked,
     * inside the option's range, and nothing heard there is cellular */
    if (!enabled || lo_bad || hz < RX800_BOT_HZ || hz > RX800_TOP_HZ)
        return 0;
    return rx800_window_clear(hz - half, hz + half);
}

int rx800_scope_max_khz(uint32_t hz, int normal_khz)
{
    int lo = 0, hi = normal_khz < RX800_SCOPE_MAX_KHZ ? normal_khz : RX800_SCOPE_MAX_KHZ;

    if (!rx800_above(hz))
        return normal_khz;
    /* the widest centred window that passes (wider only adds to every
     * range, so the test is monotonic): a binary search in kHz */
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        uint32_t half = (uint32_t)mid * 500u;

        if (hz > half && rx800_window_clear(hz - half, hz + half))
            lo = mid;
        else
            hi = mid - 1;
    }
    return lo < 1 ? 1 : lo;
}
