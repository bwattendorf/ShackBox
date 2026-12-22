/* Host test of the beacon settings C interface. */
#include "shackbox_beacon.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void) {
    uint8_t buf[32];

    /* Fixed position: lat/lon, grid, validation, round trip. */
    CHECK(sbx_beacon_fixed_set_latlon(42360000, -71060000) == 0);
    CHECK(sbx_beacon_fixed_enabled() == 1);
    CHECK(sbx_beacon_fixed_lat_e6() == 42360000);
    CHECK(sbx_beacon_fixed_lon_e6() == -71060000);
    /* Out of range refused, not clamped; state unchanged. */
    CHECK(sbx_beacon_fixed_set_latlon(91000000, 0) == -1);
    CHECK(sbx_beacon_fixed_set_latlon(0, -181000000) == -1);
    CHECK(sbx_beacon_fixed_lat_e6() == 42360000);

    memset(buf, 0, sizeof buf);
    CHECK(sbx_beacon_fixed_to_bytes(buf, sizeof buf) == SBX_BEACON_FIXED_BYTES);
    CHECK(sbx_beacon_fixed_to_bytes(buf, 3) == -1);
    sbx_beacon_fixed_disable();
    CHECK(sbx_beacon_fixed_enabled() == 0);
    sbx_beacon_fixed_from_bytes(buf, SBX_BEACON_FIXED_BYTES);
    CHECK(sbx_beacon_fixed_enabled() == 1);
    CHECK(sbx_beacon_fixed_lat_e6() == 42360000);
    /* Short/empty buffer loads disabled, no crash. */
    sbx_beacon_fixed_from_bytes(buf, 2);
    CHECK(sbx_beacon_fixed_enabled() == 0);

    /* Grid at the centre of the square. */
    CHECK(sbx_beacon_fixed_set_grid("FN42") == 0);
    CHECK(sbx_beacon_fixed_lat_e6() == 42500000);
    CHECK(sbx_beacon_fixed_lon_e6() == -71000000);
    CHECK(sbx_beacon_fixed_set_grid("zz99") == -1);
    CHECK(sbx_beacon_fixed_set_grid(NULL) == -1);

    /* SmartBeaconing: set, get, refuse, round trip. */
    CHECK(sbx_beacon_sb_set(8, 100, 1200, 30, 30, 200, 20) == 0);
    CHECK(sbx_beacon_sb_low_speed() == 8);
    CHECK(sbx_beacon_sb_high_speed() == 100);
    CHECK(sbx_beacon_sb_slow_rate() == 1200);
    CHECK(sbx_beacon_sb_fast_rate() == 30);
    CHECK(sbx_beacon_sb_turn_angle() == 30);
    CHECK(sbx_beacon_sb_turn_slope() == 200);
    CHECK(sbx_beacon_sb_turn_time() == 20);
    CHECK(sbx_beacon_sb_set(0, 100, 1200, 30, 30, 200, 20) == -1);   /* low 0 */
    CHECK(sbx_beacon_sb_set(100, 100, 1200, 30, 30, 200, 20) == -1); /* high<=low (low>50 too) */
    CHECK(sbx_beacon_sb_set(5, 90, 60, 120, 28, 255, 15) == -1);     /* fast>slow */
    CHECK(sbx_beacon_sb_set(5, 90, 1800, 60, 28, 255, -1) == -1);    /* negative */
    CHECK(sbx_beacon_sb_low_speed() == 8);                           /* unchanged */

    memset(buf, 0, sizeof buf);
    int n = sbx_beacon_sb_to_bytes(buf, sizeof buf);
    CHECK(n == SBX_BEACON_SB_BYTES);
    CHECK(sbx_beacon_sb_set(5, 90, 1800, 60, 28, 255, 15) == 0);
    sbx_beacon_sb_from_bytes(buf, n);
    CHECK(sbx_beacon_sb_low_speed() == 8);
    CHECK(sbx_beacon_sb_turn_slope() == 200);
    /* Empty buffer -> car default, no crash. */
    sbx_beacon_sb_from_bytes(buf, 0);
    CHECK(sbx_beacon_sb_low_speed() == 5);
    CHECK(sbx_beacon_sb_turn_slope() == 255);

    /* WSPR transmit: set, get, refuse, round trip. */
    CHECK(sbx_beacon_wspr_set(4, 150) == 0);
    CHECK(sbx_beacon_wspr_interval_min() == 4);
    CHECK(sbx_beacon_wspr_offset_hz() == 150);
    CHECK(sbx_beacon_wspr_set(0, 0) == 0);    /* manual */
    CHECK(sbx_beacon_wspr_set(3, 0) == -1);   /* odd */
    CHECK(sbx_beacon_wspr_set(122, 0) == -1); /* too long */
    CHECK(sbx_beacon_wspr_set(10, 201) == -1);/* offset */
    CHECK(sbx_beacon_wspr_set(4, 150) == 0);
    memset(buf, 0, sizeof buf);
    CHECK(sbx_beacon_wspr_to_bytes(buf, sizeof buf) == SBX_BEACON_WSPR_BYTES);
    sbx_beacon_wspr_from_bytes(NULL, 0); /* defaults */
    CHECK(sbx_beacon_wspr_interval_min() == 10);
    CHECK(sbx_beacon_wspr_offset_hz() == 100);
    sbx_beacon_wspr_from_bytes(buf, SBX_BEACON_WSPR_BYTES);
    CHECK(sbx_beacon_wspr_offset_hz() == 150);

    if (fails) { printf("test_beacon: %d failed\n", fails); return 1; }
    printf("test_beacon: ok\n");
    return 0;
}
