/* MENU > DIGITAL > CODE PLUG: see cp_ui.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "cp_card.h"
#include "cp_list.h"
#include "cp_state.h"
#include "cp_tune.h"
#include "cp_ui.h"
#include "dig_ui.h"
#include "gps.h"
#include "lang.h"
#include "lv_port.h"
#include "menu_ui.h"
#include "tx_guard.h"
#include "popup.h"
#include "theme.h"
#include "log.h"
#include "web_kbd_lv.h"

#undef LOG_TAG
#define LOG_TAG "cp"

#define LIST_X  2
#define LIST_W  (DIG_UI_KEYS_X - 8)
#define ROW_H   18
#define ROWS    CP_LIST_ROWS
#define LIST_Y  22                      /* under the title line */
#define SEL_BG  0x0E6A80                /* the row picked, as MEMORY's */

/* what a channel's answer is for */
enum { WANT_NONE, WANT_PICK };

static struct {
    lv_obj_t *root, *title, *row[ROWS], *row_l[ROWS], *status, *detail;
    lv_obj_t *kbd_panel, *kbd_ta;
    void (*exit)(void);
    int built, top, h;
    struct cp_ask q;                    /* the list shown (or being read) */
    struct cp_list l;
    int have, asking, picked, dirty;
    int want;                           /* WANT_*: a channel asked for */
    int card_shown, pct_shown;
    struct sbx_cp_channel ch;           /* the channel picked last; ch.ch 0 none */
    char note[CP_UI_NOTE];                    /* the status line, when not the page's own */
    TickType_t note_at;
    int lock_says;                      /* STR_*: nothing keys, or the locks not saved; 0 */
    struct cp_unlock unlock;            /* UNLOCK touched once (cp_tune.h) */
} u;

static const char *const kb_map[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", LV_SYMBOL_BACKSPACE, "\n",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "/", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
    "Z", "X", "C", "V", "B", "N", "M", "\n",
    LV_SYMBOL_CLOSE, LV_SYMBOL_LEFT, LV_SYMBOL_RIGHT, LV_SYMBOL_OK, "",
};

static const lv_buttonmatrix_ctrl_t kb_ctrl[] = {
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, LV_BUTTONMATRIX_CTRL_CHECKED | 6,
    4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4, 4, 4,
    4, 4, 4, 4, 4, 4, 4,
    LV_KEYBOARD_CTRL_BUTTON_FLAGS | 3, LV_BUTTONMATRIX_CTRL_CHECKED | 2,
    LV_BUTTONMATRIX_CTRL_CHECKED | 2, LV_KEYBOARD_CTRL_BUTTON_FLAGS | 3,
};

#define NOTE_MS 8000                    /* a note, without a code plug: then the card's state again */

/* anything but UNLOCK touched: its first touch forgotten */
static void not_unlock(void)
{
    memset(&u.unlock, 0, sizeof u.unlock);
}

void cp_ui_note(const char *t)
{
    lv_snprintf(u.note, sizeof u.note, "%s", t);
    u.note_at = xTaskGetTickCount();
    u.dirty = 1;
}

/* the list @q asked for (shown when it comes) */
static void show(const struct cp_ask *q)
{
    not_unlock();
    u.q = *q;
    u.have = 0;
    u.picked = -1;
    u.note[0] = 0;
    cp_list_cancel();                   /* a question still under way: this one instead */
    u.want = WANT_NONE;
    u.asking = cp_list_ask(&u.q) == 0;
    u.dirty = 1;
}

