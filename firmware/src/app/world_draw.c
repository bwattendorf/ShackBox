/* The world map as a page draws it: see world_draw.h */
#include "lib.h"
#include "gps.h"
#include "maiden.h"
#include "settings.h"
#include "theme.h"
#include "timeset.h"
#include "utc_clock.h"
#include "world_draw.h"
#include "world_file.h"

#define BAND_H  4                       /* map rows drawn at a time */
#define GRID    30                      /* degrees between grid lines */
#define RGB565(r, g, b) (uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

/* the map's colours with no map file: the sea */
static const uint8_t plain_sea[3] = { 16, 44, 84 };
/* The map is drawn by its object's draw event, BAND_H rows at a time
 * from this buffer: with LVGL 9.2's software renderer and no OS
 * (lv_conf.h: LV_USE_OS NONE) a draw task runs as it is made
 * (lv_draw_finalize_task_creation -> lv_draw_dispatch), so the buffer is
 * free again when lv_draw_image returns. The whole map in RGB565 would
 * be 130 KB; this is 2.9 KB, and WORLD.MAP's 32 KB of pixels. */
static uint16_t band[WMAP_W * BAND_H];
static lv_image_dsc_t band_dsc;
static struct wmap_shade shade;
static uint16_t pal[4][WMAP_COLOURS], pal_grid[4][WMAP_COLOURS];    /* by SUN_DAY .. SUN_NIGHT */

static struct {
    int have_sun;                       /* the time is known: shade and the sun's place */
    struct sun_pos sun;
    int have_me;
    int32_t me_lat, me_lon;
    int pal_from;                       /* the palette made from: 0 none yet, 1 plain, 2 the file */
    int32_t minute;                     /* the shading's minute (UTC day), -1 none */
} w;

/* the colour @rgb at the sun's @level, and with the grid over it */
static void make_colour(int i, const uint8_t rgb[3])
{
    /* day; the gray line a little darker and warmer; then darker and bluer */
    static const uint8_t keep[4] = { 255, 150, 100, 70 };
    static const uint8_t blue[4] = { 0, 4, 10, 16 };

    for (int l = 0; l < 4; l++) {
        int r = rgb[0] * keep[l] / 255 + (l == 1 ? 10 : 0), g = rgb[1] * keep[l] / 255,
            b = rgb[2] * keep[l] / 255 + blue[l];
        int gr = r + (200 - r) / 4, gg = g + (210 - g) / 4, gb = b + (220 - b) / 4;

        r = r > 255 ? 255 : r;
        b = b > 255 ? 255 : b;
        pal[l][i] = RGB565(r, g, b);
        pal_grid[l][i] = RGB565(gr, gg, gb);
    }
}

static void make_palette(void)
{
    const uint8_t *px = world_file_px();
    const struct wmap_info *info = world_file_info();
    int from = px ? 2 : 1;

    if (w.pal_from == from)
        return;
    w.pal_from = from;
    for (int i = 0; i < WMAP_COLOURS; i++)
        make_colour(i, px && i < info->colours ? info->rgb[i] : plain_sea);
}

/* the map's rows @y0 .. @y0 + @n - 1 into the band */
static void fill_band(const uint8_t *px, int y0, int n)
{
    for (int r = 0; r < n; r++) {
        int y = y0 + r, grid_row = y % GRID == 0;
        uint16_t *o = &band[r * WMAP_W];

        for (int x = 0; x < WMAP_W; x++) {
            int c = px ? wmap_px(px, x, y) : 0, l = w.have_sun ? wmap_shade_at(&shade, x, y) : SUN_DAY;

            o[x] = grid_row || x % GRID == 0 ? pal_grid[l][c] : pal[l][c];
        }
    }
}

int world_draw_overlap(lv_area_t *out, const lv_area_t *a, const lv_area_t *b)
{
    out->x1 = a->x1 > b->x1 ? a->x1 : b->x1;
    out->y1 = a->y1 > b->y1 ? a->y1 : b->y1;
    out->x2 = a->x2 < b->x2 ? a->x2 : b->x2;
    out->y2 = a->y2 < b->y2 ? a->y2 : b->y2;
    return out->x1 <= out->x2 && out->y1 <= out->y2;
}

void world_draw_dot(lv_layer_t *layer, const lv_area_t *clip, int cx, int cy, int r, uint32_t colour, int opa,
                    int hollow)
{
    lv_draw_rect_dsc_t d;
    lv_area_t a = { cx - r, cy - r, cx + r, cy + r }, in;

    if (!world_draw_overlap(&in, &a, clip))
        return;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_opa = hollow ? LV_OPA_TRANSP : (lv_opa_t)opa;
    d.bg_color = ui_c(colour);
    d.border_width = 1;
    d.border_color = hollow ? ui_c(colour) : lv_color_black();
    d.border_opa = (lv_opa_t)(hollow ? opa : opa / 2);
    lv_draw_rect(layer, &d, &a);
}

