/* Host check of the HF propagation C interface the way the ShackBox
 * firmware would call it: the estimate for a path, day vs night, short vs
 * long path, the band list, a per-hour band-open table, and bad input
 * refused.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <string.h>
#include "shackbox_prop.h"

static int fails = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL prop: %s\n", msg); fails++; } } while (0)

/* 2026-06-21, around European midday and around midnight UTC. */
#define JUN_NOON     1781956800u
#define JUN_MIDNIGHT 1781913600u

int main(void)
{
    /* Grid validity. */
    CHECK(sbx_prop_grid_valid("FN42") == 1, "FN42 valid");
    CHECK(sbx_prop_grid_valid("FN42hn") == 1, "FN42hn valid");
    CHECK(sbx_prop_grid_valid("nope") == 0, "nope invalid");
    CHECK(sbx_prop_grid_valid(0) == 0, "null invalid");

    /* A European path (mid-point in Europe) at European midday: Sun up,
     * daytime LUF non-zero. */
    struct sbx_prop_est e;
    memset(&e, 0, sizeof e);
    int r = sbx_prop_estimate("IO91", "JO62", 1500, 20, JUN_NOON, 0, &e);
    CHECK(r == 0, "estimate ok");
    CHECK(e.day == 1, "midday is day");
    CHECK(e.luf_khz > 0, "daytime LUF non-zero");
    CHECK(e.fof2_khz >= 3000 && e.fof2_khz <= 20000, "foF2 in a sane range");
    CHECK(e.ssn > 0, "sunspots from a high flux");

    /* The same path in the small hours of the night: Sun down, LUF zero. */
    struct sbx_prop_est n;
    memset(&n, 0, sizeof n);
    sbx_prop_estimate("IO91", "JO62", 1500, 20, JUN_MIDNIGHT, 0, &n);
    CHECK(n.day == 0, "midnight is night");
    CHECK(n.luf_khz == 0, "night LUF zero");

    /* A DX path: several hops, MUF well above the mid-point foF2. */
    struct sbx_prop_est dx;
    memset(&dx, 0, sizeof dx);
    sbx_prop_estimate("IO91", "QF56", 1500, 20, JUN_NOON, 0, &dx);
    CHECK(dx.hops >= 4, "DX path several hops");
    CHECK(dx.muf_khz > dx.fof2_khz, "MUF above foF2 on a long path");

    /* Long path is longer than short. */
    struct sbx_prop_est lp;
    memset(&lp, 0, sizeof lp);
    sbx_prop_estimate("IO91", "QF56", 1500, 20, JUN_NOON, 1, &lp);
    CHECK(lp.dist_km > dx.dist_km, "long path longer");

    /* A short near-vertical path: one hop, MUF close to foF2. */
    struct sbx_prop_est s;
    memset(&s, 0, sizeof s);
    sbx_prop_estimate("IO91", "JO31", 1500, 20, JUN_NOON, 0, &s);
    CHECK(s.hops == 1, "short path one hop");
    CHECK(s.muf_khz < s.fof2_khz * 2, "short path MUF near foF2");

    /* Bad grid and null out are refused, nothing written. */
    struct sbx_prop_est before = e;
    CHECK(sbx_prop_estimate("bad", "QF56", 1500, 20, JUN_NOON, 0, &e) == SBX_PROP_BAD_GRID,
          "bad grid refused");
    CHECK(memcmp(&before, &e, sizeof e) == 0, "bad grid wrote nothing");
    CHECK(sbx_prop_estimate("IO91", "QF56", 1500, 20, JUN_NOON, 0, 0) == SBX_PROP_BAD_ARG,
          "null out refused");

    /* Band list. */
    int nb = sbx_prop_band_count();
    CHECK(nb == 10, "ten HF bands");
    CHECK(strcmp(sbx_prop_band_name(0), "160m") == 0, "band 0 is 160m");
    CHECK(strcmp(sbx_prop_band_name(5), "20m") == 0, "band 5 is 20m");
    CHECK(sbx_prop_band_khz(5) == 14100, "20m dial");
    CHECK(sbx_prop_band_khz(999) == 0, "out-of-range band 0 kHz");
    CHECK(sbx_prop_band_name(999)[0] == '\0', "out-of-range band empty name");

    /* Band state in the three categories at least appears, with errors. */
    int st = sbx_prop_band_state("IO91", "QF56", 1500, 20, JUN_NOON, 0, 5);
    CHECK(st >= SBX_PROP_ABSORBED && st <= SBX_PROP_CLOSED, "band state code");
    CHECK(sbx_prop_band_state("IO91", "QF56", 1500, 20, JUN_NOON, 0, 99) == SBX_PROP_BAD_ARG,
          "bad band index");
    CHECK(sbx_prop_band_state("bad", "QF56", 1500, 20, JUN_NOON, 0, 5) == SBX_PROP_BAD_GRID,
          "bad grid band state");

    /* Per-hour band-open table (short path, equinox). */
    uint32_t masks[10];
    memset(masks, 0, sizeof masks);
    int w = sbx_prop_band_open_mask("FN42", "IO91", 1300, 20, 81, masks, 10);
    CHECK(w == 10, "mask filled all bands");
    /* The band state at a given hour agrees with the mask bit. */
    int hour = 15;
    uint32_t utc = (uint32_t)(81 - 1) * 86400u + (uint32_t)hour * 3600u + 946684800u;
    /* 946684800 = 2000-01-01; day 81 of 2000. */
    int bs = sbx_prop_band_state("FN42", "IO91", 1300, 20, utc, 0, 3); /* 40m */
    int bit = (masks[3] >> hour) & 1u;
    CHECK((bs == SBX_PROP_OPEN) == (bit == 1), "mask bit matches band state");
    /* 40m is open for a fair part of the day. */
    int open40 = __builtin_popcount(masks[3]);
    CHECK(open40 >= 6, "40m open several hours");
    /* A short buffer is refused, nothing written. */
    uint32_t two[2] = { 123u, 456u };
    CHECK(sbx_prop_band_open_mask("FN42", "IO91", 1300, 20, 81, two, 2) == SBX_PROP_BAD_ARG,
          "short mask buffer refused");
    CHECK(two[0] == 123u, "short buffer untouched");

    if (fails == 0) printf("PASS prop: %d bands, estimate, day/night, long path, masks\n", nb);
    return fails ? 1 : 0;
}
