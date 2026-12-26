/* AWARDS.BIN's page: the award progress the card task worked out from the
 * radio's own log, and a key to write an ADIF export of the new contacts.
 * Receive side only: it reads the log and shows numbers; nothing is sent
 * and nothing keys the radio. */
#include "awards_ui.h"

#include "awards_work.h"
#include "lang.h"
#include "popup.h"
#include "str_id.h"
#include "theme.h"

#define LEFT 8
#define ROW_H 22
#define KEY_W 66
#define KEY_H UI_POPUP_RETURN_H
#define KEY_GAP 4
#define NEED_ROWS 6                     /* "still needed" items shown at once */

enum { V_SUMMARY, V_DETAIL, V_SYNC };

/* the award rows, in the order shown. `lib` is the library's award id. */
static const struct aw_row {
    uint16_t name;
    uint32_t lib;
    uint8_t by_slot;                    /* 1: the mode slot changes the count (DXCC, WAS) */
    uint8_t vucc;                       /* 1: count grids across the band slots */
    uint8_t dxcc;                       /* 1: show current/deleted, has a "needed" list */
} ROWS[] = {
    { STR_AWARD_DXCC, SBX_AWARD_DXCC, 1, 0, 1 },
    { STR_AWARD_WAS, SBX_AWARD_WAS, 1, 0, 0 },
    { STR_AWARD_VUCC, SBX_AWARD_VUCC, 0, 1, 0 },
    { STR_AWARD_POTA, SBX_AWARD_POTA_HUNTER, 0, 0, 0 },
    { STR_AWARD_POTA_ACT, SBX_AWARD_POTA_ACTIVATOR, 0, 0, 0 },
    { STR_AWARD_SOTA, SBX_AWARD_SOTA_CHASER, 0, 0, 0 },
    { STR_AWARD_SOTA_ACT, SBX_AWARD_SOTA_ACTIVATOR, 0, 0, 0 },
};
#define N_ROWS ((int)(sizeof ROWS / sizeof ROWS[0]))

static const uint32_t SLOTS[] = { SBX_SLOT_MIXED, SBX_SLOT_CW, SBX_SLOT_PHONE, SBX_SLOT_DATA };
static const uint16_t SLOT_NAME[] = { STR_AWARD_MIXED, STR_AWARD_CW, STR_AWARD_PHONE, STR_AWARD_DATA };
#define N_SLOTS 4

static struct {
    void (*exit)(void);
    int view;
    int sel;                            /* the picked award row */
    int confirmed;                      /* show confirmed, not worked */
    int slot;                           /* 0..N_SLOTS-1 */
    int need_at;                        /* first "needed" item shown */
    lv_obj_t *head;                     /* the footer/state line */
    lv_obj_t *note;                     /* a second line (table, source) */
    lv_obj_t *rows[8];                  /* the summary rows (N_ROWS) */
    lv_obj_t *detail[10];               /* the detail lines */
    lv_obj_t *key[4], *key_lbl[4];      /* the four action keys */
} u;

/* vucc grids across every band slot */
static uint32_t vucc_total(int confirmed)
{
    uint32_t n = 0, s;
    for (s = 4; s < sbx_awards_slots(); s++)
        n += aw_core_count(SBX_AWARD_VUCC, s, confirmed);
    return n;
}

static void row_text(int i, char *out, int cap)
{
    const struct aw_row *r = &ROWS[i];
    uint32_t slot = SLOTS[u.slot];
    uint32_t w, c, goal;

    if (r->vucc) {
        w = vucc_total(0);
        c = vucc_total(1);
        lv_snprintf(out, cap, "%s   %lu worked, %lu conf", tr_id(r->name), (unsigned long)w,
                    (unsigned long)c);
        return;
    }
    if (r->dxcc) {
        w = aw_core_dxcc_count(slot, 0, 0);     /* current entities */
        c = aw_core_dxcc_count(slot, 1, 0);
        goal = aw_core_goal(r->lib, slot);
        lv_snprintf(out, cap, "%s   %lu / %lu   (%lu conf)", tr_id(r->name), (unsigned long)w,
                    (unsigned long)goal, (unsigned long)c);
        return;
    }
    w = aw_core_count(r->lib, r->by_slot ? slot : SBX_SLOT_MIXED, 0);
    c = aw_core_count(r->lib, r->by_slot ? slot : SBX_SLOT_MIXED, 1);
    goal = aw_core_goal(r->lib, r->by_slot ? slot : SBX_SLOT_MIXED);
    if (goal)
        lv_snprintf(out, cap, "%s   %lu / %lu   (%lu conf)", tr_id(r->name), (unsigned long)w,
                    (unsigned long)goal, (unsigned long)c);
    else
        lv_snprintf(out, cap, "%s   %lu   (%lu conf)", tr_id(r->name), (unsigned long)w,
                    (unsigned long)c);
}

