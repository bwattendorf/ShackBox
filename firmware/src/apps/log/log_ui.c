/* See log_ui.h. Views on the one logbook: the browse list (newest first), a
 * search view (band, mode, confirmation), a detail view (tap a row), an edit
 * view that corrects a contact field by field, and a delete confirm. The card
 * driver does the card reads and the appends; this draws a snapshot, moves the
 * view, edits the draft and asks the driver to correct or delete. A correction
 * is a new revision and a deletion is a deletion record: the file is never
 * rewritten in place. Receive side only: nothing keys or tunes. */
#include "log_ui.h"

#include <string.h>

#include "entry.h"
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
#define NKEY   5
#define EF_PAGE LOG_VIS                 /* edit fields shown at once (reuse the rows) */

enum { VIEW_LIST, VIEW_SEARCH, VIEW_DETAIL, VIEW_EDIT, VIEW_DELASK, VIEW_EXPORT,
       VIEW_TOOLS, VIEW_IMPSEL, VIEW_IMPORT };

static const char *FMTNAME[] = { "Full ADIF", "POTA", "WWFF", "SOTA", "TQSL" };
#define NFMT ((int)(sizeof FMTNAME / sizeof FMTNAME[0]))

static const struct { int id; const char *name; } BANDS[] = {
    { -1, 0 },
    { 3, "160M" }, { 4, "80M" }, { 5, "60M" }, { 6, "40M" }, { 7, "30M" },
    { 8, "20M" }, { 9, "17M" }, { 10, "15M" }, { 11, "12M" }, { 12, "10M" },
    { 14, "6M" }, { 17, "2M" }, { 18, "1.25M" }, { 19, "70CM" },
};
#define NBANDS ((int)(sizeof BANDS / sizeof BANDS[0]))

static const char *MODES[] = { 0, "CW", "PHONE", "IMAGE", "DATA" };
#define NMODES ((int)(sizeof MODES / sizeof MODES[0]))

static struct {
    void (*exit)(void);
    int view;
    lv_obj_t *head;
    lv_obj_t *row[LOG_VIS];             /* the browse list, and the edit field list */
    lv_obj_t *sv;                        /* search summary */
    lv_obj_t *dv;                        /* contact detail / delete question */
    lv_obj_t *foot;
    lv_obj_t *key[NKEY], *key_lbl[NKEY];
    uint32_t shown_top, shown_total;
    int shown_state, shown_view;
    struct log_filter pend;
    int bandi;
    struct log_row sel;                  /* the contact in detail / delete / edit */
    int want_edit;                       /* waiting for the driver to load the draft */
    int ef_top;                          /* first edit field shown (0 or EF_PAGE/2) */
    int edit_field;                      /* the field a text entry is editing */
    int need_fields;                     /* redraw the edit field list */
    int exp_fmt;                         /* the export format (SBX_LOGJ_EXPORT_*) */
    uint32_t exp_from, exp_to;           /* the export date range (0 = open) */
    int exp_which;                       /* a date entry: 0 from, 1 to */
    int need_export;                     /* redraw the export rows */
    int job;                             /* VIEW_IMPORT job: 0 import, 1 backup, 2 tidy */
} u;

enum { JOB_IMPORT, JOB_BACKUP, JOB_TIDY };

static void set_key(int i, const char *label)
{
    lv_label_set_text(u.key_lbl[i], label);
}

