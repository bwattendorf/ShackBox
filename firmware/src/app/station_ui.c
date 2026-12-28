/* SET > My Station: see station_ui.h */
#include <string.h>
#include "gps.h"
#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "settings.h"
#include "station.h"
#include "station_ui.h"
#include "theme.h"
#include "lang.h"
#include "web_kbd_lv.h"

#define LBL_X   14
#define VAL_X   120
#define SIDE_X  320
#define ROW_H   42

enum kbd_for { KBD_NONE, KBD_CALL, KBD_GRID };

static struct {
    lv_obj_t *root;
    int top, h;
    lv_obj_t *call, *grid, *gps, *k_gps;
    lv_obj_t *kbd_panel, *kbd_ta;
    enum kbd_for kbd_for;
    void (*exit)(void);
    char call_shown[16], grid_shown[8], gps_shown[8];
} st;

/* the keyboard: a call's characters only, as the textarea takes */
static const char *const kb_map[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", LV_SYMBOL_BACKSPACE, "\n",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "/", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
    "Z", "X", "C", "V", "B", "N", "M", "\n",
    LV_SYMBOL_CLOSE, LV_SYMBOL_LEFT, LV_SYMBOL_RIGHT, LV_SYMBOL_OK, "",
};

static const lv_buttonmatrix_ctrl_t kb_ctrl[] = {
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, LV_BUTTONMATRIX_CTRL_CHECKED | 6,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4,
    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 3, LV_BUTTONMATRIX_CTRL_CHECKED | 2,
    LV_BUTTONMATRIX_CTRL_CHECKED | 2, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 3,
};

static void open_keyboard(enum kbd_for what);
static void close_keyboard(void);

/* the saved call and grid, ended */
static void saved(char *call, char *grid)
{
    struct settings s;

    settings_get(&s);
    memcpy(call, s.ft8_call, sizeof s.ft8_call);
    call[sizeof s.ft8_call - 1] = 0;
    memcpy(grid, s.ft8_grid, STATION_GRID_LEN);
    grid[STATION_GRID_LEN] = 0;
}

static void save_grid(const char *g)
{
    struct settings s;

    settings_get(&s);
    memset(s.ft8_grid, 0, sizeof s.ft8_grid);
    memcpy(s.ft8_grid, g, STATION_GRID_LEN);
    settings_set(&s);
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (st.exit)
        st.exit();
}

static void on_edit(lv_event_t *e)
{
    open_keyboard((enum kbd_for)(intptr_t)lv_event_get_user_data(e));
}

static void on_use_gps(lv_event_t *e)
{
    char g[8], sq[STATION_GRID_LEN + 1];

    (void)e;
    gps_grid(g);
    if (!g[0]) {
        menu_ui_note(tr(STR_STATION_GPS_NO_FIX_YET));
        return;
    }
    if (station_grid(g, sq))
        return;
    save_grid(sq);
    menu_ui_note(tr(STR_STATION_GRID_THE_GPS_S));
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, intptr_t id, const char *name)
{
    lv_obj_t *k = ui_box(st.root, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)id);
    if (name)
        lv_obj_center(ui_text(k, &ui_font_semi_14, UI_FG, name));
    return k;
}

static lv_obj_t *row(int y, const char *name, const lv_font_t *font)
{
    lv_obj_t *l = ui_text(st.root, &ui_font_semi_14, UI_DIM, name);

    lv_obj_set_pos(l, LBL_X, y + 8);
    l = ui_text(st.root, font, UI_FG, "");
    lv_obj_set_pos(l, VAL_X, y + 5);
    return l;
}

/* ------------------------------------------------------------ the keyboard */

static void on_kbd(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    const char *text;
    struct settings s;

    if (c == LV_EVENT_CANCEL) {
        close_keyboard();
        return;
    }
    if (c != LV_EVENT_READY || !st.kbd_ta)
        return;
    text = lv_textarea_get_text(st.kbd_ta);
    if (st.kbd_for == KBD_CALL) {
        char call[STATION_CALL_MAX + 1];

        if (station_call(text, call, sizeof call)) {
            menu_ui_note(tr(STR_STATION_A_CALL_3_11));
            return;
        }
        settings_get(&s);
        memset(s.ft8_call, 0, sizeof s.ft8_call);
        memcpy(s.ft8_call, call, strlen(call));
        settings_set(&s);
    } else {
        char g[STATION_GRID_LEN + 1];

        if (station_grid(text, g)) {
            menu_ui_note(tr(STR_STATION_A_GRID_AA00_TO));
            return;
        }
        save_grid(g);
    }
    close_keyboard();
}

