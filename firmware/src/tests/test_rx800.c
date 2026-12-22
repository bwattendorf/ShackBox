/* rx800.c: the 800 MHz receive-only option (drivers/rx800.h). The cellular
 * edges (47 CFR 15.121) and the mixer arithmetic are written out here from
 * the rule and the physics, not taken from the code under test, so a wrong
 * constant, a missing product or a wrong formula fails here. radio.c's use
 * of the gate (radio_can_tune, the route, RIT, the watch) is in
 * test_radio_band.c. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../drivers/rx800.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

/* the rule's numbers and the review's margins, on their own */
#define IF 39.35e6
#define GUARD 1.0e6
static const double cell[2][2] = { { 824.0e6, 849.0e6 }, { 869.0e6, 894.0e6 } };

static int touches_cellular(double lo, double hi)
{
    for (int s = 0; s < 2; s++)
        if (lo <= cell[s][1] + GUARD && hi >= cell[s][0] - GUARD)
            return 1;
    return 0;
}

/* Every RF a harmonic mixer with its LO at (f + IF) / 2 turns into the IF
 * for the displayed window lo..hi: n*RF = m*LO + k*IF, m 1..3, n 1..2,
 * k +-1 and +-2, the wanted one too; with the passband and the tuning
 * error on both sides. 1 if any of them (or the window) touches cellular
 * or its 1 MHz guard. Doubles, its own loops: not rx800.c's table. */
static int heard_cellular(double lo, double hi, double half, double err)
{
    if (touches_cellular(lo - half - err, hi + half + err))
        return 1;
    for (int m = 1; m <= 3; m++)
        for (int n = 1; n <= 2; n++)
            for (int k = -2; k <= 2; k++) {
                double lo_lo = (lo - err + IF) / 2, hi_lo = (hi + err + IF) / 2;

                if (k == 0)
                    continue;
                if (touches_cellular((m * lo_lo + k * IF - half) / n, (m * hi_lo + k * IF + half) / n))
                    return 1;
            }
    return 0;
}

/* --------------------------------------------------- the cellular block */

static void cellular_edges(void)
{
    CHECK(rx800_cellular(824000000u));
    CHECK(!rx800_cellular(823999999u));
    CHECK(rx800_cellular(849000000u));
    CHECK(!rx800_cellular(849000001u));
    CHECK(rx800_cellular(869000000u));
    CHECK(!rx800_cellular(868999999u));
    CHECK(rx800_cellular(894000000u));
    CHECK(!rx800_cellular(894000001u));
    /* the guard: 1 MHz round each segment, edges inclusive */
    CHECK(rx800_guarded(823000000, 823000000));
    CHECK(!rx800_guarded(822999999, 822999999));
    CHECK(rx800_guarded(850000000, 850000000));
    CHECK(!rx800_guarded(850000001, 867999999));
    CHECK(rx800_guarded(868000000, 868000000));
    CHECK(rx800_guarded(895000000, 895000000));
    CHECK(!rx800_guarded(895000001, 900000000));
    CHECK(rx800_guarded(800000000, 900000000));     /* a range across both */
}

/* ------------------------------------------------- the product table */

static void product_table(void)
{
    int seen[4][3][5] = { { { 0 } } };

    /* every m 1..3, n 1..2, k +-1 +-2 once, the wanted one (2, 1, -1) not */
    for (int i = 0; i < rx800_n_products; i++) {
        const struct rx800_product *p = &rx800_products[i];

        CHECK(p->m >= 1 && p->m <= 3 && p->n >= 1 && p->n <= 2 && p->k >= -2 && p->k <= 2 && p->k);
        if (p->m >= 1 && p->m <= 3 && p->n >= 1 && p->n <= 2 && p->k >= -2 && p->k <= 2)
            seen[p->m][p->n][p->k + 2]++;
    }
    for (int m = 1; m <= 3; m++)
        for (int n = 1; n <= 2; n++)
            for (int k = -2; k <= 2; k++)
                if (k)
                    CHECK_EQ(seen[m][n][k + 2], m == 2 && n == 1 && k == -1 ? 0 : 1);

    /* each range holds the product's own frequency at the window's middle,
     * and is as wide as the error and passband make it: m*ERR/n + 2*HALF/n */
    for (int i = 0; i < rx800_n_products; i++) {
        const struct rx800_product *p = &rx800_products[i];
        double f = 856.0e6, rf = (p->m * (f + IF) / 2 + p->k * IF) / p->n;
        double width = (p->m * (double)RX800_ERR_HZ + 2.0 * RX800_HALF_HZ) / p->n;
        int64_t lo, hi;

        rx800_product_range(i, MHZ(856.0), MHZ(856.0), &lo, &hi);
        CHECK(lo <= (int64_t)rf && hi >= (int64_t)rf);
        CHECK((double)(hi - lo) >= width - 1.0 && (double)(hi - lo) <= width + 2.0);
    }
}