static void show_kind(int kind)
{
    struct cp_ask q;

    memset(&q, 0, sizeof q);
    q.kind = (uint8_t)kind;
    show(&q);
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void on_zones(lv_event_t *e)
{
    (void)e;
    show_kind(CPL_ZONES);
}

static void on_site(lv_event_t *e)
{
    struct cp_ask q;

    (void)e;
    not_unlock();
    if (!u.ch.ch || !u.ch.site[0]) {
        cp_ui_note(tr(STR_CP_NO_SITE));
        return;
    }
    memset(&q, 0, sizeof q);
    q.kind = CPL_SITE;
    lv_snprintf(q.text, sizeof q.text, "%s", u.ch.site);
    show(&q);
}

static void on_near(lv_event_t *e)
{
    struct cp_ask q;

    (void)e;
    not_unlock();
    if (!gps.on) {
        cp_ui_note(tr(STR_CP_GPS_OFF));
        return;
    }
    if (!gps.fix) {
        cp_ui_note(tr(STR_CP_NO_FIX));
        return;
    }
    memset(&q, 0, sizeof q);
    q.kind = CPL_NEAR;
    q.lat_e6 = gps.lat_e6;
    q.lon_e6 = gps.lon_e6;
    show(&q);
}

/* the next page, or the first after the last */
static void page_by(int dir)
{
    struct cp_ask q = u.q;

    if (!u.have)
        return;
    if (dir > 0)
        q.skip = u.l.more ? q.skip + ROWS : 0;
    else if (q.skip)
        q.skip = q.skip >= ROWS ? q.skip - ROWS : 0;
    else
        return;
    show(&q);
    u.picked = dir > 0 ? 0 : ROWS - 1;
}

static void on_more(lv_event_t *e)
{
    (void)e;
    page_by(1);
}

/* UNLOCK: a receive-only lock let go, by the operator, touched twice on
 * the panel (cp_tune.h says which, and when that counts) */
static void on_unlock(lv_event_t *e)
{
    char t[sizeof u.note];
    unsigned long lo, hi;

    (void)e;
    switch (cp_tune_unlock(&u.unlock, xTaskGetTickCount() * portTICK_PERIOD_MS, lv_port_hand())) {
    case CPU_NONE:
        cp_ui_note(tr(STR_CP_NO_LOCK));
        break;
    case CPU_AGAIN:
        lo = u.unlock.lo;
        hi = u.unlock.hi;
        if (u.unlock.what == TXG_CP_U_CHANNEL)
            lv_snprintf(t, sizeof t, tr(STR_CP_UNLOCK_CH), lo / 1000000, lo % 1000000 / 1000);
        else if (u.unlock.what == TXG_CP_U_OLD)
            lv_snprintf(t, sizeof t, tr(STR_CP_UNLOCK_OLD), lo / 1000000, lo % 1000000 / 1000);
        else if (u.unlock.what == TXG_CP_U_ALL)
            lv_snprintf(t, sizeof t, "%s", tr(STR_CP_UNLOCK_ALL));
        else
            lv_snprintf(t, sizeof t, tr(STR_CP_UNLOCK_AGAIN), lo / 1000000, lo % 1000000 / 1000,
                        hi / 1000000, hi % 1000000 / 1000);
        cp_ui_note(t);
        break;
    case CPU_MORE:
        LOGI("code plug: a receive-only lock let go (UNLOCK), another there still");
        cp_ui_note(tr(STR_CP_UNLOCK_MORE));
        break;
    case CPU_BUSY:
        cp_ui_note(tr(STR_CP_PICK_BUSY));
        break;
    case CPU_HAND:
        LOGW("code plug: UNLOCK refused, not a touch on the radio's own screen");
        cp_ui_note(tr(STR_CP_UNLOCK_HAND));
        break;
    default:
        LOGI("code plug: a receive-only lock or channel let go (UNLOCK)");
        cp_ui_note(tr(STR_CP_UNLOCKED));
        break;
    }
}

/* ---- the callsign keyboard */

static void close_keyboard(void)
{
    if (u.kbd_panel)
        lv_obj_delete_async(u.kbd_panel);
    u.kbd_panel = u.kbd_ta = 0;
}

static void on_kbd(lv_event_t *e)
{
    struct cp_ask q;

    if (lv_event_get_code(e) == LV_EVENT_READY && u.kbd_ta) {
        memset(&q, 0, sizeof q);
        q.kind = CPL_CALLS;
        lv_snprintf(q.text, sizeof q.text, "%s", lv_textarea_get_text(u.kbd_ta));
        show(&q);
    }
    close_keyboard();
}

static void on_call(lv_event_t *e)
{
    lv_obj_t *t, *kb;
    int ph = u.h - u.top - 4;

    (void)e;
    close_keyboard();
    u.kbd_panel = ui_box(u.root, 0, u.top, LV_HOR_RES, ph);
    ui_panel_style(u.kbd_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(u.kbd_panel, LV_OBJ_FLAG_CLICKABLE);       /* touches stop here */
    t = ui_text(u.kbd_panel, &ui_font_semi_14, UI_DIM, tr(STR_CP_CALL_PROMPT));
    lv_obj_set_pos(t, 10, 4);
    u.kbd_ta = lv_textarea_create(u.kbd_panel);
    lv_textarea_set_one_line(u.kbd_ta, true);
    lv_textarea_set_accepted_chars(u.kbd_ta, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/");
    lv_textarea_set_max_length(u.kbd_ta, CP_LIST_PREFIX - 1);
    lv_textarea_set_text(u.kbd_ta, u.q.kind == CPL_CALLS ? u.q.text : "");
    lv_obj_set_style_text_font(u.kbd_ta, &ui_font_bold_16, 0);
    lv_obj_set_size(u.kbd_ta, LV_HOR_RES - 20, 36);
    lv_obj_set_pos(u.kbd_ta, 10, 24);
    kb = lv_keyboard_create(u.kbd_panel);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_USER_1, kb_map, kb_ctrl);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_USER_1);
    lv_obj_set_size(kb, LV_HOR_RES, ph - 66);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, u.kbd_ta);
    web_kbd_enter_ok(kb);              /* its OK sends nothing (web_kbd_lv.h) */
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_kbd, LV_EVENT_CANCEL, 0);
}

