/* MENU > MAPS > BEACONS: see beacons_ui.h. Receive only. No doubles
 * here (the LVGL task); the schedule and great-circle geometry are the
 * library's integers (shackbox_ncdxf.h). */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "beacons_ui.h"
#include "dig_ui.h"
#include "gps.h"
#include "kit_radio.h"
#include "lang.h"
#include "popup.h"
#include "settings.h"
#include "shackbox_ncdxf.h"
#include "theme.h"
#include "timeset.h"

#define ROW_H  24
#define LEFT   6
#define RIGHT  (DIG_UI_KEYS_X - 6)

/* the table's columns: a cell clips what is wider than its column, so the
 * place's is as wide as the list's longest ("United Nations, New York",
 * 162 px) and a space more, all there is between the call sign and the
 * distance (#201). tools/test_beacons_fit.py measures every call sign and
 * place of the list against these, with the cells' font */
enum { C_BAND, C_CALL, C_QTH, C_DIST, C_BRG, COLS };
static const int col_x[COLS] = { LEFT, LEFT + 48, LEFT + 112, LEFT + 280, LEFT + 340 };
static const int col_w[COLS] = { 44, 64, 168, 56, 54 };
static const uint16_t col_head[COLS] = {
    STR_BEACONS_BAND, STR_BEACONS_ONNOW, STR_BEACONS_QTH, STR_BEACONS_DIST, STR_BEACONS_BRG,
};

static struct {
    lv_obj_t *root, *head[COLS], *row[BEACONS_BANDS], *cell[BEACONS_BANDS][COLS];
    lv_obj_t *detail, *place, *clock, *rxonly;
    void (*exit)(void);
    int top, sel, built;
} u;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* ------------------------------------------------------------ snapshot */

void beacons_snapshot(struct beacons_snap *s)
{
    uint32_t t = now_ms();
    int32_t lat = 0, lon = 0;

    memset(s, 0, sizeof *s);
    s->utc = timeset_unix(&gps, t);
    s->have_time = s->utc != 0;
    if (s->have_time) {
        timeset_utc(s->utc_str, sizeof s->utc_str, &gps, t);
        s->slot = sbx_ncdxf_slot(s->utc);
        s->secs = sbx_ncdxf_secs_into_slot(s->utc);
    } else {
        s->utc_str[0] = '-';
        s->utc_str[1] = '-';
        s->utc_str[2] = 0;
    }

    if (gps.on && gps.fix) {
        lat = gps.lat_e6;
        lon = gps.lon_e6;
        s->have_pos = 1;
        s->from_fix = 1;
    } else {
        struct settings set;

        settings_get(&set);
        s->grid[0] = set.ft8_grid[0];
        s->grid[1] = set.ft8_grid[1];
        s->grid[2] = set.ft8_grid[2];
        s->grid[3] = set.ft8_grid[3];
        s->grid[4] = 0;
        /* a grid we have is confirmed by the library parsing it */
        {
            uint32_t d = 0, b = 0;

            s->have_pos = sbx_ncdxf_range_bearing_grid(s->grid, 0, &d, &b) == 0;
        }
    }

    for (int i = 0; i < BEACONS_BANDS; i++) {
        s->band[i].khz = sbx_ncdxf_band_khz(i);
        s->band[i].beacon = s->have_time ? sbx_ncdxf_on_band(s->utc, i) : -1;
        s->band[i].call = s->band[i].beacon >= 0 ? sbx_ncdxf_call(s->band[i].beacon) : "";
        s->band[i].qth = s->band[i].beacon >= 0 ? sbx_ncdxf_qth(s->band[i].beacon) : "";
        if (s->have_pos && s->band[i].beacon >= 0) {
            uint32_t d = 0, b = 0;
            int r = s->from_fix ? sbx_ncdxf_range_bearing_e6(lat, lon, s->band[i].beacon, &d, &b)
                                : sbx_ncdxf_range_bearing_grid(s->grid, s->band[i].beacon, &d, &b);

            if (r == 0) {
                s->band[i].have_geo = 1;
                s->band[i].dist_km = d;
                s->band[i].brg = b;
            }
        }
    }
}

/* ------------------------------------------------------------------ UI */

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void on_row(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);

    if (i >= 0 && i < BEACONS_BANDS)
        u.sel = i;
    beacons_ui_update();
}

static void on_tune(lv_event_t *e)
{
    uint32_t hz;

    (void)e;
    if (u.sel < 0 || u.sel >= BEACONS_BANDS)
        return;
    hz = sbx_ncdxf_band_khz(u.sel) * 1000u;
    if (hz && kit_rx_can(KIT_RX_MAIN, hz, KIT_CW))
        kit_rx_tune(KIT_RX_MAIN, hz, KIT_CW);       /* receive tuning only */
}

