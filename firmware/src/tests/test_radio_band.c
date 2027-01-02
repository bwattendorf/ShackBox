/* drivers/radio_band.c: the band records, radio_can_tune, the route
 * radio_set takes (band record, sub-CPU frequency, RIT), the 800 MHz watch
 * and the transmit path, as the radio builds them. Built twice: as is
 * (test_radio_band) and with the 800 MHz option (test_radio_band800,
 * -DSBX_RX800), so each build's own radio_can_tune is the one tested. */
#include "host.h"
#include "lib.h"
#include "radio.h"
#include "radio_band.h"
#include "rx800.h"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

/* radio.c's: the V/UHF LO unlocked after its lock time */
static int lo_bad;

int radio_lo_bad(void)
{
    return lo_bad;
}

/* the battery by AN7 (BTVIN): Icom's own marks, docs/ic705/BOARD.md; the
 * low battery's 6.9 V and 6.6 V are judged by it */
static void supply(void)
{
    static const struct { unsigned an7; int mv; } marks[] = { { 0x300, 6900 }, { 0x337, 7400 }, { 0x391, 8200 } };

    for (int i = 0; i < 3; i++)
        CHECK(radio_vd_of(marks[i].an7) > marks[i].mv - 15 && radio_vd_of(marks[i].an7) < marks[i].mv + 15);
    for (int mv = 6000; mv <= 8400; mv += 10) {     /* through the divider and back, within a count */
        int back = radio_vd_of((unsigned)(mv * 0.359 / 3300 * 1023));

        CHECK(back <= mv + 1 && back > mv - 11);
    }
}

static void band_records(void)
{
    CHECK_EQ(radio_band_of(29999), -1);
    CHECK_EQ(radio_band_of(30000), 0);
    CHECK_EQ(radio_band_of(MHZ(14.074)), 10);
    CHECK_EQ(radio_band_of(MHZ(146.52)), 27);
    CHECK_EQ(radio_band_of(MHZ(446.0)), 28);
    CHECK_EQ(radio_band_of(469999999u), 28);
    CHECK_EQ(radio_band_of(470000000u), -1);
    CHECK_EQ(radio_band_of(MHZ(860.0)), -1);
}

/* the transmit path: none 200..400 MHz, none from 470 MHz up, any build */
static void tx_path(void)
{
    CHECK(radio_tx_path_at(MHZ(14.074)));
    CHECK(radio_tx_path_at(MHZ(146.52)));
    CHECK(!radio_tx_path_at(MHZ(222.0)));
    CHECK(radio_tx_path_at(MHZ(446.0)));
    CHECK(radio_tx_path_at(469999999u));
    CHECK(!radio_tx_path_at(470000000u));
    CHECK(!radio_tx_path_at(MHZ(860.0)));
    CHECK(!radio_tx_path_at(MHZ(836.5)));
}

