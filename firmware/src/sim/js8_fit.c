/* The label-fit harness of JS8.BIN's page (tools/test_label_fit.py), as
 * sim/label_fit.c is for the receive-only apps: app/js8_ui.c with the real
 * LVGL and fonts, the receiver, the sender and the radio stood in for. Each
 * speed at its widest, each thing the status line says about the JSC
 * dictionary, whose time the slots run on (the GPS's, the PC's at its
 * oldest, the PC's too old), and the LOG key beside them: fit.c's faults for each screen,
 * "cut: ..." for a line that dots end, "wide: ..." for one past the screen,
 * then the LOG key itself: nothing under it, and it does not open its card
 * while a message is being sent (the card would lie over STOP). Ends with
 * "js8: N screens, M wrong". */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "gen_tx.h"
#include "js8_dict.h"
#include "js8_inbox.h"
#include "js8_rx.h"
#include "js8_tx.h"
#include "js8_ui.h"
#include "kit_qso.h"
#include "lang.h"
#include "lvgl.h"
#include "ontime.h"
#include "radio.h"
#include "sim.h"
#include "stn_touch.h"
#include "tx_guard.h"

/* ------------------------------------------------------- stood in for */
uint32_t sim_ms;
struct radio_state radio;
static struct js8_rx_status st;
static const char *dict_says = "";
static int sending, logged;
static int (*busy)(void);
static struct ontime time_says = { .src = ONTIME_GPS };     /* whose time the slots run on (rtos/ontime.h) */
enum ontime_src ontime_get(struct ontime *o) { *o = time_says; return o->src; }

const struct js8_sub js8_subs[JS8_SUBS] = {
    { 0, 15, 500, 1920, "Normal" }, { 1, 10, 200, 1200, "Fast" },
    { 2, 6, 100, 600, "Turbo" }, { 3, 30, 500, 3840, "Slow" },
};
void js8_rx_on(int on, int sub_i) { (void)on; (void)sub_i; }
int js8_rx_line(int i, struct js8_line *l)
{
    if (i)
        return -1;
    *l = (struct js8_line){ .slot_s = 86399, .snr_db = -24, .hz = 2650 };
    strcpy(l->text, "W1BAW: HELLO FROM THE BENCH");
    return 0;
}
uint32_t js8_rx_seq(void) { return 1; }
void js8_rx_clear(void) { }
void js8_rx_status(struct js8_rx_status *s) { *s = st; }
int32_t js8_utc_ms(void) { return 0; }
int js8_tx_fits(int s, int hz) { (void)s; (void)hz; return 1; }
int js8_tx_send(const char *t, int s, int b, uint32_t hz, int m)
{ (void)t; (void)s; (void)b; (void)hz; (void)m; return TXG_LOCKED; }
void js8_tx_poll(void) { }
void js8_tx_stop(void) { sending = 0; }
int js8_tx_busy(void) { return sending; }
int js8_tx_frame(void) { return 8; }
int js8_tx_frames(void) { return 9; }
int js8_tx_refused(void) { return 0; }
int js8_tx_locked(void) { return 1; }
int js8_tx_last_why(void) { return TXG_OK; }
static struct js8_box box;
static uint32_t box_at = 2;
static int asked_what;
static char asked_text[JS8_BOX_TEXT];
int js8_box_ask(int what, const char *t)
{ asked_what = what; snprintf(asked_text, sizeof asked_text, "%s", t ? t : ""); return 0; }
uint32_t js8_box_seq(void) { return box_at; }
int js8_box_get(struct js8_box *o) { *o = box; return 0; }
const char *gen_tx_why_text(int why) { (void)why; return "?"; }
void js8_dict_text(char *out, int size) { snprintf(out, (size_t)size, "%s", dict_says); }
void stn_touch_text(lv_obj_t *l) { (void)l; }
void stn_last_text_call(char *out, int cap) { snprintf(out, (size_t)cap, "W1BAW"); }
void rtos_recover(const char *why) { printf("wrong: LVGL stopped: %s\n", why); for (;;) ; }
void kit_qso_set_busy(int (*f)(void)) { busy = f; }
/* kit_qso.c's rule: not while the app says it sends */
void kit_qso_log(const char *call, const char *mode, const char *sub, const char *s, const char *r)
{
    (void)call; (void)mode; (void)sub; (void)s; (void)r;
    if (!busy || !busy())
        logged++;
}

/* ------------------------------------------------------- the screen */
static uint16_t draw_buffer[480 * 40];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { (void)a; (void)p; lv_display_flush_ready(d); }
static uint32_t tick(void) { return sim_ms; }

static int screens, wrong;

