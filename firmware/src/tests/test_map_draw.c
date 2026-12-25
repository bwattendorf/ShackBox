/* map_draw.c: the MAP app's drawing and text formatting, on a small
 * frame buffer (no RTOS, no LVGL, no card). */
#include "host.h"
#include "../apps/map/map_draw.c"

#define W 40
#define H 24
static uint16_t buf[W * H];
static struct map_fb fb = { buf, W, H };

static int painted(uint16_t rgb)
{
    int n = 0;

    for (int i = 0; i < W * H; i++)
        if (buf[i] == rgb)
            n++;
    return n;
}

static void clears_the_whole_buffer(void)
{
    map_draw_clear(&fb, MAP_C_BG);
    CHECK_EQ(painted(MAP_C_BG), W * H);
    map_draw_clear(&fb, MAP_C_WATER);
    CHECK_EQ(painted(MAP_C_WATER), W * H);
}

static void a_segment_is_drawn_and_clipped(void)
{
    map_draw_clear(&fb, MAP_C_BG);
    /* a horizontal line across the middle, half 0 (one pixel high) */
    map_draw_seg(&fb, 0, 12, W - 1, 12, 0, MAP_C_MINOR);
    CHECK_EQ(painted(MAP_C_MINOR), W);
    CHECK_EQ(buf[12 * W + 0], MAP_C_MINOR);
    CHECK_EQ(buf[12 * W + (W - 1)], MAP_C_MINOR);
    CHECK_EQ(buf[11 * W + 5], MAP_C_BG);
    /* wholly off the top: nothing painted, no crash */
    map_draw_clear(&fb, MAP_C_BG);
    map_draw_seg(&fb, 5, -50, 20, -40, 1, MAP_C_HIWAY);
    CHECK_EQ(painted(MAP_C_HIWAY), 0);
    /* partly off the left edge: only the on-screen part */
    map_draw_clear(&fb, MAP_C_BG);
    map_draw_seg(&fb, -10, 6, 10, 6, 0, MAP_C_MAJOR);
    CHECK_EQ(painted(MAP_C_MAJOR), 11);         /* x = 0..10 */
}

static void a_highway_is_wider_than_a_minor_road(void)
{
    map_draw_clear(&fb, MAP_C_BG);
    map_draw_map_seg(&fb, SBX_MAP_HIGHWAY, 2, 12, W - 3, 12);
    int hiway = painted(MAP_C_HIWAY);

    map_draw_clear(&fb, MAP_C_BG);
    map_draw_map_seg(&fb, SBX_MAP_ROAD_MINOR, 2, 12, W - 3, 12);
    int minor = painted(MAP_C_MINOR);

    CHECK(hiway > minor);               /* half 1 vs half 0 */
    CHECK_EQ(minor, W - 4);
}

static void a_dot_a_ring_and_a_cross(void)
{
    map_draw_clear(&fb, MAP_C_BG);
    map_draw_dot(&fb, 20, 12, 2, MAP_C_ST_APRS);
    CHECK_EQ(painted(MAP_C_ST_APRS), 25);       /* side 5 */

    map_draw_clear(&fb, MAP_C_BG);
    map_draw_ring(&fb, 20, 12, 3, MAP_C_FOCUS);
    /* a hollow square of side 7: perimeter 4*7 - 4 = 24 */
    CHECK_EQ(painted(MAP_C_FOCUS), 24);
    CHECK_EQ(buf[12 * W + 20], MAP_C_BG);       /* the middle is clear */

    map_draw_clear(&fb, MAP_C_BG);
    map_draw_cross(&fb, 20, 12, 4, MAP_C_ME);
    CHECK(painted(MAP_C_ME) >= 9);
    CHECK_EQ(buf[12 * W + 20], MAP_C_ME);
}

static void a_scale_bar(void)
{
    map_draw_clear(&fb, MAP_C_BG);
    map_draw_scalebar(&fb, 3, 20, 10, MAP_C_SCALE);
    CHECK_EQ(buf[20 * W + 3], MAP_C_SCALE);
    CHECK_EQ(buf[20 * W + 13], MAP_C_SCALE);
    CHECK_EQ(buf[17 * W + 3], MAP_C_SCALE);     /* the left tick, 3 up */
}

static void distances_read_well(void)
{
    char s[24];

    map_fmt_distance(0, s, sizeof s);
    CHECK_STR(s, "0 m");
    map_fmt_distance(850, s, sizeof s);
    CHECK_STR(s, "850 m");
    map_fmt_distance(999, s, sizeof s);
    CHECK_STR(s, "999 m");
    map_fmt_distance(1000, s, sizeof s);
    CHECK_STR(s, "1.0 km");
    map_fmt_distance(12345, s, sizeof s);
    CHECK_STR(s, "12.3 km");
    map_fmt_distance(99949, s, sizeof s);
    CHECK_STR(s, "99.9 km");
    map_fmt_distance(123456, s, sizeof s);      /* >= 100 km: whole km, rounded */
    CHECK_STR(s, "123 km");
    map_fmt_distance(4000075, s, sizeof s);
    CHECK_STR(s, "4000 km");
    /* a tiny buffer never overruns */
    char t[4];
    map_fmt_distance(12345, t, sizeof t);
    CHECK_EQ(t[3], 0);
}

static void bearings_and_the_compass(void)
{
    char s[16];

    map_fmt_bearing(0, s, sizeof s);
    CHECK_STR(s, "000 N");
    map_fmt_bearing(45, s, sizeof s);
    CHECK_STR(s, "045 NE");
    map_fmt_bearing(90, s, sizeof s);
    CHECK_STR(s, "090 E");
    map_fmt_bearing(220, s, sizeof s);
    CHECK_STR(s, "220 SW");
    map_fmt_bearing(359, s, sizeof s);
    CHECK_STR(s, "359 N");         /* 359 rounds to N */
    CHECK_STR(map_compass(0), "N");
    CHECK_STR(map_compass(23), "NE");
    CHECK_STR(map_compass(180), "S");
    CHECK_STR(map_compass(200), "S");
    CHECK_STR(map_compass(315), "NW");
    CHECK_STR(map_compass(337), "NW");
    CHECK_STR(map_compass(338), "N");
}

static void scale_labels(void)
{
    char s[16];

    map_fmt_scale(500, s, sizeof s);
    CHECK_STR(s, "500 m");
    map_fmt_scale(5000, s, sizeof s);
    CHECK_STR(s, "5 km");
    map_fmt_scale(200000, s, sizeof s);
    CHECK_STR(s, "200 km");
}

static void the_kind_colours_and_src_colours(void)
{
    CHECK_EQ(map_draw_kind_colour(SBX_MAP_WATER), MAP_C_WATER);
    CHECK_EQ(map_draw_kind_colour(SBX_MAP_COAST), MAP_C_COAST);
    CHECK_EQ(map_draw_kind_colour(99), 0);
    CHECK_EQ(map_draw_src_colour(WST_APRS), MAP_C_ST_APRS);
    CHECK_EQ(map_draw_src_colour(WST_FT8), MAP_C_ST_FT8);
    CHECK_EQ(map_draw_src_colour(99), MAP_C_ST_APRS);   /* unknown: APRS's */
}

int main(void)
{
    clears_the_whole_buffer();
    a_segment_is_drawn_and_clipped();
    a_highway_is_wider_than_a_minor_road();
    a_dot_a_ring_and_a_cross();
    a_scale_bar();
    distances_read_well();
    bearings_and_the_compass();
    scale_labels();
    the_kind_colours_and_src_colours();
    return check_done("map_draw");
}
