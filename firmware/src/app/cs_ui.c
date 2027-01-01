/* MENU > DV > CS: see cs_ui.h */
#include <string.h>
#include "call_log.h"
#include "cs_ui.h"
#include "dv_cs.h"
#include "lib.h"
#include "menu_ui.h"
#include "cp_tune.h"
#include "popup.h"
#include "radio.h"
#include "settings.h"
#include "theme.h"
#include "lang.h"
#include "web_kbd_lv.h"

#define LBL_X    10
#define VAL_X    50
#define KIND_X   170
#define EDIT_X   330
#define KEYS_X   (LV_HOR_RES - 70)
#define ROW_H    38
#define HEARD_N  4                      /* RX>CS: the calls listed */

static const uint16_t labels[DV_CS_N] = { STR_CS_UR, STR_CS_R1, STR_CS_R2, STR_CS_MY, STR_CS_NOTE };

static struct {
    lv_obj_t *root;
    int top, h;
    lv_obj_t *value[DV_CS_N], *kind[DV_CS_N];
    lv_obj_t *kbd_panel, *kbd_ta, *rx_panel;
    int kbd_for;                        /* DV_CS_*; -1 none */
    void (*exit)(void);
    char shown[(DV_CS_N + 1) * 12];     /* what is drawn; differs: draw again */
    /* RX>CS: the calls listed, their UR and R1/R2 ("" none) */
    char rx_ur[HEARD_N][DV_CS_LEN + 1], rx_r1[HEARD_N][DV_CS_LEN + 1], rx_r2[HEARD_N][DV_CS_LEN + 1];
} cs;

/* ------------------------------------------------------------ the settings */

static char *field_of(struct settings *s, int f, int *n)
{
    *n = DV_CS_LEN;
    switch (f) {
    case DV_CS_UR: return s->dv_ur;
    case DV_CS_R1: return s->dv_r1;
    case DV_CS_R2: return s->dv_r2;
    case DV_CS_MY: return s->dv_my;
    default: *n = DV_CS_NOTE_LEN; return s->dv_note;
    }
}

void cs_saved(int f, char *out)
{
    struct settings s;
    int n;
    const char *p;

    out[0] = 0;
    if (f < 0 || f >= DV_CS_N)
        return;
    settings_get(&s);
    p = field_of(&s, f, &n);
    dv_cs_field(p, n, out);
}

struct cs_put {
    int f;
    const char *v;
};

/* settings_update's: the field written in place, NUL padded */
static int put_field(struct settings *s, void *arg)
{
    const struct cs_put *c = arg;
    int n, i = 0;
    char *p = field_of(s, c->f, &n);

    for (; i < n && c->v[i]; i++)
        p[i] = c->v[i];
    for (; i < n; i++)
        p[i] = 0;
    return 1;
}

void cs_save(int f, const char *v)
{
    struct cs_put c = { f, v };

    if (f < 0 || f >= DV_CS_N || !v)
        return;
    settings_update(put_field, &c);     /* at once: no other task's change lost between a get and a set */
    radio_cp_hand = 1;                  /* on a code plug channel: its own until the next pick */
}

static void header_now(struct dv_cs_header *h)
{
    struct settings s;

    settings_get(&s);
    s.ft8_call[sizeof s.ft8_call - 1] = 0;
    dv_cs_header(s.dv_ur, s.dv_r1, s.dv_r2, s.dv_my, s.dv_note, s.ft8_call, h);
}

/* R1 set: R2 its gateway; R1 cleared: R2 too */
static void r1_changed(const char *r1)
{
    char gw[DV_CS_LEN + 1];

    if (!r1[0]) {
        cs_save(DV_CS_R2, "");
    } else if (!dv_cs_gateway(r1, gw)) {
        cs_save(DV_CS_R2, gw);
    }
}

/* ------------------------------------------------------------ keys */

static lv_obj_t *key(lv_obj_t *parent, int x, int y, int w, int h, lv_event_cb_t cb, intptr_t id,
                     const char *name)
{
    lv_obj_t *k = ui_box(parent, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, (void *)id);
    if (name)
        lv_obj_center(ui_text(k, &ui_font_semi_14, UI_FG, name));
    return k;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (cs.exit)
        cs.exit();
}

/* not while a code plug channel is being set or left: its route, or the
 * VFO's, would go over what is saved here (cp_tune.h). Said */
static int not_now(void)
{
    int r = cp_tune_stay();

    if (r)
        menu_ui_note(r == -2 ? tr(STR_CP_TRANSMITTING) : tr(STR_CP_PICK_BUSY));
    return r;
}

static void on_cq(lv_event_t *e)
{
    (void)e;
    if (not_now())
        return;
    cs_save(DV_CS_UR, "CQCQCQ  ");
    menu_ui_note(tr(STR_CS_UR_CQCQCQ));
}

