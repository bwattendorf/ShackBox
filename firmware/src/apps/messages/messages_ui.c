/* MESSAGES.BIN's screen: see messages_ui.h. A list, a form editor, a
 * read-aloud view, save and delete. The form itself is the library's
 * (shackbox_traffic.h): this file sets and reads its fields, builds the
 * plain text that is saved, and views it. Nothing here transmits. */
#include "errors.h"
#include "kit_page.h"
#include "lang.h"
#include "lib.h"
#include "messages_ui.h"
#include "msg_form.h"
#include "msg_store.h"
#include "popup.h"
#include "shackbox_traffic.h"
#include "str_id.h"
#include "theme.h"

/* ------------------------------------------------------------ geometry */
#define PANEL_X 4
#define PANEL_W (LV_HOR_RES - 8)
#define ROW_H 26
#define ROW_PITCH (ROW_H + 3)
#define KEY_W 74
#define KEY_H 32
#define LABEL_W 150                     /* a field row's label column */

/* ------------------------------------------------------------ fields */
struct field {
    uint8_t id;                         /* the library's field number */
    uint16_t label;                     /* str_id */
    uint8_t multi;                      /* a multi-line value */
    uint16_t max;                       /* the editor's character limit */
};

static const struct field ics_fields[] = {
    { SBX_ICS_INCIDENT, STR_MSG_L_INCIDENT, 0, 40 },
    { SBX_ICS_TO_NAME, STR_MSG_L_TO_NAME, 0, 40 },
    { SBX_ICS_TO_POSITION, STR_MSG_L_TO_POS, 0, 40 },
    { SBX_ICS_FROM_NAME, STR_MSG_L_FROM_NAME, 0, 40 },
    { SBX_ICS_FROM_POSITION, STR_MSG_L_FROM_POS, 0, 40 },
    { SBX_ICS_SUBJECT, STR_MSG_L_SUBJECT, 0, 60 },
    { SBX_ICS_DATE, STR_MSG_L_DATE, 0, 10 },
    { SBX_ICS_TIME, STR_MSG_L_TIME, 0, 8 },
    { SBX_ICS_MESSAGE, STR_MSG_L_MESSAGE, 1, 1000 },
    { SBX_ICS_APPROVED_NAME, STR_MSG_L_APP_NAME, 0, 40 },
    { SBX_ICS_APPROVED_POSITION, STR_MSG_L_APP_POS, 0, 40 },
    { SBX_ICS_APPROVED_SIGNATURE, STR_MSG_L_APP_SIG, 0, 40 },
    { SBX_ICS_REPLY, STR_MSG_L_REPLY, 1, 1000 },
    { SBX_ICS_REPLIED_NAME, STR_MSG_L_REP_NAME, 0, 40 },
    { SBX_ICS_REPLIED_POSITION, STR_MSG_L_REP_POS, 0, 40 },
    { SBX_ICS_REPLIED_SIGNATURE, STR_MSG_L_REP_SIG, 0, 40 },
    { SBX_ICS_REPLY_DATE, STR_MSG_L_REP_DATE, 0, 10 },
    { SBX_ICS_REPLY_TIME, STR_MSG_L_REP_TIME, 0, 8 },
};

static const struct field rg_fields[] = {
    { SBX_RG_SERVICE, STR_MSG_L_SERVICE, 0, 8 },
    { SBX_RG_NUMBER, STR_MSG_L_NUMBER, 0, 6 },
    { SBX_RG_PRECEDENCE, STR_MSG_L_PREC, 0, 12 },
    { SBX_RG_HANDLING, STR_MSG_L_HANDLING, 0, 24 },
    { SBX_RG_STATION, STR_MSG_L_STATION, 0, 16 },
    { SBX_RG_CHECK, STR_MSG_L_CHECK, 0, 8 },
    { SBX_RG_PLACE, STR_MSG_L_PLACE, 0, 30 },
    { SBX_RG_TIME, STR_MSG_L_TFILED, 0, 10 },
    { SBX_RG_DATE, STR_MSG_L_DATE, 0, 8 },
    { SBX_RG_ADDRESS, STR_MSG_L_ADDRESS, 1, 220 },
    { SBX_RG_PHONE, STR_MSG_L_PHONE, 0, 20 },
    { SBX_RG_ADDRESS_NOTE, STR_MSG_L_ADDR_NOTE, 0, 60 },
    { SBX_RG_TEXT, STR_MSG_L_TEXT, 1, 320 },
    { SBX_RG_SIGNATURE, STR_MSG_L_SIG, 0, 30 },
    { SBX_RG_SIGNATURE_NOTE, STR_MSG_L_SIG_NOTE, 0, 60 },
};

