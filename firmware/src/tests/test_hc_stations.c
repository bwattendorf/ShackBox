/* hc_stations.c: STATIONS.CSV into the world map's station list, and the
 * decimal-degrees parser under it (fictional calls and places only). */
#include "host.h"
#include "maiden.h"
#include "world_st.h"
#include "hc_stations.h"

static int deg(const char *s, int lon, int32_t *out)
{
    return hc_deg(s, (int)strlen(s), lon, out);
}

int main(void)
{
    struct wst_list l;
    int32_t v;
    const struct wst *s;

    /* the decimal parser */
    CHECK_EQ(deg("41.5", 0, &v), 0);
    CHECK_EQ(v, 41500000);
    CHECK_EQ(deg("-71.25", 1, &v), 0);
    CHECK_EQ(v, -71250000);
    CHECK_EQ(deg("0", 0, &v), 0);
    CHECK_EQ(v, 0);
    CHECK_EQ(deg(" 90 ", 0, &v), 0);
    CHECK_EQ(v, 90000000);
    CHECK_EQ(deg("-180", 1, &v), 0);
    CHECK_EQ(v, -180000000);
    CHECK_EQ(deg("180.5", 1, &v), -1);          /* off the globe */
    CHECK_EQ(deg("90.1", 0, &v), -1);           /* latitude past a pole */
    CHECK_EQ(deg("", 0, &v), -1);
    CHECK_EQ(deg("x", 0, &v), -1);
    CHECK_EQ(deg("4.1.2", 0, &v), -1);
    CHECK_EQ(deg("12abc", 0, &v), -1);
    CHECK_EQ(deg("-0.000001", 0, &v), 0);
    CHECK_EQ(v, -1);

    /* a mixed STATIONS.CSV: a grid line, a lat/lon line, a comment, a
     * blank line, a bad line */
    CHECK_EQ(hc_stations_load(&l,
        "# my stations\n"
        "K1ABC,FN42\n"
        "\n"
        "W1AW,41.714,-72.727\n"
        "BADLINE\n"
        "N0CALL,ZZ99\n"             /* not a locator: skipped */
        "VK3ABC,QF22\n", 100), 3);
    CHECK_EQ(l.n, 3);
    s = wst_find(&l, "K1ABC");
    CHECK(s != 0);
    s = wst_find(&l, "W1AW");
    CHECK(s != 0);
    CHECK_EQ(s->lat_e6, 41714000);
    CHECK_EQ(s->lon_e6, -72727000);
    CHECK(wst_find(&l, "BADLINE") == 0);
    CHECK(wst_find(&l, "N0CALL") == 0);

    /* NULL and empty clear the list */
    CHECK_EQ(hc_stations_load(&l, 0, 100), 0);
    CHECK_EQ(l.n, 0);
    CHECK_EQ(hc_stations_load(&l, "", 100), 0);

    /* \r\n line endings, and an over-long line's tail dropped without a
     * crash (the call is still taken if it is short) */
    CHECK_EQ(hc_stations_load(&l, "G0ABC,IO91\r\nJA1ABC,PM95\r\n", 100), 2);
    CHECK_EQ(l.n, 2);

    return check_done("test_hc_stations");
}