static void on_direct(lv_event_t *e)
{
    (void)e;
    if (not_now())
        return;
    cs_save(DV_CS_R1, "");
    cs_save(DV_CS_R2, "");
    menu_ui_note(tr(STR_CS_R1_R2_DIRECT_SIMPLEX));
}

/* ------------------------------------------------------------ the keyboard */

static const char *const kb_map[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", LV_SYMBOL_BACKSPACE, "\n",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "/", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
    "Z", "X", "C", "V", "B", "N", "M", "\n",
    LV_SYMBOL_CLOSE, LV_SYMBOL_LEFT, " ", LV_SYMBOL_RIGHT, LV_SYMBOL_OK, "",
};

static const lv_buttonmatrix_ctrl_t kb_ctrl[] = {
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, LV_BUTTONMATRIX_CTRL_CHECKED | 6,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4,
    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 3, LV_BUTTONMATRIX_CTRL_CHECKED | 2, 6,
    LV_BUTTONMATRIX_CTRL_CHECKED | 2, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 3,
};

static const uint16_t kb_hint[DV_CS_N] = {
    STR_CS_UR_CQCQCQ_A_CALL,
    STR_CS_R1_REPEATER_SPACE_MODULE,
    STR_CS_R2_THE_GATEWAY_N0CALL,
    STR_CS_MY_YOUR_CALL_3,
    STR_CS_NOTE_UP_TO_4,
};

static void close_keyboard(void)
{
    if (cs.kbd_panel)
        lv_obj_delete_async(cs.kbd_panel);
    cs.kbd_panel = cs.kbd_ta = 0;
    cs.kbd_for = -1;
}

static void on_kbd(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    char out[DV_CS_LEN + 1], r1[DV_CS_LEN + 1];
    const char *why;
    int f = cs.kbd_for;

    if (c == LV_EVENT_CANCEL) {
        close_keyboard();
        return;
    }
    if (c != LV_EVENT_READY || !cs.kbd_ta || f < 0 || f >= DV_CS_N)
        return;
    if ((why = dv_cs_take(f, lv_textarea_get_text(cs.kbd_ta), out)) != 0) {
        menu_ui_note(why);
        return;
    }
    if (f == DV_CS_R2) {
        cs_saved(DV_CS_R1, r1);
        if ((why = dv_cs_pair(r1, out)) != 0) {
            menu_ui_note(why);
            return;
        }
    }
    if (not_now())
        return;                         /* the keyboard stays: its OK again */
    cs_save(f, out);
    if (f == DV_CS_R1)
        r1_changed(out);
    close_keyboard();
}

static void open_keyboard(int f)
{
    lv_obj_t *t, *kb;
    char now[DV_CS_LEN + 1], shown[DV_CS_LEN + 1];
    int ph = cs.h - cs.top - 4;

    close_keyboard();
    if (f < 0 || f >= DV_CS_N)
        return;
    cs_saved(f, now);
    dv_cs_trim(now, DV_CS_LEN, shown);
    cs.kbd_for = f;
    cs.kbd_panel = ui_box(cs.root, 0, cs.top, LV_HOR_RES, ph);
    ui_panel_style(cs.kbd_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(cs.kbd_panel, LV_OBJ_FLAG_CLICKABLE);       /* touches stop here */
    t = ui_text(cs.kbd_panel, &ui_font_semi_14, UI_DIM, tr_id(kb_hint[f]));
    lv_obj_set_pos(t, 10, 4);
    cs.kbd_ta = lv_textarea_create(cs.kbd_panel);
    lv_textarea_set_one_line(cs.kbd_ta, true);
    lv_textarea_set_accepted_chars(cs.kbd_ta, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/ ");
    lv_textarea_set_max_length(cs.kbd_ta, f == DV_CS_NOTE ? DV_CS_NOTE_LEN : DV_CS_LEN);
    lv_textarea_set_text(cs.kbd_ta, shown);
    lv_obj_set_style_text_font(cs.kbd_ta, &ui_font_bold_16, 0);
    lv_obj_set_size(cs.kbd_ta, LV_HOR_RES - 20, 36);
    lv_obj_set_pos(cs.kbd_ta, 10, 24);
    kb = lv_keyboard_create(cs.kbd_panel);
    ui_keyboard_look(kb);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_USER_1, kb_map, kb_ctrl);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_USER_1);
    lv_obj_set_size(kb, LV_HOR_RES, ph - 66);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, cs.kbd_ta);
    web_kbd_enter_ok(kb);              /* its OK sends nothing (web_kbd_lv.h) */
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_CANCEL, 0);
}

static void on_edit(lv_event_t *e)
{
    open_keyboard((int)(intptr_t)lv_event_get_user_data(e));
}

