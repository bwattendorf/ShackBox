/* The world map page: see world_ui.h */
#include "FreeRTOS.h"
#include "task.h"
#include "gps.h"
#include "hotspot.h"
#include "hs_net.h"
#include "hs_pos.h"
#include "maiden.h"
#include "popup.h"
#include "scout_run.h"
#include "scout_ui.h"
#include "settings.h"
#include "stn_touch.h"
#include "sun.h"
#include "theme.h"
#include "timeset.h"
#include "tz_clock.h"
#include "utc_clock.h"
#include "world_feed.h"
#include "world_file.h"
#include "world_map.h"
#include "world_ui.h"
#include "heard_run.h"                  /* who heard our own call (app/heard_run.h) */
#include "heard.h"
#include "lang.h"

#define MAP_X   0
#define PANEL_X (WMAP_W + 6)
#define PANEL_W (LV_HOR_RES - PANEL_X - 4)
#define BAND_H  4                       /* map rows drawn at a time */
#define GRID    30                      /* degrees between grid lines */
#define DX_S    3600                    /* the farthest station: heard in the last hour */
#define RGB565(r, g, b) (uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))

/* the map's colours with no map file: the sea */
static const uint8_t plain_sea[3] = { 16, 44, 84 };
static const uint32_t src_colour[WST_SRC_N] = { 0x60DC8C, 0x40CEEC, 0xB48CFF, 0xFFB840, 0xFF5A6E };
#define HEARD_LINE_COLOUR 0xFF6FB5      /* who heard us: a pink apart from the station palette */
static const uint16_t src_name[WST_SRC_N] = { STR_WORLD_FT8, STR_WORLD_FT4, STR_WORLD_WSPR, STR_WORLD_APRS, STR_WORLD_DV };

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
    lv_obj_t *root, *map, *note;
    lv_obj_t *utc, *date, *local, *zone, *grid, *sun_l, *hs, *hs_ref, *dx, *dx_call;
    lv_obj_t *count[WST_SRC_N], *dv;
    lv_obj_t *sc_title, *sc_band[SCOUT_BANDS];     /* Scout's scan: its time, its bands' colours */
    void (*exit)(void);
    int top;
    int have_sun;                       /* the time is known: shade and the sun's place */
    struct sun_pos sun;
    int have_me;
    int32_t me_lat, me_lon;
    int pal_from;                       /* the palette made from: 0 none yet, 1 plain, 2 the file */
    int32_t minute;                     /* the shading's minute (UTC day), -1 none */
    uint32_t list_seq;
    uint32_t scout_seq;
    uint32_t second;
    int state;
    const char *note_shown;
    /* who heard our own call: the key beside the return key, the list over the map */
    lv_obj_t *hm_key, *hm_text, *hm_more, *hm_more_text, *hm_list, *hm_line, *hm_col[HEARD_COLS];
    int hm_open, hm_page, hm_n;
    uint32_t hm_seq;
    uint8_t hm_shown[HEARD_MAX];        /* the ones not aged out, in hm.s */
} w;
static struct heard_map hm;             /* 3 KB: not on the stack; the GUI task's */

#define HM_ROWS 7                       /* the list's rows at once */
#define HM_ROW_H 20

static void on_return(lv_event_t *e)
{
    (void)e;
    if (w.exit)
        w.exit();
}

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

/* the part of @a in @b into @out: 1, or 0 none */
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
    d.bg_color = ui_c(colour);
    d.border_width = 1;
    d.border_color = hollow ? ui_c(colour) : lv_color_black();
    d.border_opa = (lv_opa_t)(hollow ? opa : opa / 2);
    lv_draw_rect(layer, &d, &a);
}

static void square(lv_layer_t *layer, const lv_area_t *clip, int cx, int cy, int r, uint32_t colour)
{
    lv_draw_rect_dsc_t d;
    lv_area_t a = { cx - r, cy - r, cx + r, cy + r }, in;

    if (!overlap(&in, &a, clip))
        return;
    lv_draw_rect_dsc_init(&d);
    d.radius = 0;
    d.bg_color = ui_c(colour);
    d.border_width = 1;
    d.border_color = lv_color_black();
    d.border_opa = LV_OPA_50;
    lv_draw_rect(layer, &d, &a);
}

