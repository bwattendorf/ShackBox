/* Host test of the repeaters-along-a-route C interface. Made-up positions
 * only (a short leg on the equator). */
#include "shackbox_route.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static unsigned char area[40000];

static void line(void *w, const char *s) { sbx_route_line_in(w, s, (int)strlen(s)); }

int main(void) {
    CHECK(sizeof(struct sbx_route_rpt) == 80);
    CHECK(offsetof(struct sbx_route_rpt, along_m) == 32);
    CHECK(offsetof(struct sbx_route_rpt, call) == 40);
    CHECK(offsetof(struct sbx_route_rpt, name) == 51);

    /* A bad work pointer is refused. */
    CHECK(sbx_route_count_in(NULL) == SBX_ROUTE_BAD_WORK);
    CHECK(sbx_route_begin_in(area, 0) == SBX_ROUTE_BAD_WORK);

    uint32_t need = sbx_route_work_size();
    CHECK(need > 0 && need <= sizeof(area));
    CHECK(sbx_route_work_init(NULL, sizeof(area)) == -1);
    CHECK(sbx_route_work_init(area, 4) == -2);
    void *w = area;
    CHECK(sbx_route_work_init(w, sizeof(area)) == 0);

    /* No points yet: begin refuses. */
    CHECK(sbx_route_begin_in(w, 0) == -1);

    /* Route: equator leg (0,0) -> (0,0.3) from a waypoint list. */
    const char *wp = "# route\n0.0,0.0\n0.0,0.3\n";
    CHECK(sbx_route_waypoints_in(w, wp, (int)strlen(wp)) == 2);
    CHECK(sbx_route_begin_in(w, 3000) == 2);

    /* ~0.3 deg of equator is about 33.4 km. */
    uint64_t len = sbx_route_len_m_in(w);
    CHECK(len > 33000 && len < 33800);

    line(w, "Frequency,Mode,Call,Lat,Lon");
    line(w, "146.940,FM,INNER,0.02,0.10");   /* ~2.2 km off the leg, in */
    line(w, "145.670,FM,OUTER,0.05,0.10");   /* ~5.6 km off the leg, out */
    line(w, "146.520,FM,NEXT,0.01,0.25");    /* in, further along */
    line(w, "not,a,repeater");

    CHECK(sbx_route_count_in(w) == 2);

    struct sbx_route_rpt r;
    CHECK(sbx_route_get_in(w, 0, &r) == 0);
    CHECK(!strcmp(r.call, "INNER"));
    CHECK(r.out_khz == 146940 && r.offset_khz == 0);
    CHECK(r.dist_m > 2000 && r.dist_m < 2500);        /* leg distance, not a waypoint */
    CHECK(r.along_m > 11000 && r.along_m < 11300);    /* ~0.10 deg along */

    CHECK(sbx_route_get_in(w, 1, &r) == 0);
    CHECK(!strcmp(r.call, "NEXT"));
    CHECK(r.along_m > 27000 && r.along_m < 28200);    /* ~0.25 deg along */
    CHECK(sbx_route_get_in(w, 2, &r) == -1);

    int lines = 0, errors = 0, matched = 0;
    sbx_route_stats_in(w, &lines, &errors, &matched);
    CHECK(lines == 5 && errors == 1 && matched == 2);

    /* One-tap preset line for the first repeater: tunes, never transmits. */
    char buf[256];
    int n = sbx_route_preset_line_in(w, 0, buf, (int)sizeof(buf));
    CHECK(n > 0 && n < (int)sizeof(buf));
    buf[n] = 0;
    CHECK(strstr(buf, "146940000") != NULL);
    CHECK(strstr(buf, ";FM;") != NULL);
    CHECK(strstr(buf, "tx") == NULL && strstr(buf, "power") == NULL);

    /* A GPX route, and a manual point, into a fresh search. */
    sbx_route_clear_in(w);
    const char *g =
        "<gpx><trk><trkseg>"
        "<trkpt lat=\"0.0\" lon=\"0.0\"/>"
        "<trkpt lat=\"0.0\" lon=\"0.2\"/>"
        "</trkseg></trk></gpx>";
    CHECK(sbx_route_gpx_in(w, g, (int)strlen(g)) == 2);
    CHECK(sbx_route_point_in(w, 2000000, 2000000) == 0);   /* (0.2, 0.2) */
    CHECK(sbx_route_begin_in(w, 0) == 3);
    line(w, "Frequency,Mode,Call,Lat,Lon");
    line(w, "146.940,FM,ONE,0.02,0.10");
    CHECK(sbx_route_count_in(w) == 1);
    CHECK(sbx_route_get_in(w, 0, &r) == 0 && !strcmp(r.call, "ONE"));

    /* Date line: a leg straddling 180, a point just past it, short distance. */
    sbx_route_clear_in(w);
    CHECK(sbx_route_point_in(w, 0, 1799000000) == 0);    /* (0, 179.9) */
    CHECK(sbx_route_point_in(w, 0, -1799000000) == 0);   /* (0, -179.9) */
    CHECK(sbx_route_begin_in(w, 0) == 2);
    line(w, "Frequency,Mode,Call,Lat,Lon");
    line(w, "146.940,FM,DL,0.02,-179.95");
    CHECK(sbx_route_count_in(w) == 1);
    CHECK(sbx_route_get_in(w, 0, &r) == 0);
    CHECK(r.dist_m < 4000);                              /* not the long way round */

    sbx_route_work_done(w);
    CHECK(sbx_route_count_in(w) == SBX_ROUTE_BAD_WORK);  /* refused after done */

    if (fails) { printf("test_route: %d failed\n", fails); return 1; }
    printf("test_route: ok\n");
    return 0;
}
