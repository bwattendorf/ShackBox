/* The pages' macro keys: see macro_ui.h */
#include <stdint.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "gps.h"
#include "lang.h"
#include "lib.h"
#include "macro_ui.h"
#include "menu_ui.h"
#include "page_mem.h"
#include "settings.h"
#include "theme.h"
#include "timeset.h"

static struct macro_set set;
static struct {
    lv_obj_t *ta;                       /* the TX line the row fills */
    int mode;
} row;
static char mycall[13], grid[7];        /* the station's, for the tokens */

int macro_ui_open(void)
{
    uint32_t n = macro_set_bytes();
    void *mem;

    macro_ui_close();
    if (!n || !(mem = page_mem_take(n, "macros")))
        return -1;
    if (macro_set_open(&set, mem, n)) {
        vPortFree(mem);
        return -1;
    }
    return 0;
}

void macro_ui_close(void)
{
    void *mem = macro_set_close(&set);

    if (mem)
        vPortFree(mem);
    row.ta = 0;
}

struct macro_set *macro_ui_set(void)
{
    return set.work ? &set : 0;
}

/* the GPS's UTC, Unix seconds; 0 not known */
static uint32_t utc_now(void)
{
    return timeset_unix(&gps, (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS));
}

/* @from (at most @n bytes, NUL-ended or not) into @to (@size), ended */
static void copy(char *to, int size, const char *from, int n)
{
    int i = 0;

    while (i < n && i < size - 1 && from[i]) {
        to[i] = from[i];
        i++;
    }
    to[i] = 0;
}

void macro_ui_ctx(struct sbx_macro_ctx *c, const char *call, const char *rst, uint32_t serial)
{
    /* the three fields, not a whole struct settings kept for them; my_call
     * zero-padded to ft8_call's size, as copy() reads that many at most */
    char ft8_call[sizeof ((struct settings *)0)->ft8_call];
    char my_call[sizeof ft8_call] = { 0 };
    char ft8_grid[sizeof ((struct settings *)0)->ft8_grid];

    _Static_assert(sizeof ((struct settings *)0)->my_call <= sizeof my_call, "my_call fits");
    SETTINGS_FIELD(ft8_call, &ft8_call);
    settings_read(offsetof(struct settings, my_call), my_call, sizeof ((struct settings *)0)->my_call);
    SETTINGS_FIELD(ft8_grid, &ft8_grid);
    copy(mycall, sizeof mycall, ft8_call[0] ? ft8_call : my_call, sizeof ft8_call);
    copy(grid, sizeof grid, ft8_grid, sizeof ft8_grid);
    macro_set_ctx(c, mycall, grid, call, rst, serial, utc_now());
}

const char *macro_ui_why(int r)
{
    return tr_id(r == SBX_MACRO_E_EMPTY ? STR_MACRO_EMPTY : r == SBX_MACRO_E_SEND ? STR_MACRO_NOT_SENDABLE
                 : r == SBX_MACRO_E_LONG ? STR_MACRO_LONG : STR_MACRO_BAD);
}

void macro_ui_note(const char *label, int r)
{
    char t[120];

    format(t, sizeof t, tr(STR_MACRO_REFUSED), label, macro_ui_why(r));
    menu_ui_note(t);
}

static void on_macro(lv_event_t *e)
{
    static char t[SBX_MACRO_TEXT_MAX + 1];
    char label[SBX_MACRO_LABEL_MAX + 1];
    struct sbx_macro_ctx c;
    int slot = (int)(intptr_t)lv_event_get_user_data(e), r;

    if (!row.ta || macro_set_label(&set, row.mode, slot, label))
        return;
    macro_ui_ctx(&c, 0, 0, 0);
    r = macro_set_text(&set, row.mode, slot, &c, t, sizeof t);
    if (r < 0) {
        macro_ui_note(label, r);        /* nothing put in: never half a message */
        return;
    }
    macro_set_one_line(t);
    if (t[0])
        lv_textarea_add_text(row.ta, t);
}

void macro_ui_row(lv_obj_t *parent, int x, int y, int w, int h, int mode, lv_obj_t *ta)
{
    char label[SBX_MACRO_LABEL_MAX + 1];
    int n = 0, kw;

    row.ta = ta;
    row.mode = mode;
    if (!set.work)
        return;
    for (int s = 0; s < MACRO_SLOTS; s++)
        n += !macro_set_label(&set, mode, s, label) && label[0];
    if (!n)
        return;
    kw = w / MACRO_SLOTS;               /* the same width whatever the count */
    for (int s = 0, i = 0; s < MACRO_SLOTS; s++) {
        lv_obj_t *k, *l;

        if (macro_set_label(&set, mode, s, label) || !label[0])
            continue;
        k = ui_box(parent, x + i++ * kw, y, kw - 4, h);
        ui_tile_style(k, UI_TILE_NORMAL);
        lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
        lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(k, on_macro, LV_EVENT_CLICKED, (void *)(intptr_t)s);
        l = ui_text(k, &ui_font_semi_12, UI_FG, label);
        lv_obj_center(l);
    }
}
