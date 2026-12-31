/* MENU > DIGITAL > APPS: see apps_ui.h. The card's work is apps.c's (the
 * remote task); this page asks and shows. */
#include "FreeRTOS.h"
#include "task.h"
#include "apps.h"
#include "apps_ui.h"
#include "dig_ui.h"
#include "lang.h"
#include "lib.h"
#include "menu_nav.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "theme.h"
#include "timeset.h"
#include "utc_clock.h"

#define ROW_X 6
/* a page of the list, two columns; every app the list holds is on one of
 * the PAGES, by the MORE key or MULTI (tools/test_apps_page.py) */
#define COLS  2
#define ROWS  4
#define ROW_W (DIG_UI_KEYS_X - 12)
#define COL_W ((ROW_W - COL_GAP) / COLS)
#define COL_GAP 4
#define ROW_TOP 44
#define ROW_H 42
#define ROW_GAP 3
#define PLACES (ROWS * COLS)
#define LINE_H 19                       /* ui_font_semi_14's */
_Static_assert(2 * LINE_H <= ROW_H, "a row holds its two lines");
#define PAGES 8
_Static_assert(PLACES * PAGES >= APPS_MAX, "an app listed with no place on the pages");

static struct {
    lv_obj_t *root, *head, *row[PLACES], *start_l, *more, *more_l;
    void (*exit)(void);
    int built, state, n, pick, top;
    struct apps_entry list[APPS_MAX];
} u;

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void show(void);
static void on_more(lv_event_t *e);

static void on_row(lv_event_t *e)
{
    int i = u.top + (int)(intptr_t)lv_event_get_user_data(e);

    if (i < u.n && !u.list[i].why)
        u.pick = i;
    else if (i < u.n)
        menu_ui_note(u.list[i].why);
    show();
}

static void on_reload(lv_event_t *e)
{
    (void)e;
    apps_scan();
    u.state = -1;
}

static void on_start(lv_event_t *e)
{
    char t[64];

    (void)e;
    if (u.pick < 0 || u.pick >= u.n || u.list[u.pick].why)
        return;
    if (apps_start(u.list[u.pick].file, radio.hz, radio.mode, P_APPS,
                   utc_clock_unix()))
        return;
    lv_snprintf(t, sizeof t, tr(STR_APPS_STARTING), u.list[u.pick].name);
    lv_label_set_text(u.head, t);
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb, const char *name, lv_obj_t **lbl)
{
    lv_obj_t *k = ui_box(u.root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, h), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    if (name) {
        l = ui_text(k, &ui_font_bold_16, UI_FG, name);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
        if (lbl)
            *lbl = l;
    }
    return k;
}

void apps_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.pick = -1;
    u.state = -1;
    u.head = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(u.head, ROW_X, top + 4);
    lv_obj_set_width(u.head, ROW_W);
    lv_label_set_long_mode(u.head, LV_LABEL_LONG_WRAP);
    for (int i = 0; i < PLACES; i++) {
        lv_obj_t *b = ui_box(root, ROW_X + i / ROWS * (COL_W + COL_GAP),
                             top + ROW_TOP + i % ROWS * (ROW_H + ROW_GAP), COL_W, ROW_H), *l;

        ui_tile_style(b, UI_TILE_NORMAL);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        l = ui_text(b, &ui_font_semi_14, UI_FG, "");
        lv_obj_set_style_text_line_space(l, 0, 0);
        lv_obj_set_size(l, COL_W - 54, 2 * LINE_H);     /* two lines: the name, then the rest */
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 50, 0);      /* the app's picture before it (show) */
        lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
        u.row[i] = l;
    }
    key(top + 4, 50, on_start, tr(STR_APPS_START), &u.start_l);
    key(top + 60, 40, on_reload, tr(STR_APPS_RELOAD), 0);
    u.more = key(top + 106, 40, on_more, "", &u.more_l);
    lv_obj_add_flag(u.more, LV_OBJ_FLAG_HIDDEN);
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, on_return, 0, 0));
    u.built = 1;
    apps_scan();
    apps_ui_update();
}

