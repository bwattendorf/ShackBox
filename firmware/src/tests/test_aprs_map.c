/* aprs_map.c: the street map under the APRS map, drawn into a buffer of
 * palette numbers. Run over the tiled fixture map
 * (tools/mapbake/tests/ocean-tiles.o7m: open water with a coast and the
 * city "Port Nowhere" at 30 N 40 W) through the real reader and geometry
 * in the host library (sbx_mapfile_*, sbx_map_*). No RTOS, LVGL or card. */
#include "host.h"
#include "../app/aprs_map.c"
#include "shackbox_map.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the fixture's centre and a street-level scale, as the ffi C test uses */
#define CLAT 30030000
#define CLON (-40030000)
#define MPP  12u

/* the window: a little smaller than the APRS radar (404 x 204) so the test
 * also proves a non-480 window works */
#define W 404
#define H 204

static uint8_t data[65536];
static uint32_t flen;

static uint32_t size_cb(void *ctx) { (void)ctx; return flen; }
static uint32_t read_cb(void *ctx, uint32_t off, uint8_t *buf, uint32_t n)
{
    (void)ctx;
    if (off >= flen)
        return 0;
    if (n > flen - off)
        n = flen - off;
    memcpy(buf, data + off, n);
    return n;
}

static uint8_t fb_px[W * H];
static struct aprs_map_fb fb = { fb_px, W, H };
static uint8_t work[8192] __attribute__((aligned(4)));

static int painted(void)
{
    int n = 0;

    for (int i = 0; i < W * H; i++)
        if (fb_px[i] != APRS_MAP_BG)
            n++;
    return n;
}

static void all_background(void)
{
    for (int i = 0; i < W * H; i++)
        if (fb_px[i] != APRS_MAP_BG) {
            CHECK(fb_px[i] == APRS_MAP_BG);
            return;
        }
    CHECK(1);
}

