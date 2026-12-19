/* MENU > DIGITAL > FOX: see fox_ui.h. Receive only. No floats (the LVGL
 * task): the sums are fox_log.c's integers. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "aprs_view.h"
#include "dig_ui.h"
#include "errors.h"
#include "fox_card.h"
#include "fox_log.h"
#include "fox_ui.h"
#include "gps.h"
#include "heap_room.h"
#include "lang.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "recfile.h"
#include "scope_rx.h"
#include "shackbox_radar.h"
#include "theme.h"

#define MAP_X   2
#define MAP_W   300
#define MAP_H   196
#define INFO_X  (MAP_X + MAP_W + 6)
#define INFO_W  (DIG_UI_KEYS_X - INFO_X - 2)
#define DOT     4
#define RING_PX 40                      /* range rings at least this far apart */
#define SCALE0  10u                     /* m a pixel at the start: 1.5 km to the map's sides */
#define BRG_STEP 5                      /* degrees a click of the MAIN dial */
#define CLEAR_MS 3000                   /* CLEAR's second touch within this */

/* weak .. strong (fox_colour) */
static const uint32_t ramp[FOX_COLOURS] = { 0x3060FF, 0x40CEEC, 0x60DC8C, 0xF0E040, 0xFFA030, 0xF45048 };
static const uint8_t rf_steps[] = { 255, 128, 64, 32, 16 };

static uint32_t scale = SCALE0;         /* kept from one opening to the next */
static int brg;                         /* the bearing to mark: kept too */

static struct {
    lv_obj_t *root, *map, *none, *info[8], *status, *run, *run_lbl, *att, *rf_lbl, *clear_lbl;
    void (*exit)(void);
    struct fox_mem *m;                  /* the block; 0 not (yet) taken */
    int why;                            /* fox_mem_take's answer while there is none */
    uint32_t clear_at;                  /* CLEAR's first touch; 0 none */
    uint32_t shown_n, shown_marks;
    int have_centre;
    int32_t c_lat, c_lon;               /* the map's middle: the last position */
    struct fox_guess g;
    struct fox_cross x;
    int built;
} u;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static int fix_now(void)
{
    return gps.on && gps.fix;
}

/* ---- the map ---- */

static void rect(lv_layer_t *layer, int x, int y, int w, int h, uint32_t colour, int radius, int border,
                 uint32_t edge)
{
    lv_draw_rect_dsc_t d;
    lv_area_t a = { x, y, x + w - 1, y + h - 1 };

    lv_draw_rect_dsc_init(&d);
    d.radius = radius;
    d.bg_opa = colour == 0xFFFFFFFFu ? LV_OPA_TRANSP : LV_OPA_COVER;
    if (colour != 0xFFFFFFFFu)
        d.bg_color = ui_c(colour);
    d.border_width = border;
    d.border_color = ui_c(edge);
    lv_draw_rect(layer, &d, &a);
}

static void ring(lv_layer_t *layer, int cx, int cy, int r, uint32_t colour, int width)
{
    rect(layer, cx - r, cy - r, 2 * r + 1, 2 * r + 1, 0xFFFFFFFFu, LV_RADIUS_CIRCLE, width, colour);
}

static void seg(lv_layer_t *layer, int x1, int y1, int x2, int y2, uint32_t colour, int width)
{
    lv_draw_line_dsc_t d;

    lv_draw_line_dsc_init(&d);
    d.color = ui_c(colour);
    d.width = width;
    d.p1.x = x1;
    d.p1.y = y1;
    d.p2.x = x2;
    d.p2.y = y2;
    lv_draw_line(layer, &d);
}

static void label(lv_layer_t *layer, int x, int y, const char *t, uint32_t colour)
{
    lv_draw_label_dsc_t d;
    lv_area_t a = { x, y, x + 80, y + 14 };

    lv_draw_label_dsc_init(&d);
    d.font = &ui_font_semi_12;
    d.color = ui_c(colour);
    d.text = t;
    d.text_local = 1;
    lv_draw_label(layer, &d, &a);
}

