/* Repeaters along a route on a made-up ROUTE.GPX / waypoint list and a
 * made-up REPEATER.CSV (shackbox-modes docs/REPEATERS.md), through the
 * simulator's stand-in for the route library (sim/fake_route.c); and the
 * ROUTE app's reuse of the repeater directory's tuning (app/rptdir.c), so
 * a row tunes with one copy of that logic. Made-up repeaters, calls and
 * positions only; nothing tunes a real radio or transmits. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "shackbox_route.h"
#include "../app/rptdir.c"

static uint8_t work_buf[4096];
static void *work;

/* a route of waypoints (1: GPX, 0: waypoint list), then the CSV fed a line
 * at a time, keeping within @max_m; the kept count */
static int run(int gpx, const char *route, const char *csv, uint32_t max_m)
{
    int n = (int)strlen(csv), at = 0;

    sbx_route_clear_in(work);
    if (gpx)
        sbx_route_gpx_in(work, route, (int)strlen(route));
    else
        sbx_route_waypoints_in(work, route, (int)strlen(route));
    CHECK(sbx_route_begin_in(work, max_m) > 0);
    while (at < n) {
        int e = at;

        while (e < n && csv[e] != '\n')
            e++;
        sbx_route_line_in(work, csv + at, e - at);
        at = e + 1;
    }
    return sbx_route_count_in(work);
}

static const char waypoints[] =
    "# a made-up route\n"
    "45.00,-75.00\n"
    "45.10,-75.00\n"
    "45.20,-75.00\n";

static const char gpx[] =
    "<?xml version=\"1.0\"?>\n<gpx version=\"1.1\">\n<trk><trkseg>\n"
    "  <trkpt lat=\"45.00\" lon=\"-75.00\"></trkpt>\n"
    "  <gpx:trkpt lat='45.10' lon='-75.00'/>\n"
    "  <trkpt lat=\"45.20\" lon=\"-75.00\"><ele>100</ele></trkpt>\n"
    "</trkseg></trk></gpx>\n";

/* each repeater nearest a different waypoint, so travel order is clear; the
 * last is far off the route */
static const char csv[] =
    "Output,Lat,Lon,Call,Mode,Offset,Tone\n"
    "146.940,45.00,-75.01,K1ABC,FM,-0.600,100.0\n"
    "147.000,45.10,-75.01,K1ABD,DV,,\n"
    "147.100,45.20,-75.01,K1ABE,DMR,,\n"
    "440.000,45.10,-74.50,K1FAR,FM,+5.000,\n";

int main(void)
{
    struct sbx_route_rpt r[SBX_ROUTE_MAX];
    struct sbx_rpt t;
    int lines = -1, errors = -1, matched = -1, mode;
    uint32_t hz;
    char pre[64];

    CHECK(sbx_route_work_size() <= sizeof work_buf);
    work = work_buf;
    CHECK_EQ(sbx_route_work_init(work, (uint32_t)sizeof work_buf), 0);

    /* within 25 km of the route: the three near it, the far one dropped */
    CHECK_EQ(run(0, waypoints, csv, 25000), 3);
    sbx_route_stats_in(work, &lines, &errors, &matched);
    CHECK_EQ(errors, 0);
    CHECK_EQ(matched, 3);
    for (int i = 0; i < 3; i++)
        CHECK_EQ(sbx_route_get_in(work, i, &r[i]), 0);
    CHECK_EQ(sbx_route_get_in(work, 3, &r[0]), -1);
    /* travel order: the along-route position never goes backwards */
    CHECK(r[0].along_m <= r[1].along_m && r[1].along_m <= r[2].along_m);
    CHECK_STR(r[0].call, "K1ABC");
    CHECK_STR(r[1].call, "K1ABD");
    CHECK_STR(r[2].call, "K1ABE");
    CHECK_EQ(r[0].out_khz, 146940);
    CHECK_EQ(r[0].offset_khz, -600);
    CHECK_EQ(r[0].tone_dhz, 1000);
    CHECK_EQ(r[1].mode, SBX_ROUTE_DV);
    CHECK_EQ(r[2].mode, SBX_ROUTE_DMR);
    /* each about one hundredth of a degree of longitude off, ~0.8 km */
    CHECK(r[0].dist_m < 2000 && r[2].dist_m < 2000);
    CHECK(sbx_route_len_m_in(work) > 20000 && sbx_route_len_m_in(work) < 26000);

    /* no limit keeps the far one too */
    CHECK_EQ(run(0, waypoints, csv, 0), 4);

    /* the GPX track (a namespaced tag, single quotes, a nested element)
     * reads the same three points */
    CHECK_EQ(run(1, gpx, csv, 25000), 3);
    CHECK_EQ(sbx_route_get_in(work, 0, &r[0]), 0);
    CHECK_STR(r[0].call, "K1ABC");

    /* a duplicate row (same output, mode and call) folds to one, kept at
     * whichever copy is nearer the route */
    CHECK_EQ(run(0, waypoints,
                 "Output,Lat,Lon,Call,Mode\n"
                 "146.940,45.00,-75.20,K1ABC,FM\n"   /* ~16 km off */
                 "146.940,45.00,-75.01,K1ABC,FM\n",  /* ~0.8 km off: the one kept */
                 25000),
             1);
    CHECK_EQ(sbx_route_get_in(work, 0, &r[0]), 0);
    CHECK(r[0].dist_m < 2000);

    /* a route with no point is refused (no search) */
    sbx_route_clear_in(work);
    CHECK_EQ(sbx_route_begin_in(work, 0), -1);

    /* the ROUTE app tunes with the repeater directory's own code: a route
     * repeater as an sbx_rpt, then rptdir_tune (no second copy of it) */
    CHECK_EQ(run(0, waypoints, csv, 25000), 3);
    CHECK_EQ(sbx_route_get_in(work, 1, &r[1]), 0);     /* K1ABD, 147.000, DV */
    memset(&t, 0, sizeof t);
    t.out_khz = r[1].out_khz;
    t.mode = r[1].mode;
    CHECK_EQ(rptdir_tune(&t, 0, &hz, &mode), 0);
    CHECK_EQ(hz, 147000000u);
    CHECK_EQ(mode, RADIO_DV);
    /* the preset line is the real library's; the stand-in offers none */
    CHECK_EQ(sbx_route_preset_line_in(work, 0, pre, (int)sizeof pre), 0);

    /* after the work is done, calls are refused */
    sbx_route_work_done(work);
    CHECK_EQ(sbx_route_count_in(work), SBX_ROUTE_BAD_WORK);

    return check_done("test_route_sim");
}
