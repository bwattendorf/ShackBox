/* The JS8 screen: see js8_ui.h */
#include <string.h>
#include "gen_tx.h"
#include "js8_dict.h"
#include "js8_inbox.h"
#include "js8_rx.h"
#include "js8_tx.h"
#include "js8_ui.h"
#include "lib.h"
#include "ontime.h"
#include "radio.h"
#include "stn_touch.h"
#include "theme.h"
#include "tx_guard.h"
#include "kit_qso.h"

#define W        480
#define H        272
#define KEY_W    ((W - KEY_GAP) / K_N - KEY_GAP)
#define KEY_H    40
#define KEY_GAP  6
#define STEP_HZ  10                     /* a MULTI step */
#define OFFSET_HZ 1500                  /* OFFSET's */
#define LIST_Y   48
#define LIST_H   (H - LIST_Y - KEY_H - 34)
#define LINE_N   (JS8_LINE_TEXT + 24)   /* a line: time, SNR, Hz, text */

enum { K_SPEED, K_OFFSET, K_CLEAR, K_TX, K_STOP, K_EXIT, K_N };
_Static_assert(KEY_GAP + K_N * (KEY_W + KEY_GAP) <= W, "a key off the screen: EXIT was (2026-12-25)");
static const char *const key_text[K_N] = { "SPEED", "OFFSET", "CLEAR", "TX", "STOP", "EXIT" };

static int sub_i, offset = OFFSET_HZ;

static struct {
    lv_obj_t *root, *info, *list, *status, *note, *kbd_panel, *kbd_ta, *kbd_l;
    void (*exit)(void);
    uint32_t seq;
    int stopped;
    int from_box;                       /* TX's line holds a note */
    char from_box_text[JS8_BOX_TEXT];
    char info_shown[96], status_shown[96], note_text[96];
} o;

static char list[JS8_LINES * LINE_N];

/* INBOX (js8_inbox.h): the notes kept, and SEND for one. It lies over the
 * page, STOP too, so it opens only while nothing is being sent; SEND puts
 * the text in TX's line, whose OK sends as any other message. */
#define BOX_ROWS 4
#define BOX_ROW_H 42
enum { B_UP, B_DOWN, B_SEND, B_DELETE, B_RELAY, B_BACK };
static const char *const box_text[K_N] = { "UP", "DOWN", "SEND", "DELETE", "RELAY", "BACK" };
static struct js8_box box;
static struct {
    lv_obj_t *panel, *head, *row[BOX_ROWS], *row_l[BOX_ROWS], *foot, *del_l;
    uint32_t seq;
    int top, pick, sure;                /* DELETE touched once */
} b;
static char box_sending[JS8_BOX_TEXT];  /* the note on its way: SENT once it is over */

static lv_obj_t *text(lv_obj_t *p, const lv_font_t *f, uint32_t colour, int x, int y)
{
    lv_obj_t *l = lv_label_create(p);

    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(colour), 0);
    lv_label_set_text(l, "");
    lv_obj_set_pos(l, x, y);
    return l;
}

static void set(lv_obj_t *l, char *shown, const char *t)
{
    if (strcmp(shown, t)) {
        lv_snprintf(shown, 96, "%s", t);
        lv_label_set_text(l, shown);
    }
}

static void note(const char *s)
{
    lv_snprintf(o.note_text, sizeof o.note_text, "%s", s);
    lv_label_set_text(o.note, o.note_text);
}

static void close_line(void)
{
    if (o.kbd_panel)
        lv_obj_delete_async(o.kbd_panel);
    o.kbd_panel = o.kbd_ta = o.kbd_l = 0;
}

/* no time, and the PC gave one that is too old for the slots by now (rtos/ontime.h) */
static int pc_old(void)
{
    struct ontime t;

    return ontime_get(&t) == ONTIME_NONE && t.pc_old;
}

