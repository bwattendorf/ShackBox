/* The SCOPE SET panel: see scope_panel.h */
#include "scope_panel.h"
#include "popup.h"
#include "theme.h"
#include "lang.h"

#define W 472
#define KEY_H 24

static const struct ui_scope_panel *pan;
static lv_obj_t *val[UI_SCOPE_PANEL_ROWS], *full;

static void show(void)
{
    char t[16];

    for (int i = 0; i < UI_SCOPE_PANEL_ROWS; i++)
        lv_label_set_text(val[i], pan->value(i, t));
    ui_tile_style(full, pan->full(0) ? UI_TILE_CYAN : UI_TILE_NORMAL);
}

static void closed(void)
{
    pan = 0;                            /* its objects went with the card */
}

enum { K_FULL = 100, K_RESET };

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (!pan)
        return;
    if (k == K_FULL)
        pan->full(1);
    else if (k == K_RESET)
        pan->reset();
    else
        pan->step(k / 2, k & 1 ? 1 : -1);
    show();
}

static lv_obj_t *key(lv_obj_t *card, int x, int y, int w, const char *t, int k)
{
    lv_obj_t *b = ui_box(card, x, y, w, KEY_H);

    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 1);
    /* held: again and again, as a value's keys are used */
    lv_obj_add_event_cb(b, on_key, k < K_FULL ? LV_EVENT_SHORT_CLICKED : LV_EVENT_CLICKED, (void *)(intptr_t)k);
    if (k < K_FULL)
        lv_obj_add_event_cb(b, on_key, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)k);
    lv_obj_center(ui_text(b, &ui_font_semi_14, UI_FG, t));
    return b;
}

void ui_scope_panel_open(const struct ui_scope_panel *p)
{
    lv_obj_t *card = ui_popup_open(4, 2, W, UI_SPANEL_H, tr(STR_SLOOK_TITLE), closed);

    lv_obj_set_style_bg_opa(lv_obj_get_parent(card), LV_OPA_TRANSP, 0);         /* the scope's own colours */
    pan = p;
    full = key(card, 190, 4, 86, tr(STR_SLOOK_FULL), K_FULL);
    key(card, 282, 4, 86, tr(STR_SLOOK_RESET), K_RESET);
    ui_popup_place_return(374, 4, 88, KEY_H);
    for (int i = 0; i < UI_SCOPE_PANEL_ROWS; i++) {
        int x = 10 + (i % 2) * UI_SPANEL_COL, y = UI_SPANEL_TOP + (i / 2) * UI_SPANEL_PITCH;
        lv_obj_t *l = ui_text(card, &ui_font_semi_12, UI_DIM, p->name(i));

        lv_obj_set_pos(l, x, y + 5);
        key(card, x + 78, y, 34, "-", i * 2);
        val[i] = ui_text(card, &ui_font_semi_12, UI_FG, "");
        lv_obj_set_pos(val[i], x + 112, y + 5);
        lv_obj_set_width(val[i], 72);
        lv_obj_set_style_text_align(val[i], LV_TEXT_ALIGN_CENTER, 0);
        key(card, x + 184, y, 34, "+", i * 2 + 1);
    }
    lv_obj_set_pos(ui_text(card, &ui_font_semi_12, UI_DIM, tr(STR_SLOOK_HINT)), 10, UI_SPANEL_H - 20);
    show();
}
