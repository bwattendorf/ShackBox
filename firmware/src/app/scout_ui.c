/* MENU > MAPS > SCOUT: see scout_ui.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "dig_cfg.h"
#include "dig_ui.h"
#include "ft8_rx.h"
#include "lang.h"
#include "menu_ui.h"
#include "ontime_ui.h"
#include "popup.h"
#include "stn_touch.h"
#include "radio.h"
#include "scout_run.h"
#include "scout_ui.h"
#include "theme.h"

#define ROW_X   4
#define ROW_W   (DIG_UI_KEYS_X - ROW_X - 8)
#define ROWS_H  178                     /* all the bands' rows: what is left over the two lines (at most 17 a row) */
#define COLS    6

static const uint32_t colour[SCOUT_BANDS] = {
    0xB4B4C8, 0xFF6464, 0xFFA040, 0xFFE040, 0x70E070, 0x40E0D0,
    0x50A8FF, 0xA888FF, 0xFF70D0, 0xFFFFFF, 0xC89060, 0x90C0A0,
};

uint32_t scout_ui_colour(int i)
{
    return i >= 0 && i < SCOUT_BANDS ? colour[i] : UI_DIM;
}

static struct {
    lv_obj_t *root, *row[SCOUT_BANDS], *swatch[SCOUT_BANDS], *cell[SCOUT_BANDS][COLS];
    lv_obj_t *status, *why, *start, *start_lbl, *slots_lbl;
    void (*exit)(void), (*map)(void);
    uint32_t seq, second;
    int built, running, n;
} u;

static const int col_x[COLS] = { 18, 52, 96, 146, 234, 270 }, col_w[COLS] = { 32, 40, 46, 86, 34, 48 };
static const uint16_t col_head[COLS] = { STR_SCOUT_BAND, STR_SCOUT_DEC, STR_SCOUT_FAR_KM, STR_SCOUT_CALL,
                                         STR_SCOUT_SL, STR_SCOUT_LAST };

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void on_map(lv_event_t *e)
{
    (void)e;
    if (u.map)
        u.map();
}

_Static_assert(SCOUT_SLOTS_MAX == DIG_CFG_SCOUT_SLOTS && SCOUT_BANDS <= 16, "dig_cfg.h keeps what this page can take");

/* the bands ticked and the slots a band into the settings (app/dig_cfg.h,
 * bytes 723..725; saved a few seconds later) */
static void save_cfg(void)
{
    const struct scout *s = scout_run_get();
    struct dig_cfg d;

    dig_cfg_load(&d);
    d.scout.slots = s->slots;
    d.scout.off = (uint16_t)(~s->ticked & ((1u << scout_n_bands()) - 1u));
    dig_cfg_store(&d);
}

/* once a start, before the first scan: the bands and slots as last saved */
static void load_cfg(void)
{
    static int done;
    struct dig_cfg d;

    if (done || scout_run_running())
        return;
    done = 1;
    dig_cfg_load(&d);
    if (d.scout.slots)
        scout_run_set_slots(d.scout.slots);
    for (int i = 0; i < scout_n_bands(); i++)
        if (d.scout.off >> i & 1u)
            scout_run_tick_band(i, 0);  /* refused for the last band left: one at least */
}

/* a band held (a touch ticks it): the station heard farthest on it */
static int pick_far(intptr_t i, struct stn_open *o)
{
    const struct scout *s = scout_run_get();

    if (!s->have_scan)
        return 0;
    lv_snprintf(o->q.call, sizeof o->q.call, "%s", s->b[i].far_call);
    return o->q.call[0] != 0;
}

static void on_row(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    const struct scout *s = scout_run_get();

    if (scout_run_tick_band(i, !(s->ticked >> i & 1u)))
        menu_ui_note(tr(STR_SCOUT_ONE_BAND_AT_LEAST));
    save_cfg();
    u.seq = 0xFFFFFFFFu;
}

static void on_start(lv_event_t *e)
{
    (void)e;
    if (scout_run_running()) {
        scout_run_stop(SCOUT_END_STOP);
    } else {
        int r = scout_run_start();

        if (r != SCOUT_OK)
            menu_ui_note(scout_run_refusal(r));
    }
    u.seq = 0xFFFFFFFFu;
}

static void on_slots(lv_event_t *e)
{
    const struct scout *s = scout_run_get();

    (void)e;
    scout_run_set_slots(s->slots >= SCOUT_SLOTS_MAX ? 1 : s->slots + 1);
    save_cfg();
    u.seq = 0xFFFFFFFFu;
}

