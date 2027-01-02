/* MENU > PACKET > ARDOP: see ardop_ui.h. Keys only through ardop.c
 * (ardop_connect, ardop_disconnect, ardop_abort); nothing else here
 * transmits. */
#include "FreeRTOS.h"
#include "ardop.h"
#include "ardop_tx.h"
#include "ardop_ui.h"
#include "dig_cfg2.h"
#include "dig_ui.h"
#include "heap_room.h"
#include "kit_page.h"
#include "gen_tx_text.h"
#include "lang.h"
#include "lib.h"
#include "popup.h"
#include "shackbox_ardop.h"
#include "theme.h"
#include "tx_guard.h"

#define INFO_X 6
#define INFO_W (DIG_UI_KEYS_X - 12)
#define LINE_H 22
#define LINES  8
#define ANYWAY_MS 600                   /* the key has said ANYWAY this long: not a press meant for what it said before */

/* as last left: saved in the settings (dig_cfg2.h; a target that is not a
 * plain call, A-Z 0-9 '-', is kept only while the radio is on), read when
 * the page first opens after a start. Only the choice: nothing connects
 * or transmits from it (CONNECT is the operator's touch, tx_guard's) */
static char target[ARDOP_TARGET_MAX + 1];
static int bw = ARDOP_BW_DEFAULT, cfg_restored;

_Static_assert(DIG_CFG2_CALL_MAX == ARDOP_TARGET_MAX, "dig_cfg2 keeps a whole ARDOP target");
_Static_assert(DIG_CFG2_ARDOP_BW == ARDOP_BW_DEFAULT, "dig_cfg2's bandwidth default is ardop.h's");

static void cfg_save(void)
{
    struct dig_cfg2 c;

    dig_cfg2_load(&c);
    c.ardop.bw = bw;
    memcpy(c.ardop.target, target, sizeof target);
    dig_cfg2_store(&c);
}

static void cfg_restore(void)
{
    struct dig_cfg2 c;

    if (cfg_restored)
        return;
    cfg_restored = 1;
    dig_cfg2_load(&c);
    bw = c.ardop.bw;
    memcpy(target, c.ardop.target, sizeof target);
}

static struct {
    lv_obj_t *root, *line[LINES], *conn_l, *bw_l;
    lv_obj_t *kbd_panel, *kbd_ta;
    void (*exit)(void);
    int top, built, open, dirty;
    uint32_t anyway_at;                 /* the key says ANYWAY since */
    struct ardop_status shown;
} u;

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

static void close_kbd(void)
{
    if (u.kbd_panel)
        lv_obj_delete_async(u.kbd_panel);
    u.kbd_panel = u.kbd_ta = 0;
}

static void on_call_line(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_READY && u.kbd_ta) {
        const char *t = lv_textarea_get_text(u.kbd_ta);
        int n = 0;

        for (; t[n] && n < ARDOP_TARGET_MAX; n++)
            target[n] = t[n] >= 'a' && t[n] <= 'z' ? (char)(t[n] - 'a' + 'A') : t[n];
        target[n] = 0;
        cfg_save();
    }
    close_kbd();
    u.dirty = 1;
}

/* CALL: the station to call, typed */
static void on_call(lv_event_t *e)
{
    lv_obj_t *kb;
    int ph = lv_obj_get_height(u.root) - u.top - 4;

    (void)e;
    close_kbd();
    u.kbd_panel = ui_box(u.root, 0, u.top, LV_HOR_RES, ph);
    ui_panel_style(u.kbd_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(u.kbd_panel, LV_OBJ_FLAG_CLICKABLE);    /* touches stop here */
    lv_obj_set_pos(ui_text(u.kbd_panel, &ui_font_semi_14, UI_DIM, tr(STR_ARDOP_CALL_LINE)), 10, 4);
    u.kbd_ta = lv_textarea_create(u.kbd_panel);
    lv_textarea_set_one_line(u.kbd_ta, true);
    lv_textarea_set_max_length(u.kbd_ta, ARDOP_TARGET_MAX);
    lv_textarea_set_accepted_chars(u.kbd_ta, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-");
    lv_textarea_set_text(u.kbd_ta, target);
    lv_obj_set_size(u.kbd_ta, LV_HOR_RES - 20, 36);
    lv_obj_set_pos(u.kbd_ta, 10, 24);
    kb = lv_keyboard_create(u.kbd_panel);
    ui_keyboard_look(kb);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_UPPER);
    lv_obj_set_size(kb, LV_HOR_RES, ph - 66);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, u.kbd_ta);
    lv_obj_add_event_cb(kb, on_call_line, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_call_line, LV_EVENT_CANCEL, 0);
}

