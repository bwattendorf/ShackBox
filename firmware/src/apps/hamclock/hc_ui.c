/* The HamClock app's screen: see hc_ui.h */
#include "hc_ui.h"
#include <string.h>
#include "gps.h"
#include "hc_clock.h"
#include "hc_stations.h"
#include "input.h"
#include "keys.h"
#include "lookup_view.h"
#include "maiden.h"
#include "moon.h"
#include "settings.h"
#include "stn_touch.h"
#include "sun.h"
#include "timeset.h"
#include "world_map.h"
#include "world_st.h"

#define MAP_X   0
#define MAP_Y   0
#define PANEL_X (WMAP_W + 4)            /* 364 */
#define PANEL_W HC_PANEL_W
_Static_assert(PANEL_X + PANEL_W <= 480, "the panel ends on the screen");
#define BAND_H  4                       /* map rows drawn at a time */
#define GRID    30                      /* the lat/lon grid, degrees */

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

/* the station colours by source (world_st.h WST_FT8 .. WST_DV) */
static const uint32_t src_colour[WST_SRC_N] = { 0x40FF60, 0x40E0FF, 0xC060FF, 0xFFC040, 0xFF5050 };
static const uint8_t plain_sea[3] = { 20, 32, 56 };

static uint16_t band[WMAP_W * BAND_H];
static lv_image_dsc_t band_dsc;
static uint16_t pal[4][WMAP_COLOURS], pal_grid[4][WMAP_COLOURS];
static struct wmap_shade shade;
static struct wst_list stations;
static struct {
    const sbx_heard_spot *s;
    volatile int n;
    int have_own;
    int32_t lat, lon;
    int64_t as_of;
} heard;
#define HEARD_COLOUR 0xFF6FB5           /* the CLOCK page's */
/* the clock: set by the app's start (hc_ui_set_start_utc), which may come
 * before hc_ui_build, so it is kept out of u (which the build clears) */
static struct hc_clock clock;
/* what the app hands the screen (the card's files, the call to look up):
 * from the remote task (card_ready) or the GUI task, before or after
 * hc_ui_build, so it is kept out of u as well. A file's pointer and
 * length are set once, before its generation moves on. */
static struct {
    const char *volatile stations_csv;
    volatile uint32_t stations_gen;     /* moves on with each hc_ui_set_stations */
    volatile uint32_t too_big, too_big_max;     /* STATIONS.CSV's size when too big; 0 not */
    const uint8_t *volatile look_file;
    volatile uint32_t look_len;
    char look_call[LOOKUP_CALL_MAX + 1];
    /* the land outline (WORLD.MAP, hc_ui_set_land): its pixels (0 none)
       and colours, or why not */
    const uint8_t *volatile land_px;
    struct wmap_info land_info;
    const char *volatile land_note;
} in;

enum { VIEW_MAP, VIEW_LOOKUP };

static struct {
    lv_obj_t *root, *map, *note;
    lv_obj_t *utc, *date, *grid_l, *sun_l, *light_l, *moon_l, *count_l, *time_l, *file_l;
    struct hc_load load;                /* what the last STATIONS.CSV load made of it */
    uint32_t redraws, loads;            /* map redraws asked, STATIONS.CSV parses (hc_ui_state) */
    uint32_t loaded_gen;                /* in.stations_gen of the last parse */
    uint32_t last_s;                    /* the second the screen was last brought up to date */
    int ticked;                         /* brought up to date once since the build */
    lv_obj_t *look_box, *look_title, *look_line[LOOKUP_LINES], *look_none;
    void (*exit)(void);
    int view;
    int pal_from;                       /* 0 none, 1 plain, 2 the file */
    int have_sun, have_me;
    struct sun_pos sun;
    struct moon_pos moon;
    int32_t me_lat, me_lon;
    int32_t minute;                     /* the shading's minute of the UTC day, -1 none */
    int time_src;                       /* hc_clock.h HC_T_* */
    uint32_t utc_s;                     /* Unix seconds now; 0 not known */
    uint32_t now_s;                     /* a seconds clock for the station fade */
} u;

/* ------------------------------------------------------------- the map */

