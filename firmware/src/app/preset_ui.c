/* MENU > DIGITAL > PRESETS: see preset_ui.h. Tunes and opens pages only. */
#include <string.h>
#include "FreeRTOS.h"
#include "cfg_file.h"
#include "dig_ui.h"
#include "heap_room.h"
#include "lang.h"
#include "menu_ui.h"
#include "page_mem.h"
#include "popup.h"
#include "preset.h"
#include "preset_ui.h"
#include "radio.h"
#include "sd_paths.h"
#include "theme.h"

#define LIST_X   2
#define LIST_W   (DIG_UI_KEYS_X - 8)
#define ROW_H    18
#define ROWS     8
#define LIST_Y   22                     /* under the info line */
#define NAME_W   136                    /* the name's column: 24 characters of the 12 px font, mostly */
#define SEL_BG   0x0E6A80               /* the row picked, as MEMORY's */

enum { SRC_NONE, SRC_READING, SRC_FILE, SRC_DEFAULTS };

static struct {
    lv_obj_t *root, *info, *row[ROWS], *row_n[ROWS], *row_l[ROWS], *status, *note;
    void (*exit)(void);
    char *buf;                          /* PRESETS.TXT's: the page's memory while it is read; 0 none */
    void *work;                         /* the library's list (preset_open) while the page is open; 0 none */
    int built, first, picked, dirty;
    int src, why;                       /* SRC_*; the file's state when the defaults stand */
} u;

/* the radio as a preset may use it (preset.h): tuning only */
static void want_filter(int f)
{
    radio_want_filter = f;              /* after radio_request: the new mode's filter */
}

static const struct preset_radio radio_if = {
    radio_can_tune, radio_mode_ok, radio_request, radio_filter_count, want_filter,
};

static void give_back(void)
{
    cfg_file_cancel();
    if (u.buf)
        vPortFree(u.buf);
    u.buf = 0;
}

/* how many presets (0 with no list) */
static int count(void)
{
    int n = sbx_preset_count_in(u.work);

    return n > 0 ? n : 0;
}

/* the file asked for again; until it is read, the list is as it was. With
 * no memory for the list, it is asked for again first (RELOAD retries) */