static void on_exit(lv_event_t *e)
{
    (void)e;
    u.exit();
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    switch (k) {
    case 0:                             /* W/C */
        if (u.view != V_SYNC)
            u.confirmed = !u.confirmed;
        break;
    case 1:                             /* SLOT */
        if (u.view != V_SYNC)
            u.slot = (u.slot + 1) % N_SLOTS;
        break;
    case 2:                             /* DETAIL / BACK */
        u.view = u.view == V_SUMMARY ? V_DETAIL : V_SUMMARY;
        u.need_at = 0;
        break;
    case 3:                             /* SYNC / EXPORT */
        if (u.view == V_SYNC)
            aw_export_begin();
        else {
            u.view = V_SYNC;
            u.need_at = 0;
        }
        break;
    default:
        break;
    }
}

static lv_obj_t *make_key(lv_obj_t *root, int x, int k)
{
    lv_obj_t *box = ui_box(root, x, UI_PAGE_RETURN_Y, KEY_W, KEY_H), *l;

    ui_tile_style(box, UI_TILE_NORMAL);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(box, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    l = ui_text(box, &ui_font_semi_14, UI_FG, "");
    lv_obj_center(l);
    u.key_lbl[k] = l;
    return box;
}

void awards_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *key;
    int i, x;

    u.exit = exit;
    u.view = V_SUMMARY;
    u.sel = 0;
    u.confirmed = 0;
    u.slot = 0;
    u.need_at = 0;

    u.head = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(u.head, LEFT, top + 2);
    u.note = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(u.note, LEFT, top + 18);

    for (i = 0; i < N_ROWS; i++) {
        u.rows[i] = ui_text(root, &ui_font_semi_14, UI_FG, "");
        lv_obj_set_pos(u.rows[i], LEFT, top + 36 + i * ROW_H);
    }
    for (i = 0; i < 10; i++) {
        u.detail[i] = ui_text(root, &ui_font_semi_14, UI_FG, "");
        lv_obj_set_pos(u.detail[i], LEFT, top + 36 + i * ROW_H);
        lv_obj_add_flag(u.detail[i], LV_OBJ_FLAG_HIDDEN);
    }

    x = LV_HOR_RES - (KEY_W + KEY_GAP);
    key = ui_box(root, x, UI_PAGE_RETURN_Y, KEY_W, KEY_H);   /* EXIT */
    ui_tile_style(key, UI_TILE_NORMAL);
    lv_obj_add_flag(key, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(key, on_exit, LV_EVENT_CLICKED, 0);
    ui_return_icon(key);
    for (i = 3; i >= 0; i--) {
        x -= KEY_W + KEY_GAP;
        u.key[i] = make_key(root, x, i);
    }
}

static void set_key(int k, uint16_t name, int shown)
{
    if (shown) {
        lv_obj_clear_flag(u.key[k], LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(u.key_lbl[k], tr_id(name));
    } else {
        lv_obj_add_flag(u.key[k], LV_OBJ_FLAG_HIDDEN);
    }
}

static void fill_summary(const struct aw_snap *s)
{
    char t[72];
    int i;

    lv_snprintf(t, sizeof t, "%s: %s   %s: %lu%s   %s",
                tr(STR_AWARD_SLOT), tr_id(SLOT_NAME[u.slot]),
                tr(STR_AWARD_COUNTED), (unsigned long)s->counted,
                s->log_truncated ? "+" : "",   /* "+": the log was too big to read whole, counts may be low */
                u.confirmed ? tr(STR_AWARD_CONF) : tr(STR_AWARD_WORKED));
    lv_label_set_text(u.head, t);
    if (s->have_table)
        lv_snprintf(t, sizeof t, "%s: %lu", tr(STR_AWARD_TABLE), (unsigned long)s->table_entities);
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_AWARD_NO_TABLE));
    lv_label_set_text(u.note, t);

    for (i = 0; i < N_ROWS; i++) {
        char r[72];
        row_text(i, r, sizeof r);
        lv_label_set_text(u.rows[i], r);
        lv_obj_set_style_text_color(u.rows[i], ui_c(i == u.sel ? UI_CYAN : UI_FG), 0);
        lv_obj_clear_flag(u.rows[i], LV_OBJ_FLAG_HIDDEN);
    }
    for (i = N_ROWS; i < 8; i++)
        if (u.rows[i])
            lv_obj_add_flag(u.rows[i], LV_OBJ_FLAG_HIDDEN);
    for (i = 0; i < 10; i++)
        lv_obj_add_flag(u.detail[i], LV_OBJ_FLAG_HIDDEN);

    set_key(0, STR_AWARD_WC, 1);
    set_key(1, STR_AWARD_SLOT_KEY, 1);
    set_key(2, STR_AWARD_DETAIL, 1);
    set_key(3, STR_AWARD_SYNC, 1);
}