/* a place on the map: 1 if it is on it */
static int place(const struct fox_view *v, const lv_area_t *a, int32_t lat, int32_t lon, int *x, int *y)
{
    int32_t e, n;
    int cx = (a->x1 + a->x2) / 2, cy = (a->y1 + a->y2) / 2;

    fox_view_xy(v, lat, lon, &e, &n);
    e /= (int32_t)scale;
    n /= (int32_t)scale;
    if (e < -2000 || e > 2000 || n < -2000 || n > 2000)
        return 0;                       /* far off: not drawn, and no overflow */
    *x = cx + e;
    *y = cy - n;
    return *x >= a->x1 && *x <= a->x2 && *y >= a->y1 && *y <= a->y2;
}

/* a bearing's line from (@x, @y), long enough to leave the map */
static void bearing_line(lv_layer_t *layer, int x, int y, int deg, uint32_t colour, int width)
{
    int32_t e, n;

    fox_dir(deg, &e, &n);
    seg(layer, x, y, x + (int)(e * 700 / 32768), y - (int)(n * 700 / 32768), colour, width);
}

static void on_map_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    struct fox_log *l = u.m ? &u.m->log : 0;
    struct fox_view v;
    lv_area_t a;
    int cx, cy, x, y, lo = 0, hi = 0;
    uint32_t step;
    char t[16];

    lv_obj_get_coords(lv_event_get_target(e), &a);
    cx = (a.x1 + a.x2) / 2;
    cy = (a.y1 + a.y2) / 2;
    label(layer, cx - 3, a.y1 + 1, "N", UI_DIM);
    if (!u.have_centre)
        return;
    fox_view_init(&v, u.c_lat, u.c_lon);
    /* range rings 1-2-5 apart */
    step = aprs_scale_step(scale * RING_PX, 0);
    if (step < scale * RING_PX)
        step = aprs_scale_step(step, 1);
    for (int i = 1; i <= 4; i++) {
        int r = (int)(step * (uint32_t)i / scale);
        int n;

        if (r > MAP_W)
            break;
        ring(layer, cx, cy, r, UI_EDGE, 1);
        n = sbx_radar_format_distance(step * (uint32_t)i, t, sizeof t - 1);
        t[n < 0 ? 0 : n > (int)sizeof t - 1 ? (int)sizeof t - 1 : n] = 0;
        if (cy - r + 1 > a.y1 + 12)
            label(layer, cx + 3, cy - r + 1, t, UI_DIM);
    }
    if (!l)
        return;
    /* the readings, oldest first so the newest are on top */
    fox_log_range(l, &lo, &hi);
    for (uint32_t i = 0; i < fox_log_kept(l); i++) {
        const struct fox_pt *p = fox_log_get(l, i);

        if (p->fix && place(&v, &a, p->lat, p->lon, &x, &y))
            rect(layer, x - DOT / 2, y - DOT / 2, DOT, DOT, ramp[fox_colour(p->db, lo, hi)], 1, 0, 0);
    }
    /* the strongest: ringed, the very strongest wider */
    for (int i = l->n_top - 1; i >= 0; i--)
        if (place(&v, &a, l->top[i].lat, l->top[i].lon, &x, &y))
            ring(layer, x, y, i ? 4 : 6, UI_FG, i ? 1 : 2);
    /* the bearings marked, and the one the dial is on, from here */
    for (uint32_t i = 0; i < fox_log_marks(l); i++) {
        const struct fox_mark *m = fox_log_get_mark(l, i);
        int32_t e, n;

        fox_view_xy(&v, m->lat, m->lon, &e, &n);
        e /= (int32_t)scale;
        n /= (int32_t)scale;
        if (e > -2000 && e < 2000 && n > -2000 && n < 2000)
            bearing_line(layer, cx + e, cy - n, m->deg, UI_AMBER, 2);
    }
    bearing_line(layer, cx, cy, brg, 0x7A5A20, 1);
    if (u.x.pairs && place(&v, &a, u.x.lat, u.x.lon, &x, &y))
        rect(layer, x - 4, y - 4, 9, 9, UI_RED, 2, 1, 0x000000);
    /* the best guess: a cross, and its spread */
    if (u.g.ok && place(&v, &a, u.g.lat, u.g.lon, &x, &y)) {
        int r = (int)(u.g.spread_m / scale);

        seg(layer, x - 6, y - 6, x + 6, y + 6, UI_VIOLET, 3);
        seg(layer, x - 6, y + 6, x + 6, y - 6, UI_VIOLET, 3);
        if (r > 8 && r < MAP_W)
            ring(layer, x, y, r, UI_VIOLET, 1);
    }
    /* us */
    seg(layer, cx - 6, cy, cx + 6, cy, UI_GREEN, 2);
    seg(layer, cx, cy - 6, cx, cy + 6, UI_GREEN, 2);
}