static void cross(lv_layer_t *layer, int cx, int cy, int r, uint32_t colour)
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
static void seg(lv_layer_t *layer, int x0, int y0, int x1, int y1, uint32_t colour, int opa)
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

static void on_map_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_obj_t *o = lv_event_get_target(e);
    const uint8_t *px = world_file_px();
    const struct wst_list *list = world_feed_list();
    uint32_t now = world_feed_now();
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
    /* the stations, the oldest first so the newest are on top */
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < list->n; i++) {
            const struct wst *s = &list->s[i];
            int opa = wst_fade(s, now);

            if (!opa || (pass == 0) != (now - s->heard_s > WST_FADE_S))
                continue;
            wmap_xy(s->lat_e6, s->lon_e6, WMAP_W, WMAP_H, &x, &y);
            dot(layer, &clip, a.x1 + x, a.y1 + y, s->approx ? 3 : 2, src_colour[s->src], opa, s->approx);
        }
    /* Scout's scan, running or the last: a square a locator and band, in
     * the band's colour, over the dots; the bands of one square set a
     * little apart so each shows */
    {
        const struct scout *sc = scout_run_get();

        for (int i = 0; sc->have_scan && i < sc->n_spots; i++) {
            const struct scout_spot *p = &sc->spot[i];

            if (scout_spot_xy(p, WMAP_W, WMAP_H, &x, &y))
                continue;
            x += (p->band % 3 - 1) * 2;
            y += (p->band / 3 % 3 - 1) * 2;
            square(layer, &clip, a.x1 + x, a.y1 + y, 2, scout_ui_colour(p->band));
        }
    }
    /* who heard our own call (heard_run.h): a line from us to each
     * receiving station, then its marker, newest first and aged out (from
     * now, so ones kept on the card do not look new; from when they were
     * fetched while the time is not known) */
    {
        struct heard_mark mk[HEARD_MAX];
        int hn, k;

        hn = heard_draw_prep(hm.s, hm.n, hm.have_own, hm.own_lat_e6, hm.own_lon_e6, utc_clock_unix(), hm.as_of_utc,
                             WMAP_W, WMAP_H, mk, HEARD_MAX);
        for (k = 0; k < hn; k++) {
            if (mk[k].has_line)
                seg(layer, a.x1 + mk[k].ox, a.y1 + mk[k].oy, a.x1 + mk[k].mx, a.y1 + mk[k].my, HEARD_LINE_COLOUR,
                    mk[k].opa);
            dot(layer, &clip, a.x1 + mk[k].mx, a.y1 + mk[k].my, 3, HEARD_LINE_COLOUR, mk[k].opa, 0);
        }
    }
    /* the sun, and us */
    if (w.have_sun) {
        wmap_xy(w.sun.lat_e6, w.sun.lon_e6, WMAP_W, WMAP_H, &x, &y);
        dot(layer, &clip, a.x1 + x, a.y1 + y, 5, 0xFFE040, LV_OPA_COVER, 0);
    }
    if (w.have_me) {
        wmap_xy(w.me_lat, w.me_lon, WMAP_W, WMAP_H, &x, &y);
        cross(layer, a.x1 + x, a.y1 + y, 5, 0xFFFFFF);
    }
}

/* a station on the map touched: the nearest of those heard (its place and
 * time are stn_heard.c's, from the same list) and of those that heard us */