int main(void)
{
    FILE *f = fopen(APRS_MAP_FIXTURE, "rb");
    struct sbx_mapsrc src = { size_cb, read_cb, 0 };
    struct sbx_mapsrc srcs[2];
    struct sbx_mapinfo2 info, infos[2];
    struct aprs_map_result out;
    uint32_t wl;

    if (!f) {
        printf("aprs_map       1 checks, 1 failed (no fixture %s)\n", APRS_MAP_FIXTURE);
        return 1;
    }
    flen = (uint32_t)fread(data, 1, sizeof data, f);
    fclose(f);
    CHECK(sbx_mapfile_open2(&src, &info) == 0);
    CHECK(info.version == 2);
    wl = sbx_mapfile_work_min();

    srcs[0] = src;
    infos[0] = info;

    /* no GPS fix: the dark map background only, no file read */
    CHECK_EQ(aprs_map_draw(work, sizeof work, srcs, infos, 1, 0, CLAT, CLON, MPP, &fb, &out), 0);
    CHECK_EQ(out.has_map, 0);
    all_background();

    /* a fix over the fixture: the street map is drawn, pixels painted, the
     * ODbL credit carried out, our place at the window's centre */
    CHECK_EQ(aprs_map_draw(work, sizeof work, srcs, infos, 1, 1, CLAT, CLON, MPP, &fb, &out), 0);
    CHECK_EQ(out.has_map, 1);
    CHECK_EQ(out.which, 0);
    CHECK_EQ(out.damaged, 0);
    CHECK(painted() > 50);
    CHECK_EQ(out.credit_len, 30);
    CHECK(memcmp(out.credit, "(c) OpenStreetMap contributors", 30) == 0);
    {   /* its town's name, on the buffer, and every pixel one of the palette */
        int bad = 0, port = 0;

        CHECK(out.n_towns >= 1 && out.n_towns <= APRS_MAP_TOWNS);
        for (int i = 0; i < out.n_towns; i++) {
            port += !strcmp(out.town[i].name, "Port Nowhere");
            bad += out.town[i].x < 0 || out.town[i].x >= W || out.town[i].y < 0 || out.town[i].y >= H;
            bad += i && rank(out.town[i].kind) < rank(out.town[i - 1].kind);
        }
        CHECK_EQ(port, 1);
        for (int i = 0; i < W * H; i++)
            bad += fb_px[i] >= APRS_MAP_COLOURS;
        CHECK_EQ(bad, 0);
    }
    {   /* the radar's own place is the window centre, as the dots' window */
        int16_t x = -1, y = -1;

        CHECK_EQ(sbx_map_to_screen(CLAT, CLON, &x, &y), 0);
        CHECK_EQ(x, W / 2);
        CHECK_EQ(y, H / 2);
    }

    /* a place no file covers: nothing drawn, no crash, the background kept */
    CHECK_EQ(aprs_map_draw(work, sizeof work, srcs, infos, 1, 1, 0, 0, MPP, &fb, &out), 0);
    CHECK_EQ(out.has_map, 0);
    CHECK_EQ(out.which, -1);
    all_background();

    /* pick: the smallest file covering the place, or -1; a version-0 entry
     * (not opened) is skipped */
    infos[0].version = 0;               /* not opened */
    infos[1] = info;
    srcs[1] = src;
    CHECK_EQ(aprs_map_pick(infos, 2, CLAT, CLON), 1);
    CHECK_EQ(aprs_map_pick(infos, 2, 0, 0), -1);
    infos[0] = info;                    /* restore for later draws */

    /* work too small: the reader says so (-9), not a crash */
    CHECK_EQ(aprs_map_draw(work, wl - 1, srcs, infos, 1, 1, CLAT, CLON, MPP, &fb, &out), -9);

    /* a damaged first tile: the draw reports -5 and marks it damaged (the
     * page redraws or shows it); it tried, so has_map is set */
    {
        uint32_t first_tile = 136 + info.index_len + 5;

        data[first_tile] ^= 1;
        CHECK_EQ(aprs_map_draw(work, sizeof work, srcs, infos, 1, 1, CLAT, CLON, MPP, &fb, &out), -5);
        CHECK_EQ(out.damaged, 1);
        CHECK_EQ(out.has_map, 1);
        data[first_tile] ^= 1;
        CHECK_EQ(aprs_map_draw(work, sizeof work, srcs, infos, 1, 1, CLAT, CLON, MPP, &fb, &out), 0);
        CHECK_EQ(out.damaged, 0);
    }

    /* the view moved by a pixel or more: drawn again; a GPS standing still
     * (a few metres, at 20 m a pixel) is not */
    CHECK_EQ(aprs_map_moved(1, CLAT, CLON, 20, 1, CLAT, CLON, 20), 0);
    CHECK_EQ(aprs_map_moved(1, CLAT, CLON, 20, 1, CLAT + 90, CLON - 90, 20), 0);    /* 10 m */
    CHECK_EQ(aprs_map_moved(1, CLAT, CLON, 20, 1, CLAT + 180, CLON, 20), 1);
    CHECK_EQ(aprs_map_moved(1, CLAT, CLON, 20, 1, CLAT - 180, CLON, 20), 1);
    CHECK_EQ(aprs_map_moved(1, CLAT, CLON, 20, 1, CLAT, CLON + 180, 20), 1);
    CHECK_EQ(aprs_map_moved(1, CLAT, CLON, 20, 1, CLAT + 5, CLON - 180, 20), 1);
    CHECK_EQ(aprs_map_moved(1, CLAT, CLON, 20, 1, CLAT, CLON, 40), 1);              /* IN, OUT */
    CHECK_EQ(aprs_map_moved(0, 0, 0, 20, 1, 0, 0, 20), 1);                          /* a fix, or lost */
    CHECK_EQ(aprs_map_moved(1, CLAT, CLON, 20, 0, 0, 0, 20), 1);
    CHECK_EQ(aprs_map_moved(0, 1, 1, 20, 0, 5000, 5000, 20), 0);
    CHECK_EQ(aprs_map_moved(1, -90000000, -180000000, 1, 1, 90000000, 180000000, 1), 1);

    {   /* more names than are kept: the biggest, the biggest first; a long one cut between letters */
        struct draw d = { &fb, &out };

        memset(&out, 0, sizeof out);
        for (int i = 0; i < 40; i++)
            town_cb(&d, (uint8_t)(i % 3 == 0 ? SBX_MAP_LABEL_HAMLET : i % 3 == 1 ? SBX_MAP_LABEL_TOWN : 0), (int16_t)i, 5,
                    (const uint8_t *)"T", 1);
        town_cb(&d, SBX_MAP_LABEL_CITY, 7, 8, (const uint8_t *)"abcdefghijklmnopqrstuv\xC3\xA9xyz", 27);
        CHECK_EQ(out.n_towns, APRS_MAP_TOWNS);
        CHECK_EQ(out.town[0].kind, SBX_MAP_LABEL_CITY);
        CHECK(!strcmp(out.town[0].name, "abcdefghijklmnopqrstuv"));
        CHECK_EQ(out.town[1].kind, SBX_MAP_LABEL_TOWN);
        CHECK_EQ(out.town[1].x, 1);                         /* the first come of its size */
        for (int i = 1; i < APRS_MAP_TOWNS; i++)
            CHECK_EQ(out.town[i].kind, SBX_MAP_LABEL_TOWN);
    }
    return check_done("aprs_map");
}