/* ---- the keys ---- */

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static int no_block(void)
{
    if (u.m)
        return 0;
    menu_ui_note(u.why == FOX_MEM_WAIT ? tr(STR_FOX_STILL_WRITING) : tr(STR_FOX_NOT_ENOUGH_MEMORY));
    return 1;
}

static void on_run(lv_event_t *e)
{
    (void)e;
    if (no_block())
        return;
    fox_log_run(&u.m->log, !u.m->log.running, now_ms());
    fox_ui_update();
}

static void on_mark(lv_event_t *e)
{
    char t[FOX_LINE];
    uint16_t date = 0;
    uint32_t sod = 0;

    (void)e;
    if (no_block())
        return;
    if (!fix_now()) {
        menu_ui_note(tr(STR_FOX_MARK_NO_GPS_FIX));
        return;
    }
    if (gps.time_ok && gps.year >= 2020 && gps.year < 2100) {
        date = rec_fat_date(gps.year, gps.month, gps.day);
        sod = (uint32_t)(gps.hh * 3600 + gps.mm * 60 + gps.ss);
    }
    fox_card_line(&u.m->out, t,
                  fox_csv_mark(t, fox_log_mark(&u.m->log, gps.lat_e6, gps.lon_e6, brg, date, sod, now_ms())));
    lv_snprintf(t, sizeof t, tr(STR_FOX_BEARING_MARKED), brg);
    menu_ui_note(t);
    u.shown_marks = 0xFFFFFFFFu;        /* drawn again */
}

static void on_clear(lv_event_t *e)
{
    uint32_t now = now_ms();

    (void)e;
    if (no_block())
        return;
    if (!u.clear_at || now - u.clear_at > CLEAR_MS) {
        u.clear_at = now ? now : 1;
        menu_ui_note(tr(STR_FOX_CLEAR_TOUCH_AGAIN));
        return;
    }
    u.clear_at = 0;
    {
        int running = u.m->log.running;

        fox_log_init(&u.m->log);
        fox_log_run(&u.m->log, running, now);
    }
    fox_card_new(&u.m->out);
    menu_ui_note(tr(STR_FOX_MAP_EMPTIED));
    u.shown_n = 0xFFFFFFFFu;
}

static void on_att(lv_event_t *e)
{
    (void)e;
    if (!radio_func_ok(RADIO_FUNC_PREAMP, radio.mode)) {
        menu_ui_note(tr(STR_FOX_ATT_HF_ONLY));
        return;
    }
    radio_want_preamp = radio.preamp == RADIO_ATT ? RADIO_PAMP_OFF : RADIO_ATT;     /* receive only */
}

static int rf_now(void)
{
    return radio_want_rf_gain >= 0 ? radio_want_rf_gain : radio.rf_gain;
}

static void on_rf(lv_event_t *e)
{
    int v = rf_now(), i = 0;

    (void)e;
    while (i < (int)sizeof rf_steps && rf_steps[i] > v)
        i++;
    /* the next step down from where it is; from the lowest, full again */
    i = i < (int)sizeof rf_steps && rf_steps[i] == v ? i + 1 : i;
    radio_want_rf_gain = rf_steps[i < (int)sizeof rf_steps ? i : 0];
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb, const char *name, lv_obj_t **lbl)
{
    lv_obj_t *k = ui_box(u.root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, h), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    if (name) {
        l = ui_text(k, &ui_font_bold_16, UI_FG, name);
        lv_obj_center(l);
        if (lbl)
            *lbl = l;
    }
    return k;
}

