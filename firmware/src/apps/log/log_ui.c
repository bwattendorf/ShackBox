/* See log_ui.h. Three views on the one logbook: the browse list (newest
 * first), a search view that sets a filter (band, mode, confirmation), and a
 * detail view that shows one contact (tap a row). The card driver does the
 * card reads; this only draws a snapshot, moves the view and hands the driver
 * a filter. Call/date/park/summit search and "not sent" are in the engine
 * (log_search) but need the keyboard or the clock to drive, so they wait for
 * the entry card. Correcting and deleting a contact write the log, which a
 * card app does through the kit (no write call yet), so the detail view is
 * look-only for now. Receive side only: nothing keys or tunes. */
#include "log_ui.h"

#include <string.h>

#include "lang.h"
#include "log_card.h"
#include "popup.h"
#include "str_id.h"
#include "theme.h"

#define LEFT   8
#define ROW_H  20
#define KEY_W  70
#define KEY_H  UI_POPUP_RETURN_H
#define KEY_GAP 4
#define NKEY   4

enum { VIEW_LIST, VIEW_SEARCH, VIEW_DETAIL };

/* the bands offered in the search view: a band id (index into the ADIF band
 * table, as sbx_logj_band_id gives) and its plain name. -1 is "any". */
static const struct { int id; const char *name; } BANDS[] = {
    { -1, 0 },                          /* name = Any (from the string table) */
    { 3, "160M" }, { 4, "80M" }, { 5, "60M" }, { 6, "40M" }, { 7, "30M" },
    { 8, "20M" }, { 9, "17M" }, { 10, "15M" }, { 11, "12M" }, { 12, "10M" },
    { 14, "6M" }, { 17, "2M" }, { 18, "1.25M" }, { 19, "70CM" },
};
#define NBANDS ((int)(sizeof BANDS / sizeof BANDS[0]))

static const char *MODES[] = { 0, "CW", "PHONE", "IMAGE", "DATA" };  /* [0] = Any */
#define NMODES ((int)(sizeof MODES / sizeof MODES[0]))

static struct {
    void (*exit)(void);
    int view;
    lv_obj_t *head;                     /* the column header (list) */
    lv_obj_t *row[LOG_VIS];
    lv_obj_t *sv;                        /* the filter summary (search) */
    lv_obj_t *dv;                        /* the contact detail (detail) */
    lv_obj_t *foot;                     /* the state / position / hint line */
    lv_obj_t *key[NKEY], *key_lbl[NKEY];
    uint32_t shown_top, shown_total;
    int shown_state, shown_view;
    struct log_filter pend;              /* the filter being edited in search */
    int bandi;                           /* index into BANDS of pend.band */
    struct log_row sel;                  /* the contact shown in the detail view */
} u;

static void set_key(int i, const char *label)
{
    lv_label_set_text(u.key_lbl[i], label);
}

static void refresh_keys(void)
{
    for (int i = 0; i < NKEY; i++)
        lv_obj_clear_flag(u.key[i], LV_OBJ_FLAG_HIDDEN);
    if (u.view == VIEW_LIST) {
        set_key(0, tr_id(STR_LOGBK_OLDER));
        set_key(1, tr_id(STR_LOGBK_NEWER));
        set_key(2, tr_id(STR_LOGBK_FIND));
        set_key(3, tr_id(STR_LOGBK_EXIT));
    } else if (u.view == VIEW_SEARCH) {
        set_key(0, tr_id(STR_LOGBK_BAND));
        set_key(1, tr_id(STR_LOGBK_MODE));
        set_key(2, tr_id(STR_LOGBK_CONF));
        set_key(3, tr_id(STR_LOGBK_APPLY));
    } else {                             /* detail: only BACK */
        for (int i = 0; i < 3; i++)
            lv_obj_add_flag(u.key[i], LV_OBJ_FLAG_HIDDEN);
        set_key(3, tr_id(STR_LOGBK_BACK));
    }
}

