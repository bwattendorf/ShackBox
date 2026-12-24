/* The SD CARD page (sdcard_ui.h). It shows struct sdcard_view, which the
 * remote task fills (sdcard.c), and asks that task for its jobs. */
#include <stdint.h>

#include "errors.h"
#include "lib.h"
#include "popup.h"
#include "sdcard.h"
#include "settings.h"
#include "theme.h"
#include "sdcard_ui.h"
#include "sd_paths.h"
#include "lang.h"
#include "bug_card.h"

#define LBL_X   14
#define VAL_X   88
#define ROW_H   22
#define FILE_X  250                     /* the file list */
#define SIZE_X  380
#define SIZE_W  90
#define FILE_H  14
#define KEY_H   34
/* SET > SD Card > Bug report (bug_card.h): its key only in a BUGRPT=1 build
 * (src/Makefile: the default build has not the RAM for it yet) */
#ifdef SBX_BUGRPT
#define BUG_KEY 1
#else
#define BUG_KEY 0
#endif
#define KEY_W   (BUG_KEY ? 66 : 86)     /* five keys (four) and RETURN in the 480 */
#define ARM_MS  4000                    /* Load copy: the second touch within */

enum { K_LOOK, K_SAVE, K_LOAD, K_SPEED, K_BUG, K_RETURN, K_N };

static const uint16_t key_names[K_RETURN] = { STR_SD_REFRESH, STR_SD_SAVE_COPY, STR_SD_LOAD_COPY, STR_SD_SPEED_TEST,
                                              STR_SD_BUG_REPORT };

static struct {
    lv_obj_t *root;
    int top, h;
    lv_obj_t *keys[K_N], *key_text[K_N];
    lv_obj_t *card, *volume, *free, *cluster, *wr, *rd, *note;
    lv_obj_t *names[SD_FILES], *sizes[SD_FILES];
    struct sdcard_view v;
    unsigned seq;
    int armed;                          /* Load copy touched once */
    int bug;                            /* Bug report the last key touched: its state is the note */
    int bug_state;                      /* bug_card_state() as last shown */
    uint32_t armed_at;
    void (*exit)(void);
} c;

static void on_key(lv_event_t *e);
static void show(void);

static lv_obj_t *key(int x, int y, int kw, int id, const char *name)
{
    lv_obj_t *k = ui_box(c.root, x, y, kw, KEY_H);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)id);
    c.keys[id] = k;
    if (*name) {
        c.key_text[id] = ui_text(k, &ui_font_semi_14, UI_FG, name);
        lv_obj_set_width(c.key_text[id], kw - 4);       /* two lines if it must */
        lv_label_set_long_mode(c.key_text[id], LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(c.key_text[id], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_center(c.key_text[id]);
    }
    return k;
}

/* a row's dim label, and the label for its value */
static lv_obj_t *row(int i, const char *name)
{
    int y = c.top + 6 + i * ROW_H;
    lv_obj_t *l = ui_text(c.root, &ui_font_semi_14, UI_DIM, name);

    lv_obj_set_pos(l, LBL_X, y + 4);
    l = ui_text(c.root, &ui_font_bold_16, UI_FG, "-");
    lv_obj_set_pos(l, VAL_X, y + 3);
    return l;
}

static void set(lv_obj_t *l, uint32_t colour, const char *text)
{
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, ui_c(colour), 0);
}

static void disarm(void)
{
    if (c.armed) {
        c.armed = 0;
        lv_label_set_text(c.key_text[K_LOAD], tr_id(key_names[K_LOAD]));
        lv_obj_center(c.key_text[K_LOAD]);
    }
}

/* the keys that can do something now */
static int usable(int id)
{
    if (id == K_RETURN)
        return 1;
    if (c.v.busy != SD_NONE)
        return 0;
    if (id == K_LOOK)
        return 1;
    if (!c.v.open)
        return 0;
    if (id == K_BUG)
        return BUG_KEY && bug_card_state(0) != BUG_BUSY;
    if (id == K_LOAD)                   /* SETBAK.BIN is in sd_files[] */
        for (int i = 0; i < SD_FILES; i++)
            if (sd_text_writable(sd_files[i]))
                return c.v.files[i].found;
    return 1;
}

