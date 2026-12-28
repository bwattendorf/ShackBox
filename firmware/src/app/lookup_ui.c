/* The callbooks' logins, typed on the radio: see lookup_ui.h */
#include "lang.h"
#include "lib.h"
#include "lookup_cfg.h"
#include "lookup_net.h"
#include "lookup_ui.h"
#include "menu_ui.h"
#include "net_get.h"
#include "popup.h"
#include "theme.h"
#include "web_kbd_lv.h"

#define ROWS    (2 * LOOKUP_LOGINS)     /* each service's user name, then its password */
#define SHOW_W  84

static const uint16_t names[ROWS] = { STR_LOGIN_QRZ_USER, STR_LOGIN_QRZ_PASS, STR_LOGIN_HAMQTH_USER,
                                      STR_LOGIN_HAMQTH_PASS };

static struct {
    lv_obj_t *root, *panel, *val[ROWS], *kbd, *ta;
    lv_timer_t *timer;
    int top, row, have, asked;          /* asked: a save's end not said yet */
} u;

static void kbd_close(void)
{
    if (u.ta)
        lv_textarea_set_text(u.ta, "");
    if (u.kbd)
        lv_obj_delete_async(u.kbd);
    u.kbd = u.ta = 0;
}

int lookup_ui_back(void)
{
    if (u.kbd) {
        kbd_close();
        return 1;
    }
    if (!u.panel)
        return 0;
    lv_timer_delete(u.timer);
    u.timer = 0;
    lv_obj_delete_async(u.panel);
    u.panel = 0;
    return 1;
}

void lookup_ui_closed(void)
{
    if (u.timer)
        lv_timer_delete(u.timer);
    memset(&u, 0, sizeof u);
}

/* what the remote task found or saved */
static void tick(lv_timer_t *t)
{
    int have, r = lookup_net_logins(&have);

    (void)t;
    if (r == LOOKUP_PUT_BUSY)
        return;
    if (u.asked) {
        u.asked = 0;
        menu_ui_note(r == LOOKUP_PUT_OK ? tr(STR_LOGIN_SAVED) : tr(STR_LOGIN_NOT_SAVED));
    }
    if (have == u.have)
        return;
    u.have = have;
    for (int i = 0; i < ROWS; i++) {
        int is = have >> i & 1;

        lv_label_set_text(u.val[i], is ? tr(STR_LOGIN_SET) : tr(STR_LOGIN_NONE));
        lv_obj_set_style_text_color(u.val[i], ui_c(is ? UI_CYAN : UI_DIM), 0);
    }
}

static void on_kbd(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    const char *text;

    if ((c != LV_EVENT_READY && c != LV_EVENT_CANCEL) || !u.ta)
        return;
    text = lv_textarea_get_text(u.ta);
    if (c == LV_EVENT_READY && *text) {
        if (lookup_net_put(u.row / 2, u.row % 2, text)) {
            menu_ui_note(tr(STR_LOGIN_NOT_SAVED));
            return;                     /* the keyboard stays: again */
        }
        u.asked = 1;
    }
    kbd_close();
}

static void on_show(lv_event_t *e)
{
    bool hide;

    if (!u.ta)
        return;
    hide = !lv_textarea_get_password_mode(u.ta);
    lv_textarea_set_password_mode(u.ta, hide);
    lv_label_set_text(lv_event_get_user_data(e), hide ? tr(STR_WLAN_SHOW) : tr(STR_WLAN_HIDE));
}

static lv_obj_t *key(lv_obj_t *on, int x, int y, int w, int h, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *k = ui_box(on, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, arg);
    return k;
}

static void on_row(lv_event_t *e)
{
    int ph = lv_obj_get_height(u.root) - u.top, pass;
    lv_obj_t *kb;

    if (u.kbd)
        return;
    u.row = (int)(intptr_t)lv_event_get_user_data(e);
    pass = u.row % 2;
    u.kbd = ui_box(u.root, 0, u.top, LV_HOR_RES, ph);
    ui_panel_style(u.kbd, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(u.kbd, LV_OBJ_FLAG_CLICKABLE);      /* touches stop here */
    lv_obj_set_pos(ui_text(u.kbd, &ui_font_semi_14, UI_DIM, tr_id(names[u.row])), 10, 4);
    u.ta = lv_textarea_create(u.kbd);
    lv_textarea_set_one_line(u.ta, true);
    lv_textarea_set_max_length(u.ta, pass ? LOOKUP_PASS_MAX : LOOKUP_USER_MAX);
    lv_obj_set_style_text_font(u.ta, &ui_font_bold_16, 0);
    lv_obj_set_size(u.ta, LV_HOR_RES - 20 - (pass ? SHOW_W + 6 : 0), 36);
    lv_obj_set_pos(u.ta, 10, 24);
    if (pass) {
        lv_obj_t *k, *l;

        lv_textarea_set_password_bullet(u.ta, "*");
        lv_textarea_set_password_show_time(u.ta, 0);    /* never the last key, only SHOW */
        lv_textarea_set_password_mode(u.ta, true);
        k = key(u.kbd, LV_HOR_RES - 10 - SHOW_W, 24, SHOW_W, 36, on_show, 0);
        l = ui_text(k, &ui_font_semi_14, UI_FG, tr(STR_WLAN_SHOW));
        lv_obj_center(l);
        lv_obj_remove_event_cb(k, on_show);
        lv_obj_add_event_cb(k, on_show, LV_EVENT_CLICKED, l);
    }
    kb = lv_keyboard_create(u.kbd);
    lv_obj_set_size(kb, LV_HOR_RES, ph - 66);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, u.ta);
    web_kbd_enter_ok(kb);               /* its OK sends nothing (web_kbd_lv.h) */
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_CANCEL, 0);
}

static void on_return(lv_event_t *e)
{
    (void)e;
    lookup_ui_back();
}

void lookup_ui_open(lv_obj_t *root, int top)
{
    int h;
    lv_obj_t *l;

    if (u.panel)
        return;
    lv_obj_update_layout(root);
    h = lv_obj_get_height(root) - top;
    memset(&u, 0, sizeof u);
    u.root = root;
    u.top = top;
    u.have = -1;
    u.panel = ui_box(root, 0, top, LV_HOR_RES, h);
    lv_obj_set_style_bg_opa(u.panel, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(u.panel, ui_c(UI_BG0), 0);
    lv_obj_add_flag(u.panel, LV_OBJ_FLAG_CLICKABLE);    /* touches stop here */
    for (int i = 0; i < ROWS; i++) {
        lv_obj_t *k = key(u.panel, 8, 6 + i * 42, LV_HOR_RES - 16, 36, on_row, (void *)(intptr_t)i);

        lv_obj_align(ui_text(k, &ui_font_bold_16, UI_FG, tr_id(names[i])), LV_ALIGN_LEFT_MID, 10, 0);
        u.val[i] = ui_text(k, &ui_font_semi_14, UI_DIM, "...");
        lv_obj_align(u.val[i], LV_ALIGN_RIGHT_MID, -10, 0);
    }
    l = ui_text(u.panel, &ui_font_semi_12, UI_DIM, tr(STR_LOGIN_HOW));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, LV_HOR_RES - 10 - UI_POPUP_RETURN_W - 26);
    lv_obj_set_pos(l, 10, 6 + ROWS * 42);
    ui_return_icon(key(u.panel, LV_HOR_RES - 8 - UI_POPUP_RETURN_W, h - 38, UI_POPUP_RETURN_W, 34, on_return, 0));
    lookup_net_look();
    u.timer = lv_timer_create(tick, 100, 0);
}