/* The status line @t of slots running, with @lead before it ("Listening:
 * 12 slots"). The slots on the PC's time and not the GPS's: that first
 * instead, with its age: "PC time, 12 min old: 12 slots", or "PC 12 min:
 * ..." where the line would be too long for the screen; the network's the
 * same ("Network time", "NET") */
static void whose_time(char *t, int size, const char *lead)
{
    struct ontime pc;
    char rest[96];
    unsigned min;
    int net;

    lv_snprintf(rest, sizeof rest, "%s", t);
    ontime_get(&pc);
    net = pc.src == ONTIME_NET;
    if (pc.src != ONTIME_PC && !net) {
        lv_snprintf(t, (size_t)size, "%s%s", lead, rest);
        return;
    }
    min = (unsigned)(pc.age_s / 60);
    lv_snprintf(t, (size_t)size, "%s time, %u min old: %s", net ? "Network" : "PC", min, rest);
    if (lv_text_get_width(t, (uint32_t)strlen(t), &ui_font_semi_14, 0) > W - 20)
        lv_snprintf(t, (size_t)size, "%s %u min: %s", net ? "NET" : "PC", min, rest);
}

static const char *why_text(int why)
{
    return why == TXG_LOCKED && js8_tx_locked() ? "JS8 TX: locked (bench check first)"
           : why == TXG_LOCKED && js8_tx_fits(sub_i, offset) ? "JS8 TX: the signal must be inside 300..2700 Hz"
           : why == TXG_NO_MODE ? "JS8 TX: USB only"
           : why == GEN_TX_NOT_READY && js8_utc_ms() < 0 && pc_old() ? "JS8 TX: PC time too old: send it again"
           : why == GEN_TX_NOT_READY && js8_utc_ms() < 0 ? "JS8 TX: no UTC time yet (the GPS's): no slots"
           : gen_tx_why_text(why);
}

static void on_line(lv_event_t *e)
{
    int why;

    if (lv_event_get_code(e) == LV_EVENT_READY && o.kbd_ta) {
        why = js8_tx_send(lv_textarea_get_text(o.kbd_ta), sub_i, offset, radio.hz, radio.mode);
        if (why != TXG_OK) {
            note(why_text(why));
            lv_label_set_text(o.kbd_l, why_text(why));  /* the note is under the keyboard */
            return;                     /* the line kept: try again */
        }
        o.stopped = 0;
        note("");
        /* a note goes as sent only if all of it was: edited or cut, it stays */
        if (o.from_box && !strcmp(lv_textarea_get_text(o.kbd_ta), o.from_box_text))
            strcpy(box_sending, o.from_box_text);
        else
            box_sending[0] = 0;
    }
    close_line();
}

/* TX's line; @start already in it (an INBOX note), or 0 */
static void open_line(const char *start)
{
    lv_obj_t *kb, *l;

    close_line();
    o.kbd_panel = lv_obj_create(o.root);
    lv_obj_set_size(o.kbd_panel, W, H);
    lv_obj_set_pos(o.kbd_panel, 0, 0);
    lv_obj_set_style_pad_all(o.kbd_panel, 0, 0);
    lv_obj_set_style_bg_color(o.kbd_panel, lv_color_hex(0x10141C), 0);
    l = o.kbd_l = text(o.kbd_panel, &lv_font_montserrat_14, 0x8890A0, 10, 4);
    o.from_box = start != 0;
    lv_snprintf(o.from_box_text, sizeof o.from_box_text, "%s", start ? start : "");
    lv_label_set_text(l, start && strlen(start) > JS8_TX_TEXT - 1
                             ? "JS8 TX: too long, cut to 40 letters: shorten it (OK sends)"
                             : "JS8 TX: the message to send (OK sends, 40 at most)");
    o.kbd_ta = lv_textarea_create(o.kbd_panel);
    lv_textarea_set_one_line(o.kbd_ta, true);
    lv_textarea_set_max_length(o.kbd_ta, JS8_TX_TEXT - 1);
    if (start)
        lv_textarea_set_text(o.kbd_ta, start);          /* cut to the line's length */
    lv_obj_set_size(o.kbd_ta, W - 20, 36);
    lv_obj_set_pos(o.kbd_ta, 10, 24);
    kb = lv_keyboard_create(o.kbd_panel);
    ui_keyboard_look(kb);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_UPPER);
    lv_obj_set_size(kb, W, H - 66);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, o.kbd_ta);
    lv_obj_add_event_cb(kb, on_line, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_line, LV_EVENT_CANCEL, 0);
}