static void open_keyboard(enum kbd_for what)
{
    lv_obj_t *t, *kb;
    char call[16], grid[8];
    int ph = st.h - st.top - 4;

    close_keyboard();
    saved(call, grid);
    st.kbd_for = what;
    st.kbd_panel = ui_box(st.root, 0, st.top, LV_HOR_RES, ph);
    ui_panel_style(st.kbd_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(st.kbd_panel, LV_OBJ_FLAG_CLICKABLE);       /* touches stop here */
    t = ui_text(st.kbd_panel, &ui_font_semi_14, UI_DIM,
                what == KBD_CALL ? tr(STR_STATION_MY_CALL_3_11) : tr(STR_STATION_GRID_AA00_RR99_OR));
    lv_obj_set_pos(t, 10, 4);
    st.kbd_ta = lv_textarea_create(st.kbd_panel);
    lv_textarea_set_one_line(st.kbd_ta, true);
    lv_textarea_set_accepted_chars(st.kbd_ta, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/");
    lv_textarea_set_max_length(st.kbd_ta, what == KBD_CALL ? STATION_CALL_MAX : 6);
    lv_textarea_set_text(st.kbd_ta, what == KBD_CALL ? call : grid);
    lv_obj_set_style_text_font(st.kbd_ta, &ui_font_bold_16, 0);
    lv_obj_set_size(st.kbd_ta, LV_HOR_RES - 20, 36);
    lv_obj_set_pos(st.kbd_ta, 10, 24);
    kb = lv_keyboard_create(st.kbd_panel);
    ui_keyboard_look(kb);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_USER_1, kb_map, kb_ctrl);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_USER_1);
    lv_obj_set_size(kb, LV_HOR_RES, ph - 66);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, st.kbd_ta);
    web_kbd_enter_ok(kb);              /* its OK sends nothing (web_kbd_lv.h) */
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_CANCEL, 0);
}

static void close_keyboard(void)
{
    if (st.kbd_panel)
        lv_obj_delete_async(st.kbd_panel);
    st.kbd_panel = st.kbd_ta = 0;
    st.kbd_for = KBD_NONE;
}

/* ------------------------------------------------------------ the page */

void station_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int y = top + 6;

    memset(&st, 0, sizeof st);
    lv_obj_update_layout(root);
    st.h = lv_obj_get_height(root);
    st.root = root;
    st.top = top;
    st.exit = exit;
    st.call = row(y, tr(STR_STATION_MY_CALL), &ui_font_bold_18);
    key(SIDE_X, y, 80, 30, on_edit, KBD_CALL, tr(STR_STATION_EDIT));
    y += ROW_H;
    st.grid = row(y, tr(STR_STATION_GRID), &ui_font_bold_18);
    key(SIDE_X, y, 80, 30, on_edit, KBD_GRID, tr(STR_STATION_EDIT));
    y += ROW_H;
    st.gps = row(y, tr(STR_STATION_GPS_GRID), &ui_font_bold_18);
    st.k_gps = key(SIDE_X, y, 146, 30, on_use_gps, 0, tr(STR_STATION_USE_GPS_GRID));
    y += ROW_H + 4;
    lv_obj_set_pos(ui_text(root, &ui_font_semi_12, UI_DIM,
                           tr(STR_STATION_FT8_TRANSMIT_SENDS_THESE)), LBL_X, y);
    lv_obj_set_pos(ui_text(root, &ui_font_semi_12, UI_DIM,
                           tr(STR_STATION_ELSE_THE_SAVED_GRID)),
                   LBL_X, y + 16);
    ui_return_icon(key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, st.h - UI_POPUP_RETURN_H - 6,
                       UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_return, 0, 0));
    lv_strcpy(st.call_shown, "?");      /* the first update draws all */
    lv_strcpy(st.grid_shown, "?");
    lv_strcpy(st.gps_shown, "?");
    station_ui_update();
}

static void show(lv_obj_t *l, char *shown, int size, const char *value, const char *none)
{
    if (!strcmp(shown, value))
        return;
    lv_strlcpy(shown, value, size);
    lv_label_set_text(l, value[0] ? value : none);
    lv_obj_set_style_text_color(l, ui_c(value[0] ? UI_FG : UI_DIM), 0);
}

void station_ui_update(void)
{
    char call[16], grid[8], g[8];

    if (!st.root)
        return;
    saved(call, grid);
    gps_grid(g);
    g[6] = 0;
    show(st.call, st.call_shown, sizeof st.call_shown, call, tr(STR_STATION_NONE));
    show(st.grid, st.grid_shown, sizeof st.grid_shown, grid, tr(STR_STATION_NONE));
    if (strcmp(st.gps_shown, g))
        ui_tile_style(st.k_gps, g[0] ? UI_TILE_NORMAL : UI_TILE_OFF);
    show(st.gps, st.gps_shown, sizeof st.gps_shown, g, tr(STR_STATION_NO_FIX));
}

void station_ui_closed(void)
{
    st.root = st.kbd_panel = st.kbd_ta = 0;
    st.kbd_for = KBD_NONE;
}

int station_ui_back(void)
{
    if (!st.kbd_panel)
        return 0;
    close_keyboard();
    return 1;
}