/* ---- a row touched */

static void touch(int i)
{
    const struct cp_row *r;
    struct cp_ask q;

    not_unlock();
    if (!u.have || i < 0 || i >= u.l.n)
        return;
    u.picked = i;
    u.dirty = 1;
    r = &u.l.row[i];
    memset(&q, 0, sizeof q);
    if (r->what == CPR_ALL) {
        show_kind(CPL_ALL);
    } else if (r->what == CPR_ZONE) {
        q.kind = CPL_ZONE;
        q.index = r->ch;
        show(&q);
    } else if (r->what == CPR_CHANNEL) {
        if (u.asking)
            return;                     /* the list is still being read */
        q.kind = CPL_CHANNEL;           /* the channel whole: picked when it comes */
        q.index = r->ch;
        cp_list_cancel();
        if (cp_list_ask(&q) == 0)
            u.want = WANT_PICK;
    }
}

static void on_row(lv_event_t *e)
{
    touch((int)(intptr_t)lv_event_get_user_data(e));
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

void cp_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    memset(&u, 0, sizeof u);
    lv_obj_update_layout(root);
    u.h = lv_obj_get_height(root);
    u.root = root;
    u.top = top;
    u.exit = exit;
    u.picked = -1;
    u.card_shown = u.pct_shown = -1;
    u.title = clipped(root, LIST_X + 4, top + 2, LIST_W - 8, &ui_font_bold_16, UI_FG);
    for (int i = 0; i < ROWS; i++) {
        lv_obj_t *b = ui_box(root, LIST_X, top + LIST_Y + i * ROW_H, LIST_W, ROW_H);

        lv_obj_set_style_bg_color(b, ui_c(SEL_BG), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        u.row[i] = b;
        u.row_l[i] = clipped(b, 4, 2, LIST_W - 8, &ui_font_semi_12, UI_FG);
    }
    u.status = ui_text(root, &ui_font_semi_12, UI_FG, "");
    lv_label_set_long_mode(u.status, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(u.status, LIST_W - 8);
    lv_obj_set_pos(u.status, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 4);
    u.detail = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_label_set_long_mode(u.detail, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(u.detail, LIST_W - 8);
    lv_obj_set_pos(u.detail, LIST_X + 4, top + LIST_Y + ROWS * ROW_H + 20);
    key(top + 4, 28, on_zones, tr(STR_CP_ZONES));
    key(top + 34, 28, on_site, tr(STR_CP_SITE));
    key(top + 64, 28, on_call, tr(STR_CP_CALL));
    key(top + 94, 28, on_near, tr(STR_CP_NEAR));
    key(top + 124, 28, on_more, tr(STR_CP_MORE));
    key(top + 154, 28, on_unlock, tr(STR_CP_UNLOCK));
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, on_return, 0));
    u.built = 1;
    show_kind(CPL_ZONES);
    cp_ui_update();
}

/* ---- drawing */

static void draw_title(void)
{
    char t[96];

    switch (u.q.kind) {
    case CPL_ZONES: lv_snprintf(t, sizeof t, "%s", tr(STR_CP_T_ZONES)); break;
    case CPL_ALL:   lv_snprintf(t, sizeof t, "%s", tr(STR_CP_T_ALL)); break;
    case CPL_ZONE:  lv_snprintf(t, sizeof t, tr(STR_CP_T_ZONE), u.have ? u.l.title : ""); break;
    case CPL_SITE:  lv_snprintf(t, sizeof t, tr(STR_CP_T_SITE), u.q.text); break;
    case CPL_CALLS: lv_snprintf(t, sizeof t, tr(STR_CP_T_CALLS), u.q.text[0] ? u.q.text : "*"); break;
    default:        lv_snprintf(t, sizeof t, "%s", tr(STR_CP_T_NEAR)); break;
    }
    if (u.have && u.l.n) {
        int n = lv_strlen(t);

        if (u.l.total)
            lv_snprintf(t + n, sizeof t - n, "   %lu-%lu / %lu", (unsigned long)u.l.skip + 1,
                        (unsigned long)(u.l.skip + u.l.n), (unsigned long)u.l.total);
        else
            lv_snprintf(t + n, sizeof t - n, "   %lu-%lu%s", (unsigned long)u.l.skip + 1,
                        (unsigned long)(u.l.skip + u.l.n), u.l.more ? " +" : "");
    }
    lv_label_set_text(u.title, t);
}

static void draw_rows(void)
{
    int n = u.have ? u.l.n : 0;

    if (u.picked >= n)
        u.picked = n - 1;
    for (int i = 0; i < ROWS; i++) {
        lv_label_set_text(u.row_l[i], i < n ? u.l.row[i].text : "");
        lv_obj_set_style_bg_opa(u.row[i], i < n && i == u.picked ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

/* the note (what a touch did, or asks); else nothing keys, or the locks not
 * saved; else the card's state, else the list's */
static void draw_status(void)
{
    char t[sizeof u.note];
    int st = cp_card_state(), bad = 1;

    if (u.note[0])
        lv_snprintf(t, sizeof t, "%s", u.note);
    else if (u.lock_says)
        lv_snprintf(t, sizeof t, "%s", tr_id(u.lock_says));
    else if (st == CPC_NONE)
        lv_snprintf(t, sizeof t, "%s", tr(STR_CP_NO_FILE));
    else if (st == CPC_CHECKING)
        lv_snprintf(t, sizeof t, tr(STR_CP_CHECKING), cp_card_percent()), bad = 0;
    else if (st == CPC_BAD)
        lv_snprintf(t, sizeof t, tr(STR_CP_REFUSED), cp_card_why_text());
    else if (u.asking || cp_list_state() == CPL_BUSY)
        lv_snprintf(t, sizeof t, "%s", tr(STR_CP_READING)), bad = 0;
    else if (u.have && !u.l.n)
        lv_snprintf(t, sizeof t, "%s", tr(STR_CP_EMPTY)), bad = 0;
    else
        t[0] = 0, bad = 0;
    lv_label_set_text(u.status, t);
    lv_obj_set_style_text_color(u.status, ui_c(bad ? UI_AMBER : UI_FG), 0);
}

static void draw_detail(void)
{
    char t[CP_UI_NOTE];

    if (u.ch.ch)
        lv_snprintf(t, sizeof t, tr(STR_CP_PICKED), u.ch.ch, u.ch.name, u.ch.site[0] ? u.ch.site : "-",
                    u.ch.comment);
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_CP_NOTE));
    lv_label_set_text(u.detail, t);
    lv_obj_update_layout(u.status);     /* more than a line of status: in the detail's place */
    if (lv_obj_get_height(u.status) > ui_font_semi_12.line_height)
        lv_obj_add_flag(u.detail, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_remove_flag(u.detail, LV_OBJ_FLAG_HIDDEN);
}

/* ", " and @b after what @t holds */
static void join(char *t, int size, const char *b)
{
    int n = lv_strlen(t);

    lv_snprintf(t + n, size - n, "%s%s", n ? ", " : "", b);
}

/* a channel's answer: picked, the radio set to it (cp_tune.h), said */
static void picked(const struct sbx_cp_channel *c)
{
    char t[sizeof u.note], parts[200] = "";
    unsigned ns = 0;
    int n;

    u.ch = *c;
    u.dirty = 1;
    if ((n = cp_tune(c, &ns)) != 0) {
        if (n == -2)
            lv_snprintf(t, sizeof t, "%s", tr(STR_CP_TRANSMITTING));
        else if (n == -3)
            lv_snprintf(t, sizeof t, "%s", tr(STR_CP_PICK_BUSY));
        else if (n == -4)
            lv_snprintf(t, sizeof t, tr(STR_CP_FULL), TXG_CP_LOCKS);
        else
            lv_snprintf(t, sizeof t, tr(STR_CP_CANNOT_TUNE), c->ch, c->name);
        cp_ui_note(t);
        menu_ui_note(t);
        return;
    }
    if (ns & CPT_N_SHIFT)
        join(parts, sizeof parts, tr(STR_CP_N_SHIFT));
    if (ns & CPT_N_TONE)
        join(parts, sizeof parts, tr(STR_CP_N_TONE));
    if (ns & CPT_N_DV)
        join(parts, sizeof parts, tr(STR_CP_N_DV));
    if (ns & CPT_N_ROUTE)
        join(parts, sizeof parts, tr(STR_CP_N_ROUTE));
    if (ns & CPT_N_NARROW)
        join(parts, sizeof parts, tr(STR_CP_N_NARROW));
    if (ns & CPT_N_RPT)
        join(parts, sizeof parts, tr(STR_CP_N_RPT));
    if ((c->flags & SBX_CP_FLAG_TX_OFF) || !c->tx_hz) {
        lv_snprintf(t, sizeof t, tr(STR_CP_TUNED_RX), c->ch, c->name);
        n = lv_strlen(t);
        if (parts[0])
            lv_snprintf(t + n, sizeof t - n, tr(STR_CP_NOT_SET), parts);
    } else if (ns & CPT_RX_ONLY) {
        lv_snprintf(t, sizeof t, tr(STR_CP_TUNED_RX_PARTS), c->ch, c->name, parts);
    } else {
        lv_snprintf(t, sizeof t, tr(STR_CP_TUNED), c->ch, c->name);
    }
    if (ns & CPT_STILL) {
        n = lv_strlen(t);
        lv_snprintf(t + n, sizeof t - n, "%s", tr(STR_CP_STILL));
    }
    cp_ui_note(t);
    menu_ui_note(t);
}

void cp_ui_update(void)
{
    int st, card, says;

    if (!u.built)
        return;
    card = cp_card_state();
    says = tx_guard_cp_held() ? STR_CP_HELD : cp_state_unsaved() ? STR_CP_UNSAVED : 0;
    if (says != u.lock_says) {
        u.lock_says = says;
        u.dirty = 1;
    }
    if (u.note[0] && (card != CPC_READY || says) && xTaskGetTickCount() - u.note_at > pdMS_TO_TICKS(NOTE_MS)) {
        u.note[0] = 0;
        u.dirty = 1;
    }
    if (card != u.card_shown || (card == CPC_CHECKING && cp_card_percent() != u.pct_shown)) {
        if (card == CPC_READY && u.card_shown != CPC_READY)
            show(&u.q);                 /* a code plug now: the list asked again */
        if (card != CPC_READY) {
            u.have = 0;                 /* nothing listed: the card's state says why */
            u.l.n = 0;
            u.ch.ch = 0;
        }
        u.card_shown = card;
        u.pct_shown = cp_card_percent();
        u.dirty = 1;
    }
    if (card == CPC_READY && !u.have && !u.asking && cp_list_state() != CPL_BUSY && u.want == WANT_NONE)
        u.asking = cp_list_ask(&u.q) == 0;
    st = cp_list_state();
    if (st == CPL_DONE && u.want != WANT_NONE) {
        struct sbx_cp_channel c;

        if (cp_list_take_channel(&c) == 0)
            picked(&c);
        u.want = WANT_NONE;
    } else if (st == CPL_DONE && u.asking) {
        if (cp_list_take(&u.l) == 0) {
            u.have = 1;
            if (u.picked >= u.l.n)
                u.picked = u.l.n - 1;
        }
        u.asking = 0;
        u.dirty = 1;
    } else if (st == CPL_FAULT || st == CPL_NOPLUG) {
        cp_list_cancel();
        if (u.want == WANT_NONE) {
            u.asking = 0;
            u.have = 1;                 /* shown as empty, the card's state above it */
            u.l.n = 0;
        }
        u.want = WANT_NONE;
        if (st == CPL_FAULT)
            cp_ui_note(tr(STR_CP_CARD_ERROR));
        u.dirty = 1;
    }
    if (u.dirty) {
        u.dirty = 0;
        draw_title();
        draw_rows();
        draw_status();
        draw_detail();
    }
}

void cp_ui_dial(int steps)
{
    if (!u.built || !steps || !u.have)
        return;
    u.picked += steps;
    if (u.picked >= u.l.n) {
        if (u.l.more) {
            page_by(1);
            return;
        }
        u.picked = u.l.n - 1;
    }
    if (u.picked < 0) {
        if (u.l.skip) {
            page_by(-1);
            return;
        }
        u.picked = u.l.n ? 0 : -1;
    }
    u.dirty = 1;
}

void cp_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    u.kbd_panel = u.kbd_ta = 0;         /* deleted with the root */
    cp_list_cancel();                   /* a question under way dropped */
}