static void show(void)
{
    char t[96];

    for (int i = 0; i < PLACES; i++) {
        lv_obj_t *box = lv_obj_get_parent(u.row[i]);
        const struct apps_entry *e;

        if (u.top + i >= u.n) {
            lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        e = &u.list[u.top + i];
        lv_obj_remove_flag(box, LV_OBJ_FLAG_HIDDEN);
        menu_ui_app_icon(box, e->file);     /* the picture of the app now on this row */
        lv_obj_invalidate(box);
        if (e->why) {
            char r[64];

            lv_snprintf(r, sizeof r, tr(STR_APPS_REFUSED), e->why);
            lv_snprintf(t, sizeof t, "%s\n%s", e->file, r);
        } else if (e->maker[0]) {       /* not one of ours: who made it, where ours has its size */
            char by[48];

            lv_snprintf(by, sizeof by, tr(STR_APPS_BY), e->maker);
            lv_snprintf(t, sizeof t, "%s\n%s  %s", e->name, e->version, by);
        } else {
            lv_snprintf(t, sizeof t, "%s\n%s  %lu KB%s", e->name, e->version, (unsigned long)(e->size >> 10),
                        e->flags & APP_F_TX ? "  TX" : "");
        }
        lv_label_set_text(u.row[i], t);
        lv_obj_set_style_text_color(u.row[i], ui_c(e->why ? UI_AMBER : u.top + i == u.pick ? UI_CYAN : UI_FG), 0);
    }
    if (u.n > PLACES) {                 /* the MORE key: "> 1/2", the page shown of how many */
        lv_snprintf(t, sizeof t, "> %d/%d", u.top / PLACES + 1, (u.n + PLACES - 1) / PLACES);
        lv_label_set_text(u.more_l, t);
        lv_obj_remove_flag(u.more, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(u.more, LV_OBJ_FLAG_HIDDEN);
    }
    if (u.state == APPS_SCANNING)
        lv_label_set_text(u.head, tr(STR_APPS_READING));
    else if (u.state == APPS_LISTED && !u.n)
        lv_label_set_text(u.head, tr(STR_APPS_NONE));
    else if (u.pick >= 0 && u.list[u.pick].maker[0]) {
        lv_snprintf(t, sizeof t, tr(STR_APPS_MADE_BY), u.list[u.pick].maker);
        lv_label_set_text(u.head, t);
    } else if (u.pick >= 0 && u.list[u.pick].flags & APP_F_TX)
        lv_label_set_text(u.head, tr(STR_APPS_TX));
    else if (u.state == APPS_LISTED)
        lv_label_set_text(u.head, tr(STR_APPS_PICK));
}

/* the page shown: the one with the picked app on it */
static void in_view(void)
{
    u.top = u.pick >= 0 ? u.pick / PLACES * PLACES : 0;
}

/* the MORE key: the next page, after the last the first; its first app that
 * can start picked */
static void on_more(lv_event_t *e)
{
    (void)e;
    u.top = u.top + PLACES < u.n ? u.top + PLACES : 0;
    for (int i = u.top; i < u.n && i < u.top + PLACES; i++)
        if (!u.list[i].why) {
            u.pick = i;
            break;
        }
    show();
}

void apps_ui_dial(int steps)
{
    int i = u.pick;

    if (!u.built || !u.n || !steps)
        return;
    for (int n = steps < 0 ? -steps : steps; n > 0; n--) {
        int k = i + (steps < 0 ? -1 : 1);

        while (k >= 0 && k < u.n && u.list[k].why)
            k += steps < 0 ? -1 : 1;    /* past the refused ones: START cannot take them */
        if (k < 0 || k >= u.n)
            break;
        i = k;
    }
    u.pick = i;
    in_view();
    show();
}

void apps_ui_update(void)
{
    const char *note;
    int state;

    if (!u.built)
        return;
    note = apps_note();
    if (note == apps_ends_remote) {     /* a question: the pick stays for START's yes */
        lv_label_set_text(u.head, tr(STR_APPS_ENDS_REMOTE));
    } else if (note[0]) {
        char t[96];

        lv_snprintf(t, sizeof t, tr(STR_APPS_NOT_STARTED), u.pick >= 0 ? u.list[u.pick].file : "",
                    note);
        menu_ui_note(t);
        apps_scan();                    /* the card may have changed: read it again */
    }
    state = apps_state();
    if (state == u.state && apps_count() == u.n)
        return;
    u.state = state;
    if (state == APPS_LISTED || state == APPS_SCANNING) {       /* the list grows a file at a time */
        u.n = apps_list(u.list, APPS_MAX);
        if (u.pick >= u.n || (u.pick >= 0 && u.list[u.pick].why))
            u.pick = -1;
        for (int i = 0; u.pick < 0 && i < u.n; i++)
            if (!u.list[i].why)
                u.pick = i;             /* the first good one, ready for START */
        if (u.top >= u.n)
            in_view();
    }
    if (state != APPS_STARTING)
        show();
}

void apps_ui_closed(void)
{
    u.built = 0;
    u.root = 0;
}