/* ------------------------------------------------------------ RX>CS */

static void close_rx(void)
{
    if (cs.rx_panel)
        lv_obj_delete_async(cs.rx_panel);
    cs.rx_panel = 0;
}

static void on_rx_close(lv_event_t *e)
{
    (void)e;
    close_rx();
}

/* row i's station as UR */
static void on_rx_ur(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    char t[40], c[DV_CS_LEN + 1];

    if (i < 0 || i >= HEARD_N || !cs.rx_ur[i][0] || not_now())
        return;
    cs_save(DV_CS_UR, cs.rx_ur[i]);
    dv_cs_trim(cs.rx_ur[i], DV_CS_LEN, c);
    lv_snprintf(t, sizeof t, tr(STR_CS_UR_2), c);
    menu_ui_note(t);
    close_rx();
}

/* row i's repeater as R1, R2 */
static void on_rx_rpt(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    char t[40];

    if (i < 0 || i >= HEARD_N || !cs.rx_r1[i][0] || not_now())
        return;
    cs_save(DV_CS_R1, cs.rx_r1[i]);
    cs_save(DV_CS_R2, cs.rx_r2[i]);
    lv_snprintf(t, sizeof t, "R1: %s", cs.rx_r1[i]);
    menu_ui_note(t);
    close_rx();
}

/* the newest distinct D-STAR calls of the RX HISTORY: how many */
static int heard(void)
{
    static struct call_entry e;         /* not on the stack */
    int n = 0;

    for (int i = 0; n < HEARD_N && call_log_get(i, &e); i++) {
        char ur[DV_CS_LEN + 1], src[CALL_TEXT_MAX + 1];
        int dup = 0;

        if (e.mode != CALL_DSTAR)
            continue;
        lv_strlcpy(src, e.text[CALL_T_SRC], sizeof src);
        if (dv_cs_take(DV_CS_UR, src, ur) || dv_cs_ur_kind(ur) != DV_UR_CALL)
            ur[0] = 0;
        dv_cs_from_heard(e.text[CALL_T_RPT1], e.text[CALL_T_RPT2], cs.rx_r1[n], cs.rx_r2[n]);
        if (!ur[0] && !cs.rx_r1[n][0])
            continue;
        for (int j = 0; j < n; j++)
            if (!memcmp(cs.rx_ur[j], ur, sizeof ur) && !memcmp(cs.rx_r1[j], cs.rx_r1[n], DV_CS_LEN + 1))
                dup = 1;
        if (dup)
            continue;
        memcpy(cs.rx_ur[n], ur, sizeof ur);
        n++;
    }
    for (int i = n; i < HEARD_N; i++)
        cs.rx_ur[i][0] = cs.rx_r1[i][0] = cs.rx_r2[i][0] = 0;
    return n;
}

static void on_rx(lv_event_t *e)
{
    int n;
    char t[24], c[DV_CS_LEN + 1];
    lv_obj_t *l, *k;

    (void)e;
    close_keyboard();
    close_rx();
    if (!(n = heard())) {
        menu_ui_note(tr(STR_CS_RX_CS_NO_D));
        return;
    }
    cs.rx_panel = ui_box(cs.root, 0, cs.top, LV_HOR_RES, cs.h - cs.top);
    lv_obj_set_style_bg_opa(cs.rx_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(cs.rx_panel, ui_c(UI_BG0), 0);
    lv_obj_add_flag(cs.rx_panel, LV_OBJ_FLAG_CLICKABLE);
    l = ui_text(cs.rx_panel, &ui_font_semi_14, UI_DIM, tr(STR_CS_HEARD_NEWEST_FIRST_THE));
    lv_obj_set_pos(l, LBL_X, 4);
    for (int i = 0; i < n; i++) {
        int y = 26 + i * ROW_H;

        if (cs.rx_ur[i][0]) {
            dv_cs_trim(cs.rx_ur[i], DV_CS_LEN, c);
            lv_snprintf(t, sizeof t, tr(STR_CS_UR_3), c);
            key(cs.rx_panel, LBL_X, y, 190, 34, on_rx_ur, i, t);
        }
        if (cs.rx_r1[i][0]) {
            lv_snprintf(t, sizeof t, "R1 %s", cs.rx_r1[i]);
            key(cs.rx_panel, 210, y, 190, 34, on_rx_rpt, i, t);
        }
    }
    k = key(cs.rx_panel, KEYS_X, cs.h - cs.top - UI_POPUP_RETURN_H - 6, 64, UI_POPUP_RETURN_H,
            on_rx_close, 0, 0);
    ui_return_icon(k);
}

/* ------------------------------------------------------------ the page */

void cs_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *l;

    memset(&cs, 0, sizeof cs);
    lv_obj_update_layout(root);
    cs.h = lv_obj_get_height(root);
    cs.root = root;
    cs.top = top;
    cs.exit = exit;
    cs.kbd_for = -1;
    for (int f = 0; f < DV_CS_N; f++) {
        int y = top + 4 + f * ROW_H;

        l = ui_text(root, &ui_font_semi_14, UI_DIM, tr_id(labels[f]));
        lv_obj_set_pos(l, LBL_X, y + 8);
        cs.value[f] = ui_text(root, &ui_font_bold_18, UI_FG, "");
        lv_obj_set_pos(cs.value[f], VAL_X, y + 5);
        cs.kind[f] = ui_text(root, &ui_font_semi_12, UI_DIM, "");
        lv_obj_set_pos(cs.kind[f], KIND_X, y + 10);
        key(root, EDIT_X, y, 70, 34, on_edit, f, tr(STR_CS_EDIT));
    }
    key(root, KEYS_X, top + 4, 64, 34, on_cq, 0, tr(STR_CS_CQ));
    key(root, KEYS_X, top + 4 + ROW_H, 64, 34, on_rx, 0, tr(STR_CS_RX_CS));
    key(root, KEYS_X, top + 4 + 2 * ROW_H, 64, 34, on_direct, 0, tr(STR_CS_DIRECT));
    l = ui_text(root, &ui_font_semi_12, UI_DIM, tr(STR_CS_KEPT_FOR_D_STAR));
    lv_obj_set_pos(l, LBL_X, top + 4 + DV_CS_N * ROW_H + 2);
    ui_return_icon(key(root, KEYS_X, cs.h - UI_POPUP_RETURN_H - 6, 64, UI_POPUP_RETURN_H, on_return, 0, 0));
    cs.shown[0] = 1;                    /* nothing like it: the first update draws */
    cs_ui_update();
}

