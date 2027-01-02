/* The label-fit harness of JT9.BIN's page (tools/test_label_fit.py), as
 * sim/js8_fit.c is for JS8's: apps/weak/weak_app.c with the real LVGL and
 * fonts, the receiver, the sender and the radio stood in for. Each state of
 * the page with its longest texts: fit.c's faults, and "cut: ..." for a
 * line that does not fit in one line of its own (it would run into the next
 * one) or lies under the keys. Then what the keys do: TX tells why not, a
 * message tapped is answered, TEXT and LOG never open over STOP while one
 * is sent, EXIT stops it first. Ends with "jt9: N screens, M wrong". */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../apps/weak/weak_app.c"
#include "sim.h"
#include "tx_guard.h"

/* ------------------------------------------------------- stood in for */
uint32_t sim_ms;
struct gps_state gps;
static struct settings set;
void settings_get(struct settings *s) { *s = set; }
void gps_grid(char *out) { out[0] = 0; }
void gps_init(void) { }
void gps_set_on(int on) { (void)on; }
enum ontime_src ontime_get(struct ontime *o) { memset(o, 0, sizeof *o); return o->src; }
int handover_peek(const struct handover *a, struct handover *h) { (void)a; (void)h; return 0; }
int rx_clock_ms(struct rx_clock *c, const struct gps_state *g, uint32_t now, uint64_t *u)
{ (void)c; (void)g; (void)now; *u = 0; return 0; }
int rx_clock_pc(struct rx_clock *c, int64_t pc, uint32_t now, uint64_t *u)
{ (void)c; (void)pc; (void)now; *u = 0; return 0; }
void rx_clock_start(struct rx_clock *c, uint32_t utc, uint32_t now) { (void)c; (void)utc; (void)now; }
int rx_feed_start(void (*o)(const int16_t *, int)) { (void)o; return 0; }
void rx_feed_sample(int16_t s) { (void)s; }
uint32_t rx_feed_written(void) { return 0; }
uint32_t rx_feed_lost(void) { return 0; }
int weak_run_set_mode(int m) { (void)m; return 0; }
void weak_run_status(struct weak_status *s) { memset(s, 0, sizeof *s); }
int weak_run_lines(struct weak_line *l, int n) { (void)l; (void)n; return 0; }
void weak_run_clear(void) { }
void weak_run_abort(void) { }
int weak_run_step(uint64_t u, uint32_t w) { (void)u; (void)w; return 0; }
void weak_run_audio(const int16_t *x, int n) { (void)x; (void)n; }
uint32_t weak_run_period_s(int m) { (void)m; return 60; }
const char *weak_run_name(int m) { (void)m; return "JT9"; }
uint32_t weak_run_slot_of(int m, uint64_t u, uint32_t *into)
{ (void)m; *into = (uint32_t)(u % 60000u); return (uint32_t)(u / 60000u * 60u); }

static struct kit_rx rx_now = { .hz = 14078000, .mode = KIT_USB };
int kit_rx_get(int r, struct kit_rx *o) { (void)r; *o = rx_now; return 0; }
int kit_rx_can(int r, uint32_t hz, int m) { (void)r; (void)hz; (void)m; return 1; }
int kit_rx_tune(int r, uint32_t hz, int m) { (void)r; rx_now.hz = hz; rx_now.mode = m; return 0; }
int kit_rx_audio(int r, void (*t)(int16_t)) { (void)r; (void)t; return 0; }
const char *kit_mode_name(int m) { return m == KIT_USB ? "USB" : "RTTY-R"; }
int app_kit_radio_up(void) { return 1; }
static int exits, stopped_first;
static int sending, on_air, wait_s = -1, ended, ended_why, answer = TXG_LOCKED, lock = 1, sent, sent_parity;
static char sent_text[JT9_TEXT];
void app_kit_exit(void) { exits++; stopped_first = !sending; }
const struct kit_station_if kit_station;
static stn_pick_fn held;
void stn_touch(lv_obj_t *o, int how, stn_pick_fn pick, intptr_t user) { (void)o; (void)how; (void)user; held = pick; }
int stn_in_text(const char *t, char *c) { (void)t; (void)c; return -1; }
int kit_tx_start(void) { return 0; }
void kit_tx_poll(void) { }
int gen_tx_cmd(int argc, char **argv) { (void)argc; (void)argv; return 0; }
void ui_keyboard_look(lv_obj_t *kb) { (void)kb; }
static int (*busy)(void);
static int logged;
static char log_s[40];
void kit_qso_set_busy(int (*f)(void)) { busy = f; }
/* kit_qso.c's rule: not while the app says it sends */
void kit_qso_log(const char *call, const char *mode, const char *sub, const char *s, const char *r)
{
    if (busy && busy())
        return;
    logged++;
    snprintf(log_s, sizeof log_s, "%s %s%s %s %s", call, mode, sub, s, r);
}
void rtos_recover(const char *why) { printf("wrong: LVGL stopped: %s\n", why); for (;;) ; }
void say(const char *f, ...) { (void)f; }
/* the sender (test_jt9_tx has the real one) */
int jt9_tx_send(const char *t, int o, int p, uint32_t hz, int m)
{ (void)o; (void)hz; (void)m; sent++; sent_parity = p; snprintf(sent_text, sizeof sent_text, "%s", t); return answer; }
void jt9_tx_poll(uint32_t hz, int m) { (void)hz; (void)m; }
void jt9_tx_check(void) { }
void jt9_tx_stop(void) { sending = on_air = 0; wait_s = -1; }
int jt9_tx_busy(void) { return sending; }
int jt9_tx_on_air(void) { return on_air; }
int jt9_tx_wait_s(void) { return wait_s; }
const char *jt9_tx_text(void) { return "WA9XYZ WA9XYZ R-30"; }
int jt9_tx_ended(int *why) { int n = ended; ended = 0; *why = ended_why; return n; }
int jt9_tx_locked(void) { return lock; }
static const char *why_says = "locked (bench check first): receive only";
const char *jt9_tx_why_text(int w) { (void)w; return why_says; }