static lv_obj_t *key(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t cb, void *data)
{
    lv_obj_t *k = ui_box(parent, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, data);
    return k;
}

static lv_obj_t *text(lv_obj_t *parent, int x, int y, int w, const lv_font_t *f, uint32_t c)
{
    lv_obj_t *l = ui_text(parent, f, c, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

void scout_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*map)(void))
{
    lv_obj_t *k, *l;
    int y = top + 14, pitch;

    load_cfg();
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.map = map;
    u.n = scout_n_bands();
    pitch = ROWS_H / u.n > 17 ? 17 : ROWS_H / u.n;
    for (int c = 0; c < COLS; c++)
        lv_label_set_text(text(root, ROW_X + col_x[c], top - 1, col_w[c], &ui_font_semi_12, UI_DIM), tr_id(col_head[c]));
    for (int i = 0; i < u.n; i++) {
        u.row[i] = key(root, ROW_X, y + i * pitch, ROW_W, pitch - 1, on_row, (void *)(intptr_t)i);
        lv_obj_set_style_radius(u.row[i], 3, 0);
        stn_touch(u.row[i], STN_HOLD, pick_far, i);
        u.swatch[i] = ui_box(u.row[i], 4, (pitch - 11) / 2, 10, 10);
        lv_obj_set_style_radius(u.swatch[i], 2, 0);
        lv_obj_set_style_border_width(u.swatch[i], 2, 0);
        lv_obj_set_style_border_color(u.swatch[i], ui_c(colour[i]), 0);
        for (int c = 0; c < COLS; c++)
            u.cell[i][c] = text(u.row[i], col_x[c], (pitch - 15) / 2, col_w[c], &ui_font_semi_12, UI_FG);
        lv_label_set_text(u.cell[i][0], scout_band_name(i));
    }
    y += u.n * pitch;
    u.status = text(root, ROW_X, y, ROW_W, &ui_font_semi_14, UI_FG);
    u.why = text(root, ROW_X, y + 17, ROW_W, &ui_font_semi_12, UI_AMBER);

    u.start = key(root, DIG_UI_KEYS_X, top + 4, DIG_UI_KEY_W, 40, on_start, 0);
    u.start_lbl = ui_text(u.start, &ui_font_bold_16, UI_FG, tr(STR_SCOUT_START));
    lv_obj_center(u.start_lbl);
    k = key(root, DIG_UI_KEYS_X, top + 50, DIG_UI_KEY_W, 40, on_slots, 0);
    l = ui_text(k, &ui_font_semi_12, UI_DIM, tr(STR_SCOUT_SLOTS));
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 2);
    u.slots_lbl = ui_text(k, &ui_font_bold_16, UI_FG, "");
    lv_obj_align(u.slots_lbl, LV_ALIGN_BOTTOM_MID, 0, -2);
    k = key(root, DIG_UI_KEYS_X, top + 96, DIG_UI_KEY_W, 34, on_map, 0);
    lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, tr(STR_SCOUT_MAP)));
    ui_return_icon(key(root, LV_HOR_RES - 6 - UI_POPUP_RETURN_W + 30, LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6,
                       UI_POPUP_RETURN_W - 30, UI_POPUP_RETURN_H, on_return, 0));
    u.seq = 0xFFFFFFFFu;
    u.second = 0xFFFFFFFFu;
    u.built = 1;
    scout_ui_update();
}

void scout_ui_closed(void)
{
    u.built = 0;
    u.root = 0;
}

static void hhmm(char *t, int size, int32_t s)
{
    if (s < 0)
        lv_snprintf(t, size, "--:--");
    else
        lv_snprintf(t, size, "%02d:%02d", (int)(s / 3600 % 24), (int)(s / 60 % 60));
}

/* why nothing would be heard now, "" nothing wrong */
static const char *why_not(const struct scout *s)
{
    struct ft8_rx_status st;

    if (!s->running)
        return "";
    ft8_rx_status(&st);
    if (st.state == FT8_RX_NO_TIME || ft8_rx_utc_ms() < 0)
        return tr(STR_SCOUT_NO_UTC_YET);
    if (st.state == FT8_RX_BUSY)
        return tr(STR_SCOUT_WSPR_HOLDS_THE_MEMORY);
    if (!radio.squelch_open && radio.sql > 0)
        return tr(STR_SCOUT_SQUELCH_CLOSED);
    return tr(STR_SCOUT_RECEIVE_ONLY);
}