static void make_colour(int i, const uint8_t rgb[3])
{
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

/* The palette from WORLD.MAP's colours once the app has handed the land
 * over (hc_ui_set_land), as the CLOCK page makes it (app/world_ui.c);
 * without it one sea colour for every pixel (a grid-only map). */
static void make_palette(void)
{
    const uint8_t *px = in.land_px;
    int from = px ? 2 : 1;

    if (u.pal_from == from)
        return;
    u.pal_from = from;
    for (int i = 0; i < WMAP_COLOURS; i++)
        make_colour(i, px && i < in.land_info.colours ? in.land_info.rgb[i] : plain_sea);
}

/* the map's rows @y0 .. @y0 + @n - 1 into @out (WMAP_W a row), shaded by
 * the sun: @px's land (0: none, all sea) in its colours, the grid lighter */
static void fill_band(uint16_t *out, const uint8_t *px, int y0, int n)
{
    for (int r = 0; r < n; r++) {
        int y = y0 + r, grid_row = y % GRID == 0;
        uint16_t *o = &out[r * WMAP_W];

        for (int x = 0; x < WMAP_W; x++) {
            int c = px ? wmap_px(px, x, y) : 0, l = u.have_sun ? wmap_shade_at(&shade, x, y) : SUN_DAY;

            o[x] = grid_row || x % GRID == 0 ? pal_grid[l][c] : pal[l][c];
        }
    }
}

static int overlap(lv_area_t *out, const lv_area_t *a, const lv_area_t *b)
{
    out->x1 = a->x1 > b->x1 ? a->x1 : b->x1;
    out->y1 = a->y1 > b->y1 ? a->y1 : b->y1;
    out->x2 = a->x2 < b->x2 ? a->x2 : b->x2;
    out->y2 = a->y2 < b->y2 ? a->y2 : b->y2;
    return out->x1 <= out->x2 && out->y1 <= out->y2;
}

static void dot(lv_layer_t *layer, const lv_area_t *clip, int cx, int cy, int r, uint32_t colour, int opa,
                int hollow)
{
    lv_draw_rect_dsc_t d;
    lv_area_t a = { cx - r, cy - r, cx + r, cy + r }, in;

    if (!overlap(&in, &a, clip))
        return;
    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_opa = hollow ? LV_OPA_TRANSP : (lv_opa_t)opa;
    d.bg_color = lv_color_hex(colour);
    d.border_width = 1;
    d.border_color = hollow ? lv_color_hex(colour) : lv_color_black();
    d.border_opa = (lv_opa_t)(hollow ? opa : opa / 2);
    lv_draw_rect(layer, &d, &a);
}

static void mark(lv_layer_t *layer, int cx, int cy, int rr, uint32_t colour, int cross)
{
    lv_draw_line_dsc_t d;

    lv_draw_line_dsc_init(&d);
    d.color = lv_color_hex(colour);
    d.width = 2;
    if (cross) {
        d.p1.x = cx - rr; d.p1.y = cy; d.p2.x = cx + rr; d.p2.y = cy;
        lv_draw_line(layer, &d);
        d.p1.x = d.p2.x = cx; d.p1.y = cy - rr; d.p2.y = cy + rr;
        lv_draw_line(layer, &d);
    } else {                            /* a small ring for the moon */
        lv_draw_rect_dsc_t rd;
        lv_area_t a = { cx - rr, cy - rr, cx + rr, cy + rr };

        lv_draw_rect_dsc_init(&rd);
        rd.radius = LV_RADIUS_CIRCLE;
        rd.bg_opa = LV_OPA_TRANSP;
        rd.border_width = 2;
        rd.border_color = lv_color_hex(colour);
        rd.border_opa = LV_OPA_COVER;
        lv_draw_rect(layer, &rd, &a);
    }
}

static void on_map_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_obj_t *o = lv_event_get_target(e);
    const uint8_t *px = in.land_px;     /* 0: grid-only (no WORLD.MAP) */
    lv_area_t a, clip;
    int y0, y1, x, y;

    lv_obj_get_coords(o, &a);
    if (!overlap(&clip, &a, &layer->_clip_area))
        return;
    make_palette();
    y0 = (clip.y1 - a.y1) / BAND_H * BAND_H;
    y1 = clip.y2 - a.y1;
    for (int row = y0; row <= y1 && row < WMAP_H; row += BAND_H) {
        int n = WMAP_H - row < BAND_H ? WMAP_H - row : BAND_H;
        lv_draw_image_dsc_t d;
        lv_area_t ba = { a.x1, a.y1 + row, a.x1 + WMAP_W - 1, a.y1 + row + n - 1 };

        fill_band(band, px, row, n);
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
    /* the stations, the oldest first so the newest sit on top */
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < stations.n; i++) {
            const struct wst *s = &stations.s[i];
            int opa = wst_fade(s, u.now_s);

            if (!opa || (pass == 0) != (u.now_s - s->heard_s > WST_FADE_S))
                continue;
            wmap_xy(s->lat_e6, s->lon_e6, WMAP_W, WMAP_H, &x, &y);
            dot(layer, &clip, a.x1 + x, a.y1 + y, s->approx ? 3 : 2, src_colour[s->src], opa, s->approx);
        }
    /* who heard us, at what the time now makes of them */
    if (heard.n) {
        struct heard_mark mk[HEARD_MAX];
        int n = heard_draw_prep(heard.s, heard.n, heard.have_own, heard.lat, heard.lon, u.utc_s, heard.as_of, WMAP_W,
                                WMAP_H, mk, HEARD_MAX);

        for (int i = 0; i < n; i++) {
            if (mk[i].has_line) {
                lv_draw_line_dsc_t d;

                lv_draw_line_dsc_init(&d);
                d.color = lv_color_hex(HEARD_COLOUR);
                d.width = 1;
                d.opa = mk[i].opa;
                d.p1.x = a.x1 + mk[i].ox;
                d.p1.y = a.y1 + mk[i].oy;
                d.p2.x = a.x1 + mk[i].mx;
                d.p2.y = a.y1 + mk[i].my;
                lv_draw_line(layer, &d);
            }
            dot(layer, &clip, a.x1 + mk[i].mx, a.y1 + mk[i].my, 3, HEARD_COLOUR, mk[i].opa, 0);
        }
    }
    /* the moon (a gray ring), the sun (a filled disc), then us (a cross) */
    if (u.have_sun) {
        wmap_xy(u.moon.lat_e6, u.moon.lon_e6, WMAP_W, WMAP_H, &x, &y);
        mark(layer, a.x1 + x, a.y1 + y, 4, 0xC8D0E0, 0);
        wmap_xy(u.sun.lat_e6, u.sun.lon_e6, WMAP_W, WMAP_H, &x, &y);
        dot(layer, &clip, a.x1 + x, a.y1 + y, 5, 0xFFE040, LV_OPA_COVER, 0);
    }
    if (u.have_me) {
        wmap_xy(u.me_lat, u.me_lon, WMAP_W, WMAP_H, &x, &y);
        mark(layer, a.x1 + x, a.y1 + y, 5, 0xFFFFFF, 1);
    }
}