/* The review's example: 800.000 shown hears its image 78.7 MHz up, 878.7,
 * in cellular. Only the products catch that (800 itself is far from it). */
static void image_example(void)
{
    CHECK(!touches_cellular(800.0e6 - 1e6, 800.0e6 + 1e6));
    CHECK_EQ(rx800_window_clear(MHZ(800.0), MHZ(800.0)), 0);
    CHECK(heard_cellular(800.0e6, 800.0e6, RX800_HALF_HZ, RX800_ERR_HZ));
    /* 745.35-770.35 and 790.35-815.35 (images in cellular): refused */
    for (uint32_t f = MHZ(745.35); f <= MHZ(770.35); f += MHZ(0.5))
        CHECK_EQ(rx800_window_clear(f, f), 0);
    for (uint32_t f = MHZ(790.35); f <= MHZ(815.35); f += MHZ(0.5))
        CHECK_EQ(rx800_window_clear(f, f), 0);
}

/* Every 1 kHz of 851.000..868.000 MHz: the gate's window test agrees with
 * the independent sum above, and what it lets through is one stretch from
 * 851.000 up. Prints the top (docs/RX800.md quotes it). */
static void every_khz(void)
{
    uint32_t half = (uint32_t)RX800_SCOPE_MIN_KHZ * 500u, top = 0;
    int stretch_ended = 0, disagree = 0, leaks = 0;

    rx800_set_enabled(1);
    for (uint32_t f = MHZ(851.0); f <= MHZ(868.0); f += 1000u) {
        int ok = rx800_tune_ok(f, 0, 0);
        int want = !heard_cellular((double)(f - half), (double)(f + half), RX800_HALF_HZ, RX800_ERR_HZ);

        if (ok != want)
            disagree++;
        if (ok && heard_cellular((double)f, (double)f, RX800_HALF_HZ, RX800_ERR_HZ))
            leaks++;
        if (ok) {
            if (stretch_ended)
                disagree++;             /* a second stretch: not expected */
            top = f;
        } else if (top) {
            stretch_ended = 1;
        }
    }
    CHECK_EQ(disagree, 0);
    CHECK_EQ(leaks, 0);
    CHECK_EQ(rx800_tune_ok(MHZ(851.0), 0, 0), 1);   /* the bottom is open */
    CHECK(top > MHZ(851.0) && top < MHZ(868.0));
    /* the one product that sets the top: the LO's 2nd harmonic - 2*IF,
     * f - 39.35 MHz, reaching the 823 MHz guard edge */
    CHECK(heard_cellular((double)(top + 1000u - half), (double)(top + 1000u + half), RX800_HALF_HZ, RX800_ERR_HZ));
    CHECK(top + half + RX800_ERR_HZ + RX800_HALF_HZ - RX800_IF_HZ < 823000000u);
    CHECK(top + 1000u + half + RX800_ERR_HZ + RX800_HALF_HZ - RX800_IF_HZ >= 823000000u);
    printf("rx800: open 851.000 .. %lu.%03lu MHz (every 1 kHz checked)\n",
           (unsigned long)(top / 1000000u), (unsigned long)(top / 1000u % 1000u));
    rx800_set_enabled(0);
}

/* ---------------------------------------------- the gate */

static void gate(void)
{
    /* the hard block wins even over "in band" */
    rx800_set_enabled(1);
    CHECK_EQ(rx800_tune_ok(MHZ(836.5), 1, 0), 0);
    CHECK_EQ(rx800_tune_ok(MHZ(881.5), 1, 0), 0);
    /* the normal bands are as before, LO or not, option or not */
    CHECK_EQ(rx800_tune_ok(MHZ(146.52), 1, 1), 1);
    rx800_set_enabled(0);
    CHECK_EQ(rx800_tune_ok(MHZ(146.52), 1, 0), 1);

    /* above 470 MHz: off, nothing */
    CHECK_EQ(rx800_tune_ok(MHZ(856.0), 0, 0), 0);
    rx800_set_enabled(1);
    CHECK_EQ(rx800_tune_ok(MHZ(856.0), 0, 0), 1);
    /* the LO unlocked: nothing above 470 MHz */
    CHECK_EQ(rx800_tune_ok(MHZ(856.0), 0, 1), 0);
    /* only 851..868 MHz: the rest above 470 refused, image-free or not */
    CHECK_EQ(rx800_tune_ok(MHZ(850.999), 0, 0), 0);
    CHECK_EQ(rx800_tune_ok(MHZ(500.0), 0, 0), 0);
    CHECK_EQ(rx800_tune_ok(MHZ(700.0), 0, 0), 0);
    CHECK_EQ(rx800_tune_ok(MHZ(900.0), 0, 0), 0);
    CHECK_EQ(rx800_tune_ok(MHZ(868.0), 0, 0), 0);
    CHECK_EQ(rx800_tune_ok(MHZ(870.0), 0, 0), 0);
    /* every cellular frequency, every 25 kHz, option on: never */
    for (int s = 0; s < 2; s++)
        for (uint32_t f = (uint32_t)cell[s][0]; f <= (uint32_t)cell[s][1]; f += 25000u) {
            CHECK_EQ(rx800_tune_ok(f, 0, 0), 0);
            CHECK_EQ(rx800_tune_ok(f, 1, 0), 0);
        }
    rx800_set_enabled(0);
}