/* Scouting on a PC's time and not the GPS's (rtos/ontime.h): said after
 * @t, "...; PC 12 min"; with no time, and the PC's too old by now: "...;
 * PC time too old: send it again" */
static void whose_time(char *t, int size)
{
    char w[48];
    int n = (int)strlen(t);

    if (ontime_pc_words(w, sizeof w, 1) || ontime_old_words(w, sizeof w))
        lv_snprintf(t + n, (size_t)(size - n), "; %s", w);
}

void scout_ui_update(void)
{
    const struct scout *s;
    uint32_t now_s = (uint32_t)xTaskGetTickCount() / configTICK_RATE_HZ;
    char t[80], a[8], b[8];

    if (!u.built)
        return;
    s = scout_run_get();
    if (s->seq == u.seq && now_s == u.second && s->running == u.running)
        return;
    u.second = now_s;
    if (s->seq != u.seq || s->running != u.running) {
        u.seq = s->seq;
        u.running = s->running;
        for (int i = 0; i < u.n; i++) {
            const struct scout_band *bd = &s->b[i];
            int on = s->ticked >> i & 1u;

            ui_tile_style(u.row[i], s->running && s->band == i ? UI_TILE_CYAN : UI_TILE_NORMAL);
            lv_obj_set_style_radius(u.row[i], 3, 0);
            lv_obj_set_style_bg_color(u.swatch[i], ui_c(colour[i]), 0);
            lv_obj_set_style_bg_opa(u.swatch[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
            for (int c = 0; c < COLS; c++)
                lv_obj_set_style_text_color(u.cell[i][c], ui_c(on ? UI_FG : UI_DIM), 0);
            if (!s->have_scan || !bd->slots) {
                for (int c = 1; c < COLS; c++)
                    lv_label_set_text(u.cell[i][c], c == 1 && s->have_scan && on ? "-" : "");
                continue;
            }
            lv_snprintf(t, sizeof t, "%u", (unsigned)bd->decodes);
            lv_label_set_text(u.cell[i][1], t);
            if (bd->far_km)
                lv_snprintf(t, sizeof t, "%u", (unsigned)bd->far_km);
            else
                t[0] = 0;
            lv_label_set_text(u.cell[i][2], t);
            lv_label_set_text(u.cell[i][3], bd->far_call);
            lv_snprintf(t, sizeof t, "%u", (unsigned)bd->slots);
            lv_label_set_text(u.cell[i][4], t);
            hhmm(t, sizeof t, (int32_t)bd->last_s);
            lv_label_set_text(u.cell[i][5], t);
        }
        lv_label_set_text(u.start_lbl, s->running ? tr(STR_SCOUT_STOP) : tr(STR_SCOUT_START));
        lv_obj_center(u.start_lbl);
        ui_tile_style(u.start, s->running ? UI_TILE_CYAN : UI_TILE_NORMAL);
        lv_snprintf(t, sizeof t, "%d", (int)s->slots);
        lv_label_set_text(u.slots_lbl, t);
    }
    /* what it does, or how the last scan went */
    if (s->running) {
        int secs, nb = scout_next(s, ft8_rx_utc_ms(), &secs);

        if (nb >= 0 && nb != s->band)
            lv_snprintf(t, sizeof t, s->slots == 1 ? tr(STR_SCOUT_SCOUTING_SLOT_NEXT) : tr(STR_SCOUT_SCOUTING_SLOTS_NEXT),
                        scout_band_name(s->band), (unsigned)s->slots, scout_band_name(nb), secs);
        else
            lv_snprintf(t, sizeof t, tr(STR_SCOUT_SCOUTING), s->band >= 0 ? scout_band_name(s->band) : "-");
        whose_time(t, sizeof t);
    } else if (s->have_scan) {
        hhmm(a, sizeof a, s->start_s);
        hhmm(b, sizeof b, s->last_s);
        lv_snprintf(t, sizeof t, tr(STR_SCOUT_LAST_SCAN), a, b, scout_run_end_text(s->end));
    } else {
        lv_snprintf(t, sizeof t, "%s", tr(STR_SCOUT_TICK_THE_BANDS));
    }
    lv_label_set_text(u.status, t);
    lv_label_set_text(u.why, why_not(s));
}
