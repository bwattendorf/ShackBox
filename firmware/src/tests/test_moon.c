/* moon.c: the sublunar point against a float reference of the same
 * truncated Meeus chapter 47 series (tools/scratch moonref.py), itself
 * checked against Meeus' worked example 47.a (lambda 133.16, beta -3.23);
 * plus the bounds the moon keeps (declination within the obliquity plus
 * the lunar inclination) and that the point moves with time. */
#include "host.h"
#include "../app/maiden.c"
#include "../app/sun.c"
#include "../app/moon.c"

static struct moon_pos at(int y, int mo, int d, int h, int mi)
{
    struct moon_pos m = { 0, 0 };

    CHECK_EQ(moon_sublunar(y, mo, d, h * 3600 + mi * 60, &m), 0);
    return m;
}

/* @got within @tol of @want (microdegrees), on a circle for longitude */
static int near_lat(int32_t got, int32_t want) { return got >= want - 250000 && got <= want + 250000; }
static int near_lon(int32_t got, int32_t want)
{
    int32_t d = got - want;

    while (d > 180000000)
        d -= 360000000;
    while (d < -180000000)
        d += 360000000;
    return d >= -250000 && d <= 250000;
}

int main(void)
{
    struct moon_pos m;

    /* a date or time not taken */
    CHECK_EQ(moon_sublunar(1999, 12, 31, 0, &m), -1);
    CHECK_EQ(moon_sublunar(2100, 1, 1, 0, &m), -1);
    CHECK_EQ(moon_sublunar(2025, 2, 29, 0, &m), -1);
    CHECK_EQ(moon_sublunar(2025, 1, 1, -1, &m), -1);
    CHECK_EQ(moon_sublunar(2025, 1, 1, 86400, &m), -1);

    /* against the float reference (sublat, sublon in microdegrees), tol 0.25 deg */
    m = at(2026, 12, 22, 0, 0);
    CHECK(near_lat(m.lat_e6, 25279000));
    CHECK(near_lon(m.lon_e6, -32880000));
    m = at(2026, 6, 21, 12, 0);
    CHECK(near_lat(m.lat_e6, 42000));
    CHECK(near_lon(m.lon_e6, 85102000));
    m = at(2000, 1, 1, 0, 0);
    CHECK(near_lat(m.lat_e6, -8996000));
    CHECK(near_lon(m.lon_e6, 116703000));
    m = at(2030, 3, 20, 6, 30);
    CHECK(near_lat(m.lat_e6, -7106000));
    CHECK(near_lon(m.lon_e6, -90972000));
    m = at(2099, 12, 31, 23, 0);
    CHECK(near_lat(m.lat_e6, 10053000));
    CHECK(near_lon(m.lon_e6, 73338000));

    /* the moon's declination stays within the obliquity (23.44) plus the
     * orbit's inclination (5.14), about 28.6 degrees, over a lunar month */
    for (int day = 1; day <= 28; day++) {
        m = at(2026, 2, day, 0, 0);
        CHECK(m.lat_e6 > -28700000 && m.lat_e6 < 28700000);
        CHECK(m.lon_e6 > -180000001 && m.lon_e6 <= 180000000);
    }

    /* an hour on, the sublunar point has moved west by the earth's spin
     * (about 14-15 degrees of longitude), never stuck */
    {
        struct moon_pos a = at(2026, 12, 22, 0, 0), b = at(2026, 12, 22, 1, 0);
        int32_t d = a.lon_e6 - b.lon_e6;    /* west is increasing, the point regresses */

        while (d < 0)
            d += 360000000;
        while (d > 360000000)
            d -= 360000000;
        CHECK(d > 13000000 && d < 16000000);
    }
    return check_done("test_moon");
}
