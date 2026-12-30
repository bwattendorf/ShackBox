/* The TX EQ page: see txeq_ui.h */
#include <stdint.h>
#include "lang.h"
#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "settings.h"
#include "theme.h"
#include "tx_eq.h"
#include "txeq_ui.h"

#define COL_X  10
#define COL_W  46
#define BAR_W  38
#define HALF   45                       /* 18 dB, in pixels */
#define KEY_H  28
#define STEP_W 122

enum { K_ON, K_USER, K_N6MUD, K_FLAT, K_CESSB, K_BAND = 10, K_STEP = 20 };       /* K_STEP + 2 * field + (1 up) */

static struct {
    lv_obj_t *root, *on, *on_txt, *user, *n6mud, *cessb, *note;
    lv_obj_t *col[TX_EQ_BANDS], *bar[TX_EQ_BANDS], *hz[TX_EQ_BANDS], *val[3];
    void (*exit)(void);
    int sel, mid;
    uint32_t shown;
} t;

static void on_return(lv_event_t *e)
{
    (void)e;
    if (t.exit)
        t.exit();
}

static void on_key(lv_event_t *ev)
{
    int k = (int)(intptr_t)lv_event_get_user_data(ev);
    struct settings s;
    struct tx_eq e;

    if (k >= K_BAND && k < K_BAND + TX_EQ_BANDS) {
        t.sel = k - K_BAND;
        txeq_ui_update();
        return;
    }
    settings_get(&s);
    if (k == K_CESSB) {                 /* not the equaliser's: by itself, whatever ON says */
        s.tx_cessb = s.tx_cessb != 1;
        settings_set(&s);
        tx_cessb_on = s.tx_cessb;
        menu_ui_note(tr(STR_TXEQ_CESSB_NOTE));
        txeq_ui_update();
        return;
    }
    tx_eq_get(&s, &e);
    if (k == K_ON)
        e.on = !e.on;
    else if (k == K_USER || k == K_N6MUD)
        tx_eq_profile(&e, &s, k == K_N6MUD ? TX_EQ_N6MUD : TX_EQ_USER);
    else if (k == K_FLAT) {
        if (e.prof != TX_EQ_USER) {
            menu_ui_note(tr(STR_TXEQ_USER_FIRST));
            return;
        }
        for (int i = 0; i < TX_EQ_BANDS; i++)
            e.b[i].gain = 0;
    } else {
        int r = tx_eq_step(&e, &s, t.sel, (k - K_STEP) / 2, (k - K_STEP) & 1 ? 1 : -1);

        if (r <= 0) {
            menu_ui_note(r ? tr(STR_TXEQ_USER_FIRST) : tr(STR_TXEQ_LIMIT));
            return;
        }
    }
    tx_eq_put(&s, &e);
    settings_set(&s);
    tx_eq_use(&e);
    txeq_ui_update();
}

static lv_obj_t *key(int x, int y, int w, int h, int id, const char *name, lv_obj_t **txt)
{
    lv_obj_t *k = ui_box(t.root, x, y, w, h), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    l = ui_text(k, &ui_font_semi_14, UI_FG, name);
    lv_obj_center(l);
    if (txt)
        *txt = l;
    return k;
}