/* ------------------------------------------------------------- the texts */

/* what the sun's height at our place makes of the light there */
static const char *const light[] = { "Day", "Gray line", "Twilight", "Night" };

int hc_ui_too_wide(void)
{
    static const char *const fixed[] = { "Grid: none", "Sun: no grid", "Sun: no time", "Moon: no time", "2026-12-28",
                                         "Day", "Gray line", "Twilight", "Night" };
    char t[72];
    int n = 0;

#define WIDE(...) (lv_snprintf(t, sizeof t, __VA_ARGS__), \
                   lv_text_get_width(t, lv_strlen(t), &lv_font_montserrat_14, 0) > HC_PANEL_W)
    n += WIDE(HC_F_GRID, "MM88mm", "GPS");
    n += WIDE(HC_F_GRID, "MM88mm", "set");
    n += WIDE(HC_F_SUN, -88);
    n += WIDE(HC_F_MOON, -28, -168);
    n += WIDE(HC_F_COUNT, 888);
    for (unsigned i = 0; i < sizeof fixed / sizeof fixed[0]; i++)
        n += WIDE("%s", fixed[i]);
#undef WIDE
    return n + (lv_text_get_width("00:00:00", 8, &lv_font_montserrat_20, 0) > HC_PANEL_W);
}

static void texts(void)
{
    static const char *const from[] = {
        "", "Time: ShackBox's at the start (about); GPS starting",
        "Time: from the GPS", "Time: GPS lost, running on",
    };
    char t[72], g[12];
    struct settings set;
    int count = 0;

    settings_get(&set);
    if (u.utc_s) {
        struct timeset_tm tm;

        timeset_civil(u.utc_s, &tm);
        lv_snprintf(t, sizeof t, "%02d:%02d:%02d", tm.hh, tm.mm, tm.ss);
        lv_label_set_text(u.utc, t);
        lv_snprintf(t, sizeof t, "%04d-%02d-%02d", tm.year, tm.month, tm.day);
        lv_label_set_text(u.date, t);
    } else {
        lv_label_set_text(u.utc, "--");
        lv_label_set_text(u.date, "--");
    }
    lv_label_set_text(u.time_l, from[u.time_src]);
    if (in.too_big)
        lv_snprintf(t, sizeof t, "STATIONS.CSV: %lu bytes, too big (%lu at most): not shown",
                    (unsigned long)in.too_big, (unsigned long)in.too_big_max);
    else if (u.load.skipped || u.load.over)
        lv_snprintf(t, sizeof t, "STATIONS.CSV: %d lines skipped, %d past %d not shown", u.load.skipped,
                    u.load.over, WST_N);
    else
        t[0] = 0;
    lv_label_set_text(u.file_l, t);

    if (gps.on && gps.fix) {
        gps_grid(g);
        lv_snprintf(t, sizeof t, HC_F_GRID, g, "GPS");
    } else if (set.ft8_grid[0]) {
        lv_snprintf(t, sizeof t, HC_F_GRID, set.ft8_grid, "set");
    } else {
        lv_snprintf(t, sizeof t, "Grid: none");
    }
    lv_label_set_text(u.grid_l, t);

    if (u.have_sun && u.have_me) {
        int cd = sun_elev_cd(&u.sun, u.me_lat, u.me_lon);

        lv_snprintf(t, sizeof t, HC_F_SUN, (cd + (cd < 0 ? -50 : 50)) / 100);
        lv_label_set_text(u.light_l, light[sun_level(sun_sin_elev(&u.sun, u.me_lat, u.me_lon))]);
    } else {
        lv_label_set_text(u.light_l, "");
        lv_snprintf(t, sizeof t, "Sun: %s", u.have_sun ? "no grid" : "no time");
    }
    lv_label_set_text(u.sun_l, t);

    if (u.have_sun)
        lv_snprintf(t, sizeof t, HC_F_MOON, u.moon.lat_e6 / 1000000, u.moon.lon_e6 / 1000000);
    else
        lv_snprintf(t, sizeof t, "Moon: no time");
    lv_label_set_text(u.moon_l, t);

    for (int i = 0; i < stations.n; i++)
        if (wst_fade(&stations.s[i], u.now_s))
            count++;
    lv_snprintf(t, sizeof t, HC_F_COUNT, count);
    lv_label_set_text(u.count_l, t);
}

