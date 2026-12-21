/* Host check of the satellite uplink planner's C interface the way the
 * firmware would call it: load SO-50's elements, set the station, pick
 * SO-50 from the bird table, find a pass and list the split frequencies
 * and tone through it. Frequencies only: nothing keys.
 *   make -C crates/shackbox-ffi/c test_satup && ./test_satup */
#include <stdio.h>
#include <string.h>
#include "shackbox_sat.h"
#include "shackbox_satup.h"

static const char card[] =
    "SO-50\r\n"
    "1 27607U 02058C   26354.51621341  .00000247  00000-0  47366-4 0  9993\r\n"
    "2 27607  64.5526 272.3372 0064804 227.7553 131.8046 14.83408644292098\r\n";

#define CHECK(c, n) do { if (!(c)) { printf("FAIL %d: %s\n", n, #c); return n; } } while (0)

int main(void)
{
    CHECK(sizeof(struct sbx_satup_bird) == 40, 1);
    CHECK(sizeof(struct sbx_satup_freqs) == 40, 2);
    CHECK(sbx_satup_table_date() == 20261220, 3);
    CHECK(sbx_sat_load(card, (uint32_t)strlen(card)) == 1, 4);
    CHECK(sbx_sat_set_observer(42360000, -71060000, 20) == 0, 5);

    struct sbx_satup_freqs f;
    CHECK(sbx_satup_at(0, 0, &f) == SBX_SATUP_E_NO_PLAN, 6);
    int b = sbx_satup_bird_find(27607);
    CHECK(b >= 0, 7);
    struct sbx_satup_bird bird;
    CHECK(sbx_satup_bird(b, &bird) == 0, 8);
    CHECK(strcmp(bird.name, "SO-50") == 0 && bird.kind == SBX_SATUP_KIND_FM, 9);
    CHECK(bird.up_lo_hz == 145850000u && bird.dn_lo_hz == 436795000u, 10);
    CHECK(bird.ctcss_dhz == 670 && bird.arm_ctcss_dhz == 744 && bird.ic705_ok == 1, 11);
    CHECK(sbx_satup_use_bird(b, 1) == 0, 12);
    CHECK(sbx_satup_ctcss_dhz() == 670, 13);

    struct sbx_sat_pass all[16], ps[1];
    int k = sbx_sat_passes(0, 1797811200000LL, 86400, 0, all, 16, 0);
    int hi = -1;
    for (int i = 0; i < k; i++)
        if (hi < 0 && all[i].max_el_cdeg >= 2000) hi = i;
    CHECK(hi >= 0, 14);
    ps[0] = all[hi];
    static struct sbx_satup_freqs pts[128];
    int n = sbx_satup_plan(0, ps[0].aos_ms, ps[0].los_ms, 10000, pts, 128);
    CHECK(n > 20, 15);
    CHECK(pts[0].range_rate_mm_s < 0 && pts[n - 1].range_rate_mm_s > 0, 16);
    CHECK(pts[0].up_hz < 145850000u && pts[0].dn_hz > 436795000u, 17);
    CHECK(pts[n - 1].up_hz > 145850000u && pts[n - 1].dn_hz < 436795000u, 18);
    for (int i = 1; i < n; i++) {
        /* Up rises and down falls all through the pass. */
        CHECK(pts[i].up_hz >= pts[i - 1].up_hz && pts[i].dn_hz <= pts[i - 1].dn_hz, 19);
        CHECK(pts[i].ctcss_dhz == 670, 20);
    }
    printf("SO-50 pass: up %u..%u Hz, down %u..%u Hz, tone %u.%u Hz, %d points\n",
           pts[0].up_hz, pts[n - 1].up_hz, pts[0].dn_hz, pts[n - 1].dn_hz,
           pts[0].ctcss_dhz / 10, pts[0].ctcss_dhz % 10, n);

    /* Refusals keep the old plan. */
    CHECK(sbx_satup_use_fm(146520000u, 436795000u, 0, 1) == SBX_SATUP_E_OUTSIDE_UP, 21);
    CHECK(sbx_satup_ctcss_dhz() == 670, 22);
    CHECK(sbx_satup_set_point(436795000u) == SBX_SATUP_E_PASSBAND, 23);

    /* A linear plan, inverting, 10 Hz steps. */
    CHECK(sbx_satup_use_linear(145935000u, 145995000u, 435610000u, 435670000u, 1, 435640000u, 10) == 0, 24);
    CHECK(sbx_satup_at(0, ps[0].tca_ms, &f) == 0, 25);
    CHECK(f.up_hz % 10 == 0 && f.dn_hz % 10 == 0 && f.ctcss_dhz == 0, 26);
    CHECK(f.up_err_mhz >= -5000 && f.up_err_mhz <= 5000, 27);
    printf("ok\n");
    return 0;
}
