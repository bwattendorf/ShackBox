/* WEFAX.BIN: the app (apps/kit/app_kit.h) around the weather fax receiver
 * (wefax_run.h): HF radiofax charts drawn on the screen as they come in.
 * The radio in USB, 1.9 kHz below the station's published frequency (the
 * station's schedule gives it, and the line rate: LPM).
 *
 * STATION lists the stations (wefax_st.h) and tunes to the one touched;
 * EXIT puts the radio back where it was.
 *
 * Receive only: nothing here sends or keys, of any kind. The receive audio is the kit's feed (rx_feed.h), the
 * receiver runs on the app's own task in 62 KB the app lends it. Started
 * from MENU 2 > DIGITAL > APPS (the card's app list); EXIT comes back. */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "kit_radio.h"
#include "lib.h"
#include "remote.h"
#include "rx_feed.h"
#include "rx_ui.h"
#include "shackbox_wefax.h"
#include "wefax_run.h"
#include "wefax_st.h"

#define POLL_MS     50
/* words: 160 KB: the receiver is built on it first (stack_depth.py: ~110 KB);
 * its heap is wefax_kit.c's. "wefax" says what was never used */
#define WEFAX_STACK 40960
#define WORK_BYTES  (96 * 1024)         /* the receiver's (sbx_wefax_work_size, about 62 KB) */
#define CHART_X     12
#define CHART_Y     50
#define CHART_H     174                 /* rows shown */

static uint8_t work[WORK_BYTES] __attribute__((aligned(8)));

/* ------------------------------------------------------------ shared */

static struct wefax_status status;      /* the task's copy, under a critical section */
static struct {
    int reset, lpm, slant;              /* asked: lpm 0 none; slant -1 none */
} ask = { 0, 0, -1 };
static volatile int run_state;          /* 0 starting, 1 running, -1 refused */
static TaskHandle_t task;

/* ------------------------------------------------------------- the task */

static void wefax_task(void *arg)
{
    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library is hard-float */
    while (app_kit_radio_up() == 0)     /* the radio first: the settings read, the feed */
        vTaskDelay(pdMS_TO_TICKS(100));
    if (rx_feed_start(wefax_run_audio) || wefax_run_start(work, sizeof work)) {
        run_state = -1;
        for (;;)
            vTaskDelay(portMAX_DELAY);
    }
    kit_rx_audio(KIT_RX_MAIN, rx_feed_sample);
    run_state = 1;
    for (;;) {
        struct wefax_status s;
        int reset, lpm, slant;

        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        taskENTER_CRITICAL();
        reset = ask.reset;
        lpm = ask.lpm;
        slant = ask.slant;
        ask.reset = ask.lpm = 0;
        ask.slant = -1;
        taskEXIT_CRITICAL();
        if (lpm)
            wefax_run_set_lpm(lpm);
        if (slant >= 0)
            wefax_run_auto_slant(slant);
        if (reset)
            wefax_run_reset();
        rx_feed_pump(rx_feed_written());        /* the receiver fed (wefax_run_audio) */
        wefax_run_status(&s);
        taskENTER_CRITICAL();
        status = s;
        taskEXIT_CRITICAL();
    }
}

/* ------------------------------------------------------------ the screen */

enum { K_LPM, K_RESET, K_VIEW, K_SLANT, K_EXIT, K_N };
static const char *const key_names[K_N] = { "LPM 120", "NEWCHART", "LATEST", "SLANT OFF", "EXIT" };

static uint16_t px[CHART_H][WEFAX_VIEW_W];      /* the chart shown, RGB565 */
static lv_image_dsc_t chart_dsc;

static struct {
    lv_obj_t *state, *dial, *info, *chart, *over, *keys[K_N];
    lv_obj_t *list, *st[WEFAX_STATIONS], *fr[WEFAX_FREQS], *list_note;     /* STATION's */
    int picked;                         /* in the list */
    int top_view;                       /* 1 the chart's top, 0 its latest rows */
    uint32_t drawn_rows, drawn_top, drawn_chart;
    int drawn_view;
} u;