#define ICS_N ((int)(sizeof ics_fields / sizeof ics_fields[0]))
#define RG_N ((int)(sizeof rg_fields / sizeof rg_fields[0]))

static const struct field *fields_of(enum msg_kind k, int *n)
{
    if (k == MSG_KIND_ICS) {
        *n = ICS_N;
        return ics_fields;
    }
    *n = RG_N;
    return rg_fields;
}

/* ------------------------------------------------------------ state */
enum view { V_LIST, V_EDIT, V_READ };
enum pend {
    P_NONE, P_LIST_INIT, P_RELIST, P_SAVE, P_SAVE_CLEAN, P_DELETE, P_DRAFT, P_LOAD_EDIT, P_LOAD_READ
};

static int set_field(uint8_t id, const char *v);   /* forward */
static void on_list_row(lv_event_t *e);
static void on_edit_row(lv_event_t *e);
static void open_list(void);
static void open_edit(void);
static void open_read_current(int from_saved);
static void open_list_cb(lv_event_t *e);

static struct {
    int view, kind;
    void (*exit)(void);
    lv_obj_t *root;
    int top;

#define MAX_VROWS 8                     /* visible rows that fit; set per panel */
    lv_obj_t *list, *list_note;
    lv_obj_t *lrow[MAX_VROWS], *llab[MAX_VROWS];
    lv_obj_t *edit, *edit_note;
    lv_obj_t *erow[MAX_VROWS], *elab[MAX_VROWS], *eval[MAX_VROWS];
    lv_obj_t *read, *read_body, *read_note, *del_key;
    int vrows, list_first, edit_first;  /* the windowed rows (MULTI scrolls) */

    lv_obj_t *kbd_panel, *kbd_ta;
    uint8_t kbd_field;
    int kbd_multi, kbd_max;

    unsigned done_seen;
    int pending;

    char read_name[13];                 /* the saved file open in the reader */
    int del_armed;

    int draft_dirty;
} u;

static char doc[MSG_DOC_MAX];           /* a built document, to save or view */
static char vbuf[MSG_DOC_MAX];          /* the view/reader text */

/* ------------------------------------------------------------ helpers */
static lv_obj_t *key(lv_obj_t *parent, int x, int y, int w, int h, const char *text, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *k = ui_box(parent, x, y, w, h), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, arg);
    l = ui_text(k, &ui_font_bold_16, UI_FG, text);
    lv_obj_center(l);
    return k;
}

static void note(unsigned str)
{
    kit_note(tr_id(str));
}

static const char *kind_title(int kind)
{
    return tr_id(kind == MSG_KIND_ICS ? STR_MSG_TITLE_ICS : STR_MSG_TITLE_RG);
}

/* ------------------------------------------------------------ the library form */
static void form_clear(int kind)
{
    if (kind == MSG_KIND_ICS)
        sbx_ics213_clear();
    else
        sbx_rgram_clear();
}

static int form_get(int kind, uint8_t id, char *b, int cap)
{
    return kind == MSG_KIND_ICS ? sbx_ics213_get(id, b, (uint32_t)cap) : sbx_rgram_get(id, b, (uint32_t)cap);
}

static int set_field(uint8_t id, const char *v)
{
    return u.kind == MSG_KIND_ICS ? sbx_ics213_set(id, v) : sbx_rgram_set(id, v);
}

/* build the canonical plain text to save; length or <0 and fills @err */
static int form_build(int kind, char *b, int cap, struct sbx_traffic_error *err)
{
    return kind == MSG_KIND_ICS ? sbx_ics213_build(80, 0, b, (uint32_t)cap, err)
                                : sbx_rgram_build(5, 0, 1, b, (uint32_t)cap, err);
}

static int form_view(int kind, char *b, int cap, struct sbx_traffic_error *err)
{
    return kind == MSG_KIND_ICS ? sbx_ics213_view(40, 0, b, (uint32_t)cap, err)
                                : sbx_rgram_view(32, b, (uint32_t)cap, err);
}