/* ---- INBOX */
static int box_items(void)              /* the text asked for, then the notes */
{
    return (box.front[0] != 0) + box.n;
}

/* the item's text to send; *@from who left it, "" for the text asked for */
static const char *box_item(int i, const char **from, int *sent)
{
    if (box.front[0] && i-- == 0) {
        *from = "", *sent = 0;
        return box.front;
    }
    *from = box.note[i].from, *sent = box.note[i].sent;
    return box.note[i].text;
}

static void box_draw(void)
{
    char t[JS8_BOX_TEXT + 64];
    const char *from;
    int n = box_items(), sent;

    if (b.pick >= n)
        b.pick = n ? n - 1 : 0;
    if (b.top > b.pick)
        b.top = b.pick;
    if (b.top < b.pick - (BOX_ROWS - 1))
        b.top = b.pick - (BOX_ROWS - 1);
    lv_snprintf(t, sizeof t, "INBOX: %d note%s, %d asked for    RELAY %s", box.n, box.n == 1 ? "" : "s", box.waiting,
                box.relay ? "ON" : "OFF");
    lv_label_set_text(b.head, t);
    for (int r = 0; r < BOX_ROWS; r++) {
        int i = b.top + r;

        if (i >= n) {
            lv_obj_add_flag(b.row[r], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(b.row[r], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_bg_color(b.row[r], lv_color_hex(i == b.pick ? 0x205080 : 0x182030), 0);
        {
            const char *x = box_item(i, &from, &sent);

            if (from[0])
                lv_snprintf(t, sizeof t, "From %s%s\nfor %s", from, sent ? " (sent)" : "", x);
            else
                lv_snprintf(t, sizeof t, "Asked for: send it now\n%s", x);
        }
        lv_label_set_text(b.row_l[r], t);
    }
    lv_label_set_text(b.del_l, b.sure ? "SURE?" : box_text[B_DELETE]);
    lv_label_set_text(b.foot, n ? "SEND puts the note in the TX line; nothing goes out until you press OK"
                                : "No notes. Stations leave one with: YOURCALL MSG TO:CALL text");
}

static void box_close(void)
{
    if (b.panel)
        lv_obj_delete_async(b.panel);
    b.panel = 0;
}

static void box_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e), n = box_items(), sent, sure = 0;
    const char *from = "", *t = n ? box_item(b.pick, &from, &sent) : 0;

    switch (k) {
    case B_UP:
        b.pick -= b.pick > 0;
        break;
    case B_DOWN:
        b.pick += b.pick < n - 1;
        break;
    case B_SEND:
        if (t) {
            box_close();
            open_line(t);
            return;
        }
        break;
    case B_DELETE:                      /* touched twice */
        if (t && !b.sure)
            sure = 1;
        else if (t)
            js8_box_ask(from[0] ? JS8_BOX_DELETE : JS8_BOX_DROP, t);
        break;
    case B_RELAY:
        js8_box_ask(JS8_BOX_RELAY, 0);
        break;
    default:
        box_close();
        return;
    }
    b.sure = sure;
    box_draw();
}

static void box_row(lv_event_t *e)
{
    b.pick = b.top + (int)(intptr_t)lv_event_get_user_data(e);
    b.sure = 0;
    box_draw();
}

static void on_inbox(lv_event_t *e)
{
    (void)e;
    if (b.panel || js8_tx_busy())
        return;                         /* never over STOP */
    memset(&b, 0, sizeof b);
    b.seq = 1;                          /* odd: read at the next update */
    b.panel = lv_obj_create(o.root);
    lv_obj_set_size(b.panel, W, H);
    lv_obj_set_pos(b.panel, 0, 0);
    lv_obj_set_style_pad_all(b.panel, 0, 0);
    lv_obj_set_style_border_width(b.panel, 0, 0);
    lv_obj_set_style_radius(b.panel, 0, 0);
    lv_obj_set_style_bg_color(b.panel, lv_color_hex(0x10141C), 0);
    lv_obj_remove_flag(b.panel, LV_OBJ_FLAG_SCROLLABLE);
    b.head = text(b.panel, &lv_font_montserrat_14, 0xE8ECF4, 10, 8);
    for (int r = 0; r < BOX_ROWS; r++) {
        lv_obj_t *w = b.row[r] = lv_obj_create(b.panel);

        lv_obj_set_size(w, W - 12, BOX_ROW_H);
        lv_obj_set_pos(w, 6, 30 + r * (BOX_ROW_H + 2));
        lv_obj_set_style_pad_all(w, 3, 0);
        lv_obj_set_style_border_width(w, 0, 0);
        lv_obj_remove_flag(w, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(w, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(w, box_row, LV_EVENT_CLICKED, (void *)(intptr_t)r);
        b.row_l[r] = text(w, &lv_font_montserrat_14, 0xE8ECF4, 4, 0);
        lv_obj_set_width(b.row_l[r], W - 32);
        lv_obj_set_height(b.row_l[r], BOX_ROW_H - 6);
        lv_label_set_long_mode(b.row_l[r], LV_LABEL_LONG_CLIP);
    }
    b.foot = text(b.panel, &ui_font_semi_14, 0x8890A0, 10, 30 + BOX_ROWS * (BOX_ROW_H + 2) + 1);
    for (int k = 0; k < K_N; k++) {
        lv_obj_t *w = lv_button_create(b.panel), *l;

        lv_obj_set_size(w, KEY_W, KEY_H - 4);
        lv_obj_set_pos(w, KEY_GAP + k * (KEY_W + KEY_GAP), H - KEY_H);
        l = lv_label_create(w);
        lv_label_set_text(l, box_text[k]);
        lv_obj_center(l);
        lv_obj_add_event_cb(w, box_key, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        if (k == B_DELETE)
            b.del_l = l;
    }
    box_draw();
}

/* the gui tick: a note sent to its end is said so; the view if it changed */
static void box_update(void)
{
    if (box_sending[0] && !js8_tx_busy()) {
        if (o.stopped || js8_tx_refused() || js8_tx_last_why() != TXG_OK || js8_box_ask(JS8_BOX_SENT, box_sending) == 0)
            box_sending[0] = 0;
    }
    if (b.panel && b.seq != js8_box_seq()) {
        uint32_t s = js8_box_seq();

        if (js8_box_get(&box) == 0) {
            b.seq = s;
            b.sure = 0;
            box_draw();
        }
    }
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    switch (k) {
    case K_SPEED:
        if (js8_tx_busy())
            break;                      /* not while a message is going */
        sub_i = (sub_i + 1) % JS8_SUBS;
        js8_rx_on(1, sub_i);
        break;
    case K_OFFSET:
        if (!js8_tx_busy())
            offset = OFFSET_HZ;
        break;
    case K_CLEAR:
        js8_rx_clear();
        break;
    case K_TX:
        open_line(0);
        break;
    case K_STOP:
        if (js8_tx_busy()) {
            js8_tx_stop();
            o.stopped = 1;
        }
        break;
    case K_EXIT:
        if (o.exit)
            o.exit();
        break;
    default:
        break;
    }
}

/* LOG: the call the operator tapped in the messages (its current contact)
 * onto the shared confirm card, mode MFSK submode JS8; none tapped opens the
 * call entry. It keys nothing: JS8 transmit is TX/STOP through tx_guard. */
static void on_log(lv_event_t *e)
{
    char call[16];

    (void)e;
    stn_last_text_call(call, sizeof call);
    kit_qso_log(call, "MFSK", "JS8", "", "");
}

void js8_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *box, *title, *log, *log_l;

    memset(&o, 0, sizeof o);
    memset(&b, 0, sizeof b);
    box_sending[0] = 0;
    o.root = root;
    o.exit = exit;
    title = text(root, &lv_font_montserrat_20, 0xE8ECF4, 10, top + 6);
    lv_label_set_text(title, "JS8");
    o.info = text(root, &lv_font_montserrat_14, 0xE8ECF4, 70, top + 10);
    lv_obj_set_width(o.info, W - 70 - 130);  /* stops before the INBOX and LOG keys on the right */
    lv_label_set_long_mode(o.info, LV_LABEL_LONG_DOT);
    /* LOG on the top row's right, clear of the TX and STOP keys on the bottom */
    log = lv_button_create(root);
    lv_obj_set_size(log, 50, 28);
    lv_obj_set_pos(log, W - 56, top + 4);
    log_l = lv_label_create(log);
    lv_label_set_text(log_l, "LOG");
    lv_obj_center(log_l);
    lv_obj_add_event_cb(log, on_log, LV_EVENT_CLICKED, 0);
    log = lv_button_create(root);
    lv_obj_set_size(log, 64, 28);
    lv_obj_set_pos(log, W - 126, top + 4);
    log_l = lv_label_create(log);
    lv_label_set_text(log_l, "INBOX");
    lv_obj_center(log_l);
    lv_obj_add_event_cb(log, on_inbox, LV_EVENT_CLICKED, 0);
    kit_qso_set_busy(js8_tx_busy);      /* never over STOP while a message waits or is sent */
    box = lv_obj_create(root);
    lv_obj_set_size(box, W - 12, LIST_H);
    lv_obj_set_pos(box, 6, top + LIST_Y - 10);
    lv_obj_set_style_pad_all(box, 4, 0);
    lv_obj_set_style_bg_color(box, lv_color_hex(0x182030), 0);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);     /* clips the oldest off its top */
    o.list = text(box, &lv_font_montserrat_14, 0xE8ECF4, 0, 0);
    lv_label_set_long_mode(o.list, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(o.list, W - 24);
    lv_obj_align(o.list, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    stn_touch_text(o.list);             /* a call in the messages tapped: its station's page */
    o.status = text(root, &ui_font_semi_14, 0x8890A0, 10, top + LIST_Y - 10 + LIST_H + 2);  /* LANG.FNT's letters too */
    o.note = text(root, &lv_font_montserrat_14, 0xFFD060, 10, top + LIST_Y - 10 + LIST_H + 18);
    lv_obj_set_width(o.note, W - 20);
    for (int k = 0; k < K_N; k++) {
        lv_obj_t *b = lv_button_create(root), *l;

        lv_obj_set_size(b, KEY_W, KEY_H);
        lv_obj_set_pos(b, KEY_GAP + k * (KEY_W + KEY_GAP), H - KEY_H - KEY_GAP);
        if (k == K_STOP)
            lv_obj_set_style_bg_color(b, lv_color_hex(0xB02020), 0);
        l = lv_label_create(b);
        lv_label_set_text(l, key_text[k]);
        lv_obj_center(l);
        lv_obj_add_event_cb(b, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    }
    o.seq = 0xFFFFFFFFu;                /* drawn at once */
    if (js8_tx_locked())
        note("JS8 TX: locked (bench check first): receive only");
    js8_rx_on(1, sub_i);
}

/* the list, oldest first, so the newest is at the box's bottom */
static void draw_list(void)
{
    struct js8_line l;
    int n = 0, at = 0;

    while (n < JS8_LINES && js8_rx_line(n, &l) == 0)
        n++;
    list[0] = 0;
    for (int i = n - 1; i >= 0; i--) {
        uint32_t s;

        if (js8_rx_line(i, &l))
            continue;
        s = l.slot_s;
        at += lv_snprintf(list + at, sizeof list - (unsigned)at, "%s%02u:%02u:%02u %+d %u %s",
                          at ? "\n" : "", (unsigned)(s / 3600 % 24), (unsigned)(s / 60 % 60), (unsigned)(s % 60),
                          (int)l.snr_db, (unsigned)l.hz, l.text);
        if (at >= (int)sizeof list - 1)
            break;
    }
    lv_label_set_text(o.list, list);
}

void js8_ui_update(void)
{
    struct js8_rx_status s;
    const struct js8_sub *m = &js8_subs[sub_i];
    uint32_t seq;
    char t[96], dict[40];

    js8_tx_poll();                      /* the next frame at its slot; over after the last */
    if (!o.root)
        return;
    box_update();
    js8_rx_status(&s);
    js8_dict_text(dict, sizeof dict);
    seq = js8_rx_seq();
    if (seq != o.seq) {
        o.seq = seq;
        draw_list();
    }
    lv_snprintf(t, sizeof t, "%s  %d s  %d..%d Hz  TX %d Hz", m->name, (int)m->slot_s, s.lo_hz, s.hi_hz, offset);
    set(o.info, o.info_shown, t);
    if (js8_tx_busy() && js8_tx_frames()) {
        lv_snprintf(t, sizeof t, "Sending frame %d of %d (STOP ends it)", js8_tx_frame() + 1, js8_tx_frames());
        whose_time(t, sizeof t, "");
    } else if (js8_tx_busy()) {
        lv_snprintf(t, sizeof t, "Waiting for the next slot (STOP ends it)");
        whose_time(t, sizeof t, "");
    } else if (js8_tx_refused())
        lv_snprintf(t, sizeof t, "JS8 TX: this message cannot be sent in this speed");
    else if (o.stopped)
        lv_snprintf(t, sizeof t, "JS8 TX: stopped");
    else if (radio.mode != RADIO_USB)
        lv_snprintf(t, sizeof t, "JS8: put the radio in USB");
    else if (s.bad)
        lv_snprintf(t, sizeof t, "The receiver does not fit its memory");
    else if (!s.on)
        lv_snprintf(t, sizeof t, "Starting the receiver");
    else if (s.no_time && pc_old())
        lv_snprintf(t, sizeof t, "PC time too old: send it again; %s", dict);
    else if (s.no_time)
        lv_snprintf(t, sizeof t, "Waiting for UTC time (the GPS's); %s", dict);
    else {
        lv_snprintf(t, sizeof t, "%u slots, %d frames last; %s", (unsigned)s.slots, s.last_n < 0 ? 0 : s.last_n, dict);
        whose_time(t, sizeof t, "Listening: ");
    }
    set(o.status, o.status_shown, t);
}

void js8_ui_dial(int steps)
{
    if (!o.root || js8_tx_busy())
        return;
    offset += steps * STEP_HZ;
    offset = offset < JS8_TX_LOW_HZ ? JS8_TX_LOW_HZ : offset > JS8_TX_HIGH_HZ - 50 ? JS8_TX_HIGH_HZ - 50 : offset;
}

void js8_ui_closed(void)
{
    js8_tx_stop();                      /* nobody left to end it: now */
    o.kbd_panel = o.kbd_ta = o.kbd_l = 0;
    b.panel = 0;
    box_sending[0] = 0;
    o.root = 0;
    js8_rx_on(0, sub_i);
}