static void fill_detail(void)
{
    const struct aw_row *r = &ROWS[u.sel];
    char t[72];
    int line = 0, i;

    for (i = 0; i < N_ROWS; i++)
        lv_obj_add_flag(u.rows[i], LV_OBJ_FLAG_HIDDEN);

    lv_snprintf(t, sizeof t, "%s  (%s)", tr_id(r->name),
                u.confirmed ? tr(STR_AWARD_CONF) : tr(STR_AWARD_WORKED));
    lv_label_set_text(u.head, t);
    lv_label_set_text(u.note, "");

    if (r->dxcc) {
        lv_snprintf(t, sizeof t, "%s: %lu   %s: %lu", tr(STR_AWARD_CURRENT),
                    (unsigned long)aw_core_dxcc_count(SLOTS[u.slot], u.confirmed, 0),
                    tr(STR_AWARD_DELETED),
                    (unsigned long)aw_core_dxcc_count(SLOTS[u.slot], u.confirmed, 1));
        lv_label_set_text(u.detail[line++], t);
    }
    if (r->by_slot || r->dxcc) {
        int si;
        for (si = 0; si < N_SLOTS; si++) {
            uint32_t w = r->dxcc ? aw_core_dxcc_count(SLOTS[si], u.confirmed, 0)
                                 : aw_core_count(r->lib, SLOTS[si], u.confirmed);
            lv_snprintf(t, sizeof t, "%s: %lu", tr_id(SLOT_NAME[si]), (unsigned long)w);
            lv_label_set_text(u.detail[line++], t);
        }
    } else if (r->vucc) {
        lv_snprintf(t, sizeof t, "%s: %lu   %s: %lu", tr(STR_AWARD_WORKED),
                    (unsigned long)vucc_total(0), tr(STR_AWARD_CONF),
                    (unsigned long)vucc_total(1));
        lv_label_set_text(u.detail[line++], t);
    } else {
        lv_snprintf(t, sizeof t, "%s: %lu   %s: %lu", tr(STR_AWARD_WORKED),
                    (unsigned long)aw_core_count(r->lib, SBX_SLOT_MIXED, 0), tr(STR_AWARD_CONF),
                    (unsigned long)aw_core_count(r->lib, SBX_SLOT_MIXED, 1));
        lv_label_set_text(u.detail[line++], t);
    }

    /* the "still needed" list (DXCC/WAS), paged by MAIN */
    if (r->dxcc || r->lib == SBX_AWARD_WAS) {
        char item[32];
        int shown = 0, blank = line;
        lv_snprintf(t, sizeof t, "%s:", tr(STR_AWARD_NEEDED));
        lv_label_set_text(u.detail[line++], t);
        for (i = 0; i < NEED_ROWS && line < 10; i++) {
            if (aw_core_needed(r->lib, SLOTS[u.slot], u.confirmed, (uint32_t)(u.need_at + i), item,
                               sizeof item)) {
                lv_snprintf(t, sizeof t, "  %s", item);
                lv_label_set_text(u.detail[line++], t);
                shown++;
            }
        }
        if (!shown)
            lv_label_set_text(u.detail[blank], tr(STR_AWARD_NONE_NEEDED));
    }

    for (i = 0; i < 10; i++)
        if (i < line)
            lv_obj_clear_flag(u.detail[i], LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(u.detail[i], LV_OBJ_FLAG_HIDDEN);

    set_key(0, STR_AWARD_WC, 1);
    set_key(1, STR_AWARD_SLOT_KEY, 1);
    set_key(2, STR_AWARD_BACK, 1);
    set_key(3, STR_AWARD_SYNC, 0);
}

static void fill_sync(const struct aw_snap *s)
{
    char t[72];
    uint32_t recs = 0, rem = 0;
    int st = aw_export_state(&recs, &rem), line = 0, i;

    for (i = 0; i < N_ROWS; i++)
        lv_obj_add_flag(u.rows[i], LV_OBJ_FLAG_HIDDEN);

    lv_label_set_text(u.head, tr(STR_AWARD_SYNC_TITLE));
    lv_label_set_text(u.note, tr(STR_AWARD_RECV_ONLY));

    lv_snprintf(t, sizeof t, "%s%lu", tr(STR_AWARD_MARKER), (unsigned long)s->marker);
    lv_label_set_text(u.detail[line++], t);
    lv_snprintf(t, sizeof t, "%lu %s", (unsigned long)s->to_export, tr(STR_AWARD_TO_EXPORT));
    lv_label_set_text(u.detail[line++], t);

    if (st == AWX_RUNNING)
        lv_snprintf(t, sizeof t, "%s (%lu)", tr(STR_AWARD_EXPORTING), (unsigned long)recs);
    else if (st == AWX_DONE)
        lv_snprintf(t, sizeof t, "%s %lu", tr(STR_AWARD_EXPORTED), (unsigned long)recs);
    else if (st == AWX_NONE)
        lv_snprintf(t, sizeof t, "%s", tr(STR_AWARD_NO_EXPORT));
    else if (st == AWX_ERROR)
        lv_snprintf(t, sizeof t, "%s: %s", tr(STR_AWARD_EXP_ERR), s->err);
    else
        t[0] = 0;
    lv_label_set_text(u.detail[line++], t);

    for (i = 0; i < 10; i++)
        if (i < line)
            lv_obj_clear_flag(u.detail[i], LV_OBJ_FLAG_HIDDEN);
        else
            lv_obj_add_flag(u.detail[i], LV_OBJ_FLAG_HIDDEN);

    set_key(0, STR_AWARD_WC, 0);
    set_key(1, STR_AWARD_SLOT_KEY, 0);
    set_key(2, STR_AWARD_BACK, 1);
    set_key(3, STR_AWARD_EXPORT, 1);
}

void awards_ui_update(void)
{
    struct aw_snap s;
    int i;

    aw_snap(&s);

    if (s.state != AW_DONE && s.state != AW_NOLOG) {
        const char *m = s.state == AW_READING  ? tr(STR_AWARD_READING)
                        : s.state == AW_NOMEM   ? tr(STR_AWARD_NOMEM)
                        : s.state == AW_ERROR   ? s.err
                                                : tr(STR_AWARD_READING);
        lv_label_set_text(u.head, m);
        lv_label_set_text(u.note, "");
        for (i = 0; i < N_ROWS; i++)
            lv_obj_add_flag(u.rows[i], LV_OBJ_FLAG_HIDDEN);
        for (i = 0; i < 10; i++)
            lv_obj_add_flag(u.detail[i], LV_OBJ_FLAG_HIDDEN);
        for (i = 0; i < 4; i++)
            set_key(i, STR_AWARD_WC, 0);
        return;
    }
    if (s.state == AW_NOLOG && u.view != V_SYNC) {
        lv_label_set_text(u.head, tr(STR_AWARD_NOLOG));
        lv_label_set_text(u.note, "");
        for (i = 0; i < N_ROWS; i++)
            lv_obj_add_flag(u.rows[i], LV_OBJ_FLAG_HIDDEN);
        for (i = 0; i < 10; i++)
            lv_obj_add_flag(u.detail[i], LV_OBJ_FLAG_HIDDEN);
        set_key(0, STR_AWARD_WC, 0);
        set_key(1, STR_AWARD_SLOT_KEY, 0);
        set_key(2, STR_AWARD_DETAIL, 0);
        set_key(3, STR_AWARD_SYNC, 1);
        return;
    }
    if (u.view == V_SYNC)
        fill_sync(&s);
    else if (u.view == V_DETAIL)
        fill_detail();
    else
        fill_summary(&s);
}

void awards_ui_closed(void)
{
    aw_leaving();
}

void awards_ui_main(int steps)
{
    if (u.view == V_SUMMARY) {
        u.sel += steps;
        if (u.sel < 0)
            u.sel = 0;
        if (u.sel >= N_ROWS)
            u.sel = N_ROWS - 1;
    } else if (u.view == V_DETAIL) {
        u.need_at += steps;
        if (u.need_at < 0)
            u.need_at = 0;
    }
}

void awards_ui_multi(int steps)
{
    if (u.view == V_SYNC)
        return;
    if (steps > 0)
        u.slot = (u.slot + 1) % N_SLOTS;
    else if (steps < 0)
        u.slot = (u.slot + N_SLOTS - 1) % N_SLOTS;
}

int awards_ui_back(void)
{
    if (u.view != V_SUMMARY) {
        u.view = V_SUMMARY;
        return 1;                       /* a view of our own closed first */
    }
    return 0;                           /* EXIT: back to ShackBox */
}