void txeq_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int y = top + 4, sel = t.sel;
    lv_obj_t *k;

    memset(&t, 0, sizeof t);
    t.root = root;
    t.exit = exit;
    t.sel = sel;                        /* the band stays chosen */
    t.on = key(10, y, 52, KEY_H, K_ON, "", &t.on_txt);
    t.user = key(66, y, 64, KEY_H, K_USER, tr(STR_TXEQ_USER), 0);
    t.n6mud = key(134, y, 64, KEY_H, K_N6MUD, "N6MUD", 0);
    key(202, y, 60, KEY_H, K_FLAT, tr(STR_FILTER_FLAT), 0);
    t.cessb = key(266, y, 66, KEY_H, K_CESSB, "CESSB", 0);
    t.note = ui_text(root, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_pos(t.note, 340, y + 6);
    y += KEY_H + 4;
    t.mid = HALF + 1;
    for (int i = 0; i < TX_EQ_BANDS; i++) {
        lv_obj_t *c = ui_box(root, COL_X + i * COL_W, y, BAR_W, 2 * HALF + 3), *zero;

        t.col[i] = c;
        ui_tile_style(c, UI_TILE_NORMAL);
        lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(c, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)(K_BAND + i));
        zero = ui_box(c, 0, t.mid, BAR_W, 1);
        lv_obj_set_style_bg_color(zero, ui_c(UI_FAINT), 0);
        lv_obj_set_style_bg_opa(zero, LV_OPA_COVER, 0);
        t.bar[i] = ui_box(c, 8, t.mid, BAR_W - 18, 1);
        lv_obj_set_style_bg_opa(t.bar[i], LV_OPA_COVER, 0);
        t.hz[i] = ui_text(root, &ui_font_semi_14, UI_DIM, "");
        lv_obj_set_width(t.hz[i], COL_W);
        lv_obj_set_style_text_align(t.hz[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(t.hz[i], COL_X + i * COL_W - (COL_W - BAR_W) / 2, y + 2 * HALF + 6);
    }
    y = LV_VER_RES - 23 - UI_POPUP_RETURN_H - 6;
    for (int f = 0; f < 3; f++) {
        lv_obj_t *box = ui_box(root, COL_X + f * STEP_W + 30, y, 58, UI_POPUP_RETURN_H);

        key(COL_X + f * STEP_W, y, 30, UI_POPUP_RETURN_H, K_STEP + 2 * f, "-", 0);
        t.val[f] = ui_text(box, &ui_font_semi_14, UI_FG, "");
        lv_obj_center(t.val[f]);
        key(COL_X + f * STEP_W + 88, y, 30, UI_POPUP_RETURN_H, K_STEP + 2 * f + 1, "+", 0);
    }
    k = ui_box(root, LV_HOR_RES - 10 - UI_POPUP_RETURN_W, y, UI_POPUP_RETURN_W, UI_POPUP_RETURN_H);
    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(k);
    txeq_ui_update();
}

void txeq_ui_update(void)
{
    struct settings s;
    struct tx_eq e;
    uint32_t now;
    char v[24];
    int g;

    if (!t.root)
        return;
    settings_get(&s);
    tx_eq_get(&s, &e);
    now = 1u + (uint32_t)t.sel * 8 + (s.tx_cessb == 1) * 4u + e.on * 2u + e.prof;
    for (int i = 0; i < TX_EQ_BANDS; i++)
        now = ((now * 31 + e.b[i].hz) * 31 + (uint8_t)e.b[i].gain) * 31 + e.b[i].q;
    if (now == t.shown)
        return;
    t.shown = now;
    lv_label_set_text(t.on_txt, e.on ? tr(STR_RADIO_ON) : tr(STR_RADIO_OFF));
    ui_tile_style(t.on, e.on ? UI_TILE_CYAN : UI_TILE_NORMAL);
    ui_tile_style(t.user, e.prof == TX_EQ_USER ? UI_TILE_CYAN : UI_TILE_NORMAL);
    ui_tile_style(t.cessb, s.tx_cessb == 1 ? UI_TILE_CYAN : UI_TILE_NORMAL);
    ui_tile_style(t.n6mud, e.prof == TX_EQ_N6MUD ? UI_TILE_CYAN : UI_TILE_NORMAL);
    lv_label_set_text(t.note, TX_EQ_BENCHED ? tr(STR_TXEQ_SSB_MIC) : tr(STR_TXEQ_NOT_YET));
    for (int i = 0; i < TX_EQ_BANDS; i++) {
        int h = e.b[i].gain * HALF / TX_EQ_GAIN;

        lv_obj_set_pos(t.bar[i], 8, h > 0 ? t.mid - h : t.mid);
        lv_obj_set_height(t.bar[i], h > 0 ? h + 1 : 1 - h);
        lv_obj_set_style_bg_color(t.bar[i], ui_c(i == t.sel ? UI_CYAN : UI_DIM), 0);
        ui_tile_style(t.col[i], i == t.sel ? UI_TILE_CYAN : UI_TILE_NORMAL);
        lv_obj_set_style_text_color(t.hz[i], ui_c(i == t.sel ? UI_FG : UI_DIM), 0);
        if (e.b[i].hz < 1000)
            format(v, sizeof v, "%d", e.b[i].hz);
        else
            format(v, sizeof v, "%d.%dk", e.b[i].hz / 1000, e.b[i].hz % 1000 / 100);
        lv_label_set_text(t.hz[i], v);
    }
    g = e.b[t.sel].gain;
    format(v, sizeof v, "%s%d.%d dB", g > 0 ? "+" : g < 0 ? "-" : "", (g < 0 ? -g : g) / 2, g & 1 ? 5 : 0);
    lv_label_set_text(t.val[TX_EQ_F_GAIN], v);
    format(v, sizeof v, "%d Hz", e.b[t.sel].hz);
    lv_label_set_text(t.val[TX_EQ_F_HZ], v);
    format(v, sizeof v, "Q %d.%02d", e.b[t.sel].q / 20, e.b[t.sel].q % 20 * 5);
    lv_label_set_text(t.val[TX_EQ_F_Q], v);
}

void txeq_ui_closed(void)
{
    t.root = 0;
}