static void reload(void)
{
    give_back();
    u.dirty = 1;
    if (!u.work && !(u.work = preset_open())) {
        u.src = SRC_NONE;               /* HEAP_NO_ROOM, nothing to show */
        return;
    }
    u.buf = page_mem_take(PRESET_FILE_MAX, "presets");
    if (!u.buf) {
        sbx_preset_defaults_in(u.work);
        u.src = SRC_DEFAULTS;
        u.why = CFG_F_BIG;
    } else {
        cfg_file_read(SDF_PRESETS, u.buf, PRESET_FILE_MAX);
        u.src = SRC_READING;
    }
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void on_reload(lv_event_t *e)
{
    (void)e;
    reload();
}

/* preset @k tuned and its page opened */
static void tune(int k)
{
    struct sbx_preset p;
    char t[160], f[16], x[96];
    enum page to;
    int digi, r;

    u.picked = k;
    u.dirty = 1;
    if (u.src == SRC_READING || sbx_preset_get_in(u.work, k, &p)) {
        menu_ui_note(tr(STR_PRESET_PICK_FIRST));
        return;
    }
    lv_snprintf(f, sizeof f, "%lu.%03lu", (unsigned long)(p.freq_hz / 1000000u),
                (unsigned long)(p.freq_hz / 1000u % 1000u));
    r = preset_tune(u.work, k, &radio_if);
    if (r == PRESET_OUT_OF_RANGE) {
        lv_snprintf(t, sizeof t, tr(STR_PRESET_OUT), p.name);
        menu_ui_note_in(t, UI_AMBER);
        return;
    }
    if (r != PRESET_TUNED) {
        lv_snprintf(t, sizeof t, tr(STR_PRESET_CANNOT), p.name, preset_mode_name(p.mode));
        menu_ui_note_in(t, UI_AMBER);
        return;
    }
    preset_extras(&p, x, sizeof x);
    if (x[0])
        lv_snprintf(t, sizeof t, tr(STR_PRESET_TUNED_EXTRAS), p.name, f, preset_mode_name(p.mode), x);
    else
        lv_snprintf(t, sizeof t, tr(STR_PRESET_TUNED), p.name, f, preset_mode_name(p.mode));
    menu_ui_note(t);
    to = preset_page(&p, &digi);
    if (to == P_NONE)
        menu_ui_close();                /* the radio's screen */
    else
        menu_ui_ask(to, digi);          /* as a touch on its tile, at the next update */
}

static void on_row(lv_event_t *e)
{
    tune((int)(intptr_t)lv_event_get_user_data(e) + u.first);
}

static void on_tune(lv_event_t *e)
{
    (void)e;
    if (u.picked < 0)
        menu_ui_note(tr(STR_PRESET_PICK_FIRST));
    else
        tune(u.picked);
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

static lv_obj_t *clipped(lv_obj_t *parent, int x, int y, int w, const lv_font_t *f, uint32_t colour)
{
    lv_obj_t *l = ui_text(parent, f, colour, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

void preset_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    preset_close(u.work);               /* none if the page was closed, as it is */
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.picked = -1;
    u.info = clipped(root, LIST_X + 4, top + 2, LIST_W - 8, &ui_font_bold_16, UI_FG);
    for (int i = 0; i < ROWS; i++) {
        lv_obj_t *b = ui_box(root, LIST_X, top + LIST_Y + i * ROW_H, LIST_W, ROW_H);

        lv_obj_set_style_bg_color(b, ui_c(SEL_BG), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        u.row[i] = b;
        u.row_n[i] = clipped(b, 4, 2, NAME_W - 8, &ui_font_semi_12, UI_FG);
        u.row_l[i] = clipped(b, NAME_W, 2, LIST_W - NAME_W - 4, &ui_font_semi_12, UI_FG);
    }
    u.status = clipped(root, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 4, LIST_W - 8, &ui_font_semi_12, UI_FG);
    u.note = ui_text(root, &ui_font_semi_12, UI_DIM, tr(STR_PRESET_NOTE));
    lv_label_set_long_mode(u.note, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(u.note, LIST_W - 8);
    lv_obj_set_pos(u.note, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 20);
    key(top + 4, 36, on_tune, tr(STR_PRESET_TUNE_KEY));
    key(top + 42, 36, on_reload, tr(STR_PRESET_RELOAD));
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, on_return, 0));
    u.built = 1;
    reload();
    preset_ui_update();
}

static void draw_list(void)
{
    struct sbx_preset p;
    char t[96];
    int n = u.src == SRC_READING ? 0 : count();

    if (u.picked >= n)
        u.picked = n - 1;
    if (u.picked >= 0 && u.picked < u.first)
        u.first = u.picked;
    if (u.picked >= u.first + ROWS)
        u.first = u.picked - ROWS + 1;
    if (u.first > (n > ROWS ? n - ROWS : 0))
        u.first = n > ROWS ? n - ROWS : 0;
    for (int i = 0; i < ROWS; i++) {
        int k = u.first + i;

        if (k >= n || sbx_preset_get_in(u.work, k, &p)) {
            lv_label_set_text(u.row_n[i], "");
            lv_label_set_text(u.row_l[i], "");
            lv_obj_set_style_bg_opa(u.row[i], LV_OPA_TRANSP, 0);
            continue;
        }
        preset_row(&p, t, sizeof t);
        lv_label_set_text(u.row_n[i], p.name);
        lv_label_set_text(u.row_l[i], t);
        lv_obj_set_style_bg_opa(u.row[i], k == u.picked ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

/* the info line: where the list came from; the status line: the first
 * line refused and how many more */
static void draw_lines(void)
{
    char t[120], p[48];
    int lines, errors, line, code, bad = 0;

    sdp_file_path(SDF_PRESETS, p, sizeof p);
    if (!u.work)
        lv_snprintf(t, sizeof t, "%s", HEAP_NO_ROOM), bad = 1;
    else if (u.src == SRC_READING)
        lv_snprintf(t, sizeof t, tr(STR_PRESET_READING), p);
    else if (u.src == SRC_FILE)
        lv_snprintf(t, sizeof t, tr(STR_PRESET_FROM_FILE), count(), p);
    else if (u.why == CFG_F_NOFILE)
        lv_snprintf(t, sizeof t, tr(STR_PRESET_DEFAULTS), p, count());
    else if (u.why == CFG_F_BIG)
        lv_snprintf(t, sizeof t, tr(STR_PRESET_TOO_BIG), p, PRESET_FILE_MAX / 1024), bad = 1;
    else
        lv_snprintf(t, sizeof t, tr(STR_PRESET_NO_CARD), count()), bad = 1;
    lv_label_set_text(u.info, t);
    lv_obj_set_style_text_color(u.info, ui_c(bad ? UI_AMBER : UI_FG), 0);
    t[0] = 0;
    sbx_preset_stats_in(u.work, &lines, &errors);
    if (u.src == SRC_FILE && errors > 0 && !sbx_preset_report_in(u.work, 0, &line, &code)) {
        if (errors > 1)
            lv_snprintf(t, sizeof t, tr(STR_PRESET_REFUSED_MORE), line, preset_error_text(code), errors - 1);
        else
            lv_snprintf(t, sizeof t, tr(STR_PRESET_REFUSED), line, preset_error_text(code));
    } else if (!u.buf && u.src == SRC_DEFAULTS && u.why == CFG_F_BIG && !heap_room(PRESET_FILE_MAX)) {
        lv_snprintf(t, sizeof t, "%s", HEAP_NO_ROOM);
    }
    lv_label_set_text(u.status, t);
    lv_obj_set_style_text_color(u.status, ui_c(UI_AMBER), 0);
}

void preset_ui_update(void)
{
    int st;

    if (!u.built)
        return;
    if (u.src == SRC_READING && (st = cfg_file_state()) != CFG_F_BUSY) {
        if (st == CFG_F_READ) {
            preset_load(u.work, u.buf, cfg_file_len());
            u.src = SRC_FILE;
        } else {
            sbx_preset_defaults_in(u.work);     /* no file (or no card): the shipped ones */
            u.src = SRC_DEFAULTS;
            u.why = st;
        }
        give_back();                    /* the library has the list: the buffer back now */
        u.picked = count() ? 0 : -1;
        u.first = 0;
        u.dirty = 1;
    }
    if (u.dirty) {
        u.dirty = 0;
        draw_lines();
        draw_list();
    }
}

void preset_ui_dial(int steps)
{
    int n;

    if (!u.built || !steps || u.src == SRC_READING || !(n = count()))
        return;
    u.picked += steps;
    u.picked = u.picked < 0 ? 0 : u.picked >= n ? n - 1 : u.picked;
    u.dirty = 1;
}

void preset_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    give_back();                        /* a read under way let go, its buffer back */
    preset_close(u.work);               /* the list's memory back, the list gone */
    u.work = 0;
}