/* show @n keys, right-aligned, and hide the rest */
static void keys_shown(int n)
{
    for (int i = 0; i < NKEY; i++) {
        if (i < n) {
            lv_obj_set_x(u.key[i], LV_HOR_RES - (n - i) * (KEY_W + KEY_GAP) - 6 + KEY_GAP);
            lv_obj_clear_flag(u.key[i], LV_OBJ_FLAG_HIDDEN);
        } else {
            lv_obj_add_flag(u.key[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
}

static void refresh_keys(void)
{
    switch (u.view) {
    case VIEW_LIST:
        keys_shown(5);
        set_key(0, tr_id(STR_LOGBK_OLDER));
        set_key(1, tr_id(STR_LOGBK_NEWER));
        set_key(2, tr_id(STR_LOGBK_FIND));
        set_key(3, tr_id(STR_LOGBK_TOOLS));
        set_key(4, tr_id(STR_LOGBK_EXIT));
        break;
    case VIEW_TOOLS:
        keys_shown(5);
        set_key(0, tr_id(STR_LOGBK_EXPORT));
        set_key(1, tr_id(STR_LOGBK_IMPORT));
        set_key(2, tr_id(STR_LOGBK_BACKUP));
        set_key(3, tr_id(STR_LOGBK_TIDY));
        set_key(4, tr_id(STR_LOGBK_BACK));
        break;
    case VIEW_EXPORT:
        keys_shown(3);
        set_key(0, tr_id(STR_LOGBK_FORMAT));
        set_key(1, tr_id(STR_LOGBK_EXPORT));
        set_key(2, tr_id(STR_LOGBK_BACK));
        break;
    case VIEW_IMPSEL:
        keys_shown(3);
        set_key(0, tr_id(STR_LOGBK_WHOLE));
        set_key(1, tr_id(STR_LOGBK_AWARDS_ONLY));
        set_key(2, tr_id(STR_LOGBK_BACK));
        break;
    case VIEW_IMPORT:
        keys_shown(1);
        set_key(0, tr_id(STR_LOGBK_BACK));
        break;
    case VIEW_SEARCH:
        keys_shown(4);
        set_key(0, tr_id(STR_LOGBK_BAND));
        set_key(1, tr_id(STR_LOGBK_MODE));
        set_key(2, tr_id(STR_LOGBK_CONF));
        set_key(3, tr_id(STR_LOGBK_APPLY));
        break;
    case VIEW_DETAIL:
        keys_shown(4);
        set_key(0, tr_id(STR_LOGBK_CORRECT));
        set_key(1, tr_id(STR_LOGBK_DELETE));
        lv_obj_add_flag(u.key[2], LV_OBJ_FLAG_HIDDEN);
        set_key(3, tr_id(STR_LOGBK_BACK));
        break;
    case VIEW_EDIT:
        keys_shown(4);
        set_key(0, tr_id(STR_LOGBK_SAVE));
        lv_obj_add_flag(u.key[1], LV_OBJ_FLAG_HIDDEN);
        set_key(2, tr_id(STR_QSO_MORE));
        set_key(3, tr_id(STR_LOGBK_BACK));
        break;
    case VIEW_DELASK:
        keys_shown(4);
        set_key(0, tr_id(STR_LOGBK_YES));
        lv_obj_add_flag(u.key[1], LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(u.key[2], LV_OBJ_FLAG_HIDDEN);
        set_key(3, tr_id(STR_LOGBK_NO));
        break;
    default:
        break;
    }
}

static void search_text(char *out, int cap)
{
    const char *band = u.bandi == 0 ? tr_id(STR_LOGBK_ANY) : BANDS[u.bandi].name;
    const char *mode = u.pend.mode_class < 0 ? tr_id(STR_LOGBK_ANY)
                                             : MODES[u.pend.mode_class + 1];
    lv_snprintf(out, cap, "%s: %s   %s: %s   %s: %s",
                tr_id(STR_LOGBK_BAND), band, tr_id(STR_LOGBK_MODE), mode,
                tr_id(STR_LOGBK_UNCONF), u.pend.unconfirmed ? "Y" : "-");
}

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
                     r->conf ? "" : "-", r->conf & 1 ? "card " : "",
                     r->conf & 2 ? "LoTW " : "", r->conf & 4 ? "eQSL" : "");
    if (r->id)
        n += lv_snprintf(out + n, cap - n, "#%lu  rev %lu",
                         (unsigned long)r->id, (unsigned long)r->rev);
    (void)n;
}

/* fill one edit-field row: "Call      K1ABC" */
static void edit_row(int slot)
{
    int f = u.ef_top + slot;
    const struct log_edit_fdesc *fd;
    char val[48], line[80];

    if (f >= LE_N) {
        lv_label_set_text(u.row[slot], "");
        return;
    }
    fd = log_edit_fdesc((enum log_edit_field)f);
    log_edit_get(log_edit_draft(), (enum log_edit_field)f, val, sizeof val);
    lv_snprintf(line, sizeof line, "%-9s %s", tr_id(fd->str_id), val);
    lv_label_set_text(u.row[slot], line);
}

static void fill_edit_fields(void)
{
    for (int i = 0; i < EF_PAGE; i++)
        edit_row(i);
}

/* the export view's three rows: format, from-date, to-date */
static void fill_export_rows(void)
{
    char line[48];

    lv_snprintf(line, sizeof line, "%s: %s", tr_id(STR_LOGBK_FORMAT), FMTNAME[u.exp_fmt]);
    lv_label_set_text(u.row[0], line);
    if (u.exp_from)
        lv_snprintf(line, sizeof line, "%s: %08lu", tr_id(STR_LOGBK_FROM), (unsigned long)u.exp_from);
    else
        lv_snprintf(line, sizeof line, "%s: %s", tr_id(STR_LOGBK_FROM), tr_id(STR_LOGBK_ANY));
    lv_label_set_text(u.row[1], line);
    if (u.exp_to)
        lv_snprintf(line, sizeof line, "%s: %08lu", tr_id(STR_LOGBK_TO), (unsigned long)u.exp_to);
    else
        lv_snprintf(line, sizeof line, "%s: %s", tr_id(STR_LOGBK_TO), tr_id(STR_LOGBK_ANY));
    lv_label_set_text(u.row[2], line);
    for (int i = 3; i < LOG_VIS; i++)
        lv_label_set_text(u.row[i], "");
}

static void show_view(void)
{
    char t[160];
    int list = u.view == VIEW_LIST;
    int rows_on = list || u.view == VIEW_EDIT || u.view == VIEW_EXPORT;

    if (list)
        lv_obj_clear_flag(u.head, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(u.head, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < LOG_VIS; i++) {
        if (rows_on)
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
    if (u.view == VIEW_DETAIL || u.view == VIEW_DELASK || u.view == VIEW_IMPORT) {
        lv_obj_clear_flag(u.dv, LV_OBJ_FLAG_HIDDEN);
        if (u.view == VIEW_DETAIL) {
            detail_text(&u.sel, t, sizeof t);
            lv_label_set_text(u.dv, t);
            lv_label_set_text(u.foot, "");
        } else if (u.view == VIEW_DELASK) {
            lv_snprintf(t, sizeof t, "%s\n%s", tr_id(STR_LOGBK_DEL_ASK), u.sel.call);
            lv_label_set_text(u.dv, t);
            lv_label_set_text(u.foot, "");
        } else {                            /* VIEW_IMPORT: a card job's progress */
            lv_label_set_text(u.dv, tr_id(u.job == JOB_BACKUP ? STR_LOGBK_BACKING_UP :
                                          u.job == JOB_TIDY ? STR_LOGBK_TIDYING :
                                          STR_LOGBK_IMPORTING));
            lv_label_set_text(u.foot, "");
        }
    } else {
        lv_obj_add_flag(u.dv, LV_OBJ_FLAG_HIDDEN);
    }
    if (u.view == VIEW_TOOLS)
        lv_label_set_text(u.foot, tr_id(STR_LOGBK_TOOLS));
    if (u.view == VIEW_IMPSEL)
        lv_label_set_text(u.foot, tr_id(STR_LOGBK_IMPORT));
    if (u.view == VIEW_EDIT) {
        fill_edit_fields();
        lv_label_set_text(u.foot, tr_id(STR_LOGBK_LOOK));
    }
    if (u.view == VIEW_EXPORT) {
        fill_export_rows();
        lv_label_set_text(u.foot, "");
    }
    refresh_keys();
}

/* a date entry for the export range finished */
static void export_date_done(const char *text)
{
    uint32_t v = 0;

    if (text)
        for (const char *p = text; *p >= '0' && *p <= '9'; p++)
            v = v * 10u + (uint32_t)(*p - '0');
    if (u.exp_which == 0)
        u.exp_from = v;                  /* 0 (empty) means open */
    else
        u.exp_to = v;
    u.need_export = 1;
}

/* a text entry finished: apply it to the field and redraw */
static void edit_done(const char *text)
{
    if (text)
        log_edit_set(log_edit_draft(), (enum log_edit_field)u.edit_field, text);
    u.need_fields = 1;                   /* redraw on the next update (gui task) */
}

static void open_field(int f)
{
    const struct log_edit_fdesc *fd = log_edit_fdesc((enum log_edit_field)f);
    char cur[48];

    if (!fd)
        return;
    u.edit_field = f;
    log_edit_get(log_edit_draft(), (enum log_edit_field)f, cur, sizeof cur);
    ui_entry_open(tr_id(fd->str_id),
                  fd->kind == LE_KIND_DIGITS ? UI_ENTRY_DIGITS : UI_ENTRY_CALL,
                  cur, fd->max, edit_done);
}

static void on_row(lv_event_t *e)
{
    struct log_snap s;
    int i = (int)(intptr_t)lv_event_get_user_data(e);

    if (u.view == VIEW_EDIT) {
        if (u.ef_top + i < LE_N)
            open_field(u.ef_top + i);
        return;
    }
    if (u.view == VIEW_EXPORT) {
        char cur[12];
        if (i != 1 && i != 2)                            /* only the two date rows */
            return;
        u.exp_which = i - 1;
        lv_snprintf(cur, sizeof cur, "%08lu",
                    (unsigned long)(i == 1 ? u.exp_from : u.exp_to));
        ui_entry_open(tr_id(i == 1 ? STR_LOGBK_FROM : STR_LOGBK_TO),
                      UI_ENTRY_DIGITS, (i == 1 ? u.exp_from : u.exp_to) ? cur : "",
                      8, export_date_done);
        return;
    }
    if (u.view != VIEW_LIST)
        return;
    log_snap_get(&s);
    if (s.state != LGB_READY || (uint32_t)i >= s.n)
        return;
    u.sel = s.page[i];
    u.view = VIEW_DETAIL;
    show_view();
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    switch (u.view) {
    case VIEW_LIST:
        if (k == 0) log_scroll(LOG_VIS - 1);
        else if (k == 1) log_scroll(-(LOG_VIS - 1));
        else if (k == 2) {                               /* FIND */
            log_filter_get(&u.pend);
            u.bandi = 0;
            for (int i = 0; i < NBANDS; i++)
                if (BANDS[i].id == u.pend.band) { u.bandi = i; break; }
            u.view = VIEW_SEARCH;
            show_view();
        } else if (k == 3) {                             /* TOOLS */
            u.view = VIEW_TOOLS;
            show_view();
        } else if (k == 4) u.exit();
        break;
    case VIEW_TOOLS:
        if (k == 0) { u.view = VIEW_EXPORT; show_view(); }        /* EXPORT */
        else if (k == 1) { u.view = VIEW_IMPSEL; show_view(); }   /* IMPORT: pick which */
        else if (k == 2) {                                        /* BACKUP */
            u.job = JOB_BACKUP;
            if (log_backup_begin() == 0)
                u.view = VIEW_IMPORT;
            show_view();
        } else if (k == 3) {                                      /* TIDY */
            u.job = JOB_TIDY;
            if (log_tidy_begin() == 0)
                u.view = VIEW_IMPORT;
            show_view();
        } else if (k == 4) { u.view = VIEW_LIST; show_view(); }   /* BACK */
        break;
    case VIEW_IMPSEL:
        u.job = JOB_IMPORT;
        if (k == 0) {                                             /* WHOLE LOG */
            if (log_import_begin() == 0)
                u.view = VIEW_IMPORT;
            show_view();
        } else if (k == 1) {                                      /* AWARDS ONLY */
            if (log_import_awards_begin() == 0)
                u.view = VIEW_IMPORT;
            show_view();
        } else if (k == 2) { u.view = VIEW_TOOLS; show_view(); }  /* BACK */
        break;
    case VIEW_IMPORT:
        if (k == 0) { u.view = VIEW_LIST; show_view(); }          /* BACK */
        break;
    case VIEW_EXPORT:
        if (k == 0) {                                    /* FORMAT cycle */
            u.exp_fmt = (u.exp_fmt + 1) % NFMT;
            fill_export_rows();
        } else if (k == 1) {                             /* EXPORT now */
            if (log_export_begin(u.exp_fmt, u.exp_from, u.exp_to) == 0)
                lv_label_set_text(u.foot, tr_id(STR_LOGBK_EXPORTING));
            else
                lv_label_set_text(u.foot, tr_id(STR_LOGBK_EXP_FAIL));
        } else if (k == 2) {                             /* BACK */
            u.view = VIEW_LIST;
            show_view();
        }
        break;
    case VIEW_SEARCH:
        if (k == 0) { u.bandi = (u.bandi + 1) % NBANDS; u.pend.band = BANDS[u.bandi].id; show_view(); }
        else if (k == 1) { u.pend.mode_class = u.pend.mode_class + 1 >= NMODES - 1 ? -1 : u.pend.mode_class + 1; show_view(); }
        else if (k == 2) { u.pend.unconfirmed = !u.pend.unconfirmed; show_view(); }
        else if (k == 3) { log_search_set(&u.pend); u.view = VIEW_LIST; show_view(); }
        break;
    case VIEW_DETAIL:
        if (k == 0) {                                    /* CORRECT */
            if (log_correct_begin(u.sel.id) == 0)
                u.want_edit = 1;                         /* wait for the draft (update) */
        } else if (k == 1) {                             /* DELETE */
            u.view = VIEW_DELASK;
            show_view();
        } else if (k == 3) {
            u.view = VIEW_LIST;
            show_view();
        }
        break;
    case VIEW_EDIT:
        if (k == 0) {                                    /* SAVE */
            if (log_correct_commit() != 0)
                lv_label_set_text(u.foot, tr_id(STR_LOGBK_WRERR));
            /* the update loop watches for LGE_DONE, then returns to the list */
        } else if (k == 2) {                             /* MORE: page the fields */
            u.ef_top = u.ef_top ? 0 : EF_PAGE / 2;
            if (u.ef_top + EF_PAGE > LE_N && LE_N > EF_PAGE)
                u.ef_top = LE_N - EF_PAGE;
            fill_edit_fields();
        } else if (k == 3) {                             /* BACK: drop the edit */
            log_edit_clear();
            u.view = VIEW_DETAIL;
            show_view();
        }
        break;
    case VIEW_DELASK:
        if (k == 0) {                                    /* YES */
            log_delete(u.sel.id, u.sel.rev);
            /* the update loop watches for LGE_DONE */
        } else if (k == 3) {                             /* NO */
            u.view = VIEW_DETAIL;
            show_view();
        }
        break;
    default:
        break;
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

    u.head = ui_text(root, &ui_font_semi_14, UI_FG, "DATE      TIME  CALL        FREQ     MODE");
    lv_obj_set_pos(u.head, LEFT, y);
    y += ROW_H + 2;
    for (int i = 0; i < LOG_VIS; i++) {
        u.row[i] = ui_text(root, &ui_font_semi_14, UI_FG, "");
        lv_obj_set_pos(u.row[i], LEFT, y + i * ROW_H);
        lv_obj_set_size(u.row[i], LV_HOR_RES - 2 * LEFT, ROW_H);
        lv_obj_add_flag(u.row[i], LV_OBJ_FLAG_CLICKABLE);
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
}

static void row_text(const struct log_row *r, char *out, int cap)
{
    char marks[4];
    int m = 0;

    if (r->conf & 1) marks[m++] = 'Q';
    if (r->conf & 2) marks[m++] = 'L';
    if (r->conf & 4) marks[m++] = 'E';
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
    int st;

    /* a correction's draft just loaded: open the edit view */
    if (u.want_edit) {
        st = log_edit_status();
        if (st == LGE_READY) {
            u.want_edit = 0;
            u.ef_top = 0;
            u.view = VIEW_EDIT;
            u.shown_view = -1;          /* force the frame redraw below */
        } else if (st == LGE_FAIL) {
            u.want_edit = 0;
        }
    }
    /* a correction or deletion finished: back to the list (it re-reads) */
    if (u.view == VIEW_EDIT || u.view == VIEW_DELASK) {
        st = log_edit_status();
        if (st == LGE_DONE) {
            log_edit_clear();
            u.view = VIEW_LIST;
            u.shown_view = -1;
        } else if (st == LGE_FAIL && u.view == VIEW_EDIT) {
            lv_label_set_text(u.foot, tr_id(STR_LOGBK_WRERR));
        }
    }
    /* an export finished: show how many contacts it wrote, or that it failed */
    if (u.view == VIEW_EXPORT) {
        st = log_edit_status();
        if (st == LGE_DONE) {
            log_edit_clear();
            lv_snprintf(t, sizeof t, "%s: %lu", tr_id(STR_LOGBK_EXPORTED),
                        (unsigned long)log_export_count());
            lv_label_set_text(u.foot, t);
        } else if (st == LGE_FAIL) {
            log_edit_clear();
            lv_label_set_text(u.foot, tr_id(STR_LOGBK_EXP_FAIL));
        }
    }
    /* a card job finished: import counts, backup/tidy done, or a failure */
    if (u.view == VIEW_IMPORT) {
        st = log_edit_status();
        if (st == LGE_DONE) {
            log_edit_clear();
            if (u.job == JOB_BACKUP) {
                lv_label_set_text(u.dv, tr_id(STR_LOGBK_BACKED_UP));
            } else if (u.job == JOB_TIDY) {
                lv_snprintf(t, sizeof t, "%s %lu", tr_id(STR_LOGBK_TIDIED),
                            (unsigned long)log_tidy_kept());
                lv_label_set_text(u.dv, t);
            } else {
                int n = lv_snprintf(t, sizeof t, "%s %lu, %lu %s, %lu %s",
                                    tr_id(STR_LOGBK_ADDED), (unsigned long)log_import_count(),
                                    (unsigned long)log_import_skipped(), tr_id(STR_LOGBK_SKIPPED),
                                    (unsigned long)log_import_bad(), tr_id(STR_LOGBK_BADREC));
                if (log_import_unchecked())     /* the dedup set filled: warn */
                    lv_snprintf(t + n, sizeof t - n, "\n%lu %s",
                                (unsigned long)log_import_unchecked(),
                                tr_id(STR_LOGBK_NOTCHK));
                lv_label_set_text(u.dv, t);
            }
        } else if (st == LGE_FAIL) {
            log_edit_clear();
            lv_label_set_text(u.dv, tr_id(u.job == JOB_IMPORT ? STR_LOGBK_IMP_FAIL :
                                          STR_LOGBK_JOB_FAIL));
        }
    }

    if (u.view != u.shown_view) {
        show_view();
        u.shown_view = u.view;
        u.shown_state = -1;
    }
    if (u.view == VIEW_EDIT && u.need_fields) {
        u.need_fields = 0;
        fill_edit_fields();
    }
    if (u.view == VIEW_EXPORT && u.need_export) {
        u.need_export = 0;
        fill_export_rows();
    }
    if (u.view != VIEW_LIST)
        return;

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
    case LGB_READING: lv_label_set_text(u.foot, tr_id(STR_LOGBK_READING)); break;
    case LGB_NOLOG:   lv_label_set_text(u.foot, tr_id(STR_LOGBK_EMPTY)); break;
    case LGB_NOMEM:   lv_label_set_text(u.foot, tr_id(STR_LOGBK_NOMEM)); break;
    case LGB_ERROR:   lv_label_set_text(u.foot, s.err); break;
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
    default: lv_label_set_text(u.foot, ""); break;
    }
    u.shown_state = s.state;
    u.shown_top = s.top;
    u.shown_total = s.total;
}

void log_ui_closed(void)
{
    log_edit_clear();
    log_leaving();
}

void log_ui_main(int steps)
{
    if (u.view == VIEW_LIST && steps)
        log_scroll(steps);
}

int log_ui_back(void)
{
    if (u.view == VIEW_EDIT) { log_edit_clear(); u.view = VIEW_DETAIL; show_view(); return 1; }
    if (u.view != VIEW_LIST) { u.view = VIEW_LIST; show_view(); return 1; }
    return 0;
}
