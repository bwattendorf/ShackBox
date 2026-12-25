/* ALE.BIN: the app (apps/kit/app_kit.h) around the 2G ALE receiver
 * (ale_run.h): the stations heard calling, answering and sounding on an
 * ALE calling channel, freshest first, with the word type that carried
 * each call and a copy-quality figure.
 *
 * Receive only: no gen_tx, no app_tx, no keying of any kind; the dial is
 * the operator's. The receive audio is the kit's feed (rx_feed.h), the
 * receiver runs on the app's own task in the ~1.7 KB the app lends it.
 * Started from MENU 2 > DIGITAL > APPS (the card's app list) or its tile;
 * EXIT comes back to ShackBox. */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "kit_radio.h"
#include "lib.h"
#include "remote.h"
#include "rx_feed.h"
#include "rx_ui.h"
#include "ale_run.h"

#define POLL_MS     50
#define VIEW_MS     250                 /* the screen's copy made this often */
#define ALE_STACK   8192                /* words: 32 KB ("ale" says what was never used) */
#define WORK_BYTES  4096                /* the receiver's (sbx_ale_work_size, about 1.7 KB) */
#define LIST_LINES  8                   /* heard stations shown on the screen */

static uint8_t work[WORK_BYTES] __attribute__((aligned(8)));

/* ------------------------------------------------------------ shared */

static struct ale_view view;            /* the task's copy, under a critical section */
static struct {
    int clear;
} ask;
static volatile int run_state;          /* 0 starting, 1 running, -1 the receiver refused */
static TaskHandle_t task;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* ------------------------------------------------------------- the task */

static void ale_task(void *arg)
{
    uint32_t last_view = 0;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library is hard-float */
    while (app_kit_radio_up() == 0)     /* the radio first: the settings read, the feed */
        vTaskDelay(pdMS_TO_TICKS(100));
    if (rx_feed_start(ale_run_audio) || ale_run_start(work, sizeof work)) {
        run_state = -1;
        for (;;)
            vTaskDelay(portMAX_DELAY);
    }
    kit_rx_audio(KIT_RX_MAIN, rx_feed_sample);
    run_state = 1;
    for (;;) {
        int clear;

        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        taskENTER_CRITICAL();
        clear = ask.clear;
        ask.clear = 0;
        taskEXIT_CRITICAL();
        if (clear)
            ale_run_reset();
        rx_feed_pump(rx_feed_written());        /* the receiver fed (ale_run_audio) */
        if (now_ms() - last_view >= VIEW_MS || clear) {
            static struct ale_view v;

            last_view = now_ms();
            ale_run_view(&v);
            taskENTER_CRITICAL();
            view = v;
            taskEXIT_CRITICAL();
        }
    }
}

/* ------------------------------------------------------------ the screen */

enum { K_CLEAR, K_EXIT, K_N };
static const char *const key_names[K_N] = { "CLEAR", "EXIT" };

static struct {
    lv_obj_t *state, *dial, *counts, *head, *line[LIST_LINES], *note, *keys[K_N];
} u;

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (k == K_CLEAR) {
        taskENTER_CRITICAL();
        ask.clear = 1;
        taskEXIT_CRITICAL();
    } else if (k == K_EXIT) {
        app_kit_exit();
    }
}

static void gui_build(lv_obj_t *scr)
{
    lv_obj_t *t = rx_ui_label(scr, &lv_font_montserrat_20, RX_UI_FG, 8, 4, 0);

    lv_label_set_text(t, "2G ALE");
    u.state = rx_ui_label(scr, &lv_font_montserrat_20, RX_UI_GREEN, 150, 4, 0);
    u.dial = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_CYAN, 250, 9, 222);
    u.counts = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_DIM, 8, 32, 464);
    u.head = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_DIM, 8, 50, 464);
    lv_label_set_text(u.head, "STATION    TYPE   Q   HEARD   LAST");
    for (int i = 0; i < LIST_LINES; i++)
        u.line[i] = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_FG, 8, 68 + i * 19, 464);
    u.note = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_AMBER, 8, 206, 464);
    rx_ui_keys(scr, key_names, K_N, on_key, u.keys);
    lv_label_set_text(u.note, "Receive only. Tune USB on an ALE calling channel; stations heard are listed.");
}

/* "14.109.00" for @hz, "-" for 0 */
static void freq_text(char *t, int size, uint32_t hz)
{
    if (!hz)
        lv_snprintf(t, size, "-");
    else
        lv_snprintf(t, size, "%lu.%03lu.%02lu", (unsigned long)(hz / 1000000u), (unsigned long)(hz / 1000u % 1000u),
                    (unsigned long)(hz % 1000u / 10u));
}