void world_draw_cross(lv_layer_t *layer, int cx, int cy, int r, uint32_t colour)
{
    lv_draw_line_dsc_t d;

    lv_draw_line_dsc_init(&d);
    d.color = ui_c(colour);
    d.width = 2;
    d.p1.x = cx - r;
    d.p1.y = cy;
    d.p2.x = cx + r;
    d.p2.y = cy;
    lv_draw_line(layer, &d);
    d.p1.x = d.p2.x = cx;
    d.p1.y = cy - r;
    d.p2.y = cy + r;
    lv_draw_line(layer, &d);
}

/* a thin line (@colour, opacity @opa); LVGL clips it to the layer */
void world_draw_line(lv_layer_t *layer, int x0, int y0, int x1, int y1, uint32_t colour, int opa)
{
    lv_draw_line_dsc_t d;

    lv_draw_line_dsc_init(&d);
    d.color = ui_c(colour);
    d.opa = (lv_opa_t)opa;
    d.width = 1;
    d.p1.x = x0;
    d.p1.y = y0;
    d.p2.x = x1;
    d.p2.y = y1;
    lv_draw_line(layer, &d);
}

void world_draw_map(lv_layer_t *layer, const lv_area_t *a, const lv_area_t *clip, int top)
{
    const uint8_t *px = world_file_px();
    int y0 = (clip->y1 - a->y1 + top) / BAND_H * BAND_H, y1 = clip->y2 - a->y1 + top;

    make_palette();
    for (int row = y0; row <= y1 && row < WMAP_H; row += BAND_H) {
        int n = WMAP_H - row < BAND_H ? WMAP_H - row : BAND_H;
        lv_draw_image_dsc_t d;
        lv_area_t ba = { a->x1, a->y1 - top + row, a->x1 + WMAP_W - 1, a->y1 - top + row + n - 1 };

        fill_band(px, row, n);
        band_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        band_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        band_dsc.header.w = WMAP_W;
        band_dsc.header.h = (uint32_t)n;
        band_dsc.header.stride = WMAP_W * 2;
        band_dsc.data_size = (uint32_t)(WMAP_W * 2 * n);
        band_dsc.data = (const uint8_t *)band;
        lv_draw_image_dsc_init(&d);
        d.src = &band_dsc;
        lv_draw_image(layer, &d, &ba);
    }
}

void world_draw_us(lv_layer_t *layer, const lv_area_t *a, const lv_area_t *clip, int top)
{
    int x, y;

    if (w.have_sun) {
        wmap_xy(w.sun.lat_e6, w.sun.lon_e6, WMAP_W, WMAP_H, &x, &y);
        world_draw_dot(layer, clip, a->x1 + x, a->y1 - top + y, 5, 0xFFE040, LV_OPA_COVER, 0);
    }
    if (w.have_me) {
        wmap_xy(w.me_lat, w.me_lon, WMAP_W, WMAP_H, &x, &y);
        world_draw_cross(layer, a->x1 + x, a->y1 - top + y, 5, 0xFFFFFF);
    }
}

void world_draw_begin(void)
{
    memset(&w, 0, sizeof w);
    w.minute = -1;
}

const struct sun_pos *world_draw_sun(void)
{
    return w.have_sun ? &w.sun : 0;
}

int world_draw_me(int32_t *lat_e6, int32_t *lon_e6)
{
    *lat_e6 = w.me_lat;
    *lon_e6 = w.me_lon;
    return w.have_me;
}

int world_draw_poll(void)
{
    uint32_t utc;
    int redraw = 0;

    /* the sun: from the UTC now, a new shading each minute */
    if ((utc = utc_clock_unix()) != 0) {
        int32_t minute = (int32_t)(utc / 60 % 1440);

        if (minute != w.minute || !w.have_sun) {
            struct timeset_tm tm;

            timeset_civil(utc, &tm);
            if (!sun_subsolar(tm.year, tm.month, tm.day, (int)(utc % 86400), &w.sun)) {
                wmap_shade_init(&shade, &w.sun);
                w.have_sun = 1;
                w.minute = minute;
                redraw = 1;
            }
        }
    } else if (w.have_sun) {
        w.have_sun = 0;
        w.minute = -1;
        redraw = 1;
    }
    /* our place: the GPS's fix, else the grid set */
    {
        struct settings set;
        int32_t lat = 0, lon = 0;
        int have;

        settings_get(&set);
        if (gps.on && gps.fix) {
            lat = gps.lat_e6;
            lon = gps.lon_e6;
            have = 1;
        } else {
            char g[5] = { set.ft8_grid[0], set.ft8_grid[1], set.ft8_grid[2], set.ft8_grid[3], 0 };

            have = !maiden_pos(g, &lat, &lon);
        }
        if (have != w.have_me || (have && (lat / 500000 != w.me_lat / 500000 || lon / 500000 != w.me_lon / 500000)))
            redraw = 1;
        w.have_me = have;
        w.me_lat = lat;
        w.me_lon = lon;
    }
    return redraw;
}