static lv_obj_t *text(int x, int y, int w, const lv_font_t *f, uint32_t colour)
{
    lv_obj_t *l = ui_text(u.root, f, colour, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

void fox_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.shown_n = u.shown_marks = 0xFFFFFFFFu;
    u.map = ui_box(root, MAP_X, top + 2, MAP_W, MAP_H);
    lv_obj_set_style_bg_opa(u.map, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(u.map, ui_c(0x05080C), 0);
    lv_obj_set_style_border_width(u.map, 1, 0);
    lv_obj_set_style_border_color(u.map, ui_c(UI_EDGE_DIM), 0);
    lv_obj_add_event_cb(u.map, on_map_draw, LV_EVENT_DRAW_MAIN, 0);
    u.none = ui_text(u.map, &ui_font_semi_14, UI_DIM, "");
    lv_obj_center(u.none);
    for (int i = 0; i < 8; i++)
        u.info[i] = text(INFO_X, top + 2 + i * 22 + (i ? 6 : 0), INFO_W, i == 0 ? &ui_font_bold_16 : &ui_font_semi_12,
                         i == 0 ? UI_FG : i == 5 ? UI_AMBER : UI_FG);
    u.status = text(MAP_X + 2, top + 2 + MAP_H + 3, DIG_UI_KEYS_X - MAP_X - 8, &ui_font_semi_12, UI_DIM);
    lv_label_set_long_mode(u.status, LV_LABEL_LONG_WRAP);
    u.run = key(top + 4, 34, on_run, tr(STR_FOX_RUN), &u.run_lbl);
    key(top + 42, 34, on_mark, tr(STR_FOX_MARK), 0);
    key(top + 80, 34, on_clear, tr(STR_FOX_CLEAR), &u.clear_lbl);
    u.att = key(top + 118, 30, on_att, tr(STR_FOX_ATT), 0);
    key(top + 152, 30, on_rf, tr(STR_FOX_RF), &u.rf_lbl);
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, on_return, 0, 0));
    u.m = fox_mem_take(&u.why);
    u.built = 1;
    fox_ui_update();
}

void fox_ui_closed(void)
{
    u.built = 0;
    u.root = 0;
    fox_mem_give(u.m);                  /* the lines left written, then the block back */
    u.m = 0;
}

void fox_ui_dial(int steps)
{
    if (!u.built || !steps)
        return;
    brg = ((brg + steps * BRG_STEP) % 360 + 360) % 360;
    u.shown_marks = 0xFFFFFFFFu;
}

void fox_ui_zoom(int steps)
{
    if (!u.built || !steps)
        return;
    scale = aprs_scale_step(scale, -steps);     /* clockwise: in */
    u.shown_n = 0xFFFFFFFFu;
}

/* ---- a reading, and what the page shows ---- */

static void take_reading(void)
{
    struct fox_pt p;
    char t[FOX_LINE];

    memset(&p, 0, sizeof p);
    p.db = (int8_t)radio_smeter_db(radio.smeter);
    {
        uint32_t rx = radio_rx_hz(radio.hz), span = (uint32_t)radio.scope_khz * 1000;
        uint32_t c = radio_scope_centre(rx);

        p.scope = (int8_t)(span && c >= span / 2 ? fox_scope_level(scope_line(), SCOPE_BINS, c - span / 2, span, rx)
                                                 : FOX_NO_LEVEL);
    }
    if (fix_now()) {
        p.fix = 1;
        p.lat = gps.lat_e6;
        p.lon = gps.lon_e6;
    }
    if (gps.time_ok && gps.year >= 2020 && gps.year < 2100) {
        p.date = rec_fat_date(gps.year, gps.month, gps.day);
        p.sod = (uint32_t)(gps.hh * 3600 + gps.mm * 60 + gps.ss);
    }
    p.att = radio.preamp == RADIO_ATT && radio_func_ok(RADIO_FUNC_PREAMP, radio.mode);
    p.rf = (uint8_t)radio.rf_gain;
    fox_card_line(&u.m->out, t, fox_csv_pt(t, fox_log_add(&u.m->log, &p, now_ms())));
}