static int pick_marker(intptr_t user, struct stn_open *o)
{
    const struct wst_list *list = world_feed_list();
    struct stn_near n;
    uint32_t now = world_feed_now();
    int x, y, found = 0;

    (void)user;
    stn_near_begin(&n, w.map);
    for (int i = 0; i < list->n; i++) {
        const struct wst *s = &list->s[i];

        wmap_xy(s->lat_e6, s->lon_e6, WMAP_W, WMAP_H, &x, &y);
        if (wst_fade(s, now) && stn_near(&n, x, y)) {
            lv_snprintf(o->q.call, sizeof o->q.call, "%s", s->call);
            found = 1;
        }
    }
    for (int i = 0; i < hm.n; i++) {
        const sbx_heard_spot *s = &hm.s[i];

        wmap_xy(s->lat_e6, s->lon_e6, WMAP_W, WMAP_H, &x, &y);
        if (heard_fade(s, utc_clock_unix(), hm.as_of_utc) && stn_near(&n, x, y)) {
            lv_snprintf(o->q.call, sizeof o->q.call, "%.*s", (int)sizeof s->call, s->call);
            lv_snprintf(o->q.grid, sizeof o->q.grid, "%.*s", (int)sizeof s->grid, s->grid);
            found = 1;
        }
    }
    return found;
}

/* a row of the list touched: that station */
static int pick_row(intptr_t user, struct stn_open *o)
{
    int i = w.hm_page * HM_ROWS + (int)user;
    const sbx_heard_spot *s;

    if (!w.hm_open || i >= w.hm_n)
        return 0;
    s = &hm.s[w.hm_shown[i]];
    lv_snprintf(o->q.call, sizeof o->q.call, "%.*s", (int)sizeof s->call, s->call);
    lv_snprintf(o->q.grid, sizeof o->q.grid, "%.*s", (int)sizeof s->grid, s->grid);
    return 1;
}