/* FreeRTOS: the app's task is not started here */
BaseType_t xTaskCreate(TaskFunction_t fn, const char *name, uint32_t words, void *arg, UBaseType_t prio,
                       TaskHandle_t *out)
{ (void)fn; (void)name; (void)words; (void)arg; (void)prio; (void)out; return pdPASS; }
void vTaskDelay(TickType_t t) { (void)t; }
UBaseType_t uxTaskGetStackHighWaterMark(TaskHandle_t t) { (void)t; return 0; }
int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}

/* ------------------------------------------------------- the screen */
static uint16_t draw_buffer[480 * 40];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { (void)a; (void)p; lv_display_flush_ready(d); }
static uint32_t tick(void) { return sim_ms; }
static int screens, wrong;

static void must(int ok, const char *what)
{
    if (!ok)
        printf("wrong: %s\n", what), wrong++;
}

/* every label on the page in one line, above the keys */
static int lines_fit(lv_obj_t *root)
{
    int bad = 0;

    for (uint32_t i = 0; i < lv_obj_get_child_count(root); i++) {
        lv_obj_t *o = lv_obj_get_child(root, (int32_t)i);
        const lv_font_t *f;

        if (!lv_obj_check_type(o, &lv_label_class))
            continue;
        f = lv_obj_get_style_text_font(o, 0);
        if (lv_obj_get_height(o) > lv_font_get_line_height(f) + 1 || lv_obj_get_x2(o) > 480 ||
            lv_text_get_width(lv_label_get_text(o), (uint32_t)strlen(lv_label_get_text(o)), f, 0) > lv_obj_get_width(o))
            printf("cut: '%s'\n", lv_label_get_text(o)), bad++;
        if (lv_obj_get_y2(o) > RX_UI_KEYS_Y + 1)
            printf("cut: under the keys: '%s' to %d\n", lv_label_get_text(o), (int)lv_obj_get_y2(o)), bad++;
    }
    return bad;
}

static void look(const char *what)
{
    int bad;

    gui_tick();
    lv_obj_update_layout(lv_screen_active());
    bad = sim_fit_all() + (u.panel ? 0 : lines_fit(lv_screen_active()));
    if (bad)
        printf("wrong: %s\n", what);
    screens++;
    wrong += bad != 0;
}

static void click(lv_obj_t *o)
{
    lv_obj_send_event(o, LV_EVENT_CLICKED, 0);
}

static int says_so(lv_obj_t *l, const char *part)
{
    return strstr(lv_label_get_text(l), part) != 0;
}