static lv_obj_t *label(lv_obj_t *parent, int x, int y, int w, const lv_font_t *f, uint32_t colour)
{
    lv_obj_t *l = ui_text(parent, f, colour, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

void beacons_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *tune, *tl, *ret;
    int y;

    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.top = top;

    for (int c = 0; c < COLS; c++) {
        u.head[c] = label(root, col_x[c], top + 1, col_w[c], &ui_font_semi_12, UI_DIM);
        lv_label_set_text(u.head[c], tr_id(col_head[c]));
    }
    y = top + 16;
    for (int i = 0; i < BEACONS_BANDS; i++) {
        u.row[i] = ui_box(root, LEFT, y + i * (ROW_H + 1), RIGHT - LEFT, ROW_H);
        lv_obj_set_style_radius(u.row[i], 3, 0);
        lv_obj_set_style_border_width(u.row[i], 0, 0);
        lv_obj_set_style_bg_color(u.row[i], ui_c(UI_KEY), 0);
        lv_obj_set_style_bg_color(u.row[i], ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(u.row[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(u.row[i], on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        for (int c = 0; c < COLS; c++)
            u.cell[i][c] = label(u.row[i], col_x[c], 4, col_w[c], &ui_font_semi_14,
                                 c == C_BAND ? UI_GREEN : UI_FG);
    }

    y = top + 16 + BEACONS_BANDS * (ROW_H + 1) + 4;
    u.detail = label(root, LEFT, y, RIGHT - LEFT, &ui_font_bold_16, UI_AMBER);
    u.place = label(root, LEFT, y + 22, RIGHT - LEFT, &ui_font_semi_12, UI_DIM);
    u.clock = label(root, LEFT, y + 38, RIGHT - LEFT, &ui_font_semi_12, UI_DIM);
    u.rxonly = label(root, LEFT, y + 54, RIGHT - LEFT, &ui_font_semi_12, UI_GREEN);
    lv_label_set_text(u.rxonly, tr(STR_BEACONS_RXONLY));

    tune = ui_box(root, DIG_UI_KEYS_X, top + 4, DIG_UI_KEY_W, 40);
    ui_tile_style(tune, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(tune, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(tune, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(tune, on_tune, LV_EVENT_CLICKED, 0);
    tl = ui_text(tune, &ui_font_bold_16, UI_FG, tr(STR_BEACONS_TUNE));
    lv_obj_center(tl);

    ret = ui_box(root, DIG_UI_KEYS_X, UI_PAGE_RETURN_Y, DIG_UI_KEY_W, UI_POPUP_RETURN_H);
    lv_obj_add_flag(ret, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(ret, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(ret);

    u.built = 1;
    beacons_ui_update();
}

static void set(lv_obj_t *l, const char *t)
{
    if (l)
        lv_label_set_text(l, t ? t : "");
}

void beacons_ui_update(void)
{
    struct beacons_snap s;
    char t[96];

    if (!u.built)
        return;
    beacons_snapshot(&s);

    for (int i = 0; i < BEACONS_BANDS; i++) {
        set(u.cell[i][C_BAND], sbx_ncdxf_band_name(i));
        set(u.cell[i][C_CALL], s.band[i].call);
        set(u.cell[i][C_QTH], s.band[i].qth);
        if (s.band[i].have_geo) {
            lv_snprintf(t, sizeof t, "%u", (unsigned)s.band[i].dist_km);
            set(u.cell[i][C_DIST], t);
            lv_snprintf(t, sizeof t, "%u", (unsigned)s.band[i].brg);
            set(u.cell[i][C_BRG], t);
        } else {
            set(u.cell[i][C_DIST], "");
            set(u.cell[i][C_BRG], "");
        }
        lv_obj_set_style_bg_color(u.row[i], ui_c(i == u.sel ? UI_SELECT : UI_KEY), 0);
    }

    if (u.sel >= 0 && u.sel < BEACONS_BANDS) {
        uint32_t khz = s.band[u.sel].khz;

        lv_snprintf(t, sizeof t, "%s  %u.%03u MHz  %s  %s", sbx_ncdxf_band_name(u.sel),
                    (unsigned)(khz / 1000), (unsigned)(khz % 1000),
                    s.band[u.sel].call[0] ? s.band[u.sel].call : "-", s.band[u.sel].qth);
        set(u.detail, t);
    }

    if (!s.have_pos)
        set(u.place, tr(STR_BEACONS_NO_GRID));
    else if (s.from_fix)
        set(u.place, tr(STR_BEACONS_FROM_FIX));
    else {
        lv_snprintf(t, sizeof t, tr(STR_BEACONS_FROM_GRID), s.grid);
        set(u.place, t);
    }

    if (!s.have_time)
        set(u.clock, tr(STR_BEACONS_WAIT_UTC));
    else {
        lv_snprintf(t, sizeof t, tr(STR_BEACONS_SLOT), s.utc_str, s.slot + 1, s.secs);
        set(u.clock, t);
    }
}

void beacons_ui_closed(void)
{
    u.built = 0;
    u.root = 0;
}

void beacons_ui_dial(int steps)
{
    if (!u.built || !steps)
        return;
    u.sel += steps > 0 ? 1 : -1;
    if (u.sel < 0)
        u.sel = 0;
    if (u.sel >= BEACONS_BANDS)
        u.sel = BEACONS_BANDS - 1;
    beacons_ui_update();
}