/* every label right on the screen: not cut, not past its right edge */
static int lines_fit(lv_obj_t *root)
{
    int bad = 0;

    for (uint32_t i = 0; i < lv_obj_get_child_count(root); i++) {
        lv_obj_t *o = lv_obj_get_child(root, (int32_t)i);
        const char *t;
        size_t n;

        if (!lv_obj_check_type(o, &lv_label_class))
            continue;
        t = lv_label_get_text(o);
        n = strlen(t);
        if (n > 3 && !strcmp(t + n - 3, "..."))
            printf("cut: '%s'\n", t), bad++;
        if (lv_obj_get_x2(o) > 480)
            printf("wide: '%s' to %d\n", t, (int)lv_obj_get_x2(o)), bad++;
    }
    return bad;
}

static void look(const char *what)
{
    int bad;

    js8_ui_update();
    bad = sim_fit_all();
    bad += lines_fit(lv_screen_active());
    if (bad)
        printf("wrong: %s\n", what);
    screens++;
    wrong += bad != 0;
}

/* the key with caption @t on @o */
static lv_obj_t *key(lv_obj_t *o, const char *t)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        lv_obj_t *b = lv_obj_get_child(o, (int32_t)i);

        if (lv_obj_check_type(b, &lv_button_class) &&
            !strcmp(lv_label_get_text(lv_obj_get_child(b, 0)), t))
            return b;
    }
    return 0;
}

/* (theme.c's: a look, nothing the fit measures) */
void ui_keyboard_look(lv_obj_t *kb)
{
    (void)kb;
}

static void click(lv_obj_t *o)
{
    if (o)
        lv_obj_send_event(o, LV_EVENT_CLICKED, 0);
    else
        printf("wrong: a key is missing\n"), wrong++;
}

static void must(int ok, const char *what)
{
    if (!ok)
        printf("wrong: %s\n", what), wrong++;
}

/* 1: a line on @root holds @part */
static int says_so(lv_obj_t *root, const char *part)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(root); i++) {
        lv_obj_t *o = lv_obj_get_child(root, (int32_t)i);

        if (lv_obj_check_type(o, &lv_label_class) && strstr(lv_label_get_text(o), part))
            return 1;
    }
    return 0;
}

/* INBOX: empty, full, SEND into TX's line, DELETE only when touched twice */
static void inbox(lv_obj_t *scr)
{
    lv_obj_t *p;
    uint32_t kids = lv_obj_get_child_count(scr);

    sending = 1;
    click(key(scr, "INBOX"));
    must(lv_obj_get_child_count(scr) == kids, "INBOX opens over STOP while a message is sent");
    sending = 0;
    click(key(scr, "INBOX"));
    p = lv_obj_get_child(scr, -1);      /* over the whole page: what lies under it is not looked at */
    for (uint32_t i = 0; i < kids; i++)
        lv_obj_add_flag(lv_obj_get_child(scr, (int32_t)i), LV_OBJ_FLAG_HIDDEN);
    look("INBOX, no notes");
    box = (struct js8_box){ .n = JS8_BOX_N, .relay = 1, .waiting = 8 };
    strcpy(box.front, "Q3CCC MSG WELCOME BACK");
    for (int i = 0; i < JS8_BOX_N; i++) {
        strcpy(box.note[i].from, "WW8WWW/MMMMMMMMM");
        snprintf(box.note[i].text, sizeof box.note[i].text, "Q%dCCC MSG MEET ON THE REPEATER AT NOON", i);
        box.note[i].sent = i & 1;
    }
    box_at += 2;
    look("INBOX, full");
    click(key(p, "DOWN"));
    asked_what = 0;
    click(key(p, "DELETE"));
    must(!asked_what, "DELETE at the first touch");
    look("INBOX, DELETE touched once");
    click(key(p, "SURE?"));
    must(asked_what == JS8_BOX_DELETE && !strcmp(asked_text, box.note[0].text), "DELETE: not the note picked");
    for (uint32_t i = 0; i < kids; i++)
        lv_obj_remove_flag(lv_obj_get_child(scr, (int32_t)i), LV_OBJ_FLAG_HIDDEN);
    click(key(p, "UP"));
    click(key(p, "DELETE"));
    click(key(p, "SURE?"));
    must(asked_what == JS8_BOX_DROP && !strcmp(asked_text, box.front), "DELETE: not the text asked for");
    click(key(p, "RELAY"));
    must(asked_what == JS8_BOX_RELAY, "RELAY");
    asked_what = 0;
    click(key(p, "SEND"));
    lv_timer_handler();
    must(!asked_what && !sending, "SEND did more than open the line");
    p = lv_obj_get_child(scr, -1);
    must(lv_obj_check_type(lv_obj_get_child(p, 1), &lv_textarea_class) &&
         !strcmp(lv_textarea_get_text(lv_obj_get_child(p, 1)), box.front), "SEND: the note is not in TX's line");
    lv_obj_send_event(lv_obj_get_child(p, 2), LV_EVENT_CANCEL, 0);
    js8_ui_update();
    must(!asked_what, "CANCEL: the note told as sent");
    lv_timer_handler();
}

