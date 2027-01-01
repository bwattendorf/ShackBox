/* A tile that is a card app: see app_go.h. The card's work is apps.c's
 * (the remote task); this page asks and shows. */
#include "FreeRTOS.h"
#include "task.h"
#include "app_go.h"
#include "apps.h"
#include "dig_ui.h"
#include "lang.h"
#include "launch.h"
#include "lib.h"
#include "menu_nav.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "theme.h"
#include "timeset.h"
#include "utc_clock.h"

#define TEXT_X 8
#define TEXT_W (DIG_UI_KEYS_X - 16)

static struct {
    lv_obj_t *root, *state;
    void (*exit)(void);
    const struct app_tile *t;
    int asked, from, view;
} u;

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void go(void)
{
    static struct launch_in in;         /* (640 bytes of arguments: not the gui task's stack) */
    char t[64];

    if (u.asked)
        return;
    launch_in_init(&in);
    if (u.view != MENU_VIEW_NONE)
        launch_in_add_arg(&in, "view=setup");   /* on its settings (app_go.h) */
    /* where the radio is going, if a preset has just tuned it */
    if (apps_start_with(u.t->file, radio_want_hz ? radio_want_hz : radio.hz,
                        radio_want_mode >= 0 ? radio_want_mode : radio.mode, u.from,
                        utc_clock_unix(), &in))
        return;                         /* busy: the last START still going */
    u.asked = 1;
    lv_snprintf(t, sizeof t, tr(STR_APPS_STARTING), tr_id(u.t->title));
    lv_label_set_text(u.state, t);
}

static void on_start(lv_event_t *e)
{
    (void)e;
    go();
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

void app_go_build(lv_obj_t *root, int top, void (*exit)(void), const struct app_tile *a, int from, int view)
{
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.t = a;
    u.view = view;
    u.from = app_tile_from(a->page, from);
    u.state = ui_text(root, &ui_font_semi_14, UI_AMBER, "");
    lv_obj_set_pos(u.state, TEXT_X, top + 6);
    lv_obj_set_width(u.state, TEXT_W);
    lv_label_set_long_mode(u.state, LV_LABEL_LONG_WRAP);
    key(top + 4, 50, on_start, tr(STR_APPS_START));
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, on_return, 0));
    apps_note();                        /* an old refusal is not this one's */
    go();
}

void app_go_update(void)
{
    char t[192];
    const char *n;

    if (!u.root || !u.asked)
        return;
    n = apps_note();
    if (n && n[0]) {                    /* refused: why (not on the card, a bad file) */
        u.asked = 0;
        if (n == apps_not_there)
            lv_snprintf(t, sizeof t, tr(STR_APPS_NOT_INSTALLED), u.t->file);
        else if (n == apps_ends_remote)
            lv_snprintf(t, sizeof t, "%s", tr(STR_APPS_ENDS_REMOTE));
        else
            lv_snprintf(t, sizeof t, tr(STR_APPS_NOT_STARTED), u.t->file, n);
        lv_label_set_text(u.state, t);
        apps_look();                    /* the menu's tiles as the card is now */
    }
}

void app_go_closed(void)
{
    u.root = 0;
    u.asked = 0;
}
