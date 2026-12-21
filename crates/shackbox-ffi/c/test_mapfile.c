/* Host check of the map-file C interface the way the ShackBox firmware
 * would call it: the made-up tiled map (tools/mapbake/tests/ocean-tiles.o7m,
 * open water at 30 N 40 W) read through size/read callbacks, opened,
 * verified, drawn at two scales with lent memory, and a damaged tile
 * refused.
 *   make -C crates/shackbox-ffi/c test_mapfile && ./test_mapfile */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_map.h"
#include "shackbox_mapfile.h"

static uint8_t data[65536];
static uint32_t len;
static uint32_t reads;

static uint32_t size_cb(void *ctx) { (void)ctx; return len; }
static uint32_t read_cb(void *ctx, uint32_t off, uint8_t *buf, uint32_t n)
{
    (void)ctx;
    reads++;
    if (off >= len) return 0;
    if (n > len - off) n = len - off;
    memcpy(buf, data + off, n);
    return n;
}

struct seen { int segs, coast, outside, labels, city; };

static void on_seg(void *ctx, uint8_t kind, int16_t x0, int16_t y0, int16_t x1, int16_t y1)
{
    struct seen *s = ctx;
    s->segs++;
    if (kind == SBX_MAP_COAST) s->coast++;
    if (x0 < 0 || x0 >= 480 || x1 < 0 || x1 >= 480 || y0 < 0 || y0 >= 272 || y1 < 0 || y1 >= 272) s->outside++;
}

static void on_label(void *ctx, uint8_t kind, int16_t x, int16_t y, const uint8_t *text, uint8_t n)
{
    struct seen *s = ctx;
    (void)x; (void)y;
    s->labels++;
    if (kind == SBX_MAP_LABEL_CITY && n == 12 && memcmp(text, "Port Nowhere", 12) == 0) s->city++;
}

#define CHECK(c) do { if (!(c)) { printf("FAIL mapfile: %s (line %d)\n", #c, __LINE__); return 1; } } while (0)

int main(void)
{
    FILE *f = fopen("../../../tools/mapbake/tests/ocean-tiles.o7m", "rb");
    if (!f) { printf("FAIL mapfile: no test file\n"); return 1; }
    len = (uint32_t)fread(data, 1, sizeof data, f);
    fclose(f);
    struct sbx_mapsrc src = { size_cb, read_cb, 0 };
    struct sbx_mapinfo2 info;
    CHECK(sizeof info == 132);
    CHECK(sbx_mapfile_open2(&src, &info) == 0);
    CHECK(info.version == 2 && info.nlevels == 4);
    CHECK(info.credit_len == 30 && memcmp(info.credit, "(c) OpenStreetMap contributors", 30) == 0);
    struct sbx_mapinfo old;
    CHECK(sbx_mapfile_open(&src, &old) == -3);

    uint32_t wl = sbx_mapfile_work_min();
    CHECK(wl == 1280);
    uint8_t *work = malloc(4096);
    CHECK(sbx_mapfile_verify_in(work, wl, &src, &info) == 0);

    struct sbx_mapstats st;
    struct seen near = { 0 }, far = { 0 };
    CHECK(sbx_mapfile_draw_in(work, wl, &src, &info, &near, on_seg, on_label, &st) == -8);
    CHECK(sbx_map_set_view(30030000, -40030000, 12, 480, 272) == 0);
    CHECK(sbx_mapfile_draw_in(work, wl - 1, &src, &info, &near, on_seg, on_label, &st) == -9);
    CHECK(sbx_mapfile_draw_in(work, wl, &src, &info, &near, on_seg, on_label, &st) == 0);
    CHECK(st.level == 0 && st.tiles >= 6 && near.segs > 100 && near.coast > 0 && near.outside == 0 && near.city == 1);
    uint32_t small_reads = st.reads;
    CHECK(sbx_mapfile_draw_in(work, 4096, &src, &info, 0, 0, 0, &st) == 0);
    CHECK(st.reads < small_reads);
    CHECK(sbx_mapfile_level(&info, 200) == 2);
    CHECK(sbx_map_set_view(30030000, -40030000, 200, 480, 272) == 0);
    CHECK(sbx_mapfile_draw_in(work, wl, &src, &info, &far, on_seg, on_label, &st) == 0);
    CHECK(st.level == 2 && far.segs > 0 && far.segs < near.segs && far.labels <= near.labels);

    struct sbx_mapinfo2 list[2] = { { 0 }, info };
    CHECK(sbx_mapfile_pick2(list, 2, 30010000, -40010000) == 1);
    CHECK(sbx_mapfile_pick2(list, 2, 0, 0) == -1);

    /* A damaged tile: refused, not drawn as garbage. The last tile is
     * level 3's, which a street view never reads; the first is level 0's. */
    data[len - 10] ^= 1;
    CHECK(sbx_mapfile_verify_in(work, wl, &src, &info) == -5);
    CHECK(sbx_map_set_view(30030000, -40030000, 12, 480, 272) == 0);
    CHECK(sbx_mapfile_draw_in(work, wl, &src, &info, 0, 0, 0, &st) == 0);
    data[len - 10] ^= 1;
    uint32_t first_tile = 136 + info.index_len + 5;
    data[first_tile] ^= 1;
    CHECK(sbx_mapfile_draw_in(work, wl, &src, &info, 0, 0, 0, &st) == -5);
    data[first_tile] ^= 1;
    CHECK(sbx_mapfile_draw_in(work, wl, &src, &info, 0, 0, 0, &st) == 0);
    /* And a damaged index fails to open. */
    data[140] ^= 1;
    CHECK(sbx_mapfile_open2(&src, &info) == -5);
    free(work);
    printf("mapfile: ok\n");
    return 0;
}
