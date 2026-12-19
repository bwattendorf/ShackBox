/* The D-STAR auto reply on the screen: see dv_send_ui.h */
#include <stdint.h>
#include "dv_send.h"
#include "dv_send_ui.h"
#include "lib.h"
#include "theme.h"
#include "lang.h"
#include "tx_guard.h"

static lv_obj_t *badge;

void dv_send_badge(void)
{
    if (!dv_reply_armed()) {
        if (badge) {
            lv_obj_delete(badge);
            badge = 0;
        }
        return;
    }
    if (!badge) {
        badge = ui_text(lv_layer_top(), &ui_font_semi_14, UI_FG, tr(STR_DVS_BADGE));
        lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(badge, ui_c(0x5A1814), 0);
        lv_obj_set_style_border_width(badge, 2, 0);
        lv_obj_set_style_border_color(badge, ui_c(UI_RED), 0);
        lv_obj_set_style_radius(badge, 4, 0);
        lv_obj_set_style_pad_hor(badge, 6, 0);
        lv_obj_set_style_pad_ver(badge, 2, 0);
        lv_obj_align(badge, LV_ALIGN_TOP_MID, 0, 26);
        lv_obj_remove_flag(badge, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_move_foreground(badge);      /* above pages opened since */
}

static struct {
    lv_obj_t *key, *key_text, *line;
    int shown_armed, shown_why, shown_locked, refused;
} u;

static void on_key(lv_event_t *e)
{
    (void)e;
    if (dv_reply_armed()) {
        dv_reply_arm(0);
        u.refused = TXG_OK;
    } else {
        u.refused = dv_reply_arm(1);    /* this touch is the operator's */
    }
    u.shown_armed = -1;                 /* redrawn */
    dv_send_ui_update();
    dv_send_badge();
}

void dv_send_ui_build(lv_obj_t *root, int x, int y)
{
    u.key = ui_box(root, x, y, 96, 28);
    ui_tile_style(u.key, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(u.key, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(u.key, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(u.key, on_key, LV_EVENT_CLICKED, 0);
    u.key_text = ui_text(u.key, &ui_font_semi_14, UI_FG, tr(STR_DVS_REPLY_KEY));
    lv_obj_center(u.key_text);
    u.line = ui_text(root, &ui_font_semi_12, UI_AMBER, "");
    lv_obj_set_pos(u.line, x + 104, y);
    lv_obj_set_width(u.line, LV_HOR_RES - (x + 104) - 10);
    lv_label_set_long_mode(u.line, LV_LABEL_LONG_WRAP);
    u.shown_armed = -1;
    u.refused = TXG_OK;
    dv_send_ui_update();
}

void dv_send_ui_update(void)
{
    char t[160];
    int armed = dv_reply_armed(), why = dv_reply_off_why(), locked = dv_send_locked(DVS_REPLY);

    if (!u.key || (armed == u.shown_armed && why == u.shown_why && locked == u.shown_locked))
        return;
    u.shown_armed = armed;
    u.shown_why = why;
    u.shown_locked = locked;
    lv_obj_set_style_bg_color(u.key, ui_c(armed ? UI_RED : UI_UNSEL), 0);
    if (armed)
        format(t, sizeof t, tr(STR_DVS_REPLY_ARMED), (unsigned long)(DV_REPLY_IDLE_MS / 60000));
    else if (u.refused != TXG_OK)
        format(t, sizeof t, tr(STR_DVS_REPLY_REFUSED), tx_guard_why_text(u.refused));
    else if (locked)
        format(t, sizeof t, "%s", tr(STR_REPLY_TX_LOCKED_BENCH_CHECK));
    else if (why != TXG_OK)
        format(t, sizeof t, tr(STR_DVS_REPLY_WENT_OFF), tx_guard_why_text(why));
    else
        format(t, sizeof t, "%s", tr(STR_DVS_REPLY_OFF));
    lv_label_set_text(u.line, t);
    lv_obj_set_style_text_color(u.line, ui_c(armed ? UI_RED : UI_AMBER), 0);
}

void dv_send_ui_closed(void)
{
    u.key = u.key_text = u.line = 0;
}
