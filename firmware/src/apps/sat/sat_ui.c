/* MENU > FIELD > SAT: see sat_ui.h. No doubles here (the LVGL task):
 * the sky plot's geometry is sat_sky.c's integers. */
#include <string.h>
#include "dig_ui.h"
#include "kit_tune.h"
#include "ontime_ui.h"
#include "popup.h"
#include "sat_list.h"
#include "sat_sgp4.h"
#include "sat_sky.h"
#include "sat_trk.h"
#include "sat_ui.h"
#include "sat_up.h"
#include "theme.h"
#include "sd_paths.h"
#include "lang.h"

#define SKY_X   4
#define SKY_S   172                     /* the plot's box */
#define SKY_R   78                      /* the horizon's radius */
#define LIST_X  (SKY_X + SKY_S + 8)
#define LIST_W  (DIG_UI_KEYS_X - LIST_X - 4)
#define ROW_H   16
#define COLS    4

static struct {
    lv_obj_t *root, *sky, *head[COLS], *row[SAT_ROWS], *cell[SAT_ROWS][COLS];
    lv_obj_t *n_lbl[4], *sel_name, *sel_pass, *info[4], *note, *track, *track_lbl;
    lv_obj_t *up, *less, *more, *tone, *tone_lbl, *up_say[2];
    void (*exit)(void);
    int built;
} u;
static struct sat_status s, shown;

/* az, el (degrees) to the plot: the zenith in the middle (sat_sky.h) */
static void sky_xy(const lv_area_t *a, int az, int el, int *x, int *y)
{
    sat_sky_xy((a->x1 + a->x2) / 2, (a->y1 + a->y2) / 2, SKY_R, az, el, x, y);
}

static void ring(lv_layer_t *layer, int cx, int cy, int r, uint32_t colour)
{
    lv_draw_rect_dsc_t d;
    lv_area_t a = { cx - r, cy - r, cx + r, cy + r };

    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_opa = LV_OPA_TRANSP;
    d.border_width = 1;
    d.border_color = ui_c(colour);
    lv_draw_rect(layer, &d, &a);
}

