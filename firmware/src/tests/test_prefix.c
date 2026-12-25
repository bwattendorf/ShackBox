/* prefix.c: callsigns to approximate places by their prefixes (only
 * N0CALL-style calls here: the prefix in front of, or after, N0CALL) */
#include "host.h"
#include "lib.h"
#include "../app/prefix.c"
#include "../app/prefix_tab.c"
#include "../app/prefix_name.c"

static int32_t lat, lon;

/* @call's place within @tol_deg degrees of (@want_lat, @want_lon) */
static int near(const char *call, double want_lat, double want_lon, double tol_deg)
{
    if (prefix_pos(call, &lat, &lon))
        return 0;
    return lat / 1e6 > want_lat - tol_deg && lat / 1e6 < want_lat + tol_deg &&
           lon / 1e6 > want_lon - tol_deg && lon / 1e6 < want_lon + tol_deg;
}

int main(void)
{
    /* the USA by call district: 0 the middle, 6 California, 1 New England */
    CHECK(near("N0CALL", 41, -98, 3));
    CHECK(near("n0call", 41, -98, 3));          /* any case */
    CHECK(near("N0CALL/6", 37, -120, 3));       /* an area after the call */
    CHECK(near("N0CALL/1", 43.5, -71.5, 3));
    CHECK(near("N0CALL/P", 41, -98, 3));        /* how, not where */
    CHECK(near("N0CALL/QRP", 41, -98, 3));
    /* the US territories by their own prefixes */
    CHECK(near("KH6/N0CALL", 20.8, -156.3, 1));
    CHECK(near("KL7/N0CALL", 61.2, -149.9, 1));
    CHECK(near("AL7/N0CALL", 61.2, -149.9, 1));
    CHECK(near("KP4/N0CALL", 18.2, -66.5, 1));
    CHECK(near("AA4/N0CALL", 33.5, -83, 3));    /* AA..AL: the USA, district 4 */
    /* Canada and Australia by area */
    CHECK(near("VE3/N0CALL", 44.5, -79.5, 2));
    CHECK(near("VA7/N0CALL", 49.5, -123, 2));
    CHECK(near("VO1/N0CALL", 48.5, -55.5, 2));
    CHECK(near("VK4/N0CALL", -27.5, 152.5, 2));
    CHECK(near("VK6/N0CALL", -31.9, 115.9, 2));
    /* countries by the ITU series: Natural Earth's label points */
    CHECK(near("G/N0CALL", 54.4, -2.1, 1));
    CHECK(near("2E0/N0CALL", 54.4, -2.1, 1));   /* 2A..2Z: the UK too */
    CHECK(near("M0/N0CALL", 54.4, -2.1, 1));
    CHECK(near("DL/N0CALL", 51, 10, 3));
    CHECK(near("F/N0CALL", 46.7, 2.6, 1));
    CHECK(near("JA1/N0CALL", 36, 138, 4));
    CHECK(near("JH1/N0CALL", 36, 138, 4));
    CHECK(near("UA3/N0CALL", 58.2, 44.7, 1));
    CHECK(near("PY2/N0CALL", -10, -52, 6));
    CHECK(near("ZL2/N0CALL", -42, 172, 4));
    CHECK(near("EA/N0CALL", 40, -4, 2));
    CHECK(near("N0CALL/EA8", 28.3, -15.6, 1));  /* a prefix after the call: the Canaries */
    CHECK(near("EA8/N0CALL", 28.3, -15.6, 1));
    CHECK(near("3DA0/N0CALL", -26.5, 31.5, 2));    /* 3DA..3DM Eswatini, 3DN.. Fiji */
    CHECK(near("3D2/N0CALL", -17.5, 178, 3));
    CHECK(near("HB9/N0CALL", 46.8, 8.2, 1));
    CHECK(near("HB0/N0CALL", 47.15, 9.55, 0.5));   /* Liechtenstein, small: given */
    CHECK(near("9V1/N0CALL", 1.35, 103.8, 0.5));
    CHECK(near("BV/N0CALL", 23.7, 121, 2));        /* Taiwan, not B's China */
    CHECK(near("BY1/N0CALL", 32.5, 106.3, 1));
    CHECK(near("OX/N0CALL", 72, -40, 8));          /* Greenland, not OU..OZ's Denmark */
    CHECK(near("OZ/N0CALL", 56, 9.5, 2));

    /* not calls, or no series */
    CHECK_EQ(prefix_pos("", &lat, &lon), -1);
    CHECK_EQ(prefix_pos("N0", &lat, &lon), -1);
    CHECK_EQ(prefix_pos("NOCALL", &lat, &lon), -1);    /* no digit */
    CHECK_EQ(prefix_pos("12345", &lat, &lon), -1);     /* no letter */
    CHECK_EQ(prefix_pos("N0CALL-9", &lat, &lon), -1);
    CHECK_EQ(prefix_pos("N0CALL/VE3/P/M", &lat, &lon), -1);
    CHECK_EQ(prefix_pos("N0CALLN0CALLN0CALL", &lat, &lon), -1);
    CHECK_EQ(prefix_pos("4U1/N0CALL", &lat, &lon), -1);     /* the UN: no place */
    CHECK_EQ(prefix_pos("N0CALL/12", &lat, &lon), -1);

    /* the table: ranges sorted, each well formed, each place on the globe */
    {
        int bad = 0;

        for (int i = 0; i < prefix_n_ranges; i++) {
            const struct prefix_range *r = &prefix_ranges[i];

            if (length(r->lo) != length(r->hi) || cmp_n(r->lo, r->hi, length(r->lo)) > 0)
                bad++;
            if (prefix_places[r->place].lat_cd < -9000 || prefix_places[r->place].lat_cd > 9000 ||
                prefix_places[r->place].lon_cd < -18000 || prefix_places[r->place].lon_cd > 18000)
                bad++;
        }
        CHECK_EQ(bad, 0);
    }

    /* the country: a name for every place, in the table's own order */
    CHECK_EQ(prefix_n_names, (int)(sizeof prefix_places / sizeof prefix_places[0]));
    for (int i = 0; i < prefix_n_names; i++)
        CHECK(prefix_names[i] != 0 && strlen(prefix_names[i]) <= 31);
    CHECK_STR(prefix_country("N0CALL"), "United States");
    CHECK_STR(prefix_country("N0CALL/6"), "United States");
    CHECK_STR(prefix_country("KH6/N0CALL"), "Hawaii");
    CHECK_STR(prefix_country("VE3/N0CALL"), "Canada");
    CHECK_STR(prefix_country("VO1/N0CALL"), "Newfoundland, Canada");
    CHECK_STR(prefix_country("G/N0CALL"), "United Kingdom");
    CHECK_STR(prefix_country("JA1/N0CALL"), "Japan");
    CHECK_STR(prefix_country("VK9/N0CALL"), "Australia");
    CHECK_STR(prefix_country("HB0/N0CALL"), "Liechtenstein");
    CHECK_STR(prefix_country("3DA0/N0CALL"), "Eswatini");
    CHECK_STR(prefix_country("ZS/N0CALL"), "South Africa");
    CHECK(prefix_country("4U1/N0CALL") == 0);
    CHECK(prefix_country("NOCALL") == 0);

    return check_done("test_prefix");
}
