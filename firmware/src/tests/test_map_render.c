/* MAP's drawing (apps/map/map_render.c) reads of a street map only what it
 * draws. It once checked every tile of the file in one go in the remote
 * task, with nobody using the answer: a 47 MB map took longer than the
 * watchdog's 5 s, and MAP.BIN was stopped at every start (seen on a radio,
 * 2026-12-30). The map library and the card are made up here; the file is
 * as big as that one. A wide view reads for seconds (4.5 s on that radio),
 * so the reads feed the watchdog, are few, and the drawing is not repeated
 * every 2 s with nothing changed. The view waits for the first GPS fix. */
#include "host.h"
#define APP_KIT_H                       /* its one call here: the rest wants LVGL */
void app_kit_waiting(void);
#define LIB_H                           /* lib.h is the radio's C library: the host has its own */
int format(char *out, int size, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
#include "fat.h"
#include "sd_paths.h"
#include "shackbox_map.h"
#include "shackbox_mapfile.h"
#include "world_st.h"
#include "../apps/map/map_draw.c"
#include "../apps/map/map_render.c"

#define BIG 47055715u
#define TILE 20000u

static uint32_t bytes;                  /* read off the card */
static int draws, reads, feeds;
static int32_t seen_lat;

int sdp_each(int sdp, void (*cb)(const char *, uint32_t, int, void *), void *ctx)
{
    (void)sdp;
    cb("SNE.O7M", BIG, 0, ctx);
    cb("RI.O7M", BIG, 0, ctx);
    cb("NOTE.TXT", 10, 0, ctx);
    return 0;
}
int sdp_find(int sdp, const char *name, uint32_t *dir, uint32_t *cluster, uint32_t *size)
{
    (void)sdp;
    (void)name;
    *dir = 1;
    *cluster = 2;
    *size = BIG;
    return 0;
}
void fat_reader_open(struct fat_reader *r, uint32_t cluster, uint32_t size) { (void)r; (void)cluster; (void)size; }
int fat_read_at(struct fat_reader *r, uint32_t off, uint8_t *buf, uint32_t n)
{
    (void)r;
    CHECK(off < BIG);
    memset(buf, 0, n);
    bytes += n;
    reads++;
    CHECK(n <= BIG - off);
    return 0;
}

static void take(const struct sbx_mapsrc *s, uint32_t from, uint32_t to)
{
    static uint8_t b[512];

    for (; from < to; from += 512)
        s->read(s->ctx, from, b, 512);
}
int sbx_mapfile_open2(const struct sbx_mapsrc *s, struct sbx_mapinfo2 *i)
{
    CHECK_EQ(s->size(s->ctx), BIG);
    take(s, 0, 512);
    memset(i, 0, sizeof *i);
    return 0;
}
int sbx_mapfile_verify_in(void *w, uint32_t n, const struct sbx_mapsrc *s, const struct sbx_mapinfo2 *i)
{
    (void)w; (void)n; (void)i;
    take(s, 0, BIG);
    return 0;
}
int sbx_mapfile_draw_in(void *w, uint32_t n, const struct sbx_mapsrc *s, const struct sbx_mapinfo2 *i, void *ctx,
                        void (*seg)(void *, uint8_t, int16_t, int16_t, int16_t, int16_t),
                        void (*label)(void *, uint8_t, int16_t, int16_t, const uint8_t *, uint8_t),
                        struct sbx_mapstats *st)
{
    (void)w; (void)n; (void)i; (void)label; (void)seg; (void)ctx; (void)st;
    draws++;
    take(s, 4096, 4096 + TILE);
    return 0;
}
int sbx_mapfile_pick2(const struct sbx_mapinfo2 *i, uint32_t n, int32_t lat, int32_t lon)
{
    (void)i; (void)n; (void)lat; (void)lon;
    return 0;
}

/* the geometry: nothing of it is looked at here */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
int sbx_map_set_view(int32_t lat_e6, int32_t lon_e6, uint32_t m_per_px, uint16_t width, uint16_t height) { seen_lat = lat_e6; return 0; }
void sbx_map_zoom_in(void) {  }
void sbx_map_zoom_out(void) {  }
void sbx_map_pan(int16_t dx, int16_t dy) {  }
int sbx_map_get_view(int32_t *lat_e6, int32_t *lon_e6, uint32_t *m_per_px) { return 0; }
int sbx_map_to_screen(int32_t lat_e6, int32_t lon_e6, int16_t *x, int16_t *y) { return -1; }
int sbx_map_scale_bar(uint16_t max_px, uint32_t *metres, uint16_t *px) { return -1; }
uint32_t sbx_map_distance_m(int32_t lat1_e6, int32_t lon1_e6, int32_t lat2_e6, int32_t lon2_e6) { return 0; }
uint16_t sbx_map_bearing_deg(int32_t lat1_e6, int32_t lon1_e6, int32_t lat2_e6, int32_t lon2_e6) { return 0; }
int wst_fade(const struct wst *s, uint32_t now_s) { return 0; }
#pragma GCC diagnostic pop
void app_kit_waiting(void) { feeds++; }

int main(void)
{
    static struct wst_list l;
    struct map_read r;
    uint8_t b[700];

    map_render_init();
    CHECK_EQ(map_render_scan_files(), 2);
    CHECK(bytes <= 8192);
    map_render_poll(1);
    CHECK_EQ(seen_lat, 0);              /* no fix yet */
    map_render_set_me(1, 41900000, -71600000);
    map_render_poll(1);
    CHECK_EQ(seen_lat, 41900000);       /* it came: the map goes there by itself */
    map_render_set_me(1, 42000000, -71600000);
    map_render_poll(1);
    CHECK_EQ(seen_lat, 41900000);       /* once: then it stays where it is */
    CHECK_EQ(draws, 3);
    draws = 0;
    l.n = 1;
    map_render_set_stations(&l);
    reads = feeds = 0;
    for (uint32_t s = 1; s < 60; s += 2) {
        uint32_t before = bytes;

        map_render_poll(s);
        CHECK(bytes - before <= TILE + 1024);       /* the tiles drawn, nothing more */
    }
    CHECK_EQ(draws, 29);                /* a station's fades: every 2 s, from 1 s on */
    CHECK_EQ(reads, feeds);
    l.n = 0;
    map_render_poll(100);
    CHECK_EQ(draws, 29);                /* none, and nothing changed: not again */
    reads = 0;
    CHECK_EQ(src_read(&meta[0], 1000, b, 700), 700);
    CHECK_EQ(reads, 1);
    CHECK_EQ(src_read(&meta[0], BIG - 100, b, 700), 100);      /* the file's end */
    CHECK_EQ(src_read(&meta[0], BIG, b, 10), 0);
    map_render_read(&r);
    CHECK_EQ(r.has_map, 1);
    CHECK_EQ(r.gen, 32);
    return check_done("test_map_render");
}