static int form_parse(int kind, const uint8_t *data, int len, struct sbx_traffic_error *err)
{
    return kind == MSG_KIND_ICS ? sbx_ics213_parse(data, (uint32_t)len, err)
                                : sbx_rgram_parse(data, (uint32_t)len, err);
}

/* ------------------------------------------------------------ the draft */
static char vpool[4096];
static struct msg_pair pr[ICS_N > RG_N ? ICS_N : RG_N];

static int gather(int kind, struct msg_pair *p)
{
    int n, np = 0, cur = 0;
    const struct field *f = fields_of(kind, &n);

    for (int i = 0; i < n; i++) {
        char *dst = vpool + cur;
        int room = (int)sizeof vpool - cur;
        int r;

        if (room < 2)
            break;
        r = form_get(kind, f[i].id, dst, room);
        if (r <= 0)
            continue;                   /* empty or did not fit */
        p[np].field = f[i].id;
        p[np].val = dst;
        np++;
        cur += r + 1;
    }
    return np;
}

static void save_draft(void)
{
    const char *name = msg_store_draft_name((enum msg_kind)u.kind);
    int np, len;

    if (!name || msg_store_busy()) {
        u.draft_dirty = 1;
        return;
    }
    np = gather(u.kind, pr);
    len = msg_draft_build((enum msg_kind)u.kind, pr, np, doc, sizeof doc);
    if (len <= 0) {                     /* nothing to keep (an empty form) */
        u.draft_dirty = 0;
        return;
    }
    if (msg_store_save(name, (const uint8_t *)doc, len)) {
        u.pending = P_DRAFT;
        u.draft_dirty = 0;
    } else {
        u.draft_dirty = 1;
    }
}

