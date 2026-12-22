/* hc_stations.c: STATIONS.CSV into the world map's station list, and the
 * decimal-degrees parser under it, hs_pos_deg (fictional calls and places
 * only). */
#include "host.h"
#include <stdio.h>
#include "lib.h"
#include "maiden.h"
#include "world_st.h"
#include "hs_pos.h"
#include "hc_stations.h"
#include "world_map.h"

static int deg(const char *s, int lon, int32_t *out)
{
    return hs_pos_deg(s, (int)strlen(s), lon, out);
}

/* @n made-up stations "K<i>AB,<lat>,<lon>" into @out */
static void many(char *out, int size, int n)
{
    int at = 0;

    for (int i = 0; i < n && at < size - 40; i++)
        at += snprintf(out + at, (size_t)(size - at), "K%dAB,%d.5,%d.25\n", i, i % 80, -(i % 170));
}

int main(void)
{
    static char big[8192];
    struct wst_list l;
    struct hc_load st;
    int32_t v;
    const struct wst *s;

    wst_clear(&l);
    /* the decimal parser the loader uses */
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
     * blank line, two bad lines */
    CHECK_EQ(hc_stations_load(&l,
        "# my stations\n"
        "K1ABC,FN42\n"
        "\n"
        "W1AW,41.714,-72.727\n"
        "BADLINE\n"
        "N0CALL,ZZ99\n"             /* not a locator: skipped */
        "VK3ABC,QF22\n", 100, &st), 3);
    CHECK_EQ(l.n, 3);
    CHECK_EQ(st.placed, 3);
    CHECK_EQ(st.skipped, 2);
    CHECK_EQ(st.over, 0);
    s = wst_find(&l, "K1ABC");
    CHECK(s != 0);
    s = wst_find(&l, "W1AW");
    CHECK(s != 0);
    CHECK_EQ(s->lat_e6, 41714000);
    CHECK_EQ(s->lon_e6, -72727000);
    CHECK(wst_find(&l, "BADLINE") == 0);
    CHECK(wst_find(&l, "N0CALL") == 0);

    /* NULL and empty clear the list */
    CHECK_EQ(hc_stations_load(&l, 0, 100, &st), 0);
    CHECK_EQ(l.n, 0);
    CHECK_EQ(hc_stations_load(&l, "", 100, 0), 0);

    /* \r\n line endings */
    CHECK_EQ(hc_stations_load(&l, "G0ABC,IO91\r\nJA1ABC,PM95\r\n", 100, 0), 2);
    CHECK_EQ(l.n, 2);

    /* an over-long line is skipped whole and counted, never read half: cut
     * at HC_LINE_MAX this one would read as 41.5,-71.1 (a wrong place);
     * a long comment is still a comment; the lines around them still load */
    {
        char t[300];

        snprintf(t, sizeof t,
                 "K1ABC,FN42\n"
                 "W1AW,41.5,-71.1%060d\n"
                 "# a long comment %0100d\n"
                 "G0ABC,IO91\n", 7, 0);
        CHECK_EQ(hc_stations_load(&l, t, 100, &st), 2);
        CHECK(wst_find(&l, "W1AW") == 0);
        CHECK(wst_find(&l, "K1ABC") != 0);
        CHECK(wst_find(&l, "G0ABC") != 0);
        CHECK_EQ(st.skipped, 1);
    }

    /* more than the list holds: the file's first WST_N are kept (none of
     * them pushed out by the later ones), the rest counted */
    many(big, sizeof big, WST_N + 5);
    CHECK_EQ(hc_stations_load(&l, big, 100, &st), WST_N);
    CHECK_EQ(l.n, WST_N);
    CHECK_EQ(st.over, 5);
    CHECK(wst_find(&l, "K0AB") != 0);
    CHECK(wst_find(&l, "K99AB") != 0);
    CHECK(wst_find(&l, "K100AB") == 0);
    CHECK(wst_find(&l, "K104AB") == 0);

    /* loaded again (the file read again): a station still there keeps the
     * time it was first placed, so it fades; only a new one is stamped
     * now; one gone from the file goes from the map; one moved in the file
     * moves but is not made new */
    wst_clear(&l);
    CHECK_EQ(hc_stations_load(&l, "K1ABC,FN42\nG0ABC,IO91\nVK3ABC,QF22\n", 100, 0), 3);
    CHECK_EQ(hc_stations_load(&l, "K1ABC,FN42\nVK3ABC,QF23\nJA1ABC,PM95\n", 100 + WST_FADE_S + 60, 0), 3);
    s = wst_find(&l, "K1ABC");
    CHECK(s && s->heard_s == 100);
    CHECK(s && wst_fade(s, 100 + WST_FADE_S + 60) < 255);
    s = wst_find(&l, "VK3ABC");
    CHECK(s && s->heard_s == 100);
    CHECK(s && s->lat_e6 != 0);
    {
        int32_t la, lo;

        CHECK_EQ(maiden_pos("QF23", &la, &lo), 0);
        CHECK(s && s->lat_e6 == la && s->lon_e6 == lo);
    }
    s = wst_find(&l, "JA1ABC");
    CHECK(s && s->heard_s == 100 + WST_FADE_S + 60);
    CHECK(wst_find(&l, "G0ABC") == 0);
    /* the same file every tick: nobody is made new */
    for (uint32_t t = 200; t < 200 + WST_AGE_S; t += 600)
        hc_stations_load(&l, "K1ABC,FN42\n", t, 0);
    s = wst_find(&l, "K1ABC");
    CHECK(s && s->heard_s == 100);

    /* a tap on the map picks the nearest station within the radius */
    {
        int x, y, i;

        wst_clear(&l);
        hc_stations_load(&l, "K1ABC,FN42\nW1AW,FN31pr\nVK3ABC,QF22\n", 100, 0);
        CHECK(wmap_grid_xy("FN42", 360, 180, &x, &y) == 0);
        i = hc_stations_hit(&l, x, y, 360, 180, 8, 100);
        CHECK(i >= 0 && !strcmp(l.s[i].call, "K1ABC"));
        CHECK(wmap_grid_xy("FN31pr", 360, 180, &x, &y) == 0);
        i = hc_stations_hit(&l, x + 1, y, 360, 180, 8, 100);
        CHECK(i >= 0 && !strcmp(l.s[i].call, "W1AW"));
        CHECK_EQ(hc_stations_hit(&l, 300, 10, 360, 180, 8, 100), -1);       /* open sea */
        CHECK_EQ(hc_stations_hit(&l, x, y, 360, 180, 8, 100 + WST_AGE_S + 1), -1);  /* gone */
    }

    return check_done("test_hc_stations");
}
