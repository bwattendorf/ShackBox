/* Host test of the antenna rotator C interface. */
#include "shackbox_rotator.h"
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int eqbytes(const uint8_t *a, const uint8_t *b, int n) {
    return memcmp(a, b, (size_t)n) == 0;
}

int main(void) {
    uint8_t b[32];
    int n;

    /* ---- GS-232 builders ---- */
    n = sbx_rot_gs232_set(12300, 4500, b, sizeof b);
    CHECK(n == 9);
    b[n > 0 ? n : 0] = 0;
    CHECK(!strcmp((char *)b, "W123 045\r"));

    n = sbx_rot_gs232_set_az(18000, b, sizeof b);
    b[n > 0 ? n : 0] = 0;
    CHECK(n == 5 && !strcmp((char *)b, "M180\r"));

    n = sbx_rot_gs232_speed(9, b, sizeof b); /* clamps to 4 */
    b[n > 0 ? n : 0] = 0;
    CHECK(!strcmp((char *)b, "X4\r"));

    n = sbx_rot_gs232_cmd(SBX_ROT_GS232_STOP, b, sizeof b);
    b[n > 0 ? n : 0] = 0;
    CHECK(!strcmp((char *)b, "S\r"));
    n = sbx_rot_gs232_cmd(SBX_ROT_GS232_READ_AZEL, b, sizeof b);
    b[n > 0 ? n : 0] = 0;
    CHECK(!strcmp((char *)b, "C2\r"));
    n = sbx_rot_gs232_cmd(SBX_ROT_GS232_RANGE_450, b, sizeof b);
    b[n > 0 ? n : 0] = 0;
    CHECK(!strcmp((char *)b, "P45\r"));
    CHECK(sbx_rot_gs232_cmd(99, b, sizeof b) == -1);
    CHECK(sbx_rot_gs232_set(0, 0, b, 3) == -1); /* too small */

    /* ---- GS-232 parse ---- */
    int32_t az = -1, el = -1;
    int f = sbx_rot_gs232_parse((const uint8_t *)"+0180+0045\r\n", 12, &az, &el);
    CHECK(f == 3 && az == 18000 && el == 4500);
    az = el = -1;
    f = sbx_rot_gs232_parse((const uint8_t *)"AZ=359\r", 7, &az, &el);
    CHECK(f == 1 && az == 35900);
    az = el = -1;
    f = sbx_rot_gs232_parse((const uint8_t *)"AZ=090 EL=010\r", 14, &az, &el);
    CHECK(f == 3 && az == 9000 && el == 1000);
    CHECK(sbx_rot_gs232_parse((const uint8_t *)"junk", 4, &az, &el) == 0);

    /* ---- SPID ROT2PROG: the documented worked examples ---- */
    /* Standard frame, set 5.5 deg / 10 deg at resolution 10. */
    n = sbx_rot_spid_set(550, 1000, SBX_ROT_SPID_STD, 10, 10, b, sizeof b);
    CHECK(n == 13);
    {
        uint8_t want[13] = {0x57, '3', '6', '5', '5', 0x0A, '3', '7', '0', '0', 0x0A, 0x2F, 0x20};
        CHECK(eqbytes(b, want, 13));
    }
    /* High-resolution frame, set az 5.54 deg / el 0 deg. */
    n = sbx_rot_spid_set(554, 0, SBX_ROT_SPID_HI, 0, 0, b, sizeof b);
    CHECK(n == 13);
    {
        uint8_t want[13] = {0x57, '3', '6', '5', '5', '4', '3', '6', '0', '0', '0', 0x5F, 0x20};
        CHECK(eqbytes(b, want, 13));
    }
    /* Stop and status. */
    n = sbx_rot_spid_stop(b, sizeof b);
    {
        uint8_t want[13] = {0x57, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x0F, 0x20};
        CHECK(n == 13 && eqbytes(b, want, 13));
    }
    n = sbx_rot_spid_status(SBX_ROT_SPID_HI, b, sizeof b);
    CHECK(n == 13 && b[11] == 0x6F);

    /* Parse the documented high-res reply (raw digit bytes). */
    {
        uint8_t rep[12] = {0x58, 3, 6, 5, 5, 4, 3, 6, 0, 0, 0, 0x20};
        az = el = -1;
        CHECK(sbx_rot_spid_parse(rep, 12, &az, &el) == 1 && az == 554 && el == 0);
    }
    /* Standard reply, 36.0 / 10.0 deg at resolution 10. */
    {
        uint8_t rep[12] = {0x57, 3, 9, 6, 0, 10, 3, 7, 0, 0, 10, 0x20};
        az = el = -1;
        CHECK(sbx_rot_spid_parse(rep, 12, &az, &el) == 1 && az == 3600 && el == 1000);
    }
    {
        uint8_t bad[12] = {0x59, 3, 6, 0, 0, 0, 3, 6, 0, 0, 0, 0x20};
        CHECK(sbx_rot_spid_parse(bad, 12, &az, &el) == 0);
    }

    /* ---- Tracker ---- */
    /* 450-degree rotator, 0.2 deg deadband. */
    sbx_rot_track_init(0, 45000, 0, 18000, 20);
    az = el = -1;
    CHECK(sbx_rot_track_step(35000, 2000, &az, &el) == 1 && az == 35000 && el == 2000);
    /* Overlap: target 10 deg reached at 370 deg, not a 340 deg unwrap. */
    CHECK(sbx_rot_track_step(1000, 2000, &az, &el) == 1 && az == 37000);
    /* Inside the deadband: Hold. */
    CHECK(sbx_rot_track_step(1010, 2010, &az, &el) == 0);
    /* Below the horizon: Blocked. */
    CHECK(sbx_rot_track_step(1000, -100, &az, &el) == -1);
    /* Last command preserved. */
    az = el = -1;
    CHECK(sbx_rot_track_last(&az, &el) == 1 && az == 37000 && el == 2000);

    /* A 360-degree rotator must unwrap through north. */
    sbx_rot_track_init(0, 36000, 0, 18000, 20);
    sbx_rot_track_step(35000, 2000, &az, &el);
    CHECK(sbx_rot_track_step(1000, 2000, &az, &el) == 1 && az == 1000);

    if (fails) { printf("test_rotator: %d failed\n", fails); return 1; }
    printf("test_rotator: ok\n");
    return 0;
}