/* ------------------------------------------------------------ the list view */
static void draw_list(void)
{
    int n = msg_store_count();
    char t[80];

    if (!u.vrows)
        return;
    if (u.list_first > n - u.vrows)
        u.list_first = n - u.vrows;
    if (u.list_first < 0)
        u.list_first = 0;
    if (!msg_store_card())
        lv_label_set_text(u.list_note, tr(STR_MSG_NO_CARD));
    else if (!n)
        lv_label_set_text(u.list_note, tr(STR_MSG_NONE_YET));
    else if (n > u.vrows)
        lv_snprintf(t, sizeof t, tr(STR_MSG_MORE), u.list_first + 1, u.list_first + u.vrows < n
                    ? u.list_first + u.vrows : n, n), lv_label_set_text(u.list_note, t);
    else
        lv_label_set_text(u.list_note, tr(STR_MSG_LIST_HINT));
    for (int i = 0; i < u.vrows; i++) {
        int k = u.list_first + i;
        const struct msg_entry *e = k < n ? msg_store_entry(k) : 0;

        if (!e) {
            lv_obj_add_flag(u.lrow[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(u.lrow[i], LV_OBJ_FLAG_HIDDEN);
        if (e->is_draft)
            lv_snprintf(t, sizeof t, "%s %s  %s", tr(STR_MSG_DRAFT),
                        tr_id(e->kind == MSG_KIND_ICS ? STR_MSG_TITLE_ICS : STR_MSG_TITLE_RG), e->label);
        else
            lv_snprintf(t, sizeof t, "%s  %s", tr_id(e->kind == MSG_KIND_ICS ? STR_MSG_TITLE_ICS
                        : e->kind == MSG_KIND_RG ? STR_MSG_TITLE_RG : STR_MSG_BAD_FILE), e->label);
        lv_label_set_text(u.llab[i], t);
        lv_obj_set_style_text_color(u.llab[i], ui_c(e->is_draft ? UI_AMBER : UI_FG), 0);
    }
}

static void on_list_row(lv_event_t *e)
{
    int i = u.list_first + (int)(intptr_t)lv_event_get_user_data(e);
    const struct msg_entry *m = msg_store_entry(i);

    if (!m || msg_store_busy())
        return;
    u.kind = m->kind == MSG_KIND_NONE ? MSG_KIND_RG : m->kind;
    if (m->is_draft) {
        if (msg_store_load(m->name)) {
            u.pending = P_LOAD_EDIT;
            u.read_name[0] = 0;
        }
    } else {
        format(u.read_name, sizeof u.read_name, "%s", m->name);
        if (msg_store_load(m->name))
            u.pending = P_LOAD_READ;
    }
}

static void on_new_rg(lv_event_t *e)
{
    (void)e;
    u.kind = MSG_KIND_RG;
    form_clear(u.kind);
    u.draft_dirty = 0;
    open_edit();
}

static void on_new_ics(lv_event_t *e)
{
    (void)e;
    u.kind = MSG_KIND_ICS;
    form_clear(u.kind);
    u.draft_dirty = 0;
    open_edit();
}

static void on_exit(lv_event_t *e)
{
    (void)e;
    u.exit();
}

/* ------------------------------------------------------------ the editor */
static void draw_edit(void)
{
    const struct field *f;
    int n;
    char t[96];

    if (!u.vrows)
        return;
    f = fields_of(u.kind, &n);
    if (u.edit_first > n - u.vrows)
        u.edit_first = n - u.vrows;
    if (u.edit_first < 0)
        u.edit_first = 0;
    if (n > u.vrows)
        lv_snprintf(t, sizeof t, tr(STR_MSG_MORE), u.edit_first + 1,
                    u.edit_first + u.vrows < n ? u.edit_first + u.vrows : n, n);
    else
        lv_snprintf(t, sizeof t, "%s", kind_title(u.kind));
    lv_label_set_text(u.edit_note, t);
    for (int i = 0; i < u.vrows; i++) {
        int k = u.edit_first + i;
        char v[96];
        int got;

        if (k >= n) {
            lv_obj_add_flag(u.erow[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(u.erow[i], LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(u.elab[i], tr_id(f[k].label));
        got = form_get(u.kind, f[k].id, v, sizeof v);
        for (char *c = v; got > 0 && *c; c++)
            if (*c == '\n')
                *c = ' ';               /* one line in the row */
        lv_label_set_text(u.eval[i], got > 0 ? v : "-");
        lv_obj_set_style_text_color(u.eval[i], ui_c(got > 0 ? UI_FG : UI_DIM), 0);
    }
}

/* ------------------------------------------------------------ the keyboard */
static void kbd_close(void)
{
    if (u.kbd_panel)
        lv_obj_delete_async(u.kbd_panel);
    u.kbd_panel = u.kbd_ta = 0;
}

static void on_kbd(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    const char *text;
    int r;

    if (c == LV_EVENT_CANCEL) {
        kbd_close();
        return;
    }
    if (c != LV_EVENT_READY || !u.kbd_ta)
        return;
    text = lv_textarea_get_text(u.kbd_ta);
    r = set_field(u.kbd_field, text);
    if (r == SBX_TR_TEXT)
        note(STR_MSG_E_TEXT);
    else if (r == SBX_TR_VALUE)
        note(STR_MSG_E_VALUE);
    else if (r == SBX_TR_OK) {
        kbd_close();
        draw_edit();
        save_draft();
        return;
    }
    /* on an error the keyboard stays open so the value can be fixed */
}

static void open_kbd(uint8_t field, const char *title, int multi, int max)
{
    lv_obj_t *t, *kb;
    char cur[1024];
    int y0 = u.top + KIT_PAGE_BAR, ph = LV_VER_RES - UI_PAGE_TOP - y0 - 4;

    kbd_close();
    u.kbd_field = field;
    u.kbd_multi = multi;
    u.kbd_max = max;
    u.kbd_panel = ui_box(u.root, 0, y0, LV_HOR_RES, ph);
    ui_panel_style(u.kbd_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    t = ui_text(u.kbd_panel, &ui_font_semi_14, UI_DIM, title);
    lv_obj_set_pos(t, 10, 4);
    u.kbd_ta = lv_textarea_create(u.kbd_panel);
    lv_textarea_set_one_line(u.kbd_ta, !multi);
    lv_textarea_set_max_length(u.kbd_ta, (uint32_t)max);
    lv_obj_set_style_text_font(u.kbd_ta, &ui_font_bold_16, 0);
    lv_obj_set_size(u.kbd_ta, LV_HOR_RES - 20, multi ? 56 : 34);
    lv_obj_set_pos(u.kbd_ta, 10, 22);
    if (form_get(u.kind, field, cur, sizeof cur) > 0)
        lv_textarea_set_text(u.kbd_ta, cur);
    kb = lv_keyboard_create(u.kbd_panel);
    ui_keyboard_look(kb);
    lv_obj_set_size(kb, LV_HOR_RES, ph - (multi ? 86 : 64));
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, u.kbd_ta);
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_CANCEL, 0);
}

static void on_edit_row(lv_event_t *e)
{
    int i = u.edit_first + (int)(intptr_t)lv_event_get_user_data(e);
    const struct field *f;
    int n;

    f = fields_of(u.kind, &n);
    if (i < 0 || i >= n)
        return;
    open_kbd(f[i].id, tr_id(f[i].label), f[i].multi, f[i].max);
}

/* ------------------------------------------------------------ check / view / save */
static unsigned reason_str(int kind, const struct sbx_traffic_error *err)
{
    if (kind == MSG_KIND_ICS) {
        switch (err->kind) {
        case 1: return STR_MSG_E_MISSING;
        case 2: return STR_MSG_E_DATE;
        case 3: return STR_MSG_E_REPLY;
        case 4: return STR_MSG_E_LONG;
        default: return STR_MSG_E_OTHER;
        }
    }
    return err->kind == 1 ? STR_MSG_E_MISSING : STR_MSG_E_OTHER;
}

static void on_check(lv_event_t *e)
{
    struct sbx_traffic_error err = { 0 };
    char t[96];
    int n;

    (void)e;
    n = form_build(u.kind, doc, sizeof doc, &err);
    if (n < 0) {
        lv_snprintf(t, sizeof t, tr_id(u.kind == MSG_KIND_ICS ? STR_MSG_CHECK_ERR_ICS : STR_MSG_CHECK_ERR_RG),
                    err.field, tr_id(reason_str(u.kind, &err)));
        kit_note(t);
        return;
    }
    if (u.kind == MSG_KIND_ICS) {
        note(STR_MSG_CHECK_OK_ICS);
        return;
    }
    {
        char ck[8];
        uint8_t arl = 0;
        char txt[400];
        int tn = form_get(MSG_KIND_RG, SBX_RG_TEXT, txt, sizeof txt);
        unsigned groups = tn > 0 ? sbx_rgram_count((const uint8_t *)txt, (uint32_t)tn, &arl) : 0;
        unsigned w = sbx_rgram_warnings();

        if (form_get(MSG_KIND_RG, SBX_RG_CHECK, ck, sizeof ck) <= 0)
            format(ck, sizeof ck, "-");
        lv_snprintf(t, sizeof t, tr_id(w ? STR_MSG_CHECK_RG_WARN : STR_MSG_CHECK_RG), (int)groups, ck);
        kit_note(t);
    }
}

static void on_setck(lv_event_t *e)
{
    char ck[8];

    (void)e;
    if (u.kind != MSG_KIND_RG)
        return;
    sbx_rgram_set_check();
    draw_edit();
    save_draft();
    if (form_get(MSG_KIND_RG, SBX_RG_CHECK, ck, sizeof ck) > 0) {
        char t[48];

        lv_snprintf(t, sizeof t, tr(STR_MSG_CK_SET), ck);
        kit_note(t);
    }
}

static void on_view(lv_event_t *e)
{
    struct sbx_traffic_error err = { 0 };

    (void)e;
    if (form_view(u.kind, vbuf, sizeof vbuf, &err) < 0) {
        char t[96];

        lv_snprintf(t, sizeof t, tr_id(u.kind == MSG_KIND_ICS ? STR_MSG_CHECK_ERR_ICS : STR_MSG_CHECK_ERR_RG),
                    err.field, tr_id(reason_str(u.kind, &err)));
        kit_note(t);
        return;
    }
    open_read_current(0);
}

static void on_save(lv_event_t *e)
{
    struct sbx_traffic_error err = { 0 };
    char name[13];
    int n;

    (void)e;
    if (!msg_store_card()) {
        note(STR_MSG_NO_CARD);
        return;
    }
    if (msg_store_busy()) {
        note(STR_MSG_BUSY);
        return;
    }
    n = form_build(u.kind, doc, sizeof doc, &err);
    if (n < 0) {
        char t[96];

        lv_snprintf(t, sizeof t, tr_id(u.kind == MSG_KIND_ICS ? STR_MSG_CHECK_ERR_ICS : STR_MSG_CHECK_ERR_RG),
                    err.field, tr_id(reason_str(u.kind, &err)));
        kit_note(t);
        return;
    }
    msg_name(msg_store_next_num(), name);
    if (msg_store_save(name, (const uint8_t *)doc, n))
        u.pending = P_SAVE;
}

/* ------------------------------------------------------------ the reader */
static void on_read_edit(lv_event_t *e)
{
    (void)e;
    open_edit();                        /* the form is already parsed in */
}

static void on_read_delete(lv_event_t *e)
{
    (void)e;
    if (!u.read_name[0] || msg_store_busy())
        return;
    if (!u.del_armed) {
        u.del_armed = 1;
        lv_label_set_text(lv_obj_get_child(u.del_key, 0), tr(STR_MSG_DELETE_SURE));
        lv_obj_set_style_text_color(lv_obj_get_child(u.del_key, 0), ui_c(UI_AMBER), 0);
        return;
    }
    if (msg_store_remove(u.read_name))
        u.pending = P_DELETE;
}

/* ------------------------------------------------------------ views */
static void show(lv_obj_t *o, int on)
{
    if (!o)
        return;
    if (on)
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void set_view(int v)
{
    u.view = v;
    show(u.list, v == V_LIST);
    show(u.edit, v == V_EDIT);
    show(u.read, v == V_READ);
    if (v != V_READ) {
        u.del_armed = 0;
        if (u.del_key) {
            lv_label_set_text(lv_obj_get_child(u.del_key, 0), tr(STR_MSG_DELETE));
            lv_obj_set_style_text_color(lv_obj_get_child(u.del_key, 0), ui_c(UI_FG), 0);
        }
    }
}

static void open_list(void)
{
    set_view(V_LIST);
    if (!msg_store_busy() && msg_store_list())
        u.pending = P_RELIST;
}

static void open_edit(void)
{
    u.edit_first = 0;
    draw_edit();
    set_view(V_EDIT);
}

static void open_read_current(int from_saved)
{
    lv_label_set_text(u.read_body, vbuf);
    lv_label_set_text(u.read_note, tr_id(from_saved ? STR_MSG_READ_HINT : STR_MSG_READ_HINT_FORM));
    show(u.del_key, from_saved);
    set_view(V_READ);
}

/* ------------------------------------------------------------ build */
/* make a fixed clickable row with one label at row @i, @y its top */
static lv_obj_t *row_make(lv_obj_t *p, int i, int y, lv_obj_t **lab, lv_event_cb_t cb)
{
    lv_obj_t *r = ui_box(p, 6, y, PANEL_W - 24, ROW_H);

    ui_tile_style(r, UI_TILE_NORMAL);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    *lab = ui_text(r, &ui_font_semi_14, UI_FG, "");
    lv_obj_align(*lab, LV_ALIGN_LEFT_MID, 8, 0);
    lv_label_set_long_mode(*lab, LV_LABEL_LONG_DOT);
    lv_obj_set_width(*lab, PANEL_W - 24 - 16);
    lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
    return r;
}

/* how many rows of ROW_PITCH fit in @avail (1..MAX_VROWS) */
static int fit_rows(int avail)
{
    int v = avail / ROW_PITCH;

    return v < 1 ? 1 : v > MAX_VROWS ? MAX_VROWS : v;
}

static void build_list(void)
{
    lv_obj_t *p;
    int y0, avail;

    int ph = LV_VER_RES - UI_PAGE_TOP - (u.top + KIT_PAGE_BAR) - 4;

    u.list = p = ui_box(u.root, PANEL_X, u.top + KIT_PAGE_BAR, PANEL_W, ph);
    key(p, 6, 4, 150, KEY_H, tr(STR_MSG_NEW_RG), on_new_rg, 0);
    key(p, 162, 4, 150, KEY_H, tr(STR_MSG_NEW_ICS), on_new_ics, 0);
    ui_return_icon(key(p, PANEL_W - KEY_W - 6, 4, KEY_W, KEY_H, "", on_exit, 0));
    u.list_note = ui_text(p, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(u.list_note, 8, 4 + KEY_H + 4);
    y0 = 4 + KEY_H + 22;
    avail = ph - y0 - 2;
    u.vrows = fit_rows(avail);
    for (int i = 0; i < u.vrows; i++)
        u.lrow[i] = row_make(p, i, y0 + i * ROW_PITCH, &u.llab[i], on_list_row);
}

static void build_edit(void)
{
    lv_obj_t *p;
    int ky, y0, avail, vr;

    int ph = LV_VER_RES - UI_PAGE_TOP - (u.top + KIT_PAGE_BAR) - 4;

    u.edit = p = ui_box(u.root, PANEL_X, u.top + KIT_PAGE_BAR, PANEL_W, ph);
    ky = ph - KEY_H - 4;
    u.edit_note = ui_text(p, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(u.edit_note, 8, 2);
    y0 = 18;
    avail = ky - y0 - 2;
    vr = fit_rows(avail);
    if (!u.vrows || vr < u.vrows)
        u.vrows = vr;                   /* the smaller of the list's and the editor's */
    for (int i = 0; i < u.vrows; i++) {
        lv_obj_t *r = ui_box(p, 6, y0 + i * ROW_PITCH, PANEL_W - 24, ROW_H);

        ui_tile_style(r, UI_TILE_NORMAL);
        lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(r, on_edit_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        u.elab[i] = ui_text(r, &ui_font_semi_14, UI_DIM, "");
        lv_obj_align(u.elab[i], LV_ALIGN_LEFT_MID, 8, 0);
        u.eval[i] = ui_text(r, &ui_font_semi_14, UI_FG, "");
        lv_obj_align(u.eval[i], LV_ALIGN_LEFT_MID, LABEL_W, 0);
        lv_label_set_long_mode(u.eval[i], LV_LABEL_LONG_DOT);
        lv_obj_set_width(u.eval[i], PANEL_W - 24 - LABEL_W - 10);
        lv_obj_add_flag(r, LV_OBJ_FLAG_HIDDEN);
        u.erow[i] = r;
    }
    key(p, 4, ky, 70, KEY_H, tr(STR_MSG_CHECK), on_check, 0);
    key(p, 78, ky, 70, KEY_H, tr(STR_MSG_VIEW), on_view, 0);
    key(p, 152, ky, 76, KEY_H, tr(STR_MSG_SETCK), on_setck, 0);
    key(p, 232, ky, 70, KEY_H, tr(STR_MSG_SAVE), on_save, 0);
    ui_return_icon(key(p, PANEL_W - KEY_W - 6, ky, KEY_W, KEY_H, "", open_list_cb, 0));
}

static void build_read(void)
{
    lv_obj_t *p, *body;
    int ky;

    int ph = LV_VER_RES - UI_PAGE_TOP - (u.top + KIT_PAGE_BAR) - 4;

    u.read = p = ui_box(u.root, PANEL_X, u.top + KIT_PAGE_BAR, PANEL_W, ph);
    ky = ph - KEY_H - 4;
    u.read_note = ui_text(p, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(u.read_note, 8, 2);
    body = ui_box(p, 6, 20, PANEL_W - 12, ky - 24);
    ui_panel_style(body, 4, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    u.read_body = ui_text(body, &ui_font_semi_14, UI_FG, "");
    lv_label_set_long_mode(u.read_body, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(u.read_body, PANEL_W - 24);
    u.del_key = key(p, 4, ky, 90, KEY_H, tr(STR_MSG_DELETE), on_read_delete, 0);
    key(p, 98, ky, 70, KEY_H, tr(STR_MSG_EDIT), on_read_edit, 0);
    ui_return_icon(key(p, PANEL_W - KEY_W - 6, ky, KEY_W, KEY_H, "", (lv_event_cb_t)open_list_cb, 0));
}

/* ------------------------------------------------------------ lifecycle */
static const char *cur_page = "MESSAGES";

static void open_list_cb(lv_event_t *e)
{
    (void)e;
    if (u.view == V_EDIT)
        save_draft();
    open_list();
}

static void draft_set_cb(void *ctx, uint8_t field, const char *val)
{
    (void)ctx;
    set_field(field, val);              /* a bad value in a draft is skipped */
}

static void done_save(int r)
{
    char t[80];

    if (r) {
        lv_snprintf(t, sizeof t, tr(STR_MSG_SAVE_FAIL), error_name(r));
        kit_note(t);
        return;
    }
    note(STR_MSG_SAVED);
    /* the message is kept now: drop its draft, then refresh and show the list */
    if (msg_store_remove(msg_store_draft_name((enum msg_kind)u.kind)))
        u.pending = P_SAVE_CLEAN;
    else if (msg_store_list())
        u.pending = P_RELIST;
}

static void complete(int pend, int r)
{
    struct sbx_traffic_error err = { 0 };
    enum msg_kind k;
    int len;
    const uint8_t *d;

    switch (pend) {
    case P_LIST_INIT:
    case P_RELIST:
        draw_list();
        if (pend == P_RELIST)
            set_view(V_LIST);
        break;
    case P_SAVE:
        done_save(r);
        break;
    case P_SAVE_CLEAN:
        if (msg_store_list())
            u.pending = P_RELIST;
        break;
    case P_DELETE:
        if (r && r != -8 /* E_NOFILE */)
            kit_note(error_name(r));
        else
            note(STR_MSG_DELETED);
        u.read_name[0] = 0;
        if (msg_store_list())
            u.pending = P_RELIST;
        break;
    case P_DRAFT:
        break;                          /* best effort, silent */
    case P_LOAD_EDIT:                   /* a draft (KEY=VALUE) opened for editing */
        if (r) {
            char t[80];

            lv_snprintf(t, sizeof t, tr(STR_MSG_LOAD_FAIL), error_name(r));
            kit_note(t);
            break;
        }
        d = msg_store_doc(&len);
        form_clear(u.kind);
        if (msg_draft_read((const char *)d, len, &k, draft_set_cb, 0))
            note(STR_MSG_BAD_FILE);
        u.draft_dirty = 0;
        open_edit();
        break;
    case P_LOAD_READ:                   /* a saved message opened to read */
        if (r) {
            char t[80];

            lv_snprintf(t, sizeof t, tr(STR_MSG_LOAD_FAIL), error_name(r));
            kit_note(t);
            break;
        }
        d = msg_store_doc(&len);
        form_clear(u.kind);
        if (form_parse(u.kind, d, len, &err) != 0) {
            note(STR_MSG_BAD_FILE);
            break;
        }
        if (form_view(u.kind, vbuf, sizeof vbuf, &err) < 0)
            format(vbuf, sizeof vbuf, "%s", (const char *)d);   /* show the raw text if it will not wrap */
        open_read_current(1);
        break;
    default:
        break;
    }
}

void msg_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    memset(&u, 0, sizeof u);
    u.root = root;
    u.top = top;
    u.exit = exit;
    u.kind = MSG_KIND_RG;
    cur_page = "MESSAGES";
    build_list();
    build_edit();
    build_read();
    set_view(V_LIST);
    u.done_seen = msg_store_done();
    if (msg_store_list())
        u.pending = P_LIST_INIT;
    else
        draw_list();
}

void msg_ui_update(void)
{
    unsigned d;

    if (!u.root)
        return;
    d = msg_store_done();
    if (d != u.done_seen) {
        int pend = u.pending, r = msg_store_result();

        u.done_seen = d;
        u.pending = P_NONE;
        complete(pend, r);
    }
    if (u.draft_dirty && u.view == V_EDIT && !u.kbd_panel && !msg_store_busy())
        save_draft();
    cur_page = u.view == V_EDIT ? kind_title(u.kind)
             : u.view == V_READ ? tr(STR_MSG_VIEW) : "MESSAGES";
}

void msg_ui_closed(void)
{
    kbd_close();
    u.root = 0;
}

void msg_ui_multi(int steps)
{
    if (!u.root || u.kbd_panel)
        return;
    if (u.view == V_EDIT) {
        u.edit_first += steps;
        draw_edit();
    } else if (u.view == V_LIST) {
        u.list_first += steps;
        draw_list();
    } else if (u.view == V_READ && u.read_body) {
        lv_obj_scroll_by(lv_obj_get_parent(u.read_body), 0, -steps * 20, LV_ANIM_OFF);
    }
}

int msg_ui_back(void)
{
    if (!u.root)
        return 0;
    if (u.kbd_panel) {
        kbd_close();
        return 1;
    }
    if (u.view == V_EDIT) {
        save_draft();
        open_list();
        return 1;
    }
    if (u.view == V_READ) {
        open_list();
        return 1;
    }
    return 0;                           /* the list: EXIT leaves the app */
}

const char *msg_ui_page_name(void)
{
    return cur_page;
}
