/* The LOG card's harness (tools/test_label_fit.py): the real
 * apps/kit/kit_qso.c with the real LVGL, popups, call entry and fonts, the
 * radio and the logbook stood in for. LOG must never lie over a page's STOP
 * key: refused while the radio transmits or the app says it will, and shut
 * at once, nothing kept, when either starts while its card or its call
 * entry is open; no other popup is touched. Touches are real ones (an LVGL
 * pointer), so a key that something covers is not pressed.
 * Ends with "qso card: N checks, M wrong". */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "entry.h"
#include "kit_launch.h"
#include "kit_qso.h"
#include "kit_radio.h"
#include "lang.h"
#include "lvgl.h"
#include "popup.h"
#include "radio.h"
#include "sim.h"
#include "theme.h"

/* ------------------------------------------------------- stood in for */
uint32_t sim_ms;
struct radio_state radio;
struct radio_tx_state radio_tx;
static int waiting;                     /* the app's own "about to send" */
static int kept, stops, typed_n;        /* contacts to the logbook; STOP pressed; the other entry's ENT */
static char kept_call[24], typed[32];

int kit_rx_get(int which, struct kit_rx *rx)
{
    (void)which;
    memset(rx, 0, sizeof *rx);
    rx->hz = 14070000u;
    return 0;
}
int kit_out_qso(const char *call, const char *grid, const char *mode, const char *submode,
                const char *rst_sent, const char *rst_rcvd)
{
    (void)grid; (void)mode; (void)submode; (void)rst_sent; (void)rst_rcvd;
    snprintf(kept_call, sizeof kept_call, "%s", call);
    kept++;
    return 0;
}
int kit_log_count(void) { return kept; }
int kit_log_full(void) { return 0; }
void rtos_recover(const char *why) { printf("wrong: LVGL stopped: %s\n", why); for (;;) ; }