/* the bandwidth; while a call is held for a clear frequency ANYWAY: the
 * operator's own decision to call now (ardop.c, a touch) */
static void on_bw(lv_event_t *e)
{
    (void)e;
    if (u.shown.may_anyway) {
        if (u.open && lv_tick_elaps(u.anyway_at) >= ANYWAY_MS) {
            int why = ardop_call_anyway();

            if (why != TXG_OK)
                kit_note(why == TXG_LOCKED ? tr(STR_ARDOP_NOT_NOW) : gen_tx_why_tr(why));
        }
        return;
    }
    bw = bw == 200 ? 500 : bw == 500 ? 1000 : bw == 1000 ? 2000 : 200;
    cfg_save();
    u.dirty = 1;
}

/* CONNECT (DISCONNECT while a session runs): ardop.c's, the operator's touch */
static void on_connect(lv_event_t *e)
{
    int why;

    (void)e;
    if (!u.open)
        return;
    if (u.shown.state == ARDOP_CALLING || u.shown.state == ARDOP_CONNECTED) {
        ardop_disconnect();
        return;
    }
    if (!target[0]) {
        kit_note(tr(STR_ARDOP_NO_TARGET));
        return;
    }
    why = ardop_connect(target, bw);
    if (why != TXG_OK)
        kit_note(why == TXG_LOCKED && ardop_locked() ? tr(STR_ARDOP_LOCKED)
                     : why == TXG_LOCKED && u.shown.no_call ? tr(STR_ARDOP_NO_CALL)
                     : why == TXG_LOCKED || why == GEN_TX_BUSY || why == GEN_TX_NOT_READY ? tr(STR_ARDOP_NOT_NOW) : gen_tx_why_tr(why));
    u.dirty = 1;
}

/* STOP: at once, no ID */
static void on_stop(lv_event_t *e)
{
    (void)e;
    if (u.open)
        ardop_abort();
    u.dirty = 1;
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb, const char *name, lv_obj_t **lbl)
{
    lv_obj_t *k = ui_box(u.root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, h), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    if (name) {
        l = ui_text(k, strlen(name) > 6 ? &ui_font_semi_14 : &ui_font_bold_16, UI_FG, name);   /* CONNECT, inside its key */
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
        if (lbl)
            *lbl = l;
    }
    return k;
}

void ardop_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    cfg_restore();
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.top = top;
    for (int i = 0; i < LINES; i++) {
        lv_obj_t *l = ui_text(root, i ? &ui_font_semi_14 : &ui_font_bold_16, UI_FG, "");

        lv_obj_set_pos(l, INFO_X, top + 4 + i * LINE_H + (i ? 4 : 0));
        lv_obj_set_width(l, INFO_W);
        lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
        u.line[i] = l;
    }
    lv_label_set_long_mode(u.line[LINES - 1], LV_LABEL_LONG_WRAP);
    key(top + 4, 34, on_call, tr(STR_ARDOP_CALL), 0);
    key(top + 42, 34, on_bw, "", &u.bw_l);
    key(top + 80, 34, on_connect, tr(STR_ARDOP_CONNECT), &u.conn_l);
    key(top + 118, 34, on_stop, tr(STR_ARDOP_STOP), 0);
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, on_return, 0, 0));
    u.open = !ardop_open();
    u.built = 1;
    u.dirty = 1;
    ardop_ui_update();
}

static const char *state_text(const struct ardop_status *s)
{
    switch (s->state) {
    case ARDOP_CALLING:
        return s->wait == ARDOP_WAIT_BUSY ? tr(STR_ARDOP_ST_IN_USE)
               : s->wait == ARDOP_WAIT_LISTEN ? tr(STR_ARDOP_ST_LISTEN) : tr(STR_ARDOP_ST_CALLING);
    case ARDOP_CONNECTED:
        return tr(STR_ARDOP_ST_CONNECTED);
    case ARDOP_ENDING:
        return tr(STR_ARDOP_ST_ENDING);
    case ARDOP_IDLE:
        return tr(STR_ARDOP_ST_IDLE);
    }
    return tr(STR_ARDOP_ST_OFF);
}