static void db_text(char *t, int size, int db)
{
    if (db > 0)
        lv_snprintf(t, size, "S9+%d dB", db);
    else
        lv_snprintf(t, size, "%d dB", db);
}

static void dist_text(char *t, int size, uint32_t m)
{
    int n = sbx_radar_format_distance(m, t, (uint32_t)size - 1);

    t[n < 0 ? 0 : n > size - 1 ? size - 1 : n] = 0;
}

static void show_info(void)
{
    struct fox_log *l = &u.m->log;
    char t[48], d[16];
    int32_t e, n;
    struct fox_view v;
    int live = radio.rx && radio.smeter >= 0;

    if (live) {
        db_text(d, sizeof d, radio_smeter_db(radio.smeter));
        lv_snprintf(t, sizeof t, "%s", d);
    } else {
        lv_snprintf(t, sizeof t, "%s", tr(STR_FOX_NO_S_METER));
    }
    lv_label_set_text(u.info[0], t);
    if (l->n) {
        const struct fox_pt *p = fox_log_get(l, fox_log_kept(l) - 1);

        if (p->scope != FOX_NO_LEVEL)
            lv_snprintf(t, sizeof t, tr(STR_FOX_SCOPE_DB), p->scope);
        else
            lv_snprintf(t, sizeof t, "%s", tr(STR_FOX_SCOPE_NONE));
    } else {
        t[0] = 0;
    }
    lv_label_set_text(u.info[1], t);
    if (l->n_top) {
        db_text(d, sizeof d, l->top[0].db);
        lv_snprintf(t, sizeof t, tr(STR_FOX_BEST), d);
    } else {
        lv_snprintf(t, sizeof t, "%s", tr(STR_FOX_BEST_NONE));
    }
    lv_label_set_text(u.info[2], t);
    if (u.g.ok && u.have_centre) {
        fox_view_init(&v, u.c_lat, u.c_lon);
        fox_view_xy(&v, u.g.lat, u.g.lon, &e, &n);
        dist_text(d, sizeof d, fox_dist(e, n));
        lv_snprintf(t, sizeof t, tr(STR_FOX_GUESS), d, fox_bearing(e, n));
    } else {
        lv_snprintf(t, sizeof t, "%s", tr(STR_FOX_GUESS_NONE));
    }
    lv_label_set_text(u.info[3], t);
    if (u.x.pairs && u.have_centre) {
        fox_view_init(&v, u.c_lat, u.c_lon);
        fox_view_xy(&v, u.x.lat, u.x.lon, &e, &n);
        dist_text(d, sizeof d, fox_dist(e, n));
        lv_snprintf(t, sizeof t, tr(STR_FOX_CROSS), d, fox_bearing(e, n));
    } else {
        lv_snprintf(t, sizeof t, "%s", fox_log_marks(l) ? tr(STR_FOX_CROSS_NONE) : "");
    }
    lv_label_set_text(u.info[4], t);
    lv_snprintf(t, sizeof t, tr(STR_FOX_BRG), brg, (unsigned)fox_log_marks(l));
    lv_label_set_text(u.info[5], t);
    lv_snprintf(t, sizeof t, "%s RF %d%%",
                radio_func_ok(RADIO_FUNC_PREAMP, radio.mode) ? radio.preamp == RADIO_ATT ? tr(STR_FOX_ATT) : tr(STR_FOX_ATT_OFF) : "",
                (rf_now() * 100 + 127) / 255);
    lv_label_set_text(u.info[6], t);
    lv_snprintf(t, sizeof t, tr(STR_FOX_READINGS), (unsigned)l->n);
    lv_label_set_text(u.info[7], t);
}

