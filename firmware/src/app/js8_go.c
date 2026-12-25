/* MENU 2 > DIGITAL > JS8: see js8_go.h. The card's work is apps.c's (the
 * remote task); this page asks and shows. */
#include "FreeRTOS.h"
#include "task.h"
#include "apps.h"
#include "dig_ui.h"
#include "js8_go.h"
#include "lang.h"
#include "lib.h"
#include "menu_nav.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "theme.h"
#include "timeset.h"

#define TEXT_X 8
#define TEXT_W (DIG_UI_KEYS_X - 16)

static struct {
    lv_obj_t *root, *state;
    void (*exit)(void);
    int asked;
} u;

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void on_start(lv_event_t *e)
{
    (void)e;
    if (apps_start(JS8_GO_FILE, radio.hz, radio.mode, P_JS8,
                   timeset_unix(&gps, (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS))))
        return;                         /* busy: the last START still going */
    u.asked = 1;
    lv_label_set_text(u.state, tr(STR_JS8_GO_STARTING));
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb, const char *name)
{
    lv_obj_t *k = ui_box(u.root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, h), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    if (name) {
        l = ui_text(k, &ui_font_bold_16, UI_FG, name);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
    }
    return k;
}

void js8_go_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *t;

    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    t = ui_text(root, &ui_font_semi_14, UI_FG, tr(STR_JS8_GO_ABOUT));
    lv_obj_set_pos(t, TEXT_X, top + 6);
    lv_obj_set_width(t, TEXT_W);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    u.state = ui_text(root, &ui_font_semi_14, UI_AMBER, "");
    lv_obj_set_pos(u.state, TEXT_X, top + 180);
    lv_obj_set_width(u.state, TEXT_W);
    lv_label_set_long_mode(u.state, LV_LABEL_LONG_WRAP);
    key(top + 4, 50, on_start, tr(STR_JS8_GO_START));
    ui_return_icon(key(LV_VER_RES - 6 - UI_POPUP_RETURN_H, UI_POPUP_RETURN_H, on_return, 0));
}

void js8_go_update(void)
{
    const char *n;

    if (!u.root || !u.asked)
        return;
    n = apps_note();
    if (n && n[0]) {                    /* refused: why (no JS8.BIN on the card, a bad file) */
        u.asked = 0;
        lv_label_set_text(u.state, n);
    }
}

void js8_go_closed(void)
{
    u.root = 0;
    u.asked = 0;
}
