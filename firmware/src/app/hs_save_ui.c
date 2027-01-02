/* DV GW > SAVED: see hs_save_ui.h */
#include <stdint.h>
#include "FreeRTOS.h"
#include "cfg_file.h"
#include "entry.h"
#include "heap_room.h"
#include "hs_save.h"
#include "hs_save_ui.h"
#include "lang.h"
#include "lib.h"
#include "menu_ui.h"
#include "popup.h"
#include "sd_paths.h"
#include "settings.h"
#include "theme.h"

enum { K_USE, K_SAVE, K_DELETE, K_BACK };
enum { F_IDLE, F_READING, F_WRITING };
#define SURE_MS 4000                    /* DELETE's second touch within this */
#define ROW_H   24

static struct {
    lv_obj_t *panel, *row[HS_SAVED_MAX], *row_t[HS_SAVED_MAX], *say, *del_t;
    struct hs_saved *list;              /* heap, while open */
    char *buf;                          /* heap, lent to cfg_file.h */
    int n, sel, bad, file, loaded;
    uint32_t sure_at;                   /* DELETE touched once; 0 not */
} u;

static void draw(void)
{
    struct settings s;
    char t[96];

    if (!u.panel)
        return;
    settings_get(&s);
    for (int i = 0; i < HS_SAVED_MAX; i++) {
        if (i >= u.n) {
            lv_obj_add_flag(u.row[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(u.row[i], LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(u.row_t[i], u.list[i].name);
        ui_tile_style(u.row[i], i == u.sel ? UI_TILE_CYAN : UI_TILE_NORMAL);
        lv_obj_set_style_text_color(u.row_t[i], ui_c(i != u.sel && hs_saved_is(&s, &u.list[i]) ? UI_GREEN : UI_FG), 0);
    }
    memset(&s, 0, sizeof s);            /* the password in it */
    if (!u.loaded)
        t[0] = 0;
    else if (u.bad)
        lv_snprintf(t, sizeof t, tr(STR_HSS_BAD), u.bad);
    else if (u.sel < u.n)
        hs_saved_text(&u.list[u.sel], t, sizeof t);
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_HSS_EMPTY));
    lv_label_set_text(u.say, t);
    lv_label_set_text(u.del_t, u.sure_at ? tr(STR_HSS_SURE) : tr(STR_HSS_DELETE));
}

static void write_list(void)
{
    int n = hs_saved_write(u.list, u.n, u.buf, HS_SAVED_FILE);

    if (n < 0)
        return;                         /* (the longest list fits: tests/test_hs_save.c) */
    u.file = F_WRITING;
    cfg_file_write(SDF_HOTSETS, u.buf, n);
}

static void name_done(const char *t)
{
    struct settings s;
    struct hs_saved v;
    int n;

    if (!u.panel || !t[0] || u.file != F_IDLE)
        return;
    settings_get(&s);
    n = hs_saved_take(&s, t, &v);
    memset(&s, 0, sizeof s);
    if (n) {
        menu_ui_note(tr(STR_HSS_NO_SERVER));
        return;
    }
    n = hs_saved_put(u.list, u.n, &v);
    if (n < 0) {
        menu_ui_note(tr(STR_HSS_FULL));
        return;
    }
    u.n = n;
    for (int i = 0; i < n; i++)
        if (!strcmp(u.list[i].name, v.name))
            u.sel = i;
    write_list();
    draw();
}

static void use_one(void)
{
    struct settings s;
    const char *why;

    settings_get(&s);
    why = hs_saved_use(&s, &u.list[u.sel]);
    if (!why)
        settings_set(&s);
    memset(&s, 0, sizeof s);
    menu_ui_note(why ? why : tr(STR_HSP_USED));
    if (!why)
        hs_save_ui_back();
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    uint32_t sure = u.sure_at;

    u.sure_at = 0;
    if (k == K_BACK) {
        hs_save_ui_back();
        return;
    }
    if (!u.loaded || u.file != F_IDLE)
        return;
    if (k == K_SAVE) {
        if (u.bad)                      /* written again it would lose the lines not read */
            return;
        ui_entry_open(tr(STR_HSS_NAME), UI_ENTRY_LINE, u.sel < u.n ? u.list[u.sel].name : "", HS_SAVED_NAME, name_done);
        ui_entry_web_enter_ok();        /* a setting: nothing sent */
    } else if (u.sel < u.n && k == K_USE) {
        use_one();
        return;
    } else if (u.sel < u.n && k == K_DELETE && !u.bad) {
        if (!sure) {
            u.sure_at = lv_tick_get() | 1;
        } else {
            for (int i = u.sel; i + 1 < u.n; i++)
                u.list[i] = u.list[i + 1];
            u.n--;
            if (u.sel >= u.n && u.sel)
                u.sel--;
            write_list();
        }
    }
    draw();
}

static void on_row(lv_event_t *e)
{
    u.sel = (int)(intptr_t)lv_event_get_user_data(e);
    u.sure_at = 0;
    draw();
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, int id, const char *t, lv_obj_t **txt)
{
    lv_obj_t *b = ui_box(u.panel, x, y, w, h), *l;

    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(b, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    l = ui_text(b, &ui_font_semi_14, UI_FG, t);
    lv_obj_center(l);
    if (txt)
        *txt = l;
    return b;
}

static void let_go(void)
{
    if (u.buf) {
        cfg_file_cancel();
        vPortFree(u.buf);
    }
    if (u.list)
        vPortFree(u.list);
    memset(&u, 0, sizeof u);
}

void hs_save_ui_open(lv_obj_t *root, int top, int h)
{
    int ph = h - top - 4, col = (LV_HOR_RES - 30) / 2, y = ph - UI_POPUP_RETURN_H - 4;

    let_go();
    if (!heap_room(HS_SAVED_MAX * sizeof *u.list + HS_SAVED_FILE) || !(u.list = pvPortMalloc(HS_SAVED_MAX * sizeof *u.list)) ||
        !(u.buf = pvPortMalloc(HS_SAVED_FILE))) {
        let_go();
        menu_ui_note(HEAP_NO_ROOM);
        return;
    }
    u.panel = ui_box(root, 0, top, LV_HOR_RES, ph);
    ui_panel_style(u.panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(u.panel, LV_OBJ_FLAG_CLICKABLE);    /* touches stop here */
    for (int i = 0; i < HS_SAVED_MAX; i++)
        u.row[i] = key(10 + i / 6 * (col + 10), 4 + i % 6 * (ROW_H + 2), col, ROW_H, on_row, i, "", &u.row_t[i]);
    u.say = ui_text(u.panel, &ui_font_semi_14, UI_CYAN, "");
    lv_obj_set_pos(u.say, 10, y - 20);
    lv_obj_set_size(u.say, LV_HOR_RES - 20, lv_font_get_line_height(&ui_font_semi_14));
    lv_label_set_long_mode(u.say, LV_LABEL_LONG_DOT);
    key(10, y, 88, UI_POPUP_RETURN_H, on_key, K_USE, tr(STR_DVMEM_USE), 0);
    key(106, y, 88, UI_POPUP_RETURN_H, on_key, K_SAVE, tr(STR_HSS_SAVE), 0);
    key(202, y, 104, UI_POPUP_RETURN_H, on_key, K_DELETE, tr(STR_HSS_DELETE), &u.del_t);
    ui_return_icon(key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, y, UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_key, K_BACK, "", 0));
    u.file = F_READING;
    cfg_file_read(SDF_HOTSETS, u.buf, HS_SAVED_FILE);
    draw();
}

void hs_save_ui_update(void)
{
    int st;

    if (!u.panel)
        return;
    if (u.sure_at && lv_tick_elaps(u.sure_at) > SURE_MS) {
        u.sure_at = 0;
        draw();
    }
    if (u.file == F_IDLE || (st = cfg_file_state()) == CFG_F_BUSY)
        return;
    if (u.file == F_WRITING) {
        menu_ui_note(st == CFG_F_SAVED ? tr(STR_SETUP_SAVED) : tr(STR_HSP_NOT_SAVED));
    } else if (st == CFG_F_READ || st == CFG_F_NOFILE) {
        struct settings s;

        u.n = st == CFG_F_READ ? hs_saved_read(u.buf, u.list, &u.bad) : 0;
        u.loaded = 1;
        settings_get(&s);
        for (int i = 0; i < u.n; i++)
            if (hs_saved_is(&s, &u.list[i]))
                u.sel = i;              /* the one in use */
        memset(&s, 0, sizeof s);
    } else {                            /* no card, too large: nothing is written over it */
        menu_ui_note(st == CFG_F_NOCARD ? tr(STR_SD_NO_CARD) : tr(STR_HSS_BIG));
    }
    u.file = F_IDLE;
    draw();
}

int hs_save_ui_is_open(void)
{
    return u.panel != 0;
}

int hs_save_ui_back(void)
{
    if (!u.panel)
        return 0;
    lv_obj_delete_async(u.panel);
    let_go();
    return 1;
}

void hs_save_ui_closed(void)
{
    let_go();
}
