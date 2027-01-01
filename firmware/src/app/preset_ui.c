/* MENU > DIGITAL > PRESETS: see preset_ui.h. Tunes, opens pages, and
 * edits the preset file. Nothing here keys, tunes a transmit frequency,
 * or touches Transmit, the power cap, the PTT or RF POWER. */
#include <string.h>
#include "FreeRTOS.h"
#include "cfg_file.h"
#include "dig_ui.h"
#include "entry.h"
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
#define ED_ROW_H 17
#define ED_VAL_X 150

enum { SRC_NONE, SRC_READING, SRC_FILE, SRC_DEFAULTS };
enum { V_LIST, V_EDIT };
/* the editor's fields, in the order they are shown */
enum { F_NAME, F_FREQ, F_MODE, F_FILTER, F_PAGE, F_FT8, F_WPM, F_PITCH, F_PATH, F_SHIFT, F_TONE, F_DCS, F_N };

static struct {
    lv_obj_t *root, *info, *row[ROWS], *row_n[ROWS], *row_l[ROWS], *status, *note;
    lv_obj_t *lk[5];                    /* the list keys */
    lv_obj_t *ed_title, *ed_row[F_N], *ed_lbl[F_N], *ed_val[F_N];
    lv_obj_t *ek[2];                    /* SAVE, CANCEL */
    void (*exit)(void);
    char *buf;                          /* PRESETS.TXT's: lent while it is read or written; 0 none */
    void *work;                         /* the library's list (preset_open) while the page is open; 0 none */
    int built, first, picked, dirty, top;
    int src, why;                       /* SRC_*; the file's state when the defaults stand */
    int view;                           /* V_LIST or V_EDIT */
    int wr;                             /* 1: a card write is under way */
    struct sbx_preset ed;               /* the preset being edited */
    int ed_i, ed_new, ed_sel;           /* the slot; a new one; the field the dial steps */
    int vis[F_N], nvis;                 /* the fields shown now, in order */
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
 * no memory for the list, it is asked for again first */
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

/* the whole list written back to the card (cfg_file_write); the buffer
 * stays lent until the write is done (preset_ui_update frees it) */
static void persist(void)
{
    int n;

    if (u.wr)
        return;                         /* one write at a time */
    give_back();
    u.buf = page_mem_take(PRESET_FILE_MAX, "presets save");
    if (!u.buf) {
        menu_ui_note_in(HEAP_NO_ROOM, UI_AMBER);
        return;
    }
    n = preset_file_text(u.work, u.buf, PRESET_FILE_MAX);
    if (n < 0) {
        give_back();
        menu_ui_note_in(tr(STR_PRESET_SAVE_FULL), UI_AMBER);
        return;
    }
    cfg_file_write(SDF_PRESETS, u.buf, n);
    u.wr = 1;
}

static void show(lv_obj_t *o, int on)
{
    if (!o)
        return;
    if (on)
        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* show the list widgets and keys, or the editor's */
static void show_view(void)
{
    int list = u.view == V_LIST;

    show(u.info, list);
    show(u.status, list);
    show(u.note, list);
    for (int i = 0; i < ROWS; i++)
        show(u.row[i], list);
    for (int i = 0; i < 5; i++)
        show(u.lk[i], list);
    show(u.ed_title, !list);
    for (int i = 0; i < F_N; i++)
        show(u.ed_row[i], !list);       /* refresh re-shows only the visible ones */
    for (int i = 0; i < 2; i++)
        show(u.ek[i], !list);
}

/* ---- the list */

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.view == V_EDIT) {
        u.view = V_LIST;
        u.dirty = 1;
        show_view();
    } else if (u.exit)
        u.exit();
}

