/* MENU > DV > DV MEMORY: see dvmem_ui.h */
#include "FreeRTOS.h"
#include "task.h"
#include "cs_ui.h"
#include "cp_tune.h"
#include "dv_cs.h"
#include "dvmem_ui.h"
#include "gps.h"
#include "memory.h"
#include "menu_ui.h"
#include "popup.h"
#include "radio.h"
#include "rpt_file.h"
#include "theme.h"
#include "sd_paths.h"
#include "lang.h"

#define ROWS    6
#define KEYS_X  (LV_HOR_RES - 70)

static struct {
    lv_obj_t *root;
    lv_obj_t *row[ROWS], *name[ROWS], *call[ROWS], *freq[ROWS], *info[ROWS];
    lv_obj_t *page_text, *near_text;
    void (*exit)(void), (*done)(void);
    int first;                          /* the view's first row shown */
    int state;                          /* rpt_file_state() the view was made with */
    int dirty;                          /* draw again */
} d;

/* kept from one opening to the next */
static int sel;                         /* the row picked, in the view */
static int group;                       /* 0 all; else group[group - 1] alone */
static int near;                        /* NEAR: by distance */

/* the view: the list's entries shown, in order */
static uint8_t view[RPT_N], order[RPT_N];
static int view_n;
static uint32_t km[RPT_N];
static uint8_t group_first[RPT_N];      /* each group's first entry */
static int groups_n;

