/* tx_guard.c built for a J radio (TX_GUARD_RADIO_JP 1): Japan's plan from
 * power-on, and nothing can choose another. test_tx_guard.c has the edges. */
#define TX_GUARD_RADIO_JP 1
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../drivers/tx_guard.c"

/* The tests here were written for transmit allowed: each fresh start
 * also turns SET > Function > Transmit ON and Max TX Power to 100 %, so
 * the build's ceiling (TX_GUARD_POWER_MAX_PCT) is the one in force.
 * test_tx_enable.c checks the switch OFF and the default (100 %) themselves. */
static void init_transmit_on(void)
{
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_set_max_power(100);
}
#define tx_guard_init init_transmit_on

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

static int ok(uint32_t hz, int mode)
{
    return tx_guard_freq(hz, mode, 0) == TXG_OK;
}

static void power_on(void)
{
    /* as the program starts: no tx_guard_init (the firmware calls none) */
    CHECK(tx_guard_radio_jp());
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    CHECK(!ok(MHZ(146.520), RADIO_FM));
    CHECK(ok(MHZ(145.000), RADIO_FM));
    /* the saved setting at start, the USB console: nothing widens it */
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), -1);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 0), -1);
    CHECK_EQ(tx_guard_region_may(TXG_REGION_US, 1), -1);
    CHECK_EQ(tx_guard_region_may(TXG_REGION_JP, 0), 0);
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_JP, 0), 0);
    CHECK(!ok(MHZ(7.250), RADIO_CW));
    CHECK(ok(MHZ(7.100), RADIO_CW));
    /* the tests' fresh start is power-on too */
    tx_guard_init();
    CHECK(tx_guard_radio_jp());
    CHECK_EQ(tx_guard_region(), TXG_REGION_JP);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), -1);
    CHECK(!ok(MHZ(445.000), RADIO_FM));
    CHECK(ok(MHZ(433.000), RADIO_FM));
}

/* Japan's plan lies inside what a J radio's sub-CPU itself allows to
 * transmit: HF 1.6..26 MHz and 28..30 MHz, 50..54, 144..146, 430..440 MHz.
 * Source: Open705 pull request #62 (open, by another contributor), its
 * docs on the J sub-CPU's transmit limits. Our plan never asks for a
 * frequency the radio would refuse on its own: every band of it, edges
 * included, inside one of these; and just past each limit refused here
 * too. */
static void inside_the_sub_cpu(void)
{
    static const struct { uint32_t lo, hi; } hard[] = {
        { 1600000, 26000000 }, { 28000000, 30000000 }, { 50000000, 54000000 },
        { 144000000, 146000000 }, { 430000000, 440000000 },
    };
    static const uint32_t past[] = { 1599999, 26000001, 27999999, 30000001, 49999999, 54000001,
                                     143999999, 146000001, 429999999, 440000001 };
    int n = 0;
    const struct tx_guard_band *b = tx_guard_plan(TXG_REGION_JP, &n);

    CHECK(b != 0 && n == tx_guard_n_bands_jp && n > 0);
    for (int i = 0; b && i < n; i++) {
        int in = 0;

        for (int k = 0; k < (int)(sizeof hard / sizeof hard[0]); k++)
            in |= b[i].lo >= hard[k].lo && b[i].hi <= hard[k].hi;
        CHECK(b[i].lo <= b[i].hi);
        CHECK(in);
        if (!in)
            printf("Japan's %s band %lu..%lu Hz: outside the J sub-CPU's limits\n", b[i].name,
                   (unsigned long)b[i].lo, (unsigned long)b[i].hi);
    }
    tx_guard_init();
    for (int i = 0; i < (int)(sizeof past / sizeof past[0]); i++) {
        CHECK(!ok(past[i], RADIO_CW));
        CHECK(!ok(past[i], RADIO_FM));
    }
}

int main(void)
{
    power_on();
    inside_the_sub_cpu();
    return check_done("test_tx_guard_jp");
}
