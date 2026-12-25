/* Host check of the NCDXF/IARU beacon schedule C interface the way the
 * ShackBox firmware would call it: the station and band tables, which
 * beacon is on each band at a UTC time, slot timing across minute/hour/day
 * edges, the distance and bearing to a beacon from a grid, the "which did
 * I hear" table, and bad input refused.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <string.h>
#include "shackbox_ncdxf.h"

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL ncdxf: %s\n", msg); fails++; } } while (0)

int main(void)
{
    /* Table sizes and lookups. */
    CHECK(sbx_ncdxf_beacon_count() == 18, "18 beacons");
    CHECK(sbx_ncdxf_band_count() == 5, "5 bands");
    CHECK(strcmp(sbx_ncdxf_band_name(0), "20m") == 0, "band 0 is 20m");
    CHECK(strcmp(sbx_ncdxf_band_name(4), "10m") == 0, "band 4 is 10m");
    CHECK(sbx_ncdxf_band_name(99)[0] == '\0', "out-of-range band empty name");
    CHECK(sbx_ncdxf_band_khz(0) == 14100, "20m 14.100 MHz");
    CHECK(sbx_ncdxf_band_khz(4) == 28200, "10m 28.200 MHz");
    CHECK(sbx_ncdxf_band_khz(99) == 0, "out-of-range band 0 kHz");
    CHECK(strcmp(sbx_ncdxf_call(0), "4U1UN") == 0, "beacon 0 is 4U1UN");
    CHECK(strcmp(sbx_ncdxf_call(13), "OH2B") == 0, "beacon 13 is OH2B");
    CHECK(sbx_ncdxf_call(99)[0] == '\0', "out-of-range call empty");
    CHECK(strcmp(sbx_ncdxf_qth(0), "United Nations, New York") == 0, "beacon 0 QTH");
    CHECK(sbx_ncdxf_lat_e6(0) == 40750000, "beacon 0 lat");
    CHECK(sbx_ncdxf_lon_e6(0) == -73966667, "beacon 0 lon");
    CHECK(sbx_ncdxf_lat_e6(99) == 0, "out-of-range lat 0");

    /* Slot timing. */
    CHECK(sbx_ncdxf_slot(0) == 0, "top of cycle slot 0");
    CHECK(sbx_ncdxf_slot(9) == 0, "9 s still slot 0");
    CHECK(sbx_ncdxf_slot(10) == 1, "10 s slot 1");
    CHECK(sbx_ncdxf_slot(179) == 17, "179 s slot 17");
    CHECK(sbx_ncdxf_slot(180) == 0, "180 s next cycle slot 0");
    CHECK(sbx_ncdxf_secs_into_slot(7) == 7, "7 s into slot");
    CHECK(sbx_ncdxf_secs_into_slot(10) == 0, "fresh slot 0 s in");
    /* Minute/hour/day edges: 180 divides an hour and a day. */
    CHECK(sbx_ncdxf_slot(60) == 6, "top of minute 1 is slot 6");
    CHECK(sbx_ncdxf_slot(3600) == 0, "top of the hour slot 0");
    CHECK(sbx_ncdxf_slot(86400) == 0, "top of the day slot 0");
    CHECK(sbx_ncdxf_slot(86399) == 17, "last second of the day slot 17");

    /* Which beacon on each band. Slot 0: 20m=0, 17m=17, 15m=16, 12m=15,
     * 10m=14. */
    CHECK(sbx_ncdxf_on_band(0, 0) == 0, "slot 0 20m beacon 0");
    CHECK(sbx_ncdxf_on_band(0, 4) == 14, "slot 0 10m beacon 14");
    CHECK(sbx_ncdxf_on_band(0, 5) == SBX_NCDXF_BAD_ARG, "bad band refused");
    CHECK(sbx_ncdxf_on_band(0, -1) == SBX_NCDXF_BAD_ARG, "negative band refused");

    uint32_t on[5];
    memset(on, 0xff, sizeof on);
    int w = sbx_ncdxf_on_now(0, on, 5);
    CHECK(w == 5, "on_now filled 5");
    CHECK(on[0] == 0 && on[1] == 17 && on[2] == 16 && on[3] == 15 && on[4] == 14,
          "on_now slot 0 pattern");
    /* The five simultaneous beacons are all different. */
    int distinct = 1;
    for (int i = 0; i < 5; i++)
        for (int j = i + 1; j < 5; j++)
            if (on[i] == on[j]) distinct = 0;
    CHECK(distinct, "five distinct beacons at once");
    /* A short buffer is refused and nothing is written. */
    uint32_t two[2] = { 123u, 456u };
    CHECK(sbx_ncdxf_on_now(0, two, 2) == SBX_NCDXF_BAD_ARG, "short on_now buffer refused");
    CHECK(two[0] == 123u, "short buffer untouched");

    /* A beacon steps down the bands each slot: 4U1UN (0) on 20m at slot 0,
     * 17m at slot 1 (t=10), ... 10m at slot 4 (t=40). */
    CHECK(sbx_ncdxf_on_band(10, 1) == 0, "4U1UN on 17m at t=10");
    CHECK(sbx_ncdxf_on_band(40, 4) == 0, "4U1UN on 10m at t=40");

    /* Distance and bearing from FN42 (Boston) to beacon 0 (New York). */
    uint32_t d = 0, b = 0;
    CHECK(sbx_ncdxf_range_bearing_grid("FN42", 0, &d, &b) == 0, "range/bearing ok");
    CHECK(d >= 200 && d <= 500, "FN42->4U1UN a few hundred km");
    CHECK(b < 360, "bearing in range");
    /* Same via the e6 entry point (FN42 centre). */
    uint32_t d2 = 0, b2 = 0;
    CHECK(sbx_ncdxf_range_bearing_e6(42500000, -71000000, 0, &d2, &b2) == 0, "e6 ok");
    CHECK(d == d2 && b == b2, "grid and e6 agree");
    /* Bad grid, bad beacon, null out refused. */
    CHECK(sbx_ncdxf_range_bearing_grid("nope", 0, &d, &b) == SBX_NCDXF_BAD_GRID,
          "bad grid refused");
    CHECK(sbx_ncdxf_range_bearing_grid("FN42", 99, &d, &b) == SBX_NCDXF_BAD_ARG,
          "bad beacon refused");
    CHECK(sbx_ncdxf_range_bearing_e6(0, 0, 0, 0, &b) == SBX_NCDXF_BAD_ARG,
          "null dist refused");

    /* Which did I hear: at t=20 (slot 2) 15m is 4U1UN (0); levels carried. */
    int32_t levels[5] = { 5, 3, 9, 0, -1 };
    struct sbx_ncdxf_heard rows[5];
    memset(rows, 0, sizeof rows);
    int n = sbx_ncdxf_heard(20, 42500000, -71000000, levels, 5, rows, 5);
    CHECK(n == 5, "heard filled 5");
    CHECK(rows[2].beacon == 0, "15m beacon is 4U1UN at t=20");
    int ok_rows = 1;
    for (int i = 0; i < 5; i++) {
        if (rows[i].band != (uint32_t)i) ok_rows = 0;
        if (rows[i].level != levels[i]) ok_rows = 0;
        if (rows[i].bearing_deg >= 360) ok_rows = 0;
        if (rows[i].beacon >= 18) ok_rows = 0;
    }
    CHECK(ok_rows, "heard rows band/level/beacon/bearing sane");
    /* The 15m row's distance matches a direct lookup to that beacon. */
    uint32_t dd = 0, bb = 0;
    sbx_ncdxf_range_bearing_e6(42500000, -71000000, rows[2].beacon, &dd, &bb);
    CHECK(rows[2].dist_km == dd && rows[2].bearing_deg == bb, "heard path matches lookup");
    /* Short levels, short out, nulls refused. */
    CHECK(sbx_ncdxf_heard(20, 0, 0, levels, 3, rows, 5) == SBX_NCDXF_BAD_ARG,
          "short levels refused");
    CHECK(sbx_ncdxf_heard(20, 0, 0, levels, 5, rows, 2) == SBX_NCDXF_BAD_ARG,
          "short out refused");
    CHECK(sbx_ncdxf_heard(20, 0, 0, 0, 5, rows, 5) == SBX_NCDXF_BAD_ARG,
          "null levels refused");

    if (fails == 0)
        printf("PASS ncdxf: %d beacons, 5 bands, schedule, range/bearing, heard table\n",
               sbx_ncdxf_beacon_count());
    return fails ? 1 : 0;
}