/* the search summary line: "BAND: 20M   MODE: CW   not confirmed: Y" */
static void search_text(char *out, int cap)
{
    const char *band = u.bandi == 0 ? tr_id(STR_LOGBK_ANY) : BANDS[u.bandi].name;
    const char *mode = u.pend.mode_class < 0 ? tr_id(STR_LOGBK_ANY)
                                             : MODES[u.pend.mode_class + 1];
    lv_snprintf(out, cap, "%s: %s   %s: %s   %s: %s",
                tr_id(STR_LOGBK_BAND), band,
                tr_id(STR_LOGBK_MODE), mode,
                tr_id(STR_LOGBK_UNCONF), u.pend.unconfirmed ? "Y" : "-");
}

/* the detail view: one contact, a line per field */
static void detail_text(const struct log_row *r, char *out, int cap)
{
    int n = 0;

    n += lv_snprintf(out + n, cap - n, "%s\n", r->call);
    n += lv_snprintf(out + n, cap - n, "%04lu-%02lu-%02lu  %02lu:%02lu:%02lu UTC\n",
                     (unsigned long)(r->date / 10000), (unsigned long)(r->date / 100 % 100),
                     (unsigned long)(r->date % 100), (unsigned long)(r->time / 10000),
                     (unsigned long)(r->time / 100 % 100), (unsigned long)(r->time % 100));
    if (r->freq_hz)
        n += lv_snprintf(out + n, cap - n, "%lu.%06lu MHz   %s\n",
                         (unsigned long)(r->freq_hz / 1000000u),
                         (unsigned long)(r->freq_hz % 1000000u), r->mode);
    else
        n += lv_snprintf(out + n, cap - n, "%s\n", r->mode);
    n += lv_snprintf(out + n, cap - n, "%s: %s%s%s%s\n", tr_id(STR_LOGBK_CONF),
                     r->conf ? "" : "-",
                     r->conf & 1 ? "card " : "", r->conf & 2 ? "LoTW " : "",
                     r->conf & 4 ? "eQSL" : "");
    if (r->id)
        n += lv_snprintf(out + n, cap - n, "#%lu  rev %lu",
                         (unsigned long)r->id, (unsigned long)r->rev);
    (void)n;
}