/* ------------------------------------------------------- the scope */

static void scope(void)
{
    /* below 470 MHz: the FPGA's own limit */
    CHECK_EQ(rx800_scope_max_khz(MHZ(146.52), 1000), 1000);
    CHECK_EQ(rx800_scope_max_khz(MHZ(146.52), 32256), 32256);
    /* in the middle: the build's cap, and never above the FPGA's */
    CHECK_EQ(rx800_scope_max_khz(MHZ(855.0), 32256), RX800_SCOPE_MAX_KHZ);
    CHECK_EQ(rx800_scope_max_khz(MHZ(855.0), 1000), 1000);
    /* near an edge: the widest window that passes, and 1 kHz more fails */
    for (uint32_t f = MHZ(851.0); f <= MHZ(861.4); f += MHZ(0.2)) {
        int k = rx800_scope_max_khz(f, 32256);
        uint32_t half = (uint32_t)k * 500u;

        CHECK(k >= RX800_SCOPE_MIN_KHZ && k <= RX800_SCOPE_MAX_KHZ);
        CHECK(!heard_cellular((double)(f - half), (double)(f + half), RX800_HALF_HZ, RX800_ERR_HZ));
        if (k < RX800_SCOPE_MAX_KHZ)
            CHECK(heard_cellular((double)(f - half - 500u), (double)(f + half + 500u),
                                 RX800_HALF_HZ, RX800_ERR_HZ));
    }
    CHECK(rx800_scope_max_khz(MHZ(851.0), 32256) < RX800_SCOPE_MAX_KHZ);  /* 850 guard 1 MHz off */
}

/* --------------------------------------------------------- transmit */

static void transmit(void)
{
    CHECK(!rx800_tx_refused(MHZ(445.99), MHZ(446.01)));
    CHECK(!rx800_tx_refused(MHZ(469.99), MHZ(469.999999)));
    CHECK(rx800_tx_refused(MHZ(469.995), MHZ(470.005)));       /* reaching 470 */
    CHECK(rx800_tx_refused(MHZ(856.0), MHZ(856.01)));
    CHECK(rx800_tx_refused(MHZ(836.5), MHZ(836.51)));
}

/* --------------------------------------------- the harmonic LO numbers */

static void harmonic(void)
{
    /* 2*LO - IF = f: the second harmonic mixes f to the IF */
    for (uint32_t f = MHZ(851.0); f <= MHZ(868.0); f += MHZ(0.5)) {
        CHECK_EQ(2u * rx800_lo_hz(f) - RX800_IF_HZ, f);
        CHECK_EQ(rx800_sub_hz(f) + RX800_IF_HZ, rx800_lo_hz(f));     /* the sub-CPU's LO = its frequency + IF */
        CHECK(rx800_sub_hz(f) > MHZ(400.0) && rx800_sub_hz(f) < MHZ(470.0));   /* band 28's LO range */
    }
    CHECK_EQ(rx800_sub_hz(MHZ(860.0)), 410325000u);
    CHECK_EQ(rx800_sub_hz(MHZ(146.52)), 0u);
    CHECK_EQ(rx800_lo_hz(MHZ(146.52)), 0u);
}

/* ------------------------------------------------- the saved SET byte */

static void saved_byte(void)
{
    rx800_load(0);
    CHECK(!rx800_enabled());
    CHECK_EQ(rx800_saved(), 0);
    rx800_load(RX800_ON);
    CHECK(rx800_enabled());
    CHECK_EQ(rx800_saved(), RX800_ON);
    /* only the one value: 1 and 2 (what other branches keep in a byte
     * like this), 0xFF (a blank file) and every other byte read OFF */
    CHECK(!rx800_on_of(1));
    CHECK(!rx800_on_of(2));
    CHECK(!rx800_on_of(0xFF));
    for (int b = 0; b < 256; b++) {
        rx800_load(b);
        CHECK_EQ(rx800_enabled(), b == 0x5A);
    }
    rx800_set_enabled(1);
    CHECK_EQ(rx800_saved(), 0x5A);
    rx800_set_enabled(0);
    CHECK_EQ(rx800_saved(), 0);
}

int main(void)
{
    cellular_edges();
    product_table();
    image_example();
    every_khz();
    gate();
    scope();
    transmit();
    harmonic();
    saved_byte();
    return check_done("test_rx800");
}
