/* The SWR trip on the screen: see tx_box_ui.h */
#define LOG_TAG "menu"
#include "log.h"
#include "lang.h"
#include "menu_ui.h"
#include "popup.h"
#include "sweep_tx.h"
#include "theme.h"
#include "tx_box_ui.h"
#include "tx_guard.h"

#define BOX_W 300
#define BOX_H 96

static lv_obj_t *box;
static int hidden;                      /* x: until it is refused again, or trips again */

static int says(const char *t, const char *what)
{
    for (; *t; t++) {
        int i = 0;

        while (what[i] && t[i] == what[i])
            i++;
        if (!what[i])
            return 1;
    }
    return 0;
}

static void on_reset(lv_event_t *e)
{
    (void)e;
    if (tx_guard_clear()) {
        menu_ui_note(tr(STR_MENU_TX_PROTECTION_LET_GO));
        return;
    }
    LOGI("TX Protection: SWR trip cleared (RESET)");
    menu_ui_note(tr(STR_MENU_TX_PROTECTION_CLEARED));
}

static void on_hide(lv_event_t *e)
{
    (void)e;
    hidden = 1;
}

static void key(int x, int w, uint32_t c, const char *t, lv_event_cb_t cb)
{
    lv_obj_t *k = ui_box(box, x, BOX_H - 42, w, 36);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    lv_obj_center(ui_text(k, &ui_font_bold_16, c, t));
}

void tx_box_update(void)
{
    static unsigned seen;
    unsigned seq;
    const char *note = menu_ui_note_last(&seq);
    int on = tx_guard_latched() == TXG_HIGH_SWR && !sweep_running();
    lv_obj_t *l;

    if (!on)
        hidden = 0;
    else if (seq != seen && says(note, tx_guard_why_text(TXG_HIGH_SWR)))
        hidden = 0;                     /* refused for it */
    seen = seq;
    if (!on || hidden) {
        if (box)
            lv_obj_delete(box);
        box = 0;
        return;
    }
    if (box) {
        if (lv_obj_get_index(box) != (int32_t)lv_obj_get_child_count(lv_layer_top()) - 1)
            lv_obj_move_foreground(box);        /* a page opened since lies on this layer too */
        return;
    }
    box = ui_box(lv_layer_top(), (LV_HOR_RES - BOX_W) / 2, 150, BOX_W, BOX_H);
    ui_panel_style(box, 8, UI_PANEL, UI_PANEL_HI, UI_RED);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);        /* no touch through it */
    l = ui_text(box, &ui_font_bold_16, UI_FG, tr(STR_TXBOX_SWR));
    lv_obj_set_width(l, BOX_W - 16);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 8);
    key(8, 200, UI_GREEN, tr(STR_TXBOX_RESET), on_reset);
    key(216, 76, UI_FG, "x", on_hide);
}