static void show_status(void)
{
    struct fox_card_status s;
    char t[128], extra[40] = "", path[32];

    if (!u.m) {
        lv_label_set_text(u.status, u.why == FOX_MEM_WAIT ? tr(STR_FOX_WRITING_THE_LAST) : HEAP_NO_ROOM);
        lv_obj_set_style_text_color(u.status, ui_c(UI_AMBER), 0);
        return;
    }
    fox_card_status(&u.m->out, &s);
    if (s.lost)
        lv_snprintf(extra, sizeof extra, tr(STR_FOX_LOST), (unsigned)s.lost);
    if (u.m->log.running && !fix_now())
        lv_snprintf(t, sizeof t, tr(STR_FOX_NO_GPS_FIX_LOGGED), extra);
    else if (s.error)
        lv_snprintf(t, sizeof t, tr(STR_FOX_TRACK_NOT_SAVED),
                    s.error == E_NOCARD ? tr(STR_FOX_NO_SD_CARD) : tr(STR_FOX_CARD_ERROR), extra);
    else if (s.name[0] && !sdp_path(SDP_FOX, SDP_AT_WRITE, path, sizeof path))
        lv_snprintf(t, sizeof t, tr(STR_FOX_TRACK_LINES), path, s.name, (unsigned)s.written, extra);
    else if (!u.m->log.running && !sdp_path(SDP_FOX, SDP_AT_WRITE, path, sizeof path))
        lv_snprintf(t, sizeof t, tr(STR_FOX_RUN_HINT), path);
    else
        lv_snprintf(t, sizeof t, tr(STR_FOX_LOGGING), extra);
    lv_label_set_text(u.status, t);
    lv_obj_set_style_text_color(u.status, ui_c(u.m->log.running && !fix_now() ? UI_AMBER
                                               : s.error || s.lost ? UI_AMBER : UI_DIM), 0);
}

void fox_ui_update(void)
{
    struct fox_log *l;
    int redraw = 0;

    if (!u.built)
        return;
    {
        static uint32_t last;           /* the texts five times a second, not every pass */
        uint32_t t = now_ms();

        if (t - last < 200 && u.m && !(u.m->log.running && (int32_t)(t - u.m->log.next_ms) >= 0))
            return;
        last = t;
    }
    if (!u.m && u.why == FOX_MEM_WAIT)  /* the last page's lines now written: take it */
        u.m = fox_mem_take(&u.why);
    if (u.clear_at && now_ms() - u.clear_at > CLEAR_MS)
        u.clear_at = 0;
    show_status();
    if (!u.m) {
        lv_label_set_text(u.none, "");
        return;
    }
    l = &u.m->log;
    if (fox_log_due(l, now_ms()) && radio.rx && radio.smeter >= 0)
        take_reading();
    /* the middle: where we are, else the last place we were */
    if (fix_now()) {
        if (!u.have_centre || u.c_lat != gps.lat_e6 || u.c_lon != gps.lon_e6)
            redraw = 1;
        u.have_centre = 1;
        u.c_lat = gps.lat_e6;
        u.c_lon = gps.lon_e6;
    }
    lv_label_set_text(u.none, u.have_centre ? "" : tr(STR_FOX_NO_GPS_FIX_NO_MAP));
    if (l->n != u.shown_n || l->n_marks != u.shown_marks) {
        fox_guess(l, &u.g);
        fox_cross(l, &u.x);
        u.shown_n = l->n;
        u.shown_marks = l->n_marks;
        redraw = 1;
    }
    lv_label_set_text(u.run_lbl, l->running ? tr(STR_FOX_PAUSE) : tr(STR_FOX_RUN));
    ui_tile_style(u.run, l->running ? UI_TILE_CYAN : UI_TILE_NORMAL);
    ui_tile_style(u.att, radio.preamp == RADIO_ATT && radio_func_ok(RADIO_FUNC_PREAMP, radio.mode)
                             ? UI_TILE_AMBER : UI_TILE_NORMAL);
    lv_label_set_text(u.clear_lbl, u.clear_at ? tr(STR_FOX_SURE) : tr(STR_FOX_CLEAR));
    show_info();
    if (redraw)
        lv_obj_invalidate(u.map);
}
