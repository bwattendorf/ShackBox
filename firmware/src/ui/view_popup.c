/* The scope's view popup: see view_popup.h. A row of tiles in the TS
 * popup's style; a touch picks and closes. */
#include "popup.h"
#include "theme.h"
#include "view_popup.h"
#include "lang.h"

#define MAX 5
_Static_assert(UI_VIEW_TILE_X0 + (MAX - 1) * UI_VIEW_TILE_PITCH + UI_VIEW_TILE_W <= UI_VIEW_CARD_W - 10,
               "the tiles inside the card");
_Static_assert(UI_VIEW_TILE_Y + UI_VIEW_TILE_H + 4 <= UI_VIEW_CARD_H - 8 - UI_POPUP_RETURN_H,
               "the tiles over the return key");

static void (*chosen_cb)(int view);

static void closed(void)
{
    chosen_cb = 0;                      /* the tiles went with the card */
}

static void on_tile(lv_event_t *e)
{
    void (*cb)(int) = chosen_cb;
    int i = (int)(intptr_t)lv_event_get_user_data(e);

    ui_popup_close();                   /* clears chosen_cb (closed) */
    if (cb)
        cb(i);
}

void ui_view_popup_open(const char *const *names, int n, int current, void (*chosen)(int view))
{
    lv_obj_t *card = ui_popup_open(UI_VIEW_CARD_X, UI_VIEW_CARD_Y, UI_VIEW_CARD_W, UI_VIEW_CARD_H,
                                   tr(STR_VIEWPOP_SCOPE_VIEW), closed);

    chosen_cb = chosen;
    for (int i = 0; i < n && i < MAX; i++) {
        lv_obj_t *t = ui_box(card, UI_VIEW_TILE_X0 + i * UI_VIEW_TILE_PITCH, UI_VIEW_TILE_Y, UI_VIEW_TILE_W,
                             UI_VIEW_TILE_H);

        ui_tile_style(t, i == current ? UI_TILE_CYAN : UI_TILE_NORMAL);
        lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(t, on_tile, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_center(ui_text(t, &ui_font_bold_16, UI_FG, names[i]));
    }
}
