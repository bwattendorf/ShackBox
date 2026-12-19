/* tx_guard's automatic-control segments (47 CFR 97.221, Bruce 2026-12-18):
 * where a digital station may answer by itself (the packet BBS under
 * automatic control): 6 m and up only, inside the segments where 97.305(c)
 * authorizes RTTY and data, minus ShackBox's own keep-outs (the band
 * plans' APRS, satellite and weak-signal segments); the whole FM emission
 * inside; the US plan only (Japan's rules are not modelled: refused);
 * refused below 6 m though 97.221(b) names HF segments. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../drivers/tx_guard.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

static void segments(void)
{
    tx_guard_init();
    /* inside: 2 m packet, 6 m, 70 cm */
    CHECK_EQ(tx_guard_auto_digital(MHZ(145.010), RADIO_FM), TXG_AUTO_OK);
    CHECK_EQ(tx_guard_auto_digital(MHZ(145.050), RADIO_FM), TXG_AUTO_OK);
    CHECK_EQ(tx_guard_auto_digital(MHZ(144.990), RADIO_FM), TXG_AUTO_OK);
    CHECK_EQ(tx_guard_auto_digital(MHZ(50.620), RADIO_FM), TXG_AUTO_OK);
    CHECK_EQ(tx_guard_auto_digital(MHZ(441.000), RADIO_FM), TXG_AUTO_OK);
    /* the edges: the whole FM emission (+-8 kHz) inside */
    CHECK_EQ(tx_guard_auto_digital(MHZ(147.992), RADIO_FM), TXG_AUTO_OK);
    CHECK_EQ(tx_guard_auto_digital(MHZ(147.993), RADIO_FM), TXG_AUTO_OUTSIDE);
    CHECK_EQ(tx_guard_auto_digital(MHZ(148.000), RADIO_FM), TXG_AUTO_OUTSIDE);
    CHECK_EQ(tx_guard_auto_digital(MHZ(50.308), RADIO_FM), TXG_AUTO_OK);
    CHECK_EQ(tx_guard_auto_digital(MHZ(50.307), RADIO_FM), TXG_AUTO_KEEPOUT);
    CHECK_EQ(tx_guard_auto_digital(MHZ(53.992), RADIO_FM), TXG_AUTO_OK);
    CHECK_EQ(tx_guard_auto_digital(MHZ(53.993), RADIO_FM), TXG_AUTO_OUTSIDE);
    CHECK_EQ(tx_guard_auto_digital(MHZ(449.992), RADIO_FM), TXG_AUTO_OK);
    CHECK_EQ(tx_guard_auto_digital(MHZ(449.993), RADIO_FM), TXG_AUTO_OUTSIDE);
    /* 97.305(c): no data under 50.1 or 144.1 (CW only): the keep-outs
       hold those and more */
    CHECK_EQ(tx_guard_auto_digital(MHZ(50.050), RADIO_FM), TXG_AUTO_OUTSIDE);
    CHECK_EQ(tx_guard_auto_digital(MHZ(144.050), RADIO_FM), TXG_AUTO_OUTSIDE);
    CHECK_EQ(tx_guard_auto_digital(MHZ(144.200), RADIO_FM), TXG_AUTO_KEEPOUT);
    /* the keep-outs: APRS 144.390, the satellite sub-bands, 432 weak signal */
    CHECK_EQ(tx_guard_auto_digital(MHZ(144.390), RADIO_FM), TXG_AUTO_KEEPOUT);
    CHECK_EQ(tx_guard_auto_digital(MHZ(144.405), RADIO_FM), TXG_AUTO_KEEPOUT);
    CHECK_EQ(tx_guard_auto_digital(MHZ(144.420), RADIO_FM), TXG_AUTO_OK);
    CHECK_EQ(tx_guard_auto_digital(MHZ(145.900), RADIO_FM), TXG_AUTO_KEEPOUT);
    CHECK_EQ(tx_guard_auto_digital(MHZ(145.795), RADIO_FM), TXG_AUTO_KEEPOUT);
    CHECK_EQ(tx_guard_auto_digital(MHZ(436.000), RADIO_FM), TXG_AUTO_KEEPOUT);
    CHECK_EQ(tx_guard_auto_digital(MHZ(432.100), RADIO_FM), TXG_AUTO_KEEPOUT);
    /* 70 cm from 430 (Line A, tx_guard's plan) */
    CHECK_EQ(tx_guard_auto_digital(MHZ(425.000), RADIO_FM), TXG_AUTO_OUTSIDE);
    /* below 6 m: refused, the 97.221(b) HF segments included (Bruce) */
    CHECK_EQ(tx_guard_auto_digital(MHZ(28.150), RADIO_FM), TXG_AUTO_BELOW_6M);
    CHECK_EQ(tx_guard_auto_digital(MHZ(14.100), RADIO_USB), TXG_AUTO_BELOW_6M);
    CHECK_EQ(tx_guard_auto_digital(MHZ(10.145), RADIO_FM), TXG_AUTO_BELOW_6M);
    CHECK_EQ(tx_guard_auto_digital(0, RADIO_FM), TXG_AUTO_BELOW_6M);
    /* FM only (AFSK as FM deviation); WFM and the rest never */
    CHECK_EQ(tx_guard_auto_digital(MHZ(145.010), RADIO_USB), TXG_AUTO_MODE);
    CHECK_EQ(tx_guard_auto_digital(MHZ(145.010), RADIO_WFM), TXG_AUTO_MODE);
    CHECK_EQ(tx_guard_auto_digital(MHZ(145.010), RADIO_AM), TXG_AUTO_MODE);
    /* outside the amateur band */
    CHECK_EQ(tx_guard_auto_digital(MHZ(162.400), RADIO_FM), TXG_AUTO_OUTSIDE);
    CHECK_EQ(tx_guard_auto_digital(0xFFFFFFFFu, RADIO_FM), TXG_AUTO_OUTSIDE);
    /* every segment lies inside the US band plan; every keep-out inside a segment's band */
    for (int i = 0; i < tx_guard_n_auto_segs; i++) {
        CHECK(tx_guard_auto_segs[i].lo >= MHZ(50.0));
        CHECK(tx_guard_auto_segs[i].lo < tx_guard_auto_segs[i].hi);
        CHECK(tx_guard_band_of(tx_guard_auto_segs[i].lo, tx_guard_auto_segs[i].hi) >= 0);
    }
    /* the words */
    CHECK(host_same(tx_guard_auto_text(TXG_AUTO_OK), "automatic control allowed (97.221)"));
    CHECK(tx_guard_auto_text(TXG_AUTO_BELOW_6M)[0] && tx_guard_auto_text(99)[0] == '?');
}

static void regions(void)
{
    tx_guard_init();
    CHECK_EQ(tx_guard_set_region(TXG_REGION_JP, 1), 0);
    CHECK_EQ(tx_guard_auto_digital(MHZ(145.010), RADIO_FM), TXG_AUTO_REGION);
    CHECK_EQ(tx_guard_auto_digital(MHZ(439.000), RADIO_FM), TXG_AUTO_REGION);
    CHECK_EQ(tx_guard_set_region(TXG_REGION_US, 1), 0);
    CHECK_EQ(tx_guard_auto_digital(MHZ(145.010), RADIO_FM), TXG_AUTO_OK);
    tx_guard_set_radio_jp();
    CHECK_EQ(tx_guard_auto_digital(MHZ(145.010), RADIO_FM), TXG_AUTO_REGION);
    tx_guard_init();
}

int main(void)
{
    segments();
    regions();
    return check_done("test_tx_auto");
}