int main(void)
{
    static const int clocks[] = { RX_T_GPS, RX_T_HELD, RX_T_PC, RX_T_PC_OLD, RX_T_SHACKBOX };
    static const char *const whys[] = {
        "JT9 cannot carry this text", "the signal must be inside 1000..2700 Hz", "no UTC: needs the GPS, NTP or a PC's time",
        "set your call first (SET > My Station)", "not on 630 m: receive only there",
        "stopped: the dial or the mode changed", "stopped by the PTT",
    };
    lv_display_t *disp;
    lv_obj_t *scr;
    struct input_event e = { .type = INPUT_KEY, .id = KEY_EXIT, .value = 1 };

    lv_init();
    lv_tick_set_cb(tick);
    disp = lv_display_create(480, 272);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp, draw_buffer, 0, sizeof draw_buffer, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush);
    scr = lv_screen_active();
    gui_build(scr);
    must(held == pick_row, "a message held does not open its station");

    run_state = 1;
    look("no call, no time");
    must(says_so(u.tx, "set your call"), "no call: not said");
    must(says_so(u.note, "locked"), "the lock: not said");
    memcpy(set.ft8_call, "WA9XYZ", 7);
    memcpy(set.ft8_grid, "EN52", 5);
    view.n_lines = SHOWN;
    for (int i = 0; i < SHOWN; i++) {
        view.line[i] = (struct weak_line){ .mode = WEAK_JT9, .slot_utc = 1797999960u, .snr_db = -27, .dt_ds = -12, .freq_dhz = 27570 };
        strcpy(view.line[i].text, "WA9XYZ WB9WWW R-27");
    }
    view.utc_ms = 1797999960u * 1000ull + 59000u;
    view.st = (struct weak_status){ .mode = WEAK_JT9, .in_slot = 1, .slots = 1440, .last_n = 88, .decodes = 99999 };
    offset = JT9_TX_HIGH_HZ - JT9_TX_WIDTH_HZ;
    rx_now.hz = 144078000;
    for (unsigned i = 0; i < sizeof clocks / sizeof clocks[0]; i++) {
        view.clock_src = clocks[i];
        view.pc_min = 120;
        rx_now.mode = i & 1 ? KIT_USB : KIT_LSB;
        look("whose time");
    }
    must(says_so(u.clock, "ShackBox's"), "the hand-over's time: not said");
    rx_now.mode = KIT_USB;
    view.st.in_slot = 0;
    look("between two slots");
    mode_refused = 1;
    look("refused");
    mode_refused = 0;
    lock = 0;
    look("unlocked");
    for (unsigned i = 0; i < sizeof whys / sizeof whys[0]; i++) {
        why_says = whys[i];
        click(u.keys[K_TX]);
        look(whys[i]);
        must(says_so(u.note, whys[i]), "why not: not said");
    }

    /* a message tapped: answered, in the minutes it does not send in */
    memset(&qso, 0, sizeof qso);
    click(u.rows[3]);
    look("tapped");
    must(says_so(u.tx, "WB9WWW WA9XYZ RRR"), "a message tapped is not answered");
    answer = TXG_OK;
    click(u.keys[K_TX]);
    must(!strcmp(sent_text, "WB9WWW WA9XYZ RRR") && sent_parity == (int)(1 - (1797999960u / 60u & 1u)),
         "TX sent something else than the line shows");
    click(u.keys[K_MSG]);
    must(qso.step == JT9_73, "MSG: not the next message");

    /* while one waits and is sent */
    sending = 1, wait_s = 121;
    look("waiting");
    wait_s = -1, on_air = 1;
    look("sending");
    must(says_so(u.tx, "STOP ends it") && says_so(u.state, "TX"), "sending: not said");
    click(u.keys[K_TEXT]);
    must(!u.panel, "TEXT opens over STOP while a message is sent");
    click(u.keys[K_LOG]);
    must(!logged, "LOG opens over STOP while a message is sent");
    click(u.rows[0]);
    click(u.keys[K_MSG]);
    must(qso.step == JT9_73, "the contact moved by a key while a message is sent");
    click(u.keys[K_STOP]);
    must(!sending, "STOP does not stop");
    click(u.keys[K_LOG]);
    must(logged == 1 && !strcmp(log_s, "WB9WWW JT9 -27 -27"), log_s);
    ended = -1, ended_why = TXG_OK;
    look("stopped");
    must(says_so(u.note, "stopped"), "stopped: not said");
    ended = 1;
    look("sent");
    must(says_so(u.note, "JT9: sent"), "sent: not said");

    /* TEXT: kept by OK, sent only by TX */
    sent = 0;
    click(u.keys[K_TEXT]);
    must(u.panel != 0, "TEXT does not open");
    for (uint32_t i = 0; i < lv_obj_get_child_count(scr); i++)
        if (lv_obj_get_child(scr, (int32_t)i) != u.panel)       /* under it: not looked at */
            lv_obj_add_flag(lv_obj_get_child(scr, (int32_t)i), LV_OBJ_FLAG_HIDDEN);
    look("TEXT");
    if (u.panel) {
        lv_textarea_set_text(u.ta, "TNX 73 GL    W");
        lv_obj_send_event(lv_obj_get_child(u.panel, 2), LV_EVENT_READY, 0);
    }
    lv_timer_handler();
    for (uint32_t i = 0; i < lv_obj_get_child_count(scr); i++)
        lv_obj_remove_flag(lv_obj_get_child(scr, (int32_t)i), LV_OBJ_FLAG_HIDDEN);
    must(!u.panel && !strcmp(own, "TNX 73 GL"), "TEXT: not kept");
    must(!sent, "TEXT's OK sends");
    look("own text");

    /* EXIT, both: what is sent is stopped first */
    sending = on_air = 1;
    click(u.keys[K_EXIT]);
    must(exits == 1 && stopped_first, "EXIT does not stop first");
    sending = on_air = 1;
    must(on_input(&e) == 1 && exits == 2 && stopped_first, "the EXIT key does not stop first");
    sending = 1;
    leaving();
    must(!sending, "leaving does not stop");
    printf("jt9: %d screens, %d wrong\n", screens, wrong);
    return 0;
}