static void show(int f, const char *saved, const char *now, const char *kind)
{
    char t[DV_CS_LEN + 1];

    dv_cs_trim(saved[0] ? saved : now, DV_CS_LEN, t);
    if (!t[0])
        lv_strcpy(t, now[0] ? tr(STR_CS_BLANK) : tr(STR_CS_NONE));
    lv_label_set_text(cs.value[f], t);
    lv_obj_set_style_text_color(cs.value[f], ui_c(saved[0] ? UI_FG : UI_DIM), 0);
    lv_label_set_text(cs.kind[f], kind);
}

void cs_ui_update(void)
{
    struct dv_cs_header h;
    char saved[DV_CS_N][DV_CS_LEN + 1], sig[sizeof cs.shown];
    int k;

    if (!cs.root)
        return;
    header_now(&h);
    memset(sig, 0, sizeof sig);
    for (int f = 0; f < DV_CS_N; f++)
        cs_saved(f, saved[f]);
    for (int f = 0; f < DV_CS_N; f++)
        memcpy(sig + f * 12, saved[f], DV_CS_LEN);
    memcpy(sig + DV_CS_N * 12, h.my, DV_CS_LEN);    /* My Station's call, when MY is not set */
    if (!memcmp(sig, cs.shown, sizeof sig))
        return;
    memcpy(cs.shown, sig, sizeof sig);
    k = dv_cs_ur_kind(h.ur);
    show(DV_CS_UR, saved[DV_CS_UR], h.ur, saved[DV_CS_UR][0] ? dv_cs_ur_kind_name(k) : tr(STR_CS_NOT_SET_CQ));
    show(DV_CS_R1, saved[DV_CS_R1], h.r1, saved[DV_CS_R1][0] ? tr(STR_CS_ACCESS_REPEATER) : tr(STR_CS_NOT_SET_SIMPLEX));
    show(DV_CS_R2, saved[DV_CS_R2], h.r2,
         saved[DV_CS_R2][0] ? tr(STR_CS_GATEWAY) : saved[DV_CS_R1][0] ? tr(STR_CS_NOT_SET_BLANK) : tr(STR_CS_NOT_SET_SIMPLEX));
    show(DV_CS_MY, saved[DV_CS_MY], h.my, saved[DV_CS_MY][0] ? "" : h.my[0] ? tr(STR_CS_MY_STATION_S) : tr(STR_CS_NOT_SET));
    show(DV_CS_NOTE, saved[DV_CS_NOTE], "", "");
}

void cs_ui_closed(void)
{
    cs.root = cs.kbd_panel = cs.kbd_ta = cs.rx_panel = 0;
    cs.kbd_for = -1;
}

int cs_ui_back(void)
{
    if (cs.kbd_panel) {
        close_keyboard();
        return 1;
    }
    if (cs.rx_panel) {
        close_rx();
        return 1;
    }
    return 0;
}