/* ------------------------------------------------------------- the lookup */

static void lookup_fill(void)
{
    char lines[LOOKUP_LINES][LOOKUP_LINE_MAX];
    char title[40];
    int found = 0, aprsfi = 0;

    memset(lines, 0, sizeof lines);     /* no call, or fewer records: empty lines */
    lv_snprintf(title, sizeof title, "LOOKUP  %s", in.look_call[0] ? in.look_call : "(no call)");
    lv_label_set_text(u.look_title, title);
    if (in.look_call[0])
        found = lookup_view_lines(in.look_file, in.look_len, in.look_call, u.utc_s, lines, &aprsfi);
    for (int i = 0; i < LOOKUP_LINES; i++)
        lv_label_set_text(u.look_line[i], lines[i]);
    /* Online lookups fetch nothing on this radio: every service (QRZ,
     * HamQTH, RadioID) is off until the operator sets it up in ShackBox,
     * and needs HTTPS, which this radio does not have yet. The card's
     * cached records are shown offline. */
    if (!in.look_call[0])
        lv_label_set_text(u.look_none, "No call: tap a station on the map (MAP) to look it up.");
    else if (!found)
        lv_label_set_text(u.look_none,
                          "No cached record for this call.\n"
                          "Online lookups (QRZ, HamQTH, RadioID) are off until set up "
                          "and need HTTPS (not on this radio yet).");
    else if (aprsfi)
        lv_label_set_text(u.look_none, sbx_lookup_aprsfi_credit());
    else
        lv_label_set_text(u.look_none,
                          "Cached from the card. Online lookups are off / need HTTPS.");
}