static void on_key(lv_event_t *e)
{
    int id = (int)(intptr_t)lv_event_get_user_data(e);

    if (!usable(id))
        return;
    if (id != K_LOAD)
        disarm();
    c.bug = id == K_BUG;
    switch (id) {
    case K_LOOK:
        sdcard_ask(SD_LOOK);
        break;
    case K_SAVE:
        sdcard_ask(SD_SAVE);
        break;
    case K_LOAD:
        if (!c.armed) {                 /* it replaces every setting: once more to be sure */
            c.armed = 1;
            c.armed_at = lv_tick_get();
            lv_label_set_text(c.key_text[K_LOAD], tr(STR_SD_SURE_LOAD));
            lv_obj_center(c.key_text[K_LOAD]);
            ui_tile_style(c.keys[K_LOAD], UI_TILE_AMBER);
            return;
        }
        disarm();
        sdcard_ask(SD_LOAD);
        break;
    case K_SPEED:
        sdcard_ask(SD_SPEED);
        break;
    case K_BUG:                         /* \SHACKBOX\BUGS\BUGRPT.TXT (bug_card.h) */
        if (BUG_KEY)
            bug_card_ask();
        c.bug_state = BUG_BUSY;
        break;
    default:
        if (c.exit)
            c.exit();
        return;
    }
    sdcard_get(&c.v);                   /* busy at once */
    c.seq = c.v.seq;
    show();
}

void sdcard_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int ky, y;
    lv_obj_t *l;

    lv_obj_update_layout(root);
    c.h = lv_obj_get_height(root);
    c.root = root;
    c.top = top;
    c.exit = exit;
    c.armed = 0;
    c.bug = 0;
    ky = c.h - KEY_H - 4;

    c.card = row(0, tr(STR_SD_CARD));
    c.volume = row(1, tr(STR_SD_VOLUME));
    c.free = row(2, tr(STR_SD_FREE));
    c.cluster = row(3, tr(STR_SD_CLUSTER));
    c.wr = row(4, tr(STR_SD_WRITE));
    c.rd = row(5, tr(STR_SD_READ));
    c.note = ui_text(root, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_pos(c.note, LBL_X, top + 6 + 6 * ROW_H + 4);
    lv_obj_set_width(c.note, FILE_X - LBL_X - 10);
    lv_label_set_long_mode(c.note, LV_LABEL_LONG_WRAP);

    l = ui_text(root, &ui_font_semi_12, UI_DIM, SDP_OLD_PATH);
    lv_obj_set_pos(l, FILE_X, top + 6);
    for (int i = 0; i < SD_FILES; i++) {
        y = top + 22 + i * FILE_H;
        c.names[i] = ui_text(root, &ui_font_semi_12, UI_FAINT, sd_files[i]);
        lv_obj_set_pos(c.names[i], FILE_X, y);
        c.sizes[i] = ui_text(root, &ui_font_semi_12, UI_FAINT, "-");
        lv_obj_set_pos(c.sizes[i], SIZE_X, y);
        lv_obj_set_width(c.sizes[i], SIZE_W);
        lv_obj_set_style_text_align(c.sizes[i], LV_TEXT_ALIGN_RIGHT, 0);
    }

    for (int i = 0; i < K_RETURN; i++)
        if (i != K_BUG || BUG_KEY)
            key(10 + i * (KEY_W + 6), ky, KEY_W, i, tr_id(key_names[i]));
    ui_return_icon(key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, ky, UI_POPUP_RETURN_W, K_RETURN, ""));

    sdcard_ask(SD_LOOK);                /* read afresh each time the page opens */
    sdcard_get(&c.v);
    c.seq = c.v.seq;
    show();
}

void sdcard_ui_closed(void)
{
    c.root = 0;
}