/* "145.500.00", as the main screen shows a frequency */
static void freq_text(char *t, int size, uint32_t hz)
{
    lv_snprintf(t, size, "%lu.%03lu.%02lu", (unsigned long)(hz / 1000000),
                (unsigned long)(hz / 1000 % 1000), (unsigned long)(hz % 1000 / 10));
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

static int has_pos(const struct rpt *list, int n)
{
    for (int i = 0; i < n; i++)
        if (list[i].has_pos)
            return 1;
    return 0;
}

/* the view again, from the list, the group and the order */
static void make_view(void)
{
    int n;
    const struct rpt *list = rpt_file_list(&n);
    const char *g;

    groups_n = 0;
    for (int i = 0; i < n; i++) {
        int seen = 0;

        if (!list[i].group[0])
            continue;
        for (int j = 0; j < groups_n && !seen; j++)
            seen = same(list[group_first[j]].group, list[i].group);
        if (!seen)
            group_first[groups_n++] = (uint8_t)i;
    }
    if (group > groups_n)
        group = 0;
    if (near && !(gps.fix && has_pos(list, n)))
        near = 0;
    if (near) {
        rpt_near(list, n, gps.lat_e6, gps.lon_e6, order, km);
    } else {
        for (int i = 0; i < n; i++)
            order[i] = (uint8_t)i;
    }
    g = group ? list[group_first[group - 1]].group : 0;
    view_n = 0;
    for (int i = 0; i < n; i++)
        if (!g || same(list[order[i]].group, g))
            view[view_n++] = order[i];
    if (sel > view_n - 1)
        sel = view_n - 1;
    if (sel < 0)
        sel = 0;
    d.first = sel / ROWS * ROWS;
    d.dirty = 1;
}

static void pick(int i)
{
    if (i > view_n - 1)
        i = view_n - 1;
    if (i < 0)
        i = 0;
    sel = i;
    d.first = sel / ROWS * ROWS;
    d.dirty = 1;
}

/* the repeater picked: R1/R2 (DV) and the receiver to it */
static void use(void)
{
    int n;
    const struct rpt *list = rpt_file_list(&n);
    const struct rpt *r;
    char t[48], f[16];
    int left;

    if (!d.root || rpt_file_state() != RPT_F_OK || sel < 0 || sel >= view_n || view[sel] >= n)
        return;
    r = &list[view[sel]];
    if (!radio_can_tune(r->hz) || !radio_mode_ok(r->mode, r->hz)) {
        lv_snprintf(t, sizeof t, tr(STR_DVMEM_CAN_T_TUNE), r->name);
        menu_ui_note(t);
        return;
    }
    freq_text(f, sizeof f, r->hz);
    if ((left = cp_tune_leave(r->hz, r->mode)) != 0) {      /* off a code plug channel first: this route wins */
        menu_ui_note(left == -2 ? tr(STR_CP_TRANSMITTING) : tr(STR_CP_PICK_BUSY));
        return;                         /* not off it: nothing of this one saved */
    }
    if (r->mode == RADIO_DV && r->call[0]) {
        cs_save(DV_CS_R1, r->call);
        cs_save(DV_CS_R2, r->gw);
        cs_save(DV_CS_UR, "CQCQCQ  ");
        lv_snprintf(t, sizeof t, tr(STR_DVMEM_R1_DV), r->call, f);
    } else {
        lv_snprintf(t, sizeof t, "%s  %s", f, memory_mode_name(r->mode));
    }
    radio_request(r->hz, r->mode);      /* receive: as MEMORY's */
    menu_ui_note(t);
    if (d.done)
        d.done();
}

static void on_row(lv_event_t *e)
{
    int i = d.first + (int)(intptr_t)lv_event_get_user_data(e);

    if (i >= view_n)
        return;
    if (i == sel)
        use();                          /* a second touch */
    else
        pick(i);
}

static void on_up(lv_event_t *e)
{
    (void)e;
    pick(sel - ROWS);
}

static void on_down(lv_event_t *e)
{
    (void)e;
    pick(sel + ROWS);
}

static void on_use(lv_event_t *e)
{
    (void)e;
    use();
}

static void on_group(lv_event_t *e)
{
    (void)e;
    if (rpt_file_state() != RPT_F_OK) {
        menu_ui_note("GROUP: no RPT.CSV read");
        return;
    }
    if (!groups_n) {
        menu_ui_note("No groups in RPT.CSV");
        return;
    }
    group = (group + 1) % (groups_n + 1);
    sel = 0;
    make_view();
}

static void on_near(lv_event_t *e)
{
    int n;
    const struct rpt *list = rpt_file_list(&n);

    (void)e;
    if (rpt_file_state() != RPT_F_OK) {
        menu_ui_note("NEAR: no RPT.CSV read");
        return;
    }
    if (!near && !gps.fix) {
        menu_ui_note(tr(STR_DVMEM_NEAR_NO_GPS_FIX));
        return;
    }
    if (!near && !has_pos(list, n)) {
        menu_ui_note("NEAR: no LAT,LON in RPT.CSV");
        return;
    }
    near = !near;
    sel = 0;
    make_view();
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (d.exit)
        d.exit();
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb, const lv_font_t *font, const char *name)
{
    lv_obj_t *k = ui_box(d.root, KEYS_X, y, 64, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    if (name)
        lv_obj_center(ui_text(k, font, UI_FG, name));
    return k;
}

void dvmem_ui_build(lv_obj_t *root, int top, void (*exit)(void), void (*done)(void))
{
    int h = LV_VER_RES - 23 - top, rh = (h - 18) / ROWS, w = KEYS_X - 6;
    lv_obj_t *k;

    d.root = root;
    d.exit = exit;
    d.done = done;
    d.state = -1;
    d.dirty = 1;
    view_n = 0;
    for (int r = 0; r < ROWS; r++) {
        lv_obj_t *b = ui_box(root, 0, top + r * rh, w, rh);

        lv_obj_set_style_border_side(b, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, ui_c(UI_EDGE), 0);
        lv_obj_set_style_bg_color(b, ui_c(UI_SELECT), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)r);
        d.row[r] = b;
        d.name[r] = ui_text(b, &ui_font_bold_16, UI_FG, "");
        lv_label_set_long_mode(d.name[r], LV_LABEL_LONG_DOT);     /* 16 characters may not fit */
        lv_obj_align(d.name[r], LV_ALIGN_LEFT_MID, 8, 0);
        d.call[r] = ui_text(b, &ui_font_semi_14, UI_CYAN, "");
        lv_obj_align(d.call[r], LV_ALIGN_LEFT_MID, 150, 0);
        d.freq[r] = ui_text(b, &ui_font_bold_16, UI_FG, "");
        lv_obj_align(d.freq[r], LV_ALIGN_LEFT_MID, 238, 0);
        d.info[r] = ui_text(b, &ui_font_semi_12, UI_DIM, "");
        lv_obj_align(d.info[r], LV_ALIGN_RIGHT_MID, -6, 0);
    }
    d.page_text = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_align(d.page_text, LV_ALIGN_TOP_LEFT, 8, top + ROWS * rh + 2);

    key(top + 2, 30, on_up, &ui_font_bold_18, "\xE2\x96\xB2");
    key(top + 36, 30, on_down, &ui_font_bold_18, "\xE2\x96\xBC");
    key(top + 70, 30, on_use, &ui_font_bold_16, tr(STR_DVMEM_USE));
    key(top + 104, 30, on_group, &ui_font_semi_14, tr(STR_DVMEM_GROUP));
    k = key(top + 138, 30, on_near, &ui_font_semi_14, 0);
    d.near_text = ui_text(k, &ui_font_semi_14, UI_FG, tr(STR_DVMEM_NEAR));
    lv_obj_center(d.near_text);
    ui_return_icon(key(top + 172, UI_POPUP_RETURN_H, on_return, 0, 0));
    rpt_file_request();                 /* the file again: it may have been changed on a PC */
}

/* the rows say why there is no list */
static void explain(const char *what)
{
    for (int r = 0; r < ROWS; r++) {
        lv_obj_set_width(d.name[r], LV_SIZE_CONTENT);
        lv_label_set_text(d.name[r], r ? "" : what);
        lv_obj_set_style_text_color(d.name[r], ui_c(UI_DIM), 0);
        lv_label_set_text(d.call[r], "");
        lv_label_set_text(d.freq[r], "");
        lv_label_set_text(d.info[r], "");
        lv_obj_set_style_bg_opa(d.row[r], LV_OPA_TRANSP, 0);
    }
}

void dvmem_ui_update(void)
{
    int st, n;
    const struct rpt *list;
    const struct rpt_count *c;
    char t[64];

    if (!d.root)
        return;
    st = rpt_file_state();
    if (st != d.state) {
        d.state = st;
        if (st == RPT_F_OK)
            make_view();
        d.dirty = 1;
    }
    if (!d.dirty)
        return;
    d.dirty = 0;
    lv_obj_set_style_text_color(d.near_text, ui_c(near ? UI_CYAN : UI_FG), 0);
    c = rpt_file_count();
    switch (st) {
    case RPT_F_OK:
        break;
    case RPT_F_NOFILE:
        explain("No RPT.CSV on the card");
        {
            char path[40];

            sdp_file_path(SDF_RPT, path, sizeof path);
            lv_snprintf(t, sizeof t, tr(STR_DVMEM_RPT_SEE_CARD_MD), path);
            lv_label_set_text(d.page_text, t);
        }
        return;
    case RPT_F_EMPTY:
        explain("RPT.CSV: no repeaters");
        lv_snprintf(t, sizeof t, tr(STR_DVMEM_LINES_SKIPPED_THE_FIRST), c->bad, c->first_bad);
        lv_label_set_text(d.page_text, c->bad ? t : tr(STR_DVMEM_ONLY_COMMENTS_OR_EMPTY));
        return;
    case RPT_F_BIG:
        explain("RPT.CSV: too big, or not read");
        lv_label_set_text(d.page_text, tr(STR_DVMEM_16_KB_AT_MOST));
        return;
    case RPT_F_NOMEM:
        explain("RPT.CSV: no memory to read it");
        lv_label_set_text(d.page_text, "");
        return;
    case RPT_F_NOCARD:
        explain("No card (or no " SDP_OLD_PATH ")");
        lv_label_set_text(d.page_text, "");
        return;
    default:
        explain("Reading RPT.CSV...");
        lv_label_set_text(d.page_text, "");
        return;
    }
    list = rpt_file_list(&n);
    for (int r = 0; r < ROWS; r++) {
        int i = d.first + r;
        const struct rpt *e;

        if (i >= view_n || view[i] >= n) {
            lv_label_set_text(d.name[r], "");
            lv_label_set_text(d.call[r], "");
            lv_label_set_text(d.freq[r], "");
            lv_label_set_text(d.info[r], "");
            lv_obj_set_style_bg_opa(d.row[r], LV_OPA_TRANSP, 0);
            continue;
        }
        e = &list[view[i]];
        lv_obj_set_width(d.name[r], 138);
        lv_label_set_text(d.name[r], e->name);
        lv_obj_set_style_text_color(d.name[r], ui_c(UI_FG), 0);
        lv_label_set_text(d.call[r], e->mode == RADIO_DV ? e->call : tr(STR_DVMEM_FM));
        freq_text(t, sizeof t, e->hz);
        lv_label_set_text(d.freq[r], t);
        if (near && km[view[i]] != 0xFFFFFFFFu)
            lv_snprintf(t, sizeof t, tr(STR_DVMEM_KM), (unsigned long)km[view[i]]);
        else
            lv_snprintf(t, sizeof t, "%s", near ? "-" : e->group);
        lv_label_set_text(d.info[r], t);
        lv_obj_set_style_bg_opa(d.row[r], i == sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
    lv_snprintf(t, sizeof t, tr(STR_DVMEM_IN_THE_FILE), view_n ? sel + 1 : 0, view_n,
                group ? list[group_first[group - 1]].group : tr(STR_DVMEM_ALL), near ? tr(STR_DVMEM_NEAR_2) : "", n,
                c->bad || c->dropped ? tr(STR_DVMEM_LINES_SKIPPED) : "");
    lv_label_set_text(d.page_text, t);
}

void dvmem_ui_closed(void)
{
    d.root = 0;
}

void dvmem_ui_dial(int steps)
{
    if (d.root && view_n)
        pick(sel + steps);
}

void dvmem_ui_push(void)
{
    use();
}