static void show_view(int v)
{
    u.view = v;
    if (u.look_box)
        lv_obj_add_flag(u.look_box, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(u.map, LV_OBJ_FLAG_HIDDEN);
    if (v == VIEW_LOOKUP && u.look_box) {
        lv_obj_remove_flag(u.look_box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(u.map, LV_OBJ_FLAG_HIDDEN);
        lookup_fill();
    }
}

/* a tap on the map: the station nearest to it (within HIT_R pixels), its
 * page (stn_touch.h) over the map; LOOKUP has its saved records after */
#define HIT_R 10
static int map_pick(intptr_t user, struct stn_open *o)
{
    lv_indev_t *ind = lv_indev_active();
    lv_point_t p;
    lv_area_t a;
    int i;

    (void)user;
    if (!ind)
        return 0;
    lv_indev_get_point(ind, &p);
    lv_obj_get_coords(u.map, &a);
    i = hc_stations_hit(&stations, p.x - a.x1, p.y - a.y1, WMAP_W, WMAP_H, HIT_R, u.now_s);
    if (i < 0)
        return 0;
    /* its place is STATIONS.CSV's, which the look-up reads itself, with its date */
    lv_snprintf(o->q.call, sizeof o->q.call, "%s", stations.s[i].call);
    hc_ui_lookup_call(stations.s[i].call);
    return 1;
}

/* ------------------------------------------------------------- the build */

static void on_btn(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (k == 0 && u.exit)                /* EXIT */
        u.exit();
    else if (k == 1)                     /* LOOKUP */
        show_view(VIEW_LOOKUP);
    else if (k == 2)                     /* MAP (back from lookup) */
        show_view(VIEW_MAP);
}

/* @w > 0 wraps (the note and the lookup lines), @w < 0 clips to one line
 * (the narrow panel), 0 leaves the width to the text */
static lv_obj_t *label(lv_obj_t *p, const lv_font_t *f, uint32_t colour, int x, int y, int w)
{
    lv_obj_t *l = lv_label_create(p);

    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(colour), 0);
    lv_label_set_text(l, "");
    lv_obj_set_pos(l, x, y);
    if (w) {
        lv_obj_set_width(l, w < 0 ? -w : w);
        lv_label_set_long_mode(l, w < 0 ? LV_LABEL_LONG_CLIP : LV_LABEL_LONG_WRAP);
    }
    return l;
}

static lv_obj_t *button(lv_obj_t *p, const char *text, int x, int y, int w, int k)
{
    lv_obj_t *b = lv_button_create(p), *l;

    lv_obj_set_size(b, w, 34);
    lv_obj_set_pos(b, x, y);
    l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, on_btn, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    return b;
}

void hc_ui_build(lv_obj_t *root, void (*exit)(void))
{
    int y = 4;

    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.pal_from = 0;
    u.minute = -1;
    wst_clear(&stations);

    u.map = lv_obj_create(root);
    lv_obj_remove_style_all(u.map);
    lv_obj_set_pos(u.map, MAP_X, MAP_Y);
    lv_obj_set_size(u.map, WMAP_W, WMAP_H);
    lv_obj_clear_flag(u.map, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(u.map, on_map_draw, LV_EVENT_DRAW_MAIN, 0);
    stn_touch(u.map, STN_TAP, map_pick, 0);

    u.note = label(root, &lv_font_montserrat_14, 0xFFC040, MAP_X + 20, WMAP_H / 2 - 8, WMAP_W - 40);
    lv_obj_set_style_text_align(u.note, LV_TEXT_ALIGN_CENTER, 0);

    /* the panel beside the map (clipped to one line each: it is narrow) */
    u.utc = label(root, &lv_font_montserrat_20, 0xE8ECF4, PANEL_X, y, -PANEL_W);
    u.date = label(root, &lv_font_montserrat_14, 0x8890A0, PANEL_X, y + 26, -PANEL_W);
    u.grid_l = label(root, &lv_font_montserrat_14, 0xE8ECF4, PANEL_X, y + 46, -PANEL_W);
    u.sun_l = label(root, &lv_font_montserrat_14, 0xFFE040, PANEL_X, y + 66, -PANEL_W);
    u.light_l = label(root, &lv_font_montserrat_14, 0xFFE040, PANEL_X, y + 86, -PANEL_W);
    u.moon_l = label(root, &lv_font_montserrat_14, 0xC8D0E0, PANEL_X, y + 106, -PANEL_W);
    u.count_l = label(root, &lv_font_montserrat_14, 0x40FF60, PANEL_X, y + 126, -PANEL_W);
    u.time_l = label(root, &lv_font_montserrat_14, 0x8890A0, MAP_X + 6, WMAP_H + 22, WMAP_W - 12);
    u.file_l = label(root, &lv_font_montserrat_14, 0xFFC040, MAP_X + 6, WMAP_H + 40, -(WMAP_W - 12));

    button(root, "LOOKUP", PANEL_X, 182, PANEL_W, 1);
    button(root, "EXIT", PANEL_X, 182 + 40, PANEL_W, 0);

    /* under the map: a legend */
    {
        lv_obj_t *lg = label(root, &lv_font_montserrat_14, 0x8890A0, MAP_X + 6, WMAP_H + 4, WMAP_W - 12);

        lv_label_set_text(lg, "Sun filled, Moon ring, You cross, Stations dots");
    }

    /* the LOOKUP view, hidden until asked */
    u.look_box = lv_obj_create(root);
    lv_obj_remove_style_all(u.look_box);
    lv_obj_set_style_bg_color(u.look_box, lv_color_hex(0x0A0E16), 0);
    lv_obj_set_style_bg_opa(u.look_box, LV_OPA_COVER, 0);
    lv_obj_set_pos(u.look_box, 0, 0);
    lv_obj_set_size(u.look_box, 480, 272);
    lv_obj_clear_flag(u.look_box, LV_OBJ_FLAG_SCROLLABLE);
    u.look_title = label(u.look_box, &lv_font_montserrat_20, 0x7FD1FF, 10, 6, 460);
    for (int i = 0; i < LOOKUP_LINES; i++)
        u.look_line[i] = label(u.look_box, &lv_font_montserrat_14,
                               i & 1 ? 0x8890A0 : 0xE8ECF4, 14, 36 + i * 18, 452);
    u.look_none = label(u.look_box, &lv_font_montserrat_14, 0xFFC040, 14, 36 + LOOKUP_LINES * 18, 452);
    button(u.look_box, "MAP", 10, 228, 120, 2);
    button(u.look_box, "EXIT", 140, 228, 120, 0);
    lv_obj_add_flag(u.look_box, LV_OBJ_FLAG_HIDDEN);

    show_view(VIEW_MAP);
    hc_ui_tick();
}

/* the map drawn again at the next refresh (counted for hc_ui_state) */
static void redraw_map(void)
{
    u.redraws++;
    lv_obj_invalidate(u.map);
}

void hc_ui_tick(void)
{
    int32_t minute = -1;

    uint32_t gen = in.stations_gen;
    int csv_new = 0;

    if (!u.root)
        return;
    u.now_s = lv_tick_get() / 1000;
    /* STATIONS.CSV parsed only when a new one was handed over */
    if (gen != u.loaded_gen) {
        hc_stations_load(&stations, in.stations_csv, u.now_s, &u.load);
        u.loaded_gen = gen;
        u.loads++;
        csv_new = 1;
    }
    /* the rest (time, sun and moon, fading stations, texts) once a second,
       or at once for a new file; this runs every 100 ms */
    if (u.ticked && u.now_s == u.last_s && !csv_new)
        return;
    u.ticked = 1;
    u.last_s = u.now_s;

    /* the sun and moon from the app's UTC (hc_clock.h: the hand-over's,
       then the GPS's) */
    u.time_src = hc_clock_now(&clock, &gps, lv_tick_get(), &u.utc_s);
    u.have_sun = 0;
    if (u.utc_s) {
        struct timeset_tm tm;
        int32_t sec;

        timeset_civil(u.utc_s, &tm);
        sec = tm.hh * 3600 + tm.mm * 60 + tm.ss;
        minute = tm.hh * 60 + tm.mm;
        if (!sun_subsolar(tm.year, tm.month, tm.day, sec, &u.sun) &&
            !moon_sublunar(tm.year, tm.month, tm.day, sec, &u.moon))
            u.have_sun = 1;
    }
    if (u.have_sun && minute != u.minute) {
        wmap_shade_init(&shade, &u.sun);
        u.minute = minute;
    }

    /* our place: the GPS's fix, else SET > My Station's grid */
    {
        struct settings set;

        settings_get(&set);
        if (gps.on && gps.fix) {
            u.me_lat = gps.lat_e6;
            u.me_lon = gps.lon_e6;
            u.have_me = 1;
        } else if (set.ft8_grid[0] && !maiden_pos(set.ft8_grid, &u.me_lat, &u.me_lon)) {
            u.have_me = 1;
        } else {
            u.have_me = 0;
        }
    }

    {   /* over the map: why it is not all there (as the CLOCK page) */
        const char *note = in.land_note;

        if (!note || !note[0])
            note = u.have_sun ? "" : "no time (set the clock / GPS)";
        lv_label_set_text(u.note, note);
    }
    redraw_map();                       /* once a second: the stations fade */
    texts();
    if (u.view == VIEW_LOOKUP)
        lookup_fill();
}

int hc_ui_input(const struct input_event *e)
{
    if (!e || e->type != INPUT_KEY || !e->value)
        return 0;
    if (e->id == KEY_EXIT) {
        if (u.view == VIEW_LOOKUP) {
            show_view(VIEW_MAP);
            return 1;
        }
        if (u.exit) {
            u.exit();
            return 1;
        }
    }
    return 0;
}

void hc_ui_closed(void)
{
    u.root = u.map = 0;
}

void hc_ui_set_start_utc(uint32_t utc, uint32_t at_ms)
{
    hc_clock_start(&clock, utc, at_ms);
}

void hc_ui_set_heard(const sbx_heard_spot *s, int n, int have_own, int32_t own_lat_e6, int32_t own_lon_e6, int64_t as_of_utc)
{
    heard.n = 0;                        /* not drawn while it changes */
    heard.s = s;
    heard.have_own = have_own;
    heard.lat = own_lat_e6;
    heard.lon = own_lon_e6;
    heard.as_of = as_of_utc;
    heard.n = s && n > 0 ? n : 0;       /* last: the screen may draw at once */
}

void hc_ui_set_stations(const char *csv)
{
    in.stations_csv = csv && csv[0] ? csv : 0;
    in.stations_gen++;
}

void hc_ui_stations_too_big(uint32_t size, uint32_t max)
{
    in.too_big_max = max;
    in.too_big = size;
}

void hc_ui_set_land(const uint8_t *px, const struct wmap_info *info, const char *note)
{
    in.land_px = 0;                     /* not drawn while its colours change */
    if (px && info)
        in.land_info = *info;
    in.land_note = note;
    in.land_px = px && info ? px : 0;
}

/* the map's pixels the land changes as drawn (fill_band with the land
 * against without it), for hc_ui_state */
static int land_drawn(void)
{
    static uint16_t with[WMAP_W], without[WMAP_W];
    const uint8_t *px = in.land_px;
    int n = 0;

    if (!px)
        return 0;
    make_palette();
    for (int y = 0; y < WMAP_H; y++) {
        fill_band(with, px, y, 1);
        fill_band(without, 0, y, 1);
        for (int x = 0; x < WMAP_W; x++)
            n += with[x] != without[x];
    }
    return n;
}

void hc_ui_set_lookup(const uint8_t *file, uint32_t len)
{
    in.look_file = file;
    in.look_len = len;
}

void hc_ui_lookup_call(const char *call)
{
    int i = 0;

    if (call)
        for (; call[i] && i < LOOKUP_CALL_MAX; i++)
            in.look_call[i] = call[i];
    in.look_call[i] = 0;
}

void hc_ui_view(int lookup)
{
    if (u.root)
        show_view(lookup ? VIEW_LOOKUP : VIEW_MAP);
}

void hc_ui_state(char *out, int size)
{
    static const char *const src[] = { "none", "handover", "gps", "held" };
    int count = 0;

    for (int i = 0; i < stations.n; i++)
        if (wst_fade(&stations.s[i], u.now_s))
            count++;
    lv_snprintf(out, (uint32_t)size,
                "time=%s utc=%s sun=%d stations=%d view=%s redraws=%lu loads=%lu call=%s line0=\"%s\" line1=\"%s\" note=\"%s\" file=\"%s\" land=%d map_note=\"%s\" too_wide=%d",
                src[u.time_src], u.root ? lv_label_get_text(u.utc) : "-", u.have_sun, count,
                u.view == VIEW_LOOKUP ? "lookup" : "map", (unsigned long)u.redraws, (unsigned long)u.loads,
                in.look_call[0] ? in.look_call : "-",
                u.root ? lv_label_get_text(u.look_line[0]) : "", u.root ? lv_label_get_text(u.look_line[1]) : "",
                u.root ? lv_label_get_text(u.look_none) : "", u.root ? lv_label_get_text(u.file_l) : "",
                u.root ? land_drawn() : 0, u.root ? lv_label_get_text(u.note) : "", hc_ui_too_wide());
}