static void show(lv_obj_t *o, int on)
{
    if (on)
        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* the key and the list: once a second */
static void heard_texts(void)
{
    static char col[HM_ROWS * (HEARD_CELL + 1)];
    uint32_t now = utc_clock_unix(), best = 0;
    int state = heard_run_state(), pages;
    char t[64];

    heard_run_snapshot(&hm);
    w.hm_n = 0;
    for (int i = 0; i < hm.n; i++)
        if (heard_fade(&hm.s[i], now, hm.as_of_utc)) {
            w.hm_shown[w.hm_n++] = (uint8_t)i;
            if (hm.s[i].dist_m > best)
                best = hm.s[i].dist_m;
        }
    show(w.hm_key, state != HEARD_S_OFF || w.hm_n);
    if (state == HEARD_S_OFF && !w.hm_n)
        w.hm_open = 0;
    pages = (w.hm_n + HM_ROWS - 1) / HM_ROWS;
    if (w.hm_page >= pages)
        w.hm_page = 0;
    if (w.hm_open)
        lv_snprintf(t, sizeof t, "%s", tr(STR_WORLD_HEARD_MAP));
    else
        lv_snprintf(t, sizeof t, tr(STR_WORLD_HEARD_KEY), w.hm_n);
    lv_label_set_text(w.hm_text, t);
    show(w.hm_list, w.hm_open);
    show(w.hm_more, w.hm_open && pages > 1);
    if (!w.hm_open)
        return;
    if (w.hm_n)
        lv_snprintf(t, sizeof t, tr(STR_WORLD_HEARD_BY), w.hm_n, (unsigned long)((best + 500) / 1000));
    else
        lv_snprintf(t, sizeof t, "%s", state == HEARD_S_ON ? tr(STR_WORLD_HEARD_NONE) : tr(STR_WORLD_HEARD_WAIT));
    lv_label_set_text(w.hm_line, t);
    lv_snprintf(t, sizeof t, "%d/%d", w.hm_page + 1, pages);
    lv_label_set_text(w.hm_more_text, t);
    for (int c = 0; c < HEARD_COLS; c++) {
        char cell[HEARD_CELL];
        int n = 0;

        col[0] = 0;
        for (int r = 0; r < HM_ROWS && w.hm_page * HM_ROWS + r < w.hm_n; r++) {
            heard_cell(&hm.s[w.hm_shown[w.hm_page * HM_ROWS + r]], c, now, hm.as_of_utc, cell);
            n += lv_snprintf(col + n, sizeof col - (size_t)n, "%s%s", r ? "\n" : "", cell);
        }
        lv_label_set_text(w.hm_col[c], col);
    }
}

static void on_heard(lv_event_t *e)
{
    (void)e;
    w.hm_open = !w.hm_open;
    w.hm_page = 0;
    heard_texts();
}

static void on_heard_more(lv_event_t *e)
{
    (void)e;
    w.hm_page++;                        /* past the last: the first (heard_texts) */
    heard_texts();
}

static lv_obj_t *heard_key(lv_obj_t *on, int x, int y, int wide, int high, lv_obj_t **text, void (*cb)(lv_event_t *))
{
    lv_obj_t *k = ui_box(on, x, y, wide, high);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    *text = ui_text(k, &ui_font_semi_12, UI_FG, "");
    lv_obj_set_style_text_align(*text, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(*text);
    return k;
}

static void heard_build(void)
{
    static const int16_t x[HEARD_COLS] = { 6, 94, 152, 198, 254, 316 };

    w.hm_open = w.hm_page = w.hm_n = 0;
    w.hm_seq = 0xFFFFFFFFu;
    w.hm_key = heard_key(w.root, PANEL_X - 4, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6, 50, UI_POPUP_RETURN_H, &w.hm_text,
                         on_heard);
    w.hm_list = ui_box(w.root, MAP_X, w.top, WMAP_W, WMAP_H);
    lv_obj_set_style_bg_color(w.hm_list, ui_c(UI_BG0), 0);
    lv_obj_set_style_bg_opa(w.hm_list, LV_OPA_COVER, 0);
    lv_obj_add_flag(w.hm_list, LV_OBJ_FLAG_CLICKABLE);     /* the map under it is not touched */
    for (int c = 0; c < HEARD_COLS; c++) {
        w.hm_col[c] = ui_text(w.hm_list, &ui_font_semi_12, c == HEARD_C_CALL ? HEARD_LINE_COLOUR : UI_FG, "");
        lv_obj_set_pos(w.hm_col[c], x[c], 7);
        lv_obj_set_style_text_line_space(w.hm_col[c], HM_ROW_H - lv_font_get_line_height(&ui_font_semi_12), 0);
    }
    for (int r = 0; r < HM_ROWS; r++) {
        lv_obj_t *b = ui_box(w.hm_list, 0, 4 + r * HM_ROW_H, WMAP_W, HM_ROW_H);

        stn_touch(b, STN_TAP, pick_row, r);
    }
    w.hm_line = ui_text(w.hm_list, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(w.hm_line, 6, WMAP_H - 22);
    w.hm_more = heard_key(w.hm_list, WMAP_W - 64, WMAP_H - 28, 60, 26, &w.hm_more_text, on_heard_more);
}

static lv_obj_t *line(int y, const lv_font_t *font, uint32_t colour)
{
    lv_obj_t *l = ui_text(w.root, font, colour, "");

    lv_obj_set_pos(l, PANEL_X, y);
    lv_obj_set_width(l, PANEL_W);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

void world_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *k;
    int y = top + 2;

    w.root = root;
    w.exit = exit;
    w.top = top;
    w.pal_from = 0;
    w.minute = -1;
    w.list_seq = 0;
    w.second = 0xFFFFFFFFu;
    w.state = -1;
    w.note_shown = 0;
    w.have_sun = 0;
    w.map = ui_box(root, MAP_X, top, WMAP_W, WMAP_H);
    lv_obj_add_event_cb(w.map, on_map_draw, LV_EVENT_DRAW_MAIN, 0);
    stn_touch(w.map, STN_TAP, pick_marker, 0);
    w.note = ui_text(root, &ui_font_bold_16, UI_AMBER, "");
    lv_obj_set_width(w.note, WMAP_W - 20);
    lv_obj_set_style_text_align(w.note, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(w.note, MAP_X + 10, top + WMAP_H / 2 - 10);

    /* the panel beside the map */
    lv_label_set_text(line(y, &ui_font_semi_12, UI_DIM), tr(STR_WORLD_UTC));
    w.utc = line(y + 12, &ui_font_bold_18, UI_FG);
    w.date = line(y + 34, &ui_font_semi_12, UI_DIM);
    w.local = line(y + 48, &ui_font_semi_12, UI_FG);
    w.zone = line(y + 62, &ui_font_semi_12, UI_DIM);     /* where the offset comes from (tz_clock.h) */
    w.grid = line(y + 76, &ui_font_semi_12, UI_FG);
    w.sun_l = line(y + 90, &ui_font_semi_12, UI_FG);
    lv_label_set_text(line(y + 106, &ui_font_semi_12, UI_DIM), tr(STR_WORLD_HOTSPOT));
    w.hs = line(y + 120, &ui_font_semi_12, UI_FG);
    w.hs_ref = line(y + 134, &ui_font_semi_12, UI_DIM);
    w.dx = line(y + 150, &ui_font_semi_12, UI_FG);        /* clear of the return key */
    w.dx_call = line(y + 164, &ui_font_semi_12, UI_DIM);

    /* under the map: the stations by source, the last digital voice calls */
    for (int i = 0; i < WST_SRC_N; i++) {
        w.count[i] = ui_text(root, &ui_font_semi_12, src_colour[i], "");
        lv_obj_set_pos(w.count[i], MAP_X + 4 + i * 72, top + WMAP_H + 4);
    }
    w.dv = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(w.dv, MAP_X + 4, top + WMAP_H + 22);
    lv_obj_set_width(w.dv, WMAP_W - 8);
    lv_label_set_long_mode(w.dv, LV_LABEL_LONG_CLIP);
    /* Scout's scan (scout_run.h): its time, then each band it listened to
     * in its colour (dim: nothing decoded there), in the DV line's place
     * while there is a scan (the calls stay in the RX HISTORY) */
    w.sc_title = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(w.sc_title, MAP_X + 4, top + WMAP_H + 22);
    for (int i = 0; i < SCOUT_BANDS; i++) {
        w.sc_band[i] = ui_text(root, &ui_font_semi_12, scout_ui_colour(i), "");
        lv_obj_set_pos(w.sc_band[i], MAP_X + 4, top + WMAP_H + 22);
    }
    w.scout_seq = 0xFFFFFFFFu;

    heard_build();

    /* the return key: the radio's screen */
    k = ui_box(root, LV_HOR_RES - 6 - UI_POPUP_RETURN_W + 30, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
               UI_POPUP_RETURN_W - 30, UI_POPUP_RETURN_H);
    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(k);

    world_file_want(1);
    world_ui_update();
}

void world_ui_closed(void)
{
    w.root = w.map = 0;
    world_file_want(0);                 /* the remote task gives the buffer back */
}

/* "2h", "12m", "now" */
static void age_text(char *t, int size, uint32_t s)
{
    if (s < 60)
        lv_snprintf(t, size, tr(STR_WORLD_NOW));
    else if (s < 3600)
        lv_snprintf(t, size, "%lum", (unsigned long)(s / 60));
    else
        lv_snprintf(t, size, "%luh", (unsigned long)(s / 3600));
}

static const char *link_text(enum hs_link l)
{
    switch (l) {
    case HS_OFF:        return tr(STR_WORLD_OFF);
    case HS_NO_CALL:    return tr(STR_WORLD_NO_CALL_SIGN);
    case HS_NO_REF:     return tr(STR_WORLD_NO_REFLECTOR);
    case HS_NO_WIFI:    return tr(STR_WORLD_NO_WI_FI);
    case HS_RESOLVING:
    case HS_LINKING:    return tr(STR_WORLD_LINKING);
    case HS_NO_ADDRESS: return tr(STR_WORLD_NOT_FOUND);
    case HS_LINKED:     return tr(STR_WORLD_LINKED);
    case HS_WAITING:    return tr(STR_WORLD_WAITING);
    default:            return "-";
    }
}

/* the texts: once a second */
static void texts(uint32_t now_ms)
{
    char t[64], u[24];
    struct settings set;
    struct hs_status hs;
    const struct wst_list *list = world_feed_list();
    uint32_t now = world_feed_now();
    int count[WST_SRC_N];

    settings_get(&set);
    utc_clock_utc(t, sizeof t);
    lv_label_set_text(w.utc, t);
    utc_clock_date(t, sizeof t);
    lv_label_set_text(w.date, t);
    utc_clock_local(u, sizeof u);
    lv_snprintf(t, sizeof t, tr(STR_WORLD_LOCAL), u);
    lv_label_set_text(w.local, t);
    tz_clock_short(t, sizeof t);
    lv_label_set_text(w.zone, t);
    if (gps.on && gps.fix) {
        gps_grid(u);
        lv_snprintf(t, sizeof t, tr(STR_WORLD_GPS), u);
    } else if (set.ft8_grid[0]) {
        lv_snprintf(t, sizeof t, tr(STR_WORLD_SET), set.ft8_grid);
    } else {
        lv_snprintf(t, sizeof t, tr(STR_WORLD_NO_GRID));
    }
    lv_label_set_text(w.grid, t);
    if (w.have_sun && w.have_me) {
        static const char *const level[] = { "day", "gray line", "twilight", "night" };
        int cd = sun_elev_cd(&w.sun, w.me_lat, w.me_lon);

        lv_snprintf(t, sizeof t, tr(STR_WORLD_SUN), (cd + (cd < 0 ? -50 : 50)) / 100,
                    level[sun_level(sun_sin_elev(&w.sun, w.me_lat, w.me_lon))]);
    } else {
        lv_snprintf(t, sizeof t, tr(STR_WORLD_SUN_2), w.have_sun ? tr(STR_WORLD_NO_GRID) : tr(STR_WORLD_NO_TIME));
    }
    lv_label_set_text(w.sun_l, t);

    hotspot_status(&hs);
    lv_label_set_text(w.hs, hs.started ? link_text(hs.link) : tr(STR_WORLD_OFF));
    lv_obj_set_style_text_color(w.hs, ui_c(hs.started && hs.link == HS_LINKED ? UI_GREEN : UI_FG), 0);
    if (hs.started && hs.ref[0])
        lv_snprintf(t, sizeof t, "%s %c", hs.ref, hs.mod ? hs.mod : ' ');
    else
        t[0] = 0;
    if (hs.started) {                   /* who is on now through the hotspot (hs_net.h): call, TG / room, RF or NET */
        const struct hs_heard_list *hl = hs_net_heard_ui();
        char who[HS_CALL_LEN + 8], note[WST_NOTE];

        if (hl->n && hl->h[0].active) {
            hs_heard_label(&hl->h[0], who, sizeof who);
            hs_pos_note(&hl->h[0], note, sizeof note);
            lv_snprintf(t, sizeof t, "%s %s", who, note);
        }
    }
    lv_label_set_text(w.hs_ref, t);

    /* the farthest station placed by its own position in the last hour */
    {
        uint32_t best = 0;
        const struct wst *far = 0;

        for (int i = 0; w.have_me && i < list->n; i++) {
            const struct wst *s = &list->s[i];
            uint32_t km;

            if (s->approx || now - s->heard_s > DX_S)
                continue;
            km = maiden_geo_km(w.me_lat, w.me_lon, s->lat_e6, s->lon_e6);
            if (km > best) {
                best = km;
                far = s;
            }
        }
        if (far) {
            lv_snprintf(t, sizeof t, tr(STR_WORLD_DX_1H_KM), (unsigned long)best);
            lv_label_set_text(w.dx, t);
            lv_snprintf(t, sizeof t, "%s %s", far->call, tr_id(src_name[far->src]));
            lv_label_set_text(w.dx_call, t);
        } else {
            lv_label_set_text(w.dx, w.have_me ? tr(STR_WORLD_DX_1H) : tr(STR_WORLD_DX_1H_NO_GRID));
            lv_label_set_text(w.dx_call, "");
        }
    }

    wst_counts(list, now, count);
    for (int i = 0; i < WST_SRC_N; i++) {
        lv_snprintf(t, sizeof t, "%s %d", tr_id(src_name[i]), count[i]);
        lv_label_set_text(w.count[i], t);
    }
    {
        int n = 0;
        struct world_dv d;

        n = lv_snprintf(t, sizeof t, tr(STR_WORLD_DV_2));
        for (int i = 0; !world_feed_dv(i, &d) && n < (int)sizeof t - 1; i++) {
            age_text(u, sizeof u, now - d.at_s);
            n += lv_snprintf(t + n, sizeof t - (size_t)n, " %s%s %s %s", i ? "| " : "", d.call,
                             world_feed_mode_name(d.mode), u);
        }
        if (n == 3)
            lv_snprintf(t, sizeof t, tr(STR_WORLD_DV_NONE_HEARD_HOLLOW));
        lv_label_set_text(w.dv, t);
    }
}

/* under the map: "SCOUT 14:02-14:31" and the bands listened to, coloured */
static void scout_legend(void)
{
    const struct scout *sc = scout_run_get();
    char t[40];
    int x = MAP_X + 4;

    if (sc->have_scan)
        lv_obj_add_flag(w.dv, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_clear_flag(w.dv, LV_OBJ_FLAG_HIDDEN);
    if (!sc->have_scan) {
        lv_label_set_text(w.sc_title, "");
    } else {
        int32_t a = sc->start_s, b = sc->last_s;

        if (a < 0)
            lv_snprintf(t, sizeof t, tr(STR_WORLD_SCOUT), sc->running ? tr(STR_WORLD_SCOUT_NO_UTC) : "");
        else
            lv_snprintf(t, sizeof t, tr(STR_WORLD_SCOUT_TIMES), (int)(a / 3600 % 24), (int)(a / 60 % 60),
                        (int)(b / 3600 % 24), (int)(b / 60 % 60), sc->running ? tr(STR_WORLD_SCOUT_NOW) : "");
        lv_label_set_text(w.sc_title, t);
        lv_obj_update_layout(w.sc_title);
        x += lv_obj_get_width(w.sc_title) + 6;
    }
    for (int i = 0; i < SCOUT_BANDS; i++) {
        if (!sc->have_scan || i >= scout_n_bands() || !sc->b[i].slots) {
            lv_label_set_text(w.sc_band[i], "");
            continue;
        }
        lv_label_set_text(w.sc_band[i], scout_band_name(i));
        lv_obj_set_style_text_color(w.sc_band[i], ui_c(sc->b[i].decodes ? scout_ui_colour(i) : UI_DIM), 0);
        lv_obj_set_x(w.sc_band[i], x);
        lv_obj_update_layout(w.sc_band[i]);
        x += lv_obj_get_width(w.sc_band[i]) + 6;
    }
}

void world_ui_update(void)
{
    uint32_t now_ms = (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
    uint32_t utc;
    int state = world_file_state(), redraw = 0;

    if (!w.root)
        return;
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
    if (world_feed_list()->seq != w.list_seq) {
        w.list_seq = world_feed_list()->seq;
        redraw = 1;
    }
    if (scout_run_get()->seq != w.scout_seq) {
        w.scout_seq = scout_run_get()->seq;
        scout_legend();
        redraw = 1;
    }
    if (state != w.state) {
        w.state = state;
        redraw = 1;
    }
    {   /* over the map: why it is not all there */
        const char *note = world_file_note();

        if (!note[0] && !w.have_sun)
            note = tr(STR_WORLD_NO_UTC_YET_DAY);
        if (note != w.note_shown) {
            w.note_shown = note;
            lv_label_set_text(w.note, note);
        }
    }
    if (heard_run_seq() != w.hm_seq) {
        w.hm_seq = heard_run_seq();
        heard_texts();
        redraw = 1;
    }
    if (redraw)
        lv_obj_invalidate(w.map);
    if (now_ms / 1000 != w.second) {
        w.second = now_ms / 1000;
        texts(now_ms);
        heard_texts();
    }
}