/* ------------------------------------------------------- the screen */
static uint16_t draw_buffer[480 * 40];
static int px, py, down;
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { (void)a; (void)p; lv_display_flush_ready(d); }
static uint32_t tick(void) { return sim_ms; }
static void finger(lv_indev_t *i, lv_indev_data_t *d)
{
    (void)i;
    d->point.x = px;
    d->point.y = py;
    d->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void run(int ms)
{
    for (int t = 0; t < ms; t += 5) {
        sim_ms += 5;
        lv_timer_handler();
    }
}

static void touch(int x, int y)
{
    px = x, py = y, down = 1;
    run(100);
    down = 0;
    run(100);
}

static int checks, wrong;
static void ok_(int good, const char *what, int line)
{
    checks++;
    if (!good) {
        wrong++;
        printf("wrong: %s (line %d)\n", what, line);
    }
}
#define OK(x, what) ok_(!!(x), what, __LINE__)

/* a label saying @t under @o, in sight */
static lv_obj_t *says(lv_obj_t *o, const char *t)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        lv_obj_t *c = lv_obj_get_child(o, (int32_t)i), *r;

        if (lv_obj_has_flag(c, LV_OBJ_FLAG_HIDDEN))
            continue;
        if (lv_obj_check_type(c, &lv_label_class) && !strcmp(lv_label_get_text(c), t))
            return c;
        r = says(c, t);
        if (r)
            return r;
    }
    return 0;
}
static int shown(const char *t) { return says(lv_layer_top(), t) != 0; }
static int timers(void)
{
    int n = 0;

    for (lv_timer_t *t = lv_timer_get_next(0); t; t = lv_timer_get_next(t))
        n++;
    return n;
}
static void press(const char *t)
{
    lv_obj_t *l = says(lv_layer_top(), t);
    lv_area_t a;

    if (!l) {
        OK(0, t);
        return;
    }
    lv_obj_update_layout(l);
    lv_obj_get_coords(l, &a);
    touch((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2);
}

static void on_stop(lv_event_t *e) { (void)e; stops++; }
static int is_waiting(void) { return waiting; }
static void other_done(const char *t) { typed_n++; snprintf(typed, sizeof typed, "%s", t); }

#define BUSY  tr(STR_QSO_BUSY)
#define CARD  tr(STR_QSO_TITLE)
#define ENTRY tr(STR_QSO_CALL_TITLE)

/* STOP under the finger, at the screen's bottom and where the note lies */
static int stop_reached(void)
{
    int was = stops;

    touch(40, 262);
    touch(240, 204);
    return stops == was + 2;
}

static void send(int how, int on)
{
    if (how)
        waiting = on;
    else
        radio_tx.on = on;
}

static void log_key(const char *call)
{
    kit_qso_log(call, "PSK", "PSK31", "599", "599");
}

/* everything as at the start: nothing open, no note, nothing sent */
static void clear(void)
{
    radio_tx.on = waiting = 0;
    ui_popup_close_all();
    run(3000);
    kept = typed_n = 0;
}

int main(void)
{
    lv_display_t *disp;
    lv_indev_t *in;
    lv_obj_t *stop, *other;
    int rest;

    lv_init();
    lv_tick_set_cb(tick);
    disp = lv_display_create(480, 272);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp, draw_buffer, 0, sizeof draw_buffer, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush);
    in = lv_indev_create();
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(in, finger);
    stop = lv_button_create(lv_screen_active());        /* the whole page is STOP */
    lv_obj_set_size(stop, 480, 272);
    lv_obj_add_event_cb(stop, on_stop, LV_EVENT_CLICKED, 0);
    kit_qso_set_busy(is_waiting);
    run(200);
    rest = timers();
    OK(stop_reached(), "the harness: STOP is pressed with nothing over it");

    for (int how = 0; how < 2; how++) {
        /* sending: refused, with the card and with the entry */
        for (int e = 0; e < 2; e++) {
            clear();
            send(how, 1);
            log_key(e ? "" : "W1BAW");
            OK(!ui_popup_is_open(), "LOG opens while sending");
            OK(shown(BUSY), "LOG does not say why it stays shut");
            OK(stop_reached(), "STOP out of reach, LOG refused");
        }

        /* sending starts with the card open */
        clear();
        log_key("W1BAW");
        run(300);
        OK(ui_popup_is_open() && shown(CARD), "LOG opens its card");
        OK(!stop_reached(), "the harness: the card lies over STOP");
        clear();
        log_key("W1BAW");
        run(300);
        send(how, 1);
        run(50);
        OK(!ui_popup_is_open(), "the card stays open over a transmission");
        OK(shown(BUSY), "the card goes without a word");
        OK(stop_reached(), "STOP out of reach under the card");
        OK(kept == 0, "a contact kept that nobody saved");
        run(3000);
        OK(timers() == rest, "a timer left behind by the card");

        /* .. with the entry open, a call half typed */
        clear();
        log_key("");
        run(100);
        OK(shown(ENTRY), "LOG opens the call entry");
        press("K");
        send(how, 1);
        run(50);
        OK(!ui_popup_is_open(), "the call entry stays open over a transmission");
        OK(shown(BUSY), "the call entry goes without a word");
        OK(stop_reached(), "STOP out of reach under the call entry");
        run(3000);
        OK(timers() == rest, "a timer left behind by the entry");
        OK(ui_entry_now() == 0, "the entry still thinks it is open");

        /* .. ENT in the very moment it starts: no card */
        clear();
        log_key("");
        ui_entry_web_key('W');
        send(how, 1);
        ui_entry_web_key('\n');
        OK(!ui_popup_is_open(), "ENT opens the card over a transmission");
        OK(shown(BUSY), "ENT while sending: without a word");
        run(300);
        OK(!ui_popup_is_open() && stop_reached(), "ENT while sending: STOP out of reach");

        /* .. SAVE in that moment: nothing kept */
        clear();
        log_key("W1BAW");
        send(how, 1);
        {
            lv_obj_t *l = says(lv_layer_top(), tr(STR_QSO_SAVE));

            if (l)
                lv_obj_send_event(lv_obj_get_parent(l), LV_EVENT_CLICKED, 0);
        }
        OK(!ui_popup_is_open() && kept == 0, "SAVE while sending keeps a contact");

        /* over: it opens again and keeps the contact */
        send(how, 0);
        run(3000);
        log_key("");
        run(300);
        press("K");
        press("9");
        press(tr(STR_ENTRY_ENT));
        OK(shown(CARD), "the card does not follow the call typed in");
        press(tr(STR_QSO_SAVE));
        OK(kept == 1 && !strcmp(kept_call, "K9"), "SAVE after a transmission does not keep the contact");
        OK(!ui_popup_is_open(), "the card stays after SAVE");
        run(3000);
        OK(timers() == rest, "a timer left behind after SAVE");

        /* another popup opened over LOG's card: only LOG's goes */
        clear();
        log_key("W1BAW");
        run(100);
        other = ui_popup_push(60, 60, 200, 100, "OTHER", 0);
        send(how, 1);
        run(50);
        OK(ui_popup_is_open() && shown("OTHER") && lv_obj_is_valid(other), "a popup over the card shut with it");
        OK(!shown(CARD), "the card stays open under another popup");
        run(500);
        OK(ui_popup_is_open() && shown("OTHER"), "a popup over the card shut later");
        ui_popup_close();
        run(100);
        OK(!ui_popup_is_open() && stop_reached(), "something left when the other popup closes");

        /* .. opened in the card's place, at once (its memory may be the card's) */
        clear();
        log_key("W1BAW");
        run(100);
        ui_popup_open(60, 60, 200, 100, "OTHER", 0);
        send(how, 1);
        run(500);
        OK(ui_popup_is_open() && shown("OTHER"), "a popup opened after the card shut");
        OK(!shown(BUSY), "a note about a card that had gone");

        /* .. another entry over LOG's: its text and its ENT still its own */
        clear();
        log_key("");
        run(100);
        ui_entry_open("OTHER", UI_ENTRY_CALL, "AB", 8, other_done);
        ui_entry_web_enter_ok();
        send(how, 1);
        run(50);
        OK(shown("OTHER") && !shown(ENTRY), "another entry shut in place of LOG's");
        OK(ui_entry_web_key('C') == 1 && ui_entry_web_key('\n') == 1 && typed_n == 1 && !strcmp(typed, "ABC"),
           "another entry's keys dead once LOG's is shut");
        OK(!ui_popup_is_open(), "something left when the other entry closes");

        /* closed by the operator, then a transmission: no note, no timer */
        clear();
        log_key("W1BAW");
        run(100);
        ui_popup_close();
        run(100);
        OK(timers() == rest, "the timer runs with LOG closed");
        send(how, 1);
        run(100);
        OK(!shown(BUSY), "a note about a card already closed");
    }
    clear();
    kit_qso_set_busy(0);                /* an app without one: the radio alone counts */
    waiting = 1;
    log_key("W1BAW");
    OK(shown(CARD), "LOG shut for an app that says nothing");
    radio_tx.on = 1;
    run(50);
    OK(!ui_popup_is_open(), "the card stays open in an app that says nothing");
    printf("qso card: %d checks, %d wrong\n", checks, wrong);
    return 0;
}