static void dot(lv_layer_t *layer, int x, int y, int r, uint32_t colour)
{
    lv_draw_rect_dsc_t d;
    lv_area_t a = { x - r, y - r, x + r, y + r };

    lv_draw_rect_dsc_init(&d);
    d.radius = LV_RADIUS_CIRCLE;
    d.bg_color = ui_c(colour);
    d.border_width = 1;
    d.border_color = lv_color_black();
    lv_draw_rect(layer, &d, &a);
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

static void on_sky_draw(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    int cx, cy, x, y, px = 0, py = 0;

    lv_obj_get_coords(lv_event_get_target(e), &a);
    cx = (a.x1 + a.x2) / 2;
    cy = (a.y1 + a.y2) / 2;
    ring(layer, cx, cy, SKY_R, UI_EDGE);
    ring(layer, cx, cy, SKY_R * 2 / 3, UI_EDGE_DIM);
    ring(layer, cx, cy, SKY_R / 3, UI_EDGE_DIM);
    seg(layer, cx - SKY_R, cy, cx + SKY_R, cy, UI_EDGE_DIM, 1);
    seg(layer, cx, cy - SKY_R, cx, cy + SKY_R, UI_EDGE_DIM, 1);
    if (s.state != SAT_ST_OK)
        return;
    /* the chosen pass */
    for (int i = 0; i < s.path_n; i++) {
        sky_xy(&a, s.path_az[i], s.path_el[i], &x, &y);
        if (i)
            seg(layer, px, py, x, y, UI_CYAN, 2);
        px = x;
        py = y;
    }
    if (s.path_n) {
        sky_xy(&a, s.path_az[0], 0, &x, &y);
        dot(layer, x, y, 4, UI_GREEN);              /* AOS */
        sky_xy(&a, s.path_az[s.path_n - 1], 0, &x, &y);
        dot(layer, x, y, 4, UI_RED);                /* LOS */
    }
    /* where it is now, if up */
    if (s.have_now && s.el_cdeg >= 0) {
        sky_xy(&a, s.az_cdeg / 100, s.el_cdeg / 100, &x, &y);
        dot(layer, x, y, 6, UI_AMBER);
    }
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void on_row(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);

    if (i < s.n_rows)
        sat_trk_select(s.rows[i].sat);
}

static void on_track(lv_event_t *e)
{
    (void)e;
    sat_trk_track(!s.track);
}

#define DIAL_STEP  10                   /* Hz a detent turned slowly, faster longer (kit_tune.c) */
#define MULTI_STEP 1000
#define WHY_MS     4000                 /* the dial turned without TRACK: how it tunes, shown this long */

static uint32_t why_at;
static int why, why_shown;

/* without TRACK the dial tunes nothing (sat_trk_dial): the page says what does */
static void turned(void)
{
    if (!s.track && s.state == SAT_ST_OK) {       /* else the line says what is missing */
        why = 1;
        why_at = lv_tick_get();
    }
}

void sat_ui_dial(int steps)
{
    static struct kit_spin spin;

    turned();
    sat_trk_dial(kit_tune_turn(&spin, steps, lv_tick_get(), DIAL_STEP));
}

void sat_ui_multi(int steps)
{
    turned();
    sat_trk_dial(steps * MULTI_STEP);
}

static void on_up(lv_event_t *e)
{
    (void)e;
    sat_trk_uplink(!s.up_want);
}

static void on_trim(lv_event_t *e)
{
    sat_trk_trim((int)(intptr_t)lv_event_get_user_data(e));
}

static int armed;                       /* the tone that switches it on chosen */

static void on_tone(lv_event_t *e)
{
    (void)e;
    armed = !armed;
    sat_trk_arm(armed);
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, void *data)
{
    lv_obj_t *k = ui_box(u.root, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, data);
    return k;
}

static lv_obj_t *text(lv_obj_t *parent, int x, int y, int w, const lv_font_t *f, uint32_t colour)
{
    lv_obj_t *l = ui_text(parent, f, colour, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

static const int col_x[COLS] = { 4, 94, 140, 174 }, col_w[COLS] = { 88, 44, 32, 44 };
static const uint16_t col_head[COLS] = { STR_SAT_SAT, STR_SAT_AOS, STR_SAT_MAX, STR_SAT_IN };

void sat_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const char *const nesw[4] = { "N", "E", "S", "W" };
    int y;

    memset(&u, 0, sizeof u);
    memset(&shown, 0xFF, sizeof shown);
    u.root = root;
    u.exit = exit;
    u.sky = ui_box(root, SKY_X, top + 2, SKY_S, SKY_S);
    lv_obj_add_event_cb(u.sky, on_sky_draw, LV_EVENT_DRAW_MAIN, 0);
    for (int i = 0; i < 4; i++) {
        int cx = SKY_X + SKY_S / 2, cy = top + 2 + SKY_S / 2;
        int dx[4] = { 0, SKY_R + 4, 0, -SKY_R - 10 }, dy[4] = { -SKY_R - 9, -7, SKY_R - 4, -7 };

        u.n_lbl[i] = ui_text(root, &ui_font_semi_12, UI_DIM, nesw[i]);
        lv_obj_set_pos(u.n_lbl[i], cx + dx[i] - (i == 0 || i == 2 ? 3 : 0), cy + dy[i]);
    }
    u.sel_name = text(root, SKY_X, top + SKY_S + 3, SKY_S, &ui_font_bold_16, UI_FG);
    u.sel_pass = text(root, SKY_X, top + SKY_S + 22, SKY_S + 8, &ui_font_semi_12, UI_DIM);

    /* the passes */
    for (int c = 0; c < COLS; c++) {
        u.head[c] = text(root, LIST_X + col_x[c], top + 1, col_w[c], &ui_font_semi_12, UI_DIM);
        lv_label_set_text(u.head[c], tr_id(col_head[c]));
    }
    y = top + 16;
    for (int i = 0; i < SAT_ROWS; i++) {
        u.row[i] = key(LIST_X, y + i * (ROW_H + 1), LIST_W, ROW_H, on_row, (void *)(intptr_t)i);
        lv_obj_set_style_radius(u.row[i], 3, 0);
        for (int c = 0; c < COLS; c++)
            u.cell[i][c] = text(u.row[i], col_x[c], 1, col_w[c], &ui_font_semi_12, UI_FG);
    }
    /* the chosen one now */
    y = top + 16 + SAT_ROWS * (ROW_H + 1) + 2;
    for (int i = 0; i < 4; i++)
        u.info[i] = text(root, LIST_X + 4, y + i * 14, i == 3 || i < 2 ? LIST_W : LIST_W + 60, i == 2 ? &ui_font_bold_16 : &ui_font_semi_12,
                         i == 2 ? UI_AMBER : UI_FG);
    lv_obj_set_y(u.info[3], y + 3 * 14 + 5);
    u.note = text(root, LIST_X + 4, y + 4 * 14 + 5, LV_HOR_RES - LIST_X - 10 - UI_POPUP_RETURN_W + 30,
                  &ui_font_semi_12, UI_AMBER);
    lv_label_set_long_mode(u.note, LV_LABEL_LONG_WRAP);

    /* TRACK, and the return key */
    u.track = key(DIG_UI_KEYS_X, top + 4, DIG_UI_KEY_W, 40, on_track, 0);
    u.track_lbl = ui_text(u.track, &ui_font_bold_16, UI_FG, tr(STR_SAT_TRACK));
    lv_obj_center(u.track_lbl);
    u.up = key(DIG_UI_KEYS_X, top + 48, DIG_UI_KEY_W, 40, on_up, 0);
    lv_obj_center(ui_text(u.up, &ui_font_bold_16, UI_FG, tr(STR_SAT_UPLINK)));
    u.less = key(DIG_UI_KEYS_X, top + 92, DIG_UI_KEY_W / 2 - 2, 32, on_trim, (void *)(intptr_t)-SAT_UP_TRIM_STEP);
    lv_obj_center(ui_text(u.less, &ui_font_bold_16, UI_FG, "-"));
    u.more = key(DIG_UI_KEYS_X + DIG_UI_KEY_W / 2 + 2, top + 92, DIG_UI_KEY_W / 2 - 2, 32, on_trim,
                 (void *)(intptr_t)SAT_UP_TRIM_STEP);
    lv_obj_center(ui_text(u.more, &ui_font_bold_16, UI_FG, "+"));
    u.tone = key(DIG_UI_KEYS_X, top + 92, DIG_UI_KEY_W, 32, on_tone, 0);
    u.tone_lbl = ui_text(u.tone, &ui_font_semi_12, UI_FG, "");
    for (int i = 0; i < 2; i++)
        u.up_say[i] = text(root, DIG_UI_KEYS_X, top + 126 + i * 14, DIG_UI_KEY_W + 4, &ui_font_semi_12, i ? UI_DIM : UI_FG);
    armed = 0;
    ui_return_icon(key(LV_HOR_RES - 6 - UI_POPUP_RETURN_W + 30, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
                       UI_POPUP_RETURN_W - 30, UI_POPUP_RETURN_H, on_return, 0));
    u.built = 1;
    sat_trk_open();
    sat_ui_update();
}

void sat_ui_closed(void)
{
    u.built = 0;
    u.root = 0;
    sat_trk_close();
}

static void hhmm(char *t, int size, int64_t ms)
{
    int32_t day_s = (int32_t)((ms / 1000) % 86400);

    lv_snprintf(t, size, "%02d:%02d", (int)(day_s / 3600), (int)(day_s / 60 % 60));
}

/* "up", "4m", "1h05" until @ms */
static void until(char *t, int size, int64_t ms, int64_t now)
{
    int32_t m = (int32_t)((ms - now + 59999) / 60000);

    if (m <= 0)
        lv_snprintf(t, size, tr(STR_SAT_NOW));
    else if (m < 60)
        lv_snprintf(t, size, "%dm", (int)m);
    else
        lv_snprintf(t, size, "%dh%02d", (int)(m / 60), (int)(m % 60));
}

/* 145.803.4 (MHz.kHz.100 Hz) */
static void freq(char *t, int size, uint32_t hz)
{
    lv_snprintf(t, size, "%u.%03u.%u", (unsigned)(hz / 1000000), (unsigned)(hz / 1000 % 1000),
                (unsigned)(hz / 100 % 10));
}

#define TLE_PATH SDP_IN_OLD(SDP_SAT_DIR "\\" SDP_SAT_TLE)

/* why there are no passes (SAT_ST_*), in @t if it needs a file's name */
static const char *state_text(int st, char *t, int size)
{
    switch (st) {
    case SAT_ST_READING: lv_snprintf(t, size, tr(STR_SAT_READING), TLE_PATH); return t;
    case SAT_ST_NOCARD:  return tr(STR_SAT_NO_SD_CARD);
    case SAT_ST_NOFILE:  lv_snprintf(t, size, tr(STR_SAT_NO_FILE), TLE_PATH); return t;
    case SAT_ST_TOOBIG:  lv_snprintf(t, size, tr(STR_SAT_TOO_LONG), SDP_SAT_TLE, SDP_SAT_SATS); return t;
    case SAT_ST_NOSATS:  lv_snprintf(t, size, tr(STR_SAT_NO_USABLE_SETS), SDP_SAT_TLE, SDP_SAT_SATS); return t;
    case SAT_ST_NOMEM:   return tr(STR_SAT_NOT_ENOUGH_MEMORY_CLOSE);
    case SAT_ST_NOTIME:  return ontime_old_words(t, size) ? t : tr(STR_SAT_NO_UTC_YET_PASSES);  /* the PC's too old: that */
    case SAT_ST_NOPLACE: return tr(STR_SAT_NO_GPS_FIX_AND);
    default:             return "";
    }
}

/* the task's note (SAT_NOTE_*), in @t if it needs a file's name */
static const char *note_text(int note, char *t, int size)
{
    switch (note) {
    case SAT_NOTE_AGE_OLD:      lv_snprintf(t, size, tr(STR_SAT_ELEMENTS_A_WEEK_OLD), SDP_SAT_TLE); return t;
    case SAT_NOTE_AGE_STALE:    return tr(STR_SAT_ELEMENTS_30_DAYS_OLD);
    case SAT_NOTE_AGE_FUTURE:   return tr(STR_SAT_ELEMENTS_AHEAD);
    case SAT_NOTE_NO_POSITION:  return tr(STR_SAT_NO_POSITION);
    case SAT_NOTE_NO_DOWNLINK:  lv_snprintf(t, size, tr(STR_SAT_TRACK_NO_DOWNLINK), SDP_SAT_SATS); return t;
    case SAT_NOTE_WAITING:      return tr(STR_SAT_TRACK_WAITING);
    case SAT_NOTE_OUT_OF_BAND:  return tr(STR_SAT_TRACK_OUT_OF_BAND);
    default:                    return "";
    }
}

/* UPLINK's reason, in @t if it needs a file's name; "" none */
static const char *up_text(int state, char *t, int size)
{
    switch (state) {
    case SAT_UP_ON:      return tr(STR_SAT_UPLINK_ON);
    case SAT_UP_LOCKED:  return tr(STR_SAT_UPLINK_LOCKED);
    case SAT_UP_NONE:    lv_snprintf(t, size, tr(STR_SAT_UPLINK_NONE), SDP_SAT_SATS); return t;
    case SAT_UP_WAITING: return tr(STR_SAT_UPLINK_WAITING);
    case SAT_UP_OUTSIDE: return tr(STR_SAT_UPLINK_OUTSIDE);
    case SAT_UP_REFUSED: return tr(STR_SAT_UPLINK_REFUSED);
    case SAT_UP_PAIR:    return tr(STR_SAT_UPLINK_PAIR);
    default:             return "";
    }
}

static void show(lv_obj_t *o, int on)
{
    if (on)
        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void uplink_update(void)
{
    int on = s.state == SAT_ST_OK && s.up_want;
    char f[16], t[32];

    if (!s.up_want && !s.track)
        armed = 0;                      /* another satellite: its own tone */
    ui_tile_style(u.up, !on ? UI_TILE_NORMAL : s.up_state == SAT_UP_ON ? UI_TILE_AMBER : UI_TILE_CYAN);
    show(u.less, on && s.up_linear);
    show(u.more, on && s.up_linear);
    show(u.tone, on && !s.up_linear && s.up_arm);
    lv_snprintf(t, sizeof t, tr(STR_SAT_TONE), (unsigned)(s.up_tone / 10), (unsigned)(s.up_tone % 10));
    lv_label_set_text(u.tone_lbl, t);
    lv_obj_center(u.tone_lbl);
    if (!on || !s.up_hz) {
        lv_label_set_text(u.up_say[0], "");
        lv_label_set_text(u.up_say[1], "");
        return;
    }
    freq(f, sizeof f, s.up_hz);
    lv_label_set_text(u.up_say[0], f);
    if (s.up_linear)
        lv_snprintf(t, sizeof t, "%s %+d", sat_list_mode_name(s.up_mode), (int)s.up_trim);
    else if (s.up_tone)
        lv_snprintf(t, sizeof t, tr(STR_SAT_TONE), (unsigned)(s.up_tone / 10), (unsigned)(s.up_tone % 10));
    else
        lv_snprintf(t, sizeof t, "%s", sat_list_mode_name(s.up_mode));
    lv_label_set_text(u.up_say[1], t);
}

void sat_ui_update(void)
{
    char t[64], f[16], w[96];

    if (!u.built)
        return;
    sat_trk_get(&s);
    if (why && (s.track || lv_tick_get() - why_at >= WHY_MS))
        why = 0;
    if (!memcmp(&s, &shown, sizeof s) && why == why_shown)
        return;
    why_shown = why;
    /* only whole seconds change the text; the plot redrawn with them */
    for (int i = 0; i < SAT_ROWS; i++) {
        const struct sat_row *r = &s.rows[i];

        if (i >= s.n_rows || s.state != SAT_ST_OK) {
            lv_obj_add_flag(u.row[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_clear_flag(u.row[i], LV_OBJ_FLAG_HIDDEN);
        ui_tile_style(u.row[i], i == s.sel_row ? UI_TILE_CYAN : UI_TILE_NORMAL);
        lv_obj_set_style_radius(u.row[i], 3, 0);
        lv_label_set_text(u.cell[i][0], r->name);
        lv_obj_set_style_text_color(u.cell[i][0], ui_c(r->age >= SAT_AGE_STALE ? UI_DIM : UI_FG), 0);
        if (r->up) {
            lv_label_set_text(u.cell[i][1], tr(STR_SAT_UP));
            lv_obj_set_style_text_color(u.cell[i][1], ui_c(UI_GREEN), 0);
        } else {
            hhmm(t, sizeof t, r->aos_ms);
            lv_label_set_text(u.cell[i][1], t);
            lv_obj_set_style_text_color(u.cell[i][1], ui_c(UI_FG), 0);
        }
        lv_snprintf(t, sizeof t, "%d\xC2\xB0", (int)r->max_el);
        lv_label_set_text(u.cell[i][2], t);
        /* up: the time left, green */
        until(t, sizeof t, r->up ? r->los_ms : r->aos_ms, s.now_ms);
        lv_label_set_text(u.cell[i][3], t);
        lv_obj_set_style_text_color(u.cell[i][3], ui_c(r->up ? UI_GREEN : UI_FG), 0);
    }
    /* the chosen one */
    {
        const struct sat_row *r = s.sel_row >= 0 ? &s.rows[s.sel_row] : 0;

        if (s.state == SAT_ST_OK && r) {
            char a[8], b[8];

            lv_label_set_text(u.sel_name, r->name);
            hhmm(a, sizeof a, r->aos_ms);
            hhmm(b, sizeof b, r->los_ms);
            lv_snprintf(t, sizeof t, tr(STR_SAT_AOS_LOS), a, (int)r->aos_az, b, (int)r->los_az);
            lv_label_set_text(u.sel_pass, t);
        } else {
            lv_label_set_text(u.sel_name, "");
            lv_label_set_text(u.sel_pass, s.state == SAT_ST_OK && s.n_rows == 0 && s.searched >= s.loaded
                                              ? tr(STR_SAT_NO_PASS_IN_THE) : "");
        }
        if (s.state == SAT_ST_OK && s.have_now) {
            int el = s.el_cdeg, az = s.az_cdeg;

            lv_snprintf(t, sizeof t, tr(STR_SAT_AZ_EL), az / 100, az % 100 / 10,
                        el < 0 ? "-" : "", (el < 0 ? -el : el) / 100, (el < 0 ? -el : el) % 100 / 10);
            lv_label_set_text(u.info[0], t);
            lv_snprintf(t, sizeof t, tr(STR_SAT_KM_KM_S), (int)s.range_km, s.rate_m_s < 0 ? "-" : "+",
                        (int)((s.rate_m_s < 0 ? -s.rate_m_s : s.rate_m_s) / 1000),
                        (int)((s.rate_m_s < 0 ? -s.rate_m_s : s.rate_m_s) % 1000 / 10));
            lv_label_set_text(u.info[1], t);
            if (s.heard_hz && r) {
                int32_t dop = (int32_t)(s.heard_hz - r->down_hz);

                freq(f, sizeof f, sat_trk_rx_hz(&s));
                lv_snprintf(t, sizeof t, tr(STR_SAT_RX), f, sat_list_mode_name(r->mode));
                lv_label_set_text(u.info[2], t);
                freq(f, sizeof f, r->down_hz);
                lv_snprintf(t, sizeof t, tr(STR_SAT_DOWN_DOPPLER_HZ), f, (int)dop);
                lv_label_set_text(u.info[3], t);
            } else {
                lv_label_set_text(u.info[2], "");
                lv_snprintf(t, sizeof t, tr(STR_SAT_NO_DOWNLINK_LISTED), SDP_SAT_SATS);
                lv_label_set_text(u.info[3], t);
            }
        } else {
            for (int i = 0; i < 4; i++)
                lv_label_set_text(u.info[i], "");
        }
    }
    /* why not, or a warning; a grid's place said */
    {
        const char *n = s.state == SAT_ST_OK ? note_text(s.note, w, sizeof w) : state_text(s.state, w, sizeof w);

        if (s.state == SAT_ST_OK && s.up_want && s.up_state != SAT_UP_OFF && s.note != SAT_NOTE_OUT_OF_BAND)
            n = up_text(s.up_state, w, sizeof w);
        if (s.state == SAT_ST_OK && !s.up_want && s.track && s.dial_hz && s.note != SAT_NOTE_OUT_OF_BAND) {
            int32_t d = s.dial_hz < 0 ? -s.dial_hz : s.dial_hz;

            lv_snprintf(w, sizeof w, tr(STR_SAT_TRACK_DIAL), s.dial_hz < 0 ? "-" : "+", (int)(d / 1000), (int)(d % 1000 / 10));
            n = w;
        }
        if (s.state == SAT_ST_OK && !n[0] && s.track && s.tuning && s.tuned_hz) {
            freq(f, sizeof f, s.tuned_hz);
            lv_snprintf(t, sizeof t, tr(STR_SAT_TRACK_RECEIVER_SET_TO), f);
            n = t;
        }
        if (s.state == SAT_ST_OK && !n[0]) {
            /* the place from the grid; the passes by the PC's time and not the
             * GPS's (no fix then, so both): said, with its age */
            char pc[40];
            int by_pc = ontime_pc_words(pc, sizeof pc, 0);

            lv_snprintf(w, sizeof w, "%s%s%s", s.from_grid ? tr(STR_SAT_PLACE_FROM_THE_GRID) : "",
                        s.from_grid && by_pc ? "; " : "", pc);
            n = w;
        }
        if (s.state == SAT_ST_OK && !n[0] && s.searched < s.loaded) {
            lv_snprintf(t, sizeof t, tr(STR_SAT_SEARCHING_OF), s.searched, s.loaded);
            n = t;
        }
        if (why)
            n = tr(STR_SAT_TRACK_FOR_DIAL);
        lv_label_set_text(u.note, n);
    }
    ui_tile_style(u.track, s.track ? (s.tuning ? UI_TILE_AMBER : UI_TILE_CYAN) : UI_TILE_NORMAL);
    uplink_update();
    lv_obj_invalidate(u.sky);
    shown = s;
}