/* line 6: a refusal of ours, else how the last session ended */
static const char *end_text(const struct ardop_status *s)
{
    if (s->why != TXG_OK)
        return gen_tx_why_tr(s->why);
    if (s->state != ARDOP_IDLE)
        return "";
    switch (s->end) {
    case ARDOP_END_NO_ANSWER:
        return tr(STR_ARDOP_END_NO_ANSWER);
    case ARDOP_END_BUSY:
        return tr(STR_ARDOP_END_BUSY);
    case ARDOP_END_BANDWIDTH:
        return tr(STR_ARDOP_END_BANDWIDTH);
    case ARDOP_END_CHANNEL:
        return tr(STR_ARDOP_END_CHANNEL);
    case ARDOP_END_DISC:
        return tr(STR_ARDOP_END_DISC);
    case ARDOP_END_TIMED_OUT:
        return tr(STR_ARDOP_END_TIMED_OUT);
    }
    return "";
}

static void draw(const struct ardop_status *s)
{
    char t[128];
    int session = s->state == ARDOP_CALLING || s->state == ARDOP_CONNECTED;

    if (!u.open)
        lv_snprintf(t, sizeof t, "%s", s->no_mem ? HEAP_NO_ROOM : tr(STR_ARDOP_ST_OFF));
    else
        lv_snprintf(t, sizeof t, "%s", state_text(s));
    lv_label_set_text(u.line[0], t);
    lv_obj_set_style_text_color(u.line[0], ui_c(s->on_air ? UI_RED : !u.open ? UI_AMBER : UI_FG), 0);
    lv_snprintf(t, sizeof t, tr(STR_ARDOP_TARGET), target[0] ? target : "-",
                s->remote[0] && session ? s->remote : "-");
    lv_label_set_text(u.line[1], t);
    lv_snprintf(t, sizeof t, tr(STR_ARDOP_BANDWIDTH), session ? s->bandwidth : bw);
    lv_label_set_text(u.line[2], t);
    lv_snprintf(t, sizeof t, tr(STR_ARDOP_FRAMES), s->frames_heard, s->quality, s->snr_db, s->frames_sent);
    lv_label_set_text(u.line[3], t);
    lv_label_set_text(u.line[4], s->on_air ? tr(STR_ARDOP_ON_AIR) : tr(STR_ARDOP_RECEIVING));
    lv_obj_set_style_text_color(u.line[4], ui_c(s->on_air ? UI_RED : UI_FG), 0);
    lv_label_set_text(u.line[5], s->in_session ? tr(STR_ARDOP_LIMIT_SESSION) : tr(STR_ARDOP_LIMIT_HOUR));
    lv_label_set_text(u.line[6], end_text(s));
    lv_obj_set_style_text_color(u.line[6], ui_c(UI_AMBER), 0);
    lv_label_set_text(u.line[7], s->no_call ? tr(STR_ARDOP_NO_CALL)
                      : s->id_state == ARDOP_ID_NOT_SENT ? tr(STR_ARDOP_ID_BY_HAND)
                      : ardop_locked() ? tr(STR_ARDOP_LOCKED) : "");
    lv_obj_set_style_text_color(u.line[7], ui_c(UI_AMBER), 0);
    lv_snprintf(t, sizeof t, "%d", bw);
    lv_label_set_text(u.bw_l, s->may_anyway ? tr(STR_ARDOP_ANYWAY) : t);
    lv_label_set_text(u.conn_l, session ? tr(STR_ARDOP_DISCONNECT) : tr(STR_ARDOP_CONNECT));
}

void ardop_ui_update(void)
{
    struct ardop_status s;

    if (!u.built)
        return;
    ardop_status(&s);
    if (u.dirty || memcmp(&s, &u.shown, sizeof s)) {
        u.dirty = 0;
        if (s.may_anyway && !u.shown.may_anyway)
            u.anyway_at = lv_tick_get();
        u.shown = s;
        draw(&s);
    }
}

void ardop_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    u.kbd_panel = u.kbd_ta = 0;         /* deleted with the page */
    if (u.open) {
        if (u.shown.state == ARDOP_CALLING || u.shown.state == ARDOP_CONNECTED || u.shown.state == ARDOP_ENDING)
            kit_note(tr(STR_ARDOP_ST_ENDING));
        ardop_close();                  /* a session ended in order (DISC, the ID), then the task */
    }
    u.open = 0;
}
