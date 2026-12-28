/* A stand-in for shackbox-modes' map file reader (shackbox_mapfile.h,
 * shackbox_map.h), which the simulator does not link. With no *.O7M file on
 * its card there is no street map, as on a card with none; with one (any
 * bytes: it is not read) a made-up one around the GPS's place, so that the
 * APRS map can be looked at. The radio's build has the real reader
 * (crates/mapfile); test_aprs_map runs it on the PC. */
#include <string.h>
#include "aprs_scr.h"
#include "gps.h"
#include "shackbox_map.h"
#include "shackbox_mapfile.h"

static struct asv view;

int sbx_map_set_view(int32_t lat_e6, int32_t lon_e6, uint32_t m_per_px, uint16_t width, uint16_t height)
{
    return asv_set(&view, lat_e6, lon_e6, m_per_px, width, height);
}

int sbx_mapfile_open2(const struct sbx_mapsrc *src, struct sbx_mapinfo2 *info)
{
    static const char credit[] = "(c) OpenStreetMap contributors";

    (void)src;
    memset(info, 0, sizeof *info);
    info->version = 2;
    info->credit_len = sizeof credit - 1;
    memcpy(info->credit, credit, sizeof credit - 1);
    return 0;
}

int sbx_mapfile_pick2(const struct sbx_mapinfo2 *infos, uint32_t n, int32_t lat_e6, int32_t lon_e6)
{
    (void)lat_e6;
    (void)lon_e6;
    for (uint32_t i = 0; i < n; i++)
        if (infos[i].version)
            return (int)i;
    return -1;
}

/* the made-up map: metres east and north of the GPS's place */
static const int8_t coast[] = { -120, -95, -90, -80, -62, -84, -40, -70, -22, -76, 5, -66, 30, -74, 60, -60, 95, -66, 127, -50 };
static const int8_t river[] = { 20, 100, 14, 70, 22, 45, 12, 22, 18, 0, 8, -20, 12, -45, 4, -67 };
static const int8_t way[] = { -127, -30, -80, -22, -45, -8, -10, 6, 30, 12, 70, 34, 127, 50 };
static const int8_t way2[] = { -30, 110, -24, 60, -12, 20, -10, 6, -16, -30, -30, -68 };
static const struct { int8_t e, n; uint8_t kind; const char *name; } towns[] = {
    { -8, 9, SBX_MAP_LABEL_CITY, "Sampleton" }, { 34, 16, SBX_MAP_LABEL_TOWN, "East Mock" },
    { -50, -14, SBX_MAP_LABEL_TOWN, "Placeholder" }, { -26, 55, SBX_MAP_LABEL_TOWN, "Northfold" },
    { 60, -40, SBX_MAP_LABEL_VILLAGE, "Fakesby" }, { -60, 40, SBX_MAP_LABEL_VILLAGE, "Pretend Hill" },
    { 24, -58, SBX_MAP_LABEL_VILLAGE, "Shamport" },
};
#define UNIT 250                        /* the tables' metres */

static int at(int32_t e, int32_t n, int *x, int *y)
{
    struct asv o;
    int ox, oy;

    if (asv_set(&o, gps.lat_e6, gps.lon_e6, 1, 2, 2) || asv_xy(&view, o.lat, o.lon, &ox, &oy))
        return -1;
    *x = ox + e / (int32_t)view.mpp;
    *y = oy - n / (int32_t)view.mpp;
    return *x < -20000 || *x > 20000 || *y < -20000 || *y > 20000 ? -1 : 0;
}

typedef void (*seg_fn)(void *ctx, uint8_t kind, int16_t x0, int16_t y0, int16_t x1, int16_t y1);

static void run(seg_fn seg, void *ctx, uint8_t kind, const int8_t *p, int n)
{
    int x0, y0, x1, y1;

    for (int i = 0; i + 3 < n; i += 2)
        if (!at(p[i] * UNIT, p[i + 1] * UNIT, &x0, &y0) && !at(p[i + 2] * UNIT, p[i + 3] * UNIT, &x1, &y1))
            seg(ctx, kind, (int16_t)x0, (int16_t)y0, (int16_t)x1, (int16_t)y1);
}

int sbx_mapfile_draw_in(void *work, uint32_t work_len, const struct sbx_mapsrc *src, const struct sbx_mapinfo2 *info,
                        void *ctx, void (*segment)(void *ctx, uint8_t kind, int16_t x0, int16_t y0, int16_t x1, int16_t y1),
                        void (*label)(void *ctx, uint8_t kind, int16_t x, int16_t y, const uint8_t *text, uint8_t len),
                        struct sbx_mapstats *stats)
{
    int x0, y0, x1, y1;

    (void)work, (void)work_len, (void)src, (void)info, (void)stats;
    for (int t = 0; t < (int)(sizeof towns / sizeof towns[0]); t++) {   /* each town's lanes, and a road to the next */
        int e = towns[t].e * UNIT, n = towns[t].n * UNIT, half = towns[t].kind == SBX_MAP_LABEL_CITY ? 2600 : 1300;
        int u = (t + 1) % (int)(sizeof towns / sizeof towns[0]);
        const int8_t road[] = { towns[t].e, towns[t].n, (int8_t)((towns[t].e + towns[u].e) / 2 + 5),
                                (int8_t)((towns[t].n + towns[u].n) / 2 - 4), towns[u].e, towns[u].n };

        for (int d = -half; view.mpp <= 100 && d <= half; d += 260) {
            if (!at(e + d, n - half + (d & 511), &x0, &y0) && !at(e + d + d / 5, n + half - (d & 255), &x1, &y1))
                segment(ctx, SBX_MAP_ROAD_MINOR, (int16_t)x0, (int16_t)y0, (int16_t)x1, (int16_t)y1);
            if (!at(e - half + (d & 255), n + d, &x0, &y0) && !at(e + half - (d & 511), n + d - d / 6, &x1, &y1))
                segment(ctx, SBX_MAP_ROAD_MINOR, (int16_t)x0, (int16_t)y0, (int16_t)x1, (int16_t)y1);
        }
        run(segment, ctx, SBX_MAP_ROAD_MAJOR, road, 6);
    }
    run(segment, ctx, SBX_MAP_WATER, river, sizeof river);
    run(segment, ctx, SBX_MAP_COAST, coast, sizeof coast);
    run(segment, ctx, SBX_MAP_HIGHWAY, way, sizeof way);
    run(segment, ctx, SBX_MAP_HIGHWAY, way2, sizeof way2);
    for (int t = 0; label && t < (int)(sizeof towns / sizeof towns[0]); t++)
        if (!at(towns[t].e * UNIT, towns[t].n * UNIT, &x0, &y0) && x0 >= 0 && y0 >= 0 && x0 < view.w && y0 < view.h)
            label(ctx, towns[t].kind, (int16_t)x0, (int16_t)y0, (const uint8_t *)towns[t].name, (uint8_t)strlen(towns[t].name));
    return 0;
}