int main(void)
{
    /* what js8_dict_text says (ui/lang/en.txt), LOADING at its longest */
    static const char *const says[] = {
        STR_JS8_DICT_LOADED_EN, "dictionary loading 100%", STR_JS8_DICT_WAIT_EN, STR_JS8_DICT_NONE_EN,
        STR_JS8_DICT_BAD_EN, STR_JS8_DICT_CARD_EN, STR_JS8_DICT_ROOM_EN,
    };
    lv_display_t *disp;
    lv_obj_t *scr, *log, *stop;
    lv_area_t a, b;

    lv_init();
    lv_tick_set_cb(tick);
    disp = lv_display_create(480, 272);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp, draw_buffer, 0, sizeof draw_buffer, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush);

    radio.mode = RADIO_USB;
    st = (struct js8_rx_status){ .on = 1, .keep = 1, .lo_hz = 100, .hi_hz = 3100, .slots = 5760, .last_n = 100 };
    scr = lv_screen_active();
    js8_ui_build(scr, 0, 0);
    js8_ui_dial(200);                   /* the TX offset at its top: four figures */
    for (int s = 0; s < JS8_SUBS; s++) {
        for (unsigned d = 0; d < sizeof says / sizeof says[0]; d++) {
            dict_says = says[d];
            st.no_time = 0;
            look(says[d]);
            must(!says_so(scr, "PC "), "the GPS's time: the PC named");
            st.no_time = 1;
            look("no UTC time");
            must(says_so(scr, "Waiting for UTC time (the GPS's)"), "no time: not said");
            /* the PC's time at its oldest, then too old for the slots */
            st.no_time = 0;
            time_says = (struct ontime){ .src = ONTIME_PC, .age_s = 120 * 60 };
            look("the PC's time");
            must(says_so(scr, "PC time, 120 min old: ") || says_so(scr, "PC 120 min: "), "the PC's time: not said");
            must(!says_so(scr, "Listening"), "the PC's time: said beside Listening, not in its place");
            time_says.src = ONTIME_NET;
            look("the network's time");
            must(says_so(scr, "Network time, 120 min old: ") || says_so(scr, "NET 120 min: "), "the network's time: not said");
            must(!says_so(scr, "PC "), "the network's time: the PC named");
            st.no_time = 1;
            time_says = (struct ontime){ .src = ONTIME_NONE, .pc_old = 1 };
            look("the PC's time too old");
            must(says_so(scr, "PC time too old: send it again"), "the PC's time too old: not said");
            time_says = (struct ontime){ .src = ONTIME_GPS };
        }
        lv_obj_send_event(key(scr, "SPEED"), LV_EVENT_CLICKED, 0);
    }
    /* a few minutes old and the usual counts: the whole words */
    st.no_time = 0;
    st.slots = 48, st.last_n = 3;
    dict_says = says[0];
    time_says = (struct ontime){ .src = ONTIME_PC, .age_s = 12 * 60 + 59 };
    look("the PC's time, 12 minutes");
    must(says_so(scr, "PC time, 12 min old: 48 slots, 3 frames last; "), "the PC's time: not in whole words");
    sending = 1;
    look("sending on the PC's time");
    must(says_so(scr, "PC time, 12 min old: ") && says_so(scr, "(STOP ends it)"), "sending on the PC's time: not said");
    time_says = (struct ontime){ .src = ONTIME_GPS };
    look("sending");
    must(!says_so(scr, "PC "), "sending on the GPS's time: the PC named");

    log = key(scr, "LOG");
    stop = key(scr, "STOP");
    if (!log || !stop) {
        printf("wrong: no LOG or no STOP key\n");
        wrong++;
    } else {
        lv_obj_get_coords(log, &a);
        for (uint32_t i = 0; i < lv_obj_get_child_count(scr); i++) {
            lv_obj_t *o = lv_obj_get_child(scr, (int32_t)i);

            lv_obj_get_coords(o, &b);
            if (o != log && b.x1 <= a.x2 && a.x1 <= b.x2 && b.y1 <= a.y2 && a.y1 <= b.y2) {
                printf("wrong: under the LOG key: %d,%d..%d,%d\n", (int)b.x1, (int)b.y1, (int)b.x2, (int)b.y2);
                wrong++;
            }
        }
        lv_obj_send_event(log, LV_EVENT_CLICKED, 0);
        if (logged) {
            printf("wrong: LOG opens its card over STOP while a message is sent\n");
            wrong++;
        }
        lv_obj_send_event(stop, LV_EVENT_CLICKED, 0);
        lv_obj_send_event(log, LV_EVENT_CLICKED, 0);
        if (sending || logged != 1) {
            printf("wrong: LOG does not open after STOP\n");
            wrong++;
        }
    }
    inbox(scr);
    printf("js8: %d screens, %d wrong\n", screens, wrong);
    return 0;
}