static void gui_tick(void)
{
    static struct ale_view v;
    char t[96], f[24];
    int state = run_state;
    struct kit_rx rx;

    kit_rx_get(KIT_RX_MAIN, &rx);
    taskENTER_CRITICAL();
    v = view;
    taskEXIT_CRITICAL();
    lv_label_set_text(u.state, state < 0 ? "ERROR" : state ? "RX" : "...");
    lv_obj_set_style_text_color(u.state, lv_color_hex(state == 1 ? RX_UI_GREEN : RX_UI_AMBER), 0);
    freq_text(f, sizeof f, rx.hz);
    lv_snprintf(t, sizeof t, "%s  %s", f,
                rx.mode == KIT_USB ? "USB" : rx.mode == KIT_LSB ? "LSB" : "not SSB");
    lv_label_set_text(u.dial, t);
    lv_snprintf(t, sizeof t, "Words %lu   Soundings %lu   Calls %lu   %lu s heard",
                (unsigned long)v.words, (unsigned long)v.soundings, (unsigned long)v.sections,
                (unsigned long)v.seconds);
    lv_label_set_text(u.counts, t);
    for (int i = 0; i < LIST_LINES; i++) {
        if (i < v.n_heard) {
            const struct ale_heard_line *h = &v.heard[i];
            uint32_t ago = v.seconds > h->last_seconds ? v.seconds - h->last_seconds : 0;

            lv_snprintf(t, sizeof t, "%-10s %-5s %2u  %4ux  %5lus%s", h->call, ale_run_type(h->kind),
                        (unsigned)h->quality, (unsigned)h->count, (unsigned long)ago, h->sounding ? "  snd" : "");
            lv_label_set_text(u.line[i], t);
            lv_obj_set_style_text_color(u.line[i], lv_color_hex(h->sounding ? RX_UI_CYAN : RX_UI_FG), 0);
        } else {
            lv_label_set_text(u.line[i], i == 0 ? (state > 0 ? "listening..." : "") : "");
            lv_obj_set_style_text_color(u.line[i], lv_color_hex(RX_UI_DIM), 0);
        }
    }
    if (state < 0)
        lv_label_set_text(u.note, "The receiver did not start (no 12 kHz audio): EXIT and tell us.");
}

/* ----------------------------------------------------------- the console */

static int cmd_ale(int argc, char **argv)
{
    static struct ale_view v;

    if (argc >= 1 && same_text(argv[0], "clear")) {
        taskENTER_CRITICAL();
        ask.clear = 1;
        taskEXIT_CRITICAL();
        say("2G ALE: cleared\n");
        return CMD_OK;
    }
    if (argc >= 1)
        return CMD_USAGE;
    taskENTER_CRITICAL();
    v = view;
    taskEXIT_CRITICAL();
    say("2G ALE: %s, %lu s of audio, %lu words, %lu soundings, %lu calls, %d stations heard\n",
        run_state < 0 ? "not started" : "receiving", (unsigned long)v.seconds, (unsigned long)v.words,
        (unsigned long)v.soundings, (unsigned long)v.sections, v.n_heard);
    for (int i = 0; i < v.n_heard; i++) {
        const struct ale_heard_line *h = &v.heard[i];
        uint32_t ago = v.seconds > h->last_seconds ? v.seconds - h->last_seconds : 0;

        say("  %-10s %-5s q%u %ux%s %lus ago\n", h->call, ale_run_type(h->kind), (unsigned)h->quality,
            (unsigned)h->count, h->sounding ? " sounding" : "", (unsigned long)ago);
    }
    say("  lost %lu audio samples; receive only, nothing is sent\n", (unsigned long)rx_feed_lost());
    if (task)
        say("  the ALE task: %lu bytes of its stack never used\n",
            (unsigned long)(uxTaskGetStackHighWaterMark(task) * sizeof(StackType_t)));
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "ale", "[clear]", 0, "2G ALE: the stations heard; clear the list (receive only)", cmd_ale },
};

/* --------------------------------------------------------------- the app */

static void start(void)
{
    if (!task)
        xTaskCreate(ale_task, "ale", ALE_STACK, 0, 1, &task);
}

static void leaving(void)
{
    kit_rx_audio(KIT_RX_MAIN, 0);
}

static void info(void)
{
    say("2G ALE: receive only; %s\n", run_state < 0 ? "not started" : "running");
}

const struct app_def app_def = {
    .name = "ALE",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .gui_build = gui_build,
    .gui_tick = gui_tick,
    .leaving = leaving,
    .info = info,
    .keep_tune = 1,                     /* ShackBox comes back where this left the radio */
};