/* what the last job came to, or what is under way */
static void note(char *t, int size, uint32_t *colour)
{
    static const char *const doing[] = {
        "", "Reading the card...", "Saving the settings to " SETTINGS_COPY "...",
        "Loading " SETTINGS_COPY "...", "Speed test: 1 MB to free space and back...",
    };
    const struct sdcard_view *v = &c.v;

    *colour = UI_DIM;
    t[0] = 0;
    if (BUG_KEY && c.bug) {             /* the bug report's, while it was the last asked */
        int r, st = bug_card_state(&r);

        if (st == BUG_BUSY) {
            format(t, size, "%s", tr(STR_SD_BUG_WRITING));
            *colour = UI_AMBER;
        } else if (st == BUG_DONE) {
            format(t, size, tr(STR_SD_BUG_SAVED), SDP_NEW_PATH "\\" SDP_D_BUGS "\\" SDP_BUG_FILE);
            *colour = UI_GREEN;
        } else if (st == BUG_FAILED) {
            format(t, size, tr(STR_SD_BUG_NOT_SAVED), error_name(r));
            *colour = UI_RED;
        }
        return;
    }
    if (v->busy > SD_NONE && v->busy <= SD_SPEED) {
        format(t, size, "%s", doing[v->busy]);
        *colour = UI_AMBER;
        return;
    }
    if (v->result) {
        *colour = UI_RED;
        if (v->result == E_UNUSABLE)
            format(t, size, tr(STR_SD_IS_NOT_A_SETTINGS), SETTINGS_COPY);
        else if (v->done == SD_LOAD && v->result == E_NOFILE)
            format(t, size, tr(STR_SD_NO_YET_SAVE_COPY), SETTINGS_COPY);
        else
            format(t, size, "%s: %s", tr_id(key_names[v->done == SD_SAVE ? K_SAVE : v->done == SD_LOAD ?
                                                K_LOAD : v->done == SD_SPEED ? K_SPEED : K_LOOK]),
                   error_name(v->result));
        return;
    }
    if (v->held) {
        format(t, size, tr(STR_SD_LOADED_SWITCH_OFF_AND), SETTINGS_COPY);
        *colour = UI_AMBER;
    } else if (v->done == SD_SAVE) {
        format(t, size, tr(STR_SD_SETTINGS_SAVED_TO), SETTINGS_COPY);
        *colour = UI_GREEN;
    } else if (v->done == SD_SPEED) {
        format(t, size, tr(STR_SD_SPEED_TEST_DONE_DATA));
        *colour = UI_GREEN;
    } else if (v->looked && !v->open) {
        format(t, size, "Open705 reads only a card with " SDP_OLD_PATH " on it");
    }
}

static void show(void)
{
    const struct sdcard_view *v = &c.v;
    char t[96], u[24];
    uint32_t colour;

    if (!v->looked) {
        set(c.card, UI_DIM, "...");
    } else if (v->open) {
        set(c.card, UI_GREEN, v->info);
    } else {
        set(c.card, UI_RED, v->present ? v->info : tr(STR_SD_NO_CARD));
    }

    if (v->open && v->kb) {
        sd_text_kb(t, sizeof t, v->kb);
        set(c.volume, UI_FG, t);
        sd_text_bytes(t, sizeof t, v->cluster_bytes);
        set(c.cluster, UI_FG, t);
        sd_text_kb(u, sizeof u, v->free_kb);
        if (v->count_error)
            format(t, sizeof t, "%s", error_name(v->count_error));
        else if (v->counted < 100)
            format(t, sizeof t, tr(STR_SD_COUNTING), v->counted);
        else
            format(t, sizeof t, "%s (%d%%)", u, sd_text_percent(v->free_kb, v->kb));
        set(c.free, v->count_error ? UI_RED : v->counted < 100 ? UI_DIM : UI_FG, t);
    } else {
        set(c.volume, UI_DIM, "-");
        set(c.cluster, UI_DIM, "-");
        set(c.free, UI_DIM, "-");
    }

    if (v->done == SD_SPEED && !v->result && v->busy == SD_NONE) {
        sd_text_rate(t, sizeof t, SD_SPEED_KB, v->write_ms);
        set(c.wr, UI_FG, t);
        sd_text_rate(t, sizeof t, SD_SPEED_KB, v->read_ms);
        set(c.rd, UI_FG, t);
    } else if (v->done == SD_SPEED || v->busy == SD_SPEED) {
        set(c.wr, UI_DIM, "-");
        set(c.rd, UI_DIM, "-");
    }

    for (int i = 0; i < SD_FILES; i++) {
        int found = v->open && v->files[i].found;
        uint32_t fg = !found ? UI_FAINT : sd_text_writable(sd_files[i]) ? UI_CYAN : UI_FG;

        if (found)
            sd_text_bytes(t, sizeof t, v->files[i].size);
        lv_obj_set_style_text_color(c.names[i], ui_c(fg), 0);
        set(c.sizes[i], fg, found ? t : "-");
    }

    note(t, sizeof t, &colour);
    set(c.note, colour, t);

    for (int i = 0; i < K_RETURN; i++)
        if ((i != K_LOAD || !c.armed) && (i != K_BUG || BUG_KEY))
            ui_tile_style(c.keys[i], usable(i) ? UI_TILE_NORMAL : UI_TILE_OFF);
}

void sdcard_ui_update(void)
{
    if (!c.root)
        return;
    if (c.armed && lv_tick_get() - c.armed_at > ARM_MS) {
        disarm();
        show();
    }
    sdcard_get(&c.v);
    if (c.v.seq == c.seq && (!BUG_KEY || bug_card_state(0) == c.bug_state))
        return;
    if (BUG_KEY)
        c.bug_state = bug_card_state(0);
    c.seq = c.v.seq;
    show();
}