#ifndef SBX_RX800
/* Without the option: the normal bands only, whatever rx800's switch says */
static void build_plain(void)
{
    struct radio_route r;

    rx800_set_enabled(1);
    CHECK(radio_can_tune(MHZ(146.52)));
    CHECK(radio_can_tune(469999999u));
    CHECK(!radio_can_tune(470000000u));
    CHECK(!radio_can_tune(MHZ(856.0)));
    CHECK(!radio_can_tune(MHZ(836.5)));
    CHECK_EQ(radio_band_route(MHZ(856.0), MHZ(856.0), &r), -1);
    CHECK_EQ(radio_band_route(MHZ(446.0), MHZ(446.0), &r), 0);
    CHECK_EQ(r.band, 28);
    CHECK_EQ(r.sub_hz, MHZ(446.0));
    /* RIT across the top: the receiver's own frequency decides, as before */
    CHECK_EQ(radio_band_route(470005000u, 469995000u, &r), 0);
    CHECK_EQ(radio_band_route(469995000u, 470005000u, &r), -1);
    rx800_set_enabled(0);
}
#else
/* With the option */
static void build_rx800(void)
{
    struct radio_route r;

    lo_bad = 0;
    rx800_set_enabled(0);
    CHECK(radio_can_tune(MHZ(146.52)));
    CHECK(!radio_can_tune(MHZ(856.0)));             /* OFF: nothing above 470 */
    rx800_set_enabled(1);
    CHECK(radio_can_tune(MHZ(856.0)));
    CHECK(!radio_can_tune(MHZ(836.5)));             /* cellular: never */
    CHECK(!radio_can_tune(MHZ(800.0)));             /* its image is cellular */
    CHECK(!radio_can_tune(MHZ(500.0)));             /* outside 851..868 */
    CHECK(!radio_can_tune(MHZ(868.0)));
    /* the LO unlocked: nothing above 470, the normal bands unchanged */
    lo_bad = 1;
    CHECK(!radio_can_tune(MHZ(856.0)));
    CHECK(radio_can_tune(MHZ(146.52)));
    CHECK(radio_can_tune(MHZ(446.0)));
    lo_bad = 0;

    /* the harmonic route: band 28's front end, the sub-CPU at (f - IF)/2 */
    CHECK_EQ(radio_band_route(MHZ(856.0), MHZ(856.0), &r), 0);
    CHECK_EQ(r.band, RADIO_BAND_RX800);
    CHECK_EQ(r.sub_hz, (MHZ(856.0) - RX800_IF_HZ) / 2u);
    CHECK_EQ(radio_band_route(MHZ(146.52), MHZ(146.52), &r), 0);
    CHECK_EQ(r.band, 27);
    CHECK_EQ(r.sub_hz, MHZ(146.52));                /* the normal bands: as before */

    /* RIT: the receiver's frequency and the displayed one must both pass */
    CHECK_EQ(radio_band_route(MHZ(851.005), MHZ(850.995), &r), -1);   /* receiver below 851 */
    CHECK_EQ(radio_band_route(MHZ(850.995), MHZ(851.005), &r), -1);   /* display below 851 */
    CHECK_EQ(radio_band_route(MHZ(851.020), MHZ(851.010), &r), 0);
    CHECK_EQ(r.sub_hz, (MHZ(851.010) - RX800_IF_HZ) / 2u);            /* the receiver's */
    CHECK_EQ(radio_band_route(469995000u, 470005000u, &r), -1);
    {
        /* the top of what is open: a display 1 kHz past it is refused
         * even when RIT puts the receiver inside */
        uint32_t top = MHZ(861.0);

        while (radio_can_tune(top + 1000u))
            top += 1000u;
        CHECK(top < MHZ(868.0));
        CHECK_EQ(radio_band_route(top, top, &r), 0);
        CHECK_EQ(radio_band_route(top + 1000u, top - 5000u, &r), -1);
    }
    rx800_set_enabled(0);
}
#endif

/* the watch (radio_poll): back to the last frequency below 470 MHz */
static void watch(void)
{
    /* nothing tuned below 470 yet: the fallback */
    lo_bad = 0;
    rx800_set_enabled(0);
    CHECK_EQ(radio_band_watch(MHZ(856.0), MHZ(856.0)), RADIO_BAND_FALLBACK_HZ);
    /* the normal bands: never moved */
    CHECK_EQ(radio_band_watch(MHZ(146.52), MHZ(146.52)), 0u);
    lo_bad = 1;
    CHECK_EQ(radio_band_watch(MHZ(446.0), MHZ(446.0)), 0u);
    lo_bad = 0;
    radio_band_tuned(MHZ(162.55), MHZ(162.55));
    radio_band_tuned(MHZ(856.0), MHZ(856.0));       /* above 470: not remembered */
    CHECK_EQ(radio_band_watch(MHZ(856.0), MHZ(856.0)), MHZ(162.55));    /* option off */
#ifdef SBX_RX800
    rx800_set_enabled(1);
    CHECK_EQ(radio_band_watch(MHZ(856.0), MHZ(856.0)), 0u);             /* on, locked: stays */
    lo_bad = 1;
    CHECK_EQ(radio_band_watch(MHZ(856.0), MHZ(856.0)), MHZ(162.55));    /* unlocked: back */
    lo_bad = 0;
    CHECK_EQ(radio_band_watch(MHZ(856.0), MHZ(855.990)), 0u);           /* RIT inside */
    CHECK_EQ(radio_band_watch(MHZ(851.005), MHZ(850.995)), MHZ(162.55)); /* RIT outside */
    rx800_set_enabled(0);
    CHECK_EQ(radio_band_watch(MHZ(856.0), MHZ(856.0)), MHZ(162.55));    /* turned OFF */
#endif
}

int main(void)
{
    supply();
    band_records();
    tx_path();
#ifdef SBX_RX800
    build_rx800();
#else
    build_plain();
#endif
    watch();
#ifdef SBX_RX800
    return check_done("test_radio_band800");
#else
    return check_done("test_radio_band");
#endif
}