static void show_view(void)
{
    char t[160];
    int list = u.view == VIEW_LIST;

    if (list)
        lv_obj_clear_flag(u.head, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(u.head, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < LOG_VIS; i++) {
        if (list)
            lv_obj_clear_flag(u.row[i], LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(u.row[i], LV_OBJ_FLAG_HIDDEN);
    }
    if (u.view == VIEW_SEARCH) {
        lv_obj_clear_flag(u.sv, LV_OBJ_FLAG_HIDDEN);
        search_text(t, sizeof t);
        lv_label_set_text(u.sv, t);
        lv_label_set_text(u.foot, tr_id(STR_LOGBK_SEARCH));
    } else {
        lv_obj_add_flag(u.sv, LV_OBJ_FLAG_HIDDEN);
    }
    if (u.view == VIEW_DETAIL) {
        lv_obj_clear_flag(u.dv, LV_OBJ_FLAG_HIDDEN);
        detail_text(&u.sel, t, sizeof t);
        lv_label_set_text(u.dv, t);
        lv_label_set_text(u.foot, tr_id(STR_LOGBK_LOOK));
    } else {
        lv_obj_add_flag(u.dv, LV_OBJ_FLAG_HIDDEN);
    }
    refresh_keys();
}

static void on_row(lv_event_t *e)
{
    struct log_snap s;
    int i = (int)(intptr_t)lv_event_get_user_data(e);

    if (u.view != VIEW_LIST)
        return;
    log_snap_get(&s);
    if (s.state != LGB_READY || (uint32_t)i >= s.n)
        return;
    u.sel = s.page[i];                   /* a copy: immune to a later re-read */
    u.view = VIEW_DETAIL;
    show_view();
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (u.view == VIEW_LIST) {
        switch (k) {
        case 0: log_scroll(LOG_VIS - 1); break;         /* OLDER */
        case 1: log_scroll(-(LOG_VIS - 1)); break;      /* NEWER */
        case 2:                                          /* FIND */
            log_filter_get(&u.pend);
            u.bandi = 0;
            for (int i = 0; i < NBANDS; i++)
                if (BANDS[i].id == u.pend.band) { u.bandi = i; break; }
            u.view = VIEW_SEARCH;
            show_view();
            break;
        case 3: u.exit(); break;                         /* EXIT */
        default: break;
        }
        return;
    }
    if (u.view == VIEW_DETAIL) {
        if (k == 3) {                                    /* BACK */
            u.view = VIEW_LIST;
            show_view();
        }
        return;
    }
    switch (k) {                                         /* search view */
    case 0:                                              /* BAND cycle */
        u.bandi = (u.bandi + 1) % NBANDS;
        u.pend.band = BANDS[u.bandi].id;
        show_view();
        break;
    case 1:                                              /* MODE cycle */
        u.pend.mode_class = u.pend.mode_class + 1 >= NMODES - 1 ? -1
                                                               : u.pend.mode_class + 1;
        show_view();
        break;
    case 2:                                              /* CONF toggle */
        u.pend.unconfirmed = !u.pend.unconfirmed;
        show_view();
        break;
    case 3:                                              /* APPLY */
        log_search_set(&u.pend);
        u.view = VIEW_LIST;
        show_view();
        break;
    default: break;
    }
}

static lv_obj_t *key(lv_obj_t *root, int i, int x)
{
    lv_obj_t *box = ui_box(root, x, UI_PAGE_RETURN_Y, KEY_W, KEY_H);

    ui_tile_style(box, UI_TILE_NORMAL);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    u.key_lbl[i] = ui_text(box, &ui_font_semi_14, UI_FG, "");
    lv_obj_center(u.key_lbl[i]);
    return box;
}

void log_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    int y = top + 4;

    memset(&u, 0, sizeof u);
    u.exit = exit;
    u.view = VIEW_LIST;
    u.shown_state = -1;
    u.shown_view = -1;
    log_filter_all(&u.pend);
    u.bandi = 0;

    u.head = ui_text(root, &ui_font_semi_14, UI_FG, "DATE      TIME  CALL        FREQ     MODE");
    lv_obj_set_pos(u.head, LEFT, y);
    y += ROW_H + 2;
    for (int i = 0; i < LOG_VIS; i++) {
        u.row[i] = ui_text(root, &ui_font_semi_14, UI_FG, "");
        lv_obj_set_pos(u.row[i], LEFT, y + i * ROW_H);
        lv_obj_set_size(u.row[i], LV_HOR_RES - 2 * LEFT, ROW_H);
        lv_obj_add_flag(u.row[i], LV_OBJ_FLAG_CLICKABLE);   /* tap to see the contact */
        lv_obj_add_event_cb(u.row[i], on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    u.sv = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(u.sv, LEFT, top + 4);
    lv_obj_add_flag(u.sv, LV_OBJ_FLAG_HIDDEN);

    u.dv = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(u.dv, LEFT, top + 4);
    lv_obj_add_flag(u.dv, LV_OBJ_FLAG_HIDDEN);

    u.foot = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(u.foot, LEFT, UI_PAGE_RETURN_Y + 4);

    for (int i = 0; i < NKEY; i++)
        u.key[i] = key(root, i, LV_HOR_RES - (NKEY - i) * (KEY_W + KEY_GAP) - 6 + KEY_GAP);
    refresh_keys();
    /* log_start() runs from the app's card_ready (the remote task) */
}

/* a contact into one list line: "26-12-20 1210 K2BBB     7.074  FT8  L" */
static void row_text(const struct log_row *r, char *out, int cap)
{
    char marks[4];
    int m = 0;

    if (r->conf & 1)
        marks[m++] = 'Q';               /* a card */
    if (r->conf & 2)
        marks[m++] = 'L';               /* LoTW */
    if (r->conf & 4)
        marks[m++] = 'E';               /* eQSL */
    marks[m] = 0;

    if (r->freq_hz)
        lv_snprintf(out, cap, "%02lu-%02lu-%02lu %02lu%02lu %-10s %lu.%03lu %-4s %s",
                    (unsigned long)(r->date / 10000 % 100), (unsigned long)(r->date / 100 % 100),
                    (unsigned long)(r->date % 100), (unsigned long)(r->time / 10000),
                    (unsigned long)(r->time / 100 % 100), r->call,
                    (unsigned long)(r->freq_hz / 1000000u), (unsigned long)(r->freq_hz / 1000u % 1000u),
                    r->mode, marks);
    else
        lv_snprintf(out, cap, "%02lu-%02lu-%02lu %02lu%02lu %-10s %-8s %-4s %s",
                    (unsigned long)(r->date / 10000 % 100), (unsigned long)(r->date / 100 % 100),
                    (unsigned long)(r->date % 100), (unsigned long)(r->time / 10000),
                    (unsigned long)(r->time / 100 % 100), r->call, "", r->mode, marks);
}

void log_ui_update(void)
{
    struct log_snap s;
    char t[96];

    if (u.view != u.shown_view) {       /* view just switched: redraw frame */
        show_view();
        u.shown_view = u.view;
        u.shown_state = -1;             /* force the list/foot redraw below */
    }
    if (u.view != VIEW_LIST)
        return;                          /* search/detail draw from keys, not snap */

    log_snap_get(&s);
    if (s.state == u.shown_state && s.top == u.shown_top && s.total == u.shown_total &&
        s.state != LGB_READY)
        return;

    for (int i = 0; i < LOG_VIS; i++) {
        if (s.state == LGB_READY && (uint32_t)i < s.n) {
            row_text(&s.page[i], t, sizeof t);
            lv_label_set_text(u.row[i], t);
        } else {
            lv_label_set_text(u.row[i], "");
        }
    }

    switch (s.state) {
    case LGB_READING:
        lv_label_set_text(u.foot, tr_id(STR_LOGBK_READING));
        break;
    case LGB_NOLOG:
        lv_label_set_text(u.foot, tr_id(STR_LOGBK_EMPTY));
        break;
    case LGB_NOMEM:
        lv_label_set_text(u.foot, tr_id(STR_LOGBK_NOMEM));
        break;
    case LGB_ERROR:
        lv_label_set_text(u.foot, s.err);
        break;
    case LGB_READY:
        if (!s.total)
            lv_label_set_text(u.foot, log_filter_on() ? tr_id(STR_LOGBK_SEARCH)
                                                      : tr_id(STR_LOGBK_EMPTY));
        else {
            lv_snprintf(t, sizeof t, "%lu-%lu / %lu%s%s", (unsigned long)(s.top + 1),
                        (unsigned long)(s.top + s.n), (unsigned long)s.total,
                        s.truncated ? " +" : "",
                        log_filter_on() ? tr_id(STR_LOGBK_FILTER) : "");
            lv_label_set_text(u.foot, t);
        }
        break;
    default:
        lv_label_set_text(u.foot, "");
        break;
    }
    u.shown_state = s.state;
    u.shown_top = s.top;
    u.shown_total = s.total;
}

void log_ui_closed(void)
{
    log_leaving();
}

void log_ui_main(int steps)
{
    if (u.view == VIEW_LIST && steps)
        log_scroll(steps);              /* a detent a contact */
}

int log_ui_back(void)
{
    if (u.view != VIEW_LIST) {          /* leave the sub-view, not the app */
        u.view = VIEW_LIST;
        show_view();
        return 1;
    }
    return 0;                           /* no sub-view: EXIT leaves the app */
}