static void ask_set(int *at, int v)
{
    taskENTER_CRITICAL();
    *at = v;
    taskEXIT_CRITICAL();
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    struct wefax_status s;

    taskENTER_CRITICAL();
    s = status;
    taskEXIT_CRITICAL();
    switch (k) {
    case K_LPM:
        ask_set(&ask.lpm, wefax_run_next_lpm(s.lpm ? s.lpm : 120));
        break;
    case K_RESET:
        ask_set(&ask.reset, 1);
        break;
    case K_VIEW:
        u.top_view = !u.top_view;
        break;
    case K_SLANT:
        ask_set(&ask.slant, !s.auto_slant);
        break;
    case K_EXIT:
        app_kit_exit();
        break;
    }
}

/* ---------------------------------------------------- the stations' list */

#define ST_COLS 2
#define ST_H    24
#define ST_W    140
#define FR_X    (ST_COLS * ST_W + 12)

static void draw_list(void)
{
    char t[24];

    for (int i = 0; i < WEFAX_STATIONS; i++)
        lv_obj_set_style_bg_color(u.st[i], lv_color_hex(i == u.picked ? 0x1F6FA8 : 0x24324A), 0);
    for (int i = 0; i < WEFAX_FREQS; i++) {
        uint32_t hz = i < wefax_freqs(u.picked) ? wefax_stations[u.picked].hz[i] : 0;

        if (!hz) {
            lv_obj_add_flag(u.fr[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(u.fr[i], LV_OBJ_FLAG_HIDDEN);
        lv_snprintf(t, sizeof t, "%lu.%02lu kHz", (unsigned long)(hz / 1000u), (unsigned long)(hz % 1000u / 10u));
        rx_ui_key_text(u.fr[i], t);
    }
}

static void on_stations(lv_event_t *e)
{
    (void)e;
    if (!lv_obj_has_flag(u.list, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_add_flag(u.list, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_label_set_text(u.list_note, "Then a frequency");
    draw_list();
    lv_obj_remove_flag(u.list, LV_OBJ_FLAG_HIDDEN);
}

static void on_station(lv_event_t *e)
{
    u.picked = (int)(intptr_t)lv_event_get_user_data(e);
    draw_list();
}

static void on_freq(lv_event_t *e)
{
    uint32_t hz = wefax_dial(wefax_stations[u.picked].hz[(int)(intptr_t)lv_event_get_user_data(e)]);

    if (!kit_rx_can(KIT_RX_MAIN, hz, KIT_USB) || kit_rx_tune(KIT_RX_MAIN, hz, KIT_USB)) {
        lv_label_set_text(u.list_note, "Not received here");
        return;
    }
    ask_set(&ask.lpm, WEFAX_LPM);
    ask_set(&ask.reset, 1);             /* what came from the last one is not this chart */
    lv_obj_add_flag(u.list, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *small_key(lv_obj_t *at, int x, int y, int w, int h, const char *name, lv_event_cb_t cb, int k)
{
    lv_obj_t *b = lv_button_create(at), *l;

    lv_obj_set_size(b, w, h);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x24324A), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x34445C), LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(b, 0, 0);
    l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_14, 0);
    lv_label_set_text(l, name);
    lv_obj_center(l);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    return b;
}

static void build_list(lv_obj_t *scr)
{
    lv_obj_t *p = lv_obj_create(scr);

    u.list = p;
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, RX_UI_W, RX_UI_KEYS_Y - 30);
    lv_obj_set_pos(p, 0, 29);
    lv_obj_set_style_bg_color(p, lv_color_hex(0x0A0E16), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);      /* touches do not fall through */
    for (int i = 0; i < WEFAX_STATIONS; i++)
        u.st[i] = small_key(p, 6 + i % ST_COLS * (ST_W + 2), 1 + i / ST_COLS * ST_H, ST_W, ST_H - 3,
                            wefax_stations[i].name, on_station, i);
    u.list_note = rx_ui_label(p, &lv_font_montserrat_14, RX_UI_AMBER, FR_X, 3, RX_UI_W - FR_X - 6);
    for (int i = 0; i < WEFAX_FREQS; i++)
        u.fr[i] = small_key(p, FR_X, 26 + i * 33, RX_UI_W - FR_X - 8, 28, "", on_freq, i);
    lv_obj_add_flag(p, LV_OBJ_FLAG_HIDDEN);
}

static void gui_build(lv_obj_t *scr)
{
    lv_obj_t *t = rx_ui_label(scr, &lv_font_montserrat_20, RX_UI_FG, 8, 4, 0);

    lv_label_set_text(t, "WEFAX");
    u.state = rx_ui_label(scr, &lv_font_montserrat_20, RX_UI_GREEN, 100, 4, 0);
    u.dial = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_CYAN, 250, 9, 222);
    u.info = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_DIM, 8, 30, 464);
    memset(px, 0xFF, sizeof px);        /* white paper until a chart comes */
    chart_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    chart_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    chart_dsc.header.w = WEFAX_VIEW_W;
    chart_dsc.header.h = CHART_H;
    chart_dsc.header.stride = WEFAX_VIEW_W * 2;
    chart_dsc.data_size = sizeof px;
    chart_dsc.data = (const uint8_t *)px;
    u.chart = lv_image_create(scr);
    lv_image_set_src(u.chart, &chart_dsc);
    lv_obj_set_pos(u.chart, CHART_X, CHART_Y);
    u.over = rx_ui_label(scr, &lv_font_montserrat_14, 0x404858, CHART_X + 10, CHART_Y + 60, WEFAX_VIEW_W - 20);
    lv_label_set_long_mode(u.over, LV_LABEL_LONG_WRAP);
    rx_ui_keys(scr, key_names, K_N, on_key, u.keys);
    u.drawn_chart = (uint32_t)-1;
    small_key(scr, 172, 3, 74, 24, "STATION", on_stations, 0);
    build_list(scr);
}

/* rows @top .. of the chart into the picture (white below the last) */
static void draw_rows(const uint8_t *rows, uint32_t n, uint32_t top)
{
    for (uint32_t y = 0; y < CHART_H; y++) {
        uint16_t *o = px[y];

        if (top + y >= n) {
            memset(o, 0xFF, WEFAX_VIEW_W * 2);
            continue;
        }
        for (int x = 0; x < WEFAX_VIEW_W; x++) {
            uint32_t g = rows[(top + y) * WEFAX_VIEW_W + (uint32_t)x];

            o[x] = (uint16_t)((g >> 3) << 11 | (g >> 2) << 5 | (g >> 3));
        }
    }
    lv_obj_invalidate(u.chart);
}

static const char *state_name(int s)
{
    return s == WEFAX_WAITING ? "waiting for a start tone" : s == WEFAX_PHASING ? "phasing"
         : s == WEFAX_CHART ? "receiving a chart" : s == WEFAX_DONE ? "chart received (stop tone)"
         : "chart ended: the signal went or no phasing";
}

/* no chart yet: what it waits for */
static void waiting_text(const struct kit_rx *rx)
{
    char t[160];
    int s, f;

    if (rx->mode != KIT_USB || wefax_find(rx->hz, &s, &f)) {
        lv_label_set_text(u.over, "STATION tunes the radio to a weather fax station.");
        return;
    }
    lv_snprintf(t, sizeof t, "%s, %lu.%02lu kHz: waiting for a chart. They come at the times of the station's "
                "schedule; NEWCHART starts in the middle of one. Receive only.", wefax_stations[s].name,
                (unsigned long)(wefax_stations[s].hz[f] / 1000u), (unsigned long)(wefax_stations[s].hz[f] % 1000u / 10u));
    lv_label_set_text(u.over, t);
}

static void gui_tick(void)
{
    struct wefax_status s;
    const uint8_t *rows;
    uint32_t n, top;
    char t[112];
    int state = run_state;
    struct kit_rx rx;

    kit_rx_get(KIT_RX_MAIN, &rx);
    taskENTER_CRITICAL();
    s = status;
    taskEXIT_CRITICAL();
    lv_label_set_text(u.state, state < 0 ? "ERROR" : state ? "RX" : "...");
    lv_obj_set_style_text_color(u.state, lv_color_hex(state > 0 ? RX_UI_GREEN : RX_UI_AMBER), 0);
    lv_snprintf(t, sizeof t, "%lu.%03lu.%02lu %s", (unsigned long)(rx.hz / 1000000u),
                (unsigned long)(rx.hz / 1000u % 1000u), (unsigned long)(rx.hz % 1000u / 10u),
                rx.mode == KIT_USB ? "USB" : "set USB");
    lv_label_set_text(u.dial, t);
    lv_obj_set_style_text_color(u.dial, lv_color_hex(rx.mode == KIT_USB ? RX_UI_CYAN : RX_UI_AMBER), 0);
    if (s.ioc)
        lv_snprintf(t, sizeof t, "%s; IOC %d, %d LPM, line %lu; tuning %+ld Hz, slant %+ld ppm", state_name(s.state),
                    s.ioc, s.lpm, (unsigned long)s.lines, (long)s.tuning_hz, (long)s.slant_ppm);
    else
        lv_snprintf(t, sizeof t, "%s; %d LPM (the station's schedule says)", state < 0 ? "not started" : state_name(s.state),
                    s.lpm ? s.lpm : 120);
    lv_label_set_text(u.info, t);
    lv_snprintf(t, sizeof t, "LPM %d", s.lpm ? s.lpm : 120);
    rx_ui_key_text(u.keys[K_LPM], t);
    rx_ui_key_text(u.keys[K_VIEW], u.top_view ? "TOP" : "LATEST");
    rx_ui_key_text(u.keys[K_SLANT], s.auto_slant ? "SLANT ON" : "SLANT OFF");
    if (state < 0)
        lv_label_set_text(u.over, "The receiver did not start (no 12 kHz audio, or no room): EXIT and tell us.");
    else if (!s.started)
        waiting_text(&rx);
    else
        lv_label_set_text(u.over, "");
    rows = wefax_run_rows(&n);
    top = u.top_view || n <= CHART_H ? 0 : n - CHART_H;
    if (n != u.drawn_rows || top != u.drawn_top || s.started != u.drawn_chart || u.top_view != u.drawn_view) {
        draw_rows(rows, n, top);
        u.drawn_rows = n;
        u.drawn_top = top;
        u.drawn_chart = s.started;
        u.drawn_view = u.top_view;
    }
}

/* ----------------------------------------------------------- the console */

static int cmd_wefax(int argc, char **argv)
{
    struct wefax_status s;
    int ok;

    if (argc >= 2 && same_text(argv[0], "lpm")) {
        int lpm = (int)parse_number(argv[1], 10, &ok);

        if (!ok || lpm < 60 || lpm > 240)
            return CMD_USAGE;
        ask_set(&ask.lpm, lpm);
        say("WEFAX: %d LPM from the next start tone\n", lpm);
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "reset")) {
        ask_set(&ask.reset, 1);
        say("WEFAX: waiting for a new chart\n");
        return CMD_OK;
    }
    if (argc >= 2 && same_text(argv[0], "slant")) {
        ask_set(&ask.slant, same_text(argv[1], "on"));
        say("WEFAX: slant %s\n", same_text(argv[1], "on") ? "measured" : "not measured");
        return CMD_OK;
    }
    if (argc >= 1)
        return CMD_USAGE;
    taskENTER_CRITICAL();
    s = status;
    taskEXIT_CRITICAL();
    say("WEFAX: %s, %lu s of audio; %d LPM; charts begun %lu, ended %lu\n",
        run_state < 0 ? "not started" : state_name(s.state), (unsigned long)(s.audio_ms / 1000u), s.lpm,
        (unsigned long)s.started, (unsigned long)s.charts);
    if (s.ioc)
        say("  IOC %d, line %lu, %lu rows on the screen, tuning %s%ld Hz, slant %s%ld ppm (%s)\n", s.ioc,
            (unsigned long)s.lines, (unsigned long)s.rows, s.tuning_hz < 0 ? "" : "+", (long)s.tuning_hz,
            s.slant_ppm < 0 ? "" : "+", (long)s.slant_ppm,
            s.auto_slant ? "measured" : "not measured");
    say("  lost %lu audio samples; the receiver lent %lu of %lu bytes; nothing is sent\n",
        (unsigned long)rx_feed_lost(), (unsigned long)sbx_wefax_work_size(), (unsigned long)sizeof work);
    if (task)
        say("  the receiver's task: %lu bytes of its stack never used\n",
            (unsigned long)(uxTaskGetStackHighWaterMark(task) * sizeof(StackType_t)));
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "wefax", "[lpm N | reset | slant on|off]", 0,
      "WEFAX: the chart's state; the line rate; a new chart; the slant (receive only)", cmd_wefax },
};

/* --------------------------------------------------------------- the app */

static void start(void)
{
    if (!task)
        xTaskCreate(wefax_task, "wefax", WEFAX_STACK, 0, 1, &task);
}

static void leaving(void)
{
    kit_rx_audio(KIT_RX_MAIN, 0);
}

static void info(void)
{
    say("WEFAX: receive only; %s\n", run_state < 0 ? "not started" : "running");
}

const struct app_def app_def = {
    .name = "WEFAX",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .gui_build = gui_build,
    .gui_tick = gui_tick,
    .leaving = leaving,
    .info = info,
};
