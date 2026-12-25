/* WEFAX.BIN: the app (apps/kit/app_kit.h) around the weather fax receiver
 * (wefax_run.h): HF radiofax charts drawn on the screen as they come in.
 * The radio in USB, 1.9 kHz below the station's published frequency (the
 * station's schedule gives it, and the line rate: LPM).
 *
 * Receive only: nothing here sends or keys, of any kind; the dial is
 * the operator's. The receive audio is the kit's feed (rx_feed.h), the
 * receiver runs on the app's own task in 62 KB the app lends it. Started
 * from MENU 2 > DIGITAL > APPS (the card's app list); EXIT comes back. */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "lib.h"
#include "radio.h"
#include "remote.h"
#include "rx_feed.h"
#include "rx_ui.h"
#include "shackbox_wefax.h"
#include "wefax_run.h"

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
    radio_audio_use(RADIO_AUDIO_RXAPP, 1);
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
static const char *const key_names[K_N] = { "LPM 120", "NEW CHART", "LATEST", "SLANT AUTO", "EXIT" };

static uint16_t px[CHART_H][WEFAX_VIEW_W];      /* the chart shown, RGB565 */
static lv_image_dsc_t chart_dsc;

static struct {
    lv_obj_t *state, *dial, *info, *chart, *over, *keys[K_N];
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

static void gui_tick(void)
{
    struct wefax_status s;
    const uint8_t *rows;
    uint32_t n, top;
    char t[112];
    int state = run_state;

    taskENTER_CRITICAL();
    s = status;
    taskEXIT_CRITICAL();
    lv_label_set_text(u.state, state < 0 ? "ERROR" : state ? "RX" : "...");
    lv_obj_set_style_text_color(u.state, lv_color_hex(state > 0 ? RX_UI_GREEN : RX_UI_AMBER), 0);
    lv_snprintf(t, sizeof t, "%lu.%03lu.%02lu %s", (unsigned long)(radio.hz / 1000000u),
                (unsigned long)(radio.hz / 1000u % 1000u), (unsigned long)(radio.hz % 1000u / 10u),
                radio.mode == RADIO_USB ? "USB" : "set USB");
    lv_label_set_text(u.dial, t);
    lv_obj_set_style_text_color(u.dial, lv_color_hex(radio.mode == RADIO_USB ? RX_UI_CYAN : RX_UI_AMBER), 0);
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
    rx_ui_key_text(u.keys[K_SLANT], s.auto_slant ? "SLANT AUTO" : "SLANT OFF");
    if (state < 0)
        lv_label_set_text(u.over, "The receiver did not start (no 12 kHz audio, or no room): EXIT and tell us.");
    else if (!s.started)
        lv_label_set_text(u.over, "Waiting for a chart. Tune USB 1.9 kHz below the station's published "
                                  "frequency, at the time its schedule gives. Receive only.");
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
    radio_audio_use(RADIO_AUDIO_RXAPP, 0);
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
    .audio_sample = rx_feed_sample,
    .leaving = leaving,
    .info = info,
};