/* preset @k tuned and its page opened */
static void tune(int k)
{
    struct sbx_preset p;
    char t[160], f[16], x[96];
    enum page to;
    int r;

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
    to = preset_page(&p);
    if (to == P_NONE)
        menu_ui_close();                /* the radio's screen */
    else
        menu_ui_show(to);               /* its page, at the next update; EXIT there: PRESETS again */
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

/* ---- the editor */

/* which fields the editor shows for the preset it holds, in order */
static void ed_relevant(void)
{
    static const int core[] = { F_NAME, F_FREQ, F_MODE, F_FILTER, F_PAGE };

    u.nvis = 0;
    for (unsigned i = 0; i < sizeof core / sizeof core[0]; i++)
        u.vis[u.nvis++] = core[i];
    if (u.ed.page == SBX_PRESET_PAGE_FT8 || u.ed.page == SBX_PRESET_PAGE_FT4)
        u.vis[u.nvis++] = F_FT8;
    if (u.ed.page == SBX_PRESET_PAGE_KEYER || u.ed.mode == SBX_PRESET_MODE_CW
        || u.ed.mode == SBX_PRESET_MODE_CWR) {
        u.vis[u.nvis++] = F_WPM;
        u.vis[u.nvis++] = F_PITCH;
    }
    if (u.ed.page == SBX_PRESET_PAGE_APRS)
        u.vis[u.nvis++] = F_PATH;
    if (u.ed.mode == SBX_PRESET_MODE_FM) {
        u.vis[u.nvis++] = F_SHIFT;
        u.vis[u.nvis++] = F_TONE;
        u.vis[u.nvis++] = F_DCS;
    }
}

static const uint16_t field_label[F_N] = {
    [F_NAME] = STR_PRESET_F_NAME, [F_FREQ] = STR_PRESET_F_FREQ, [F_MODE] = STR_PRESET_F_MODE,
    [F_FILTER] = STR_PRESET_F_FILTER, [F_PAGE] = STR_PRESET_F_PAGE, [F_FT8] = STR_PRESET_F_FT8,
    [F_WPM] = STR_PRESET_F_WPM, [F_PITCH] = STR_PRESET_F_PITCH, [F_PATH] = STR_PRESET_F_PATH,
    [F_SHIFT] = STR_PRESET_F_SHIFT, [F_TONE] = STR_PRESET_F_TONE, [F_DCS] = STR_PRESET_F_DCS,
};

static void ed_value(int field, char *out, int size)
{
    const char *none = tr(STR_PRESET_UNSET);

    switch (field) {
    case F_NAME:
        lv_snprintf(out, size, "%s", u.ed.name[0] ? u.ed.name : none);
        break;
    case F_FREQ:
        lv_snprintf(out, size, "%lu.%03lu.%02lu", (unsigned long)(u.ed.freq_hz / 1000000u),
                    (unsigned long)(u.ed.freq_hz / 1000u % 1000u),
                    (unsigned long)(u.ed.freq_hz % 1000u / 10u));
        break;
    case F_MODE:
        lv_snprintf(out, size, "%s", preset_mode_name(u.ed.mode));
        break;
    case F_FILTER:
        lv_snprintf(out, size, "FIL%d", (int)u.ed.filter);
        break;
    case F_PAGE:
        lv_snprintf(out, size, "%s", preset_page_name(u.ed.page));
        break;
    case F_FT8:
        if (u.ed.ft8_offset_hz >= 0)
            lv_snprintf(out, size, "%d Hz", (int)u.ed.ft8_offset_hz);
        else
            lv_snprintf(out, size, "%s", none);
        break;
    case F_WPM:
        if (u.ed.cw_wpm >= 0)
            lv_snprintf(out, size, "%d", (int)u.ed.cw_wpm);
        else
            lv_snprintf(out, size, "%s", none);
        break;
    case F_PITCH:
        if (u.ed.cw_pitch_hz >= 0)
            lv_snprintf(out, size, "%d Hz", (int)u.ed.cw_pitch_hz);
        else
            lv_snprintf(out, size, "%s", none);
        break;
    case F_PATH:
        lv_snprintf(out, size, "%s", u.ed.aprs_path[0] ? u.ed.aprs_path : none);
        break;
    case F_SHIFT:
        preset_shift_text(u.ed.duplex_hz, out, size);
        break;
    case F_TONE:
        preset_tone_text(u.ed.tone_dhz, out, size);
        break;
    case F_DCS:
        if (u.ed.dcs)
            lv_snprintf(out, size, "%03d", (int)u.ed.dcs);
        else
            lv_snprintf(out, size, "%s", none);
        break;
    default:
        out[0] = 0;
    }
}

static void ed_refresh(void)
{
    char v[48];

    ed_relevant();
    lv_label_set_text(u.ed_title, tr_id(u.ed_new ? STR_PRESET_NEW_TITLE : STR_PRESET_EDIT_TITLE));
    for (int i = 0; i < F_N; i++)
        show(u.ed_row[i], 0);
    for (int k = 0; k < u.nvis; k++) {
        int f = u.vis[k];

        lv_obj_set_pos(u.ed_row[f], LIST_X, u.top + LIST_Y + k * ED_ROW_H);
        show(u.ed_row[f], 1);
        lv_label_set_text(u.ed_lbl[f], tr_id(field_label[f]));
        ed_value(f, v, sizeof v);
        lv_label_set_text(u.ed_val[f], v);
    }
}

/* a number typed in, the digits only (the DIGITS keypad gives no others) */
static long digits(const char *s)
{
    long v = 0;

    for (; *s >= '0' && *s <= '9'; s++)
        v = v * 10 + (*s - '0');
    return v;
}

/* the entry popup's answer for the field in u.ed_sel */
/* text into a field of size bytes: cut to fit, the rest zeros (the radio's
 * lib has no strncpy) */
static void text_in(char *field, const char *text, unsigned size)
{
    unsigned n = strlen(text);

    memset(field, 0, size);
    memcpy(field, text, n < size ? n : size - 1);
}

static void on_entry(const char *text)
{
    switch (u.ed_sel) {
    case F_NAME:
        text_in(u.ed.name, text, sizeof u.ed.name);
        break;
    case F_FREQ:
        if (text[0])
            u.ed.freq_hz = (uint32_t)digits(text);
        break;
    case F_FT8:
        u.ed.ft8_offset_hz = text[0] ? (int32_t)digits(text) : -1;
        break;
    case F_WPM:
        u.ed.cw_wpm = text[0] ? (int32_t)digits(text) : -1;
        break;
    case F_PITCH:
        u.ed.cw_pitch_hz = text[0] ? (int32_t)digits(text) : -1;
        break;
    case F_DCS:
        u.ed.dcs = text[0] ? (int32_t)digits(text) : 0;
        break;
    default:
        break;
    }
    ed_refresh();
}

/* step a stepping field by @dir (+/-); refresh */
static void ed_step(int field, int dir)
{
    switch (field) {
    case F_MODE:
        u.ed.mode = preset_mode_step(u.ed.mode, dir);
        break;
    case F_FILTER:
        u.ed.filter = preset_filter_step(u.ed.filter, dir);
        break;
    case F_PAGE:
        u.ed.page = preset_page_step(u.ed.page, dir);
        break;
    case F_PATH: {
        int i = preset_path_index(u.ed.aprs_path) + (dir < 0 ? -1 : 1), n = preset_path_count();

        i = i < 0 ? n - 1 : i >= n ? 0 : i;
        text_in(u.ed.aprs_path, preset_path_at(i), sizeof u.ed.aprs_path);
        break;
    }
    case F_SHIFT: {
        int i = preset_shift_index(u.ed.duplex_hz) + (dir < 0 ? -1 : 1), n = preset_shift_count();

        i = i < 0 ? n - 1 : i >= n ? 0 : i;
        u.ed.duplex_hz = preset_shift_hz(i);
        break;
    }
    case F_TONE: {
        int i = preset_tone_index(u.ed.tone_dhz) + (dir < 0 ? -1 : 1), n = preset_tone_count();

        i = i < 0 ? n - 1 : i >= n ? 0 : i;
        u.ed.tone_dhz = preset_tone_dhz(i);
        break;
    }
    default:
        break;
    }
    ed_refresh();
}

static int is_entry_field(int f)
{
    return f == F_NAME || f == F_FREQ || f == F_FT8 || f == F_WPM || f == F_PITCH || f == F_DCS;
}

/* a number field edited: the DIGITS keypad with @title, @v (-1 or 0 when
 * the field is not set) shown; the answer shapes a preset, nothing on the
 * air, so the web keyboard's ENT is allowed (ui_entry_web_enter_ok) */
static void open_number(uint16_t title, long v, int unset, int max)
{
    char cur[16];

    if (v == unset)
        cur[0] = 0;
    else
        lv_snprintf(cur, sizeof cur, "%ld", v);
    ui_entry_open(tr_id(title), UI_ENTRY_DIGITS, cur, max, on_entry);
    ui_entry_web_enter_ok();
}

static void on_ed_row(lv_event_t *e)
{
    int f = (int)(intptr_t)lv_event_get_user_data(e);

    u.ed_sel = f;
    if (!is_entry_field(f)) {
        ed_step(f, 1);                  /* a tap steps forward; the dial both ways */
        return;
    }
    switch (f) {
    case F_NAME:
        ui_entry_open(tr(STR_PRESET_ENTER_NAME), UI_ENTRY_CALL, u.ed.name, 24, on_entry);
        ui_entry_web_enter_ok();        /* a preset name, nothing on the air */
        break;
    case F_FREQ:
        open_number(STR_PRESET_ENTER_FREQ, (long)u.ed.freq_hz, -1, 10);
        break;
    case F_FT8:
        open_number(STR_PRESET_ENTER_FT8, u.ed.ft8_offset_hz, -1, 5);
        break;
    case F_WPM:
        open_number(STR_PRESET_ENTER_WPM, u.ed.cw_wpm, -1, 2);
        break;
    case F_PITCH:
        open_number(STR_PRESET_ENTER_PITCH, u.ed.cw_pitch_hz, -1, 4);
        break;
    case F_DCS:
        open_number(STR_PRESET_ENTER_DCS, u.ed.dcs, 0, 3);
        break;
    default:
        break;
    }
}

static void open_editor(int is_new, int i)
{
    u.ed_new = is_new;
    u.ed_i = i;
    u.ed_sel = -1;
    if (is_new) {
        memset(&u.ed, 0, sizeof u.ed);
        u.ed.freq_hz = 14074000u;
        u.ed.mode = SBX_PRESET_MODE_USB;
        u.ed.filter = 1;
        u.ed.page = SBX_PRESET_PAGE_MAIN;
        u.ed.ft8_offset_hz = u.ed.cw_wpm = u.ed.cw_pitch_hz = -1;
        text_in(u.ed.name, tr(STR_PRESET_NEW_NAME), sizeof u.ed.name);
    } else if (sbx_preset_get_in(u.work, i, &u.ed)) {
        return;
    }
    u.view = V_EDIT;
    show_view();
    ed_refresh();
}

static void on_new(lv_event_t *e)
{
    (void)e;
    if (u.src == SRC_READING || u.wr || !u.work)
        return;
    open_editor(1, count());
}

static void on_edit(lv_event_t *e)
{
    (void)e;
    if (u.src == SRC_READING || u.wr || u.picked < 0 || u.picked >= count())
        menu_ui_note(tr(STR_PRESET_PICK_FIRST));
    else
        open_editor(0, u.picked);
}

static void on_del(lv_event_t *e)
{
    struct sbx_preset p;
    char t[96];

    (void)e;
    if (u.src == SRC_READING || u.wr || u.picked < 0 || sbx_preset_get_in(u.work, u.picked, &p)) {
        menu_ui_note(tr(STR_PRESET_PICK_FIRST));
        return;
    }
    if (sbx_preset_remove_in(u.work, u.picked) == 0) {
        lv_snprintf(t, sizeof t, tr(STR_PRESET_DELETED), p.name);
        menu_ui_note(t);
        if (u.picked >= count())
            u.picked = count() - 1;
        u.dirty = 1;
        persist();
    }
}

static void on_near(lv_event_t *e)
{
    int n;

    (void)e;
    if (u.src == SRC_READING || u.wr || !u.work)
        return;
    n = sbx_preset_add_nearest_in(u.work, PRESET_NEAR_MAX);
    if (n > 0) {
        char t[64];

        lv_snprintf(t, sizeof t, tr(STR_PRESET_ADDED_NEAR), n);
        menu_ui_note(t);
        u.dirty = 1;
        persist();
    } else
        menu_ui_note_in(tr(STR_PRESET_NO_NEAR), UI_AMBER);
}

static void on_save(lv_event_t *e)
{
    char t[80];
    int r;

    (void)e;
    if (u.wr)
        return;
    r = sbx_preset_set_in(u.work, u.ed_i, &u.ed);
    if (r != 0) {
        lv_snprintf(t, sizeof t, tr(STR_PRESET_BAD), preset_error_text(-r));
        menu_ui_note_in(t, UI_AMBER);
        return;
    }
    u.picked = u.ed_i;
    u.view = V_LIST;
    u.dirty = 1;
    show_view();
    persist();
}

static void on_cancel(lv_event_t *e)
{
    (void)e;
    u.view = V_LIST;
    u.dirty = 1;
    show_view();
}

/* ---- building the page */

static lv_obj_t *key(int y, int h, lv_event_cb_t cb, const char *name, void *data)
{
    lv_obj_t *k = ui_box(u.root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, h), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, data);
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
    int ky;

    preset_close(u.work);               /* none if the page was closed, as it is */
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.top = top;
    u.picked = -1;
    u.ed_sel = -1;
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

    /* the editor's title and rows, parented to root at the list's area */
    u.ed_title = clipped(root, LIST_X + 4, top + 2, LIST_W - 8, &ui_font_bold_16, UI_FG);
    for (int i = 0; i < F_N; i++) {
        lv_obj_t *b = ui_box(root, LIST_X, top + LIST_Y, LIST_W, ED_ROW_H);

        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_ed_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        u.ed_row[i] = b;
        u.ed_lbl[i] = clipped(b, 4, 1, ED_VAL_X - 8, &ui_font_semi_12, UI_DIM);
        u.ed_val[i] = clipped(b, ED_VAL_X, 1, LIST_W - ED_VAL_X - 4, &ui_font_semi_12, UI_FG);
    }

    /* the keys: the list's, then the editor's, at the same places */
    ky = top + 4;
    u.lk[0] = key(ky, 30, on_tune, tr(STR_PRESET_TUNE_KEY), 0);
    u.lk[1] = key(ky + 32, 30, on_new, tr(STR_PRESET_NEW_KEY), 0);
    u.lk[2] = key(ky + 64, 30, on_edit, tr(STR_PRESET_EDIT_KEY), 0);
    u.lk[3] = key(ky + 96, 30, on_del, tr(STR_PRESET_DEL_KEY), 0);
    u.lk[4] = key(ky + 128, 30, on_near, tr(STR_PRESET_NEAR_KEY), 0);
    u.ek[0] = key(ky, 36, on_save, tr(STR_PRESET_SAVE_KEY), 0);
    u.ek[1] = key(ky + 40, 36, on_cancel, tr(STR_PRESET_CANCEL_KEY), 0);
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, on_return, 0, 0));
    u.built = 1;
    u.view = V_LIST;
    show_view();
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
    if (u.wr && (st = cfg_file_state()) != CFG_F_BUSY) {
        char t[64], p[48];

        u.wr = 0;
        give_back();
        sdp_file_path(SDF_PRESETS, p, sizeof p);
        if (st == CFG_F_SAVED) {
            lv_snprintf(t, sizeof t, tr(STR_PRESET_SAVED), count(), p);
            u.src = SRC_FILE;           /* the file is on the card now */
        } else
            lv_snprintf(t, sizeof t, tr(STR_PRESET_SAVE_FAIL), p);
        menu_ui_note_in(t, st == CFG_F_SAVED ? UI_FG : UI_AMBER);
        u.dirty = 1;
    }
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
        if (u.view == V_LIST) {
            draw_lines();
            draw_list();
        }
    }
}

void preset_ui_dial(int steps)
{
    int n;

    if (!u.built || !steps || u.src == SRC_READING)
        return;
    if (u.view == V_EDIT) {
        if (u.ed_sel >= 0 && !is_entry_field(u.ed_sel))
            ed_step(u.ed_sel, steps);
        return;
    }
    if (!(n = count()))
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
    give_back();                        /* a read or write under way let go, its buffer back */
    preset_close(u.work);               /* the list's memory back, the list gone */
    u.work = 0;
}
