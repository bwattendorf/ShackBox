/* NWRSAME.BIN: the app (apps/kit/app_kit.h) around the SAME / EAS receiver
 * (same_run.h): the warning headers NOAA Weather Radio and the Emergency
 * Alert System send (47 CFR 11.31) decoded from the FM receive audio, with
 * the event, the counties, and when each expires; a county list on the
 * card (\SHACKBOX\CONFIG\COUNTIES.TXT) marks the ones that cover the
 * operator. TUNE steps through the seven NOAA Weather Radio channels.
 *
 * Receive only: no gen_tx, no app_tx, no keying of any kind; TUNE only
 * moves the main receiver. The receive audio is the kit's feed
 * (rx_feed.h), 12 kHz; the receiver runs on the app's own task. Started
 * from MENU 2 > DIGITAL > APPS (the card's app list) or its DIGITAL tile;
 * EXIT comes back to ShackBox. */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "fat.h"
#include "kit_radio.h"
#include "lib.h"
#include "remote.h"
#include "rx_feed.h"
#include "rx_ui.h"
#include "same_run.h"
#include "sd_paths.h"

#define POLL_MS     50
#define VIEW_MS     250
#define SAME_STACK  4096                /* words: the receiver is the library's own .bss, not the stack */
#define SAME_RATE   RX_FEED_OUT         /* 12 kHz, the feed's output (sbx_nwr accepts it) */
#define LIST_LINES  6
#define COUNTY_MAX  512                 /* COUNTIES.TXT bytes read */

/* the seven NOAA Weather Radio channels (public: NWS WX1..WX7), FM */
static const uint32_t nwr_chan[] = {
    162400000u, 162425000u, 162450000u, 162475000u, 162500000u, 162525000u, 162550000u,
};
#define NWR_CHANS ((int)(sizeof nwr_chan / sizeof nwr_chan[0]))

/* ------------------------------------------------------------ shared */

static struct same_view view;
static struct {
    int clear, tune, county_ready;
} ask;
static volatile int run_state;          /* 0 starting, 1 running, -1 refused */
static int last_open = 1;               /* the squelch last seen, to flush on close */

static char county_text[COUNTY_MAX + 512];
static int county_len, county_found;
static TaskHandle_t task;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* ------------------------------------------------------------- the task */

static void same_task(void *arg)
{
    uint32_t last_view = 0;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library is hard-float */
    while (app_kit_radio_up() == 0)
        vTaskDelay(pdMS_TO_TICKS(100));
    if (rx_feed_start(same_run_audio) || same_run_start(SAME_RATE)) {
        run_state = -1;
        for (;;)
            vTaskDelay(portMAX_DELAY);
    }
    kit_rx_audio(KIT_RX_MAIN, rx_feed_sample);
    run_state = 1;
    for (;;) {
        struct kit_rx rx;
        int clear, tune, county;

        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        taskENTER_CRITICAL();
        clear = ask.clear;
        tune = ask.tune;
        county = ask.county_ready;
        ask.clear = ask.tune = ask.county_ready = 0;
        taskEXIT_CRITICAL();
        if (county)
            same_run_counties(county_text, county_len);
        if (clear)
            same_run_start(SAME_RATE);
        if (tune) {                     /* step to the next NWR channel, FM */
            kit_rx_get(KIT_RX_MAIN, &rx);
            int at = -1;

            for (int i = 0; i < NWR_CHANS; i++)
                if (rx.hz == nwr_chan[i])
                    at = i;
            kit_rx_tune(KIT_RX_MAIN, nwr_chan[(at + 1) % NWR_CHANS], KIT_FM);
        }
        kit_rx_get(KIT_RX_MAIN, &rx);
        if (last_open && !rx.open)      /* squelch just closed: end any message */
            same_run_flush();
        last_open = rx.open;
        rx_feed_pump(rx_feed_written()); /* the receiver fed (same_run_audio) */
        if (now_ms() - last_view >= VIEW_MS || clear || county) {
            static struct same_view v;

            last_view = now_ms();
            same_run_view(&v);
            taskENTER_CRITICAL();
            view = v;
            taskEXIT_CRITICAL();
        }
    }
}

/* ------------------------------------------------------------- the card */

static void read_county(void)
{
    uint32_t dir, cl, size;

    county_found = 0;
    county_len = 0;
    if (!sdp_find(SDP_CONFIG, COUNTIES_FILE, &dir, &cl, &size)) {
        if (size > COUNTY_MAX)
            size = COUNTY_MAX;
        if (!fat_load(cl, size, (uint8_t *)county_text, sizeof county_text / 512 * 512)) {
            county_len = (int)size;
            county_found = 1;
        }
    }
    taskENTER_CRITICAL();
    ask.county_ready = 1;
    taskEXIT_CRITICAL();
}

static void card_ready(void)
{
    read_county();
}

static volatile int reread;

static void card_poll(void)
{
    if (reread) {
        reread = 0;
        read_county();
    }
}

/* ------------------------------------------------------------ the screen */

enum { K_TUNE, K_COUNTY, K_CLEAR, K_EXIT, K_N };
static const char *const key_names[K_N] = { "TUNE", "COUNTY", "CLEAR", "EXIT" };

static struct {
    lv_obj_t *state, *dial, *counts, *line[LIST_LINES], *note, *keys[K_N];
} u;

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    taskENTER_CRITICAL();
    if (k == K_TUNE)
        ask.tune = 1;
    else if (k == K_CLEAR)
        ask.clear = 1;
    taskEXIT_CRITICAL();
    if (k == K_COUNTY)
        reread = 1;
    if (k == K_EXIT)
        app_kit_exit();
}

static void gui_build(lv_obj_t *scr)
{
    lv_obj_t *t = rx_ui_label(scr, &lv_font_montserrat_20, RX_UI_FG, 8, 4, 0);

    lv_label_set_text(t, "NOAA WX ALERTS");
    u.state = rx_ui_label(scr, &lv_font_montserrat_20, RX_UI_GREEN, 210, 4, 0);
    u.dial = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_CYAN, 300, 9, 172);
    u.counts = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_DIM, 8, 32, 464);
    for (int i = 0; i < LIST_LINES; i++)
        u.line[i] = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_FG, 8, 52 + i * 20, 464);
    u.note = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_AMBER, 8, 206, 464);
    rx_ui_keys(scr, key_names, K_N, on_key, u.keys);
    lv_label_set_text(u.note, "Receive only. TUNE a NOAA weather channel (162 MHz, FM) and leave it on.");
}

static void freq_text(char *t, int size, uint32_t hz)
{
    if (!hz)
        lv_snprintf(t, size, "-");
    else
        lv_snprintf(t, size, "%lu.%03lu", (unsigned long)(hz / 1000000u), (unsigned long)(hz / 1000u % 1000u));
}

static void gui_tick(void)
{
    static struct same_view v;
    char t[160], ev[SAME_EVENT_MAX], f[16];
    int state = run_state, for_me = 0;
    struct kit_rx rx;

    kit_rx_get(KIT_RX_MAIN, &rx);
    taskENTER_CRITICAL();
    v = view;
    taskEXIT_CRITICAL();
    lv_label_set_text(u.state, state < 0 ? "ERROR" : v.tone ? "ALERT TONE" : state ? "RX" : "...");
    lv_obj_set_style_text_color(u.state, lv_color_hex(state < 0 ? RX_UI_AMBER : v.tone ? RX_UI_AMBER : RX_UI_GREEN), 0);
    freq_text(f, sizeof f, rx.hz);
    lv_snprintf(t, sizeof t, "%s %s", f, rx.mode == KIT_FM ? "FM" : kit_mode_name(rx.mode));
    lv_label_set_text(u.dial, t);
    lv_snprintf(t, sizeof t, "Alerts %lu   EOM %lu   bad %lu   filtered %lu   counties %d%s   %lu s",
                (unsigned long)v.c.alerts, (unsigned long)v.c.eoms, (unsigned long)v.c.discarded,
                (unsigned long)v.c.filtered, v.counties, county_found ? "" : " (no " COUNTIES_FILE ")",
                (unsigned long)(v.audio_ms / 1000u));
    lv_label_set_text(u.counts, t);
    for (int i = 0; i < LIST_LINES; i++) {
        if (i < v.n) {
            const struct same_alert *a = &v.a[i];

            same_run_event_line(a->event, ev, sizeof ev);
            lv_snprintf(t, sizeof t, "%s%s  %s  %u co.  exp %03u %02u:%02uz", a->for_me ? "! " : "", ev,
                        a->org, (unsigned)a->loc_count, (unsigned)a->exp_day, (unsigned)a->exp_hour,
                        (unsigned)a->exp_min);
            lv_label_set_text(u.line[i], t);
            lv_obj_set_style_text_color(u.line[i], lv_color_hex(a->for_me ? RX_UI_AMBER : RX_UI_FG), 0);
            if (a->for_me)
                for_me = 1;
        } else {
            lv_label_set_text(u.line[i], i == 0 ? (state > 0 ? "No alerts yet (listening)." : "") : "");
            lv_obj_set_style_text_color(u.line[i], lv_color_hex(RX_UI_DIM), 0);
        }
    }
    if (state < 0) {
        lv_label_set_text(u.note, "The receiver did not start (no 12 kHz audio): EXIT and tell us.");
    } else if (v.n && v.a[0].seq <= v.last_eom_seq) {
        lv_label_set_text(u.note, "End of Message: the last warning is over.");
    } else if (for_me) {
        lv_label_set_text(u.note, "An alert covers your area (" COUNTIES_FILE "). Listen for the voice message.");
    } else if (v.counties == 0 && v.n) {
        lv_label_set_text(u.note, "Set " COUNTIES_FILE " in the card's config folder to flag alerts for your area.");
    } else {
        lv_label_set_text(u.note, "Receive only. TUNE a NOAA weather channel (162 MHz, FM) and leave it on.");
    }
}

/* ----------------------------------------------------------- the console */

static int cmd_same(int argc, char **argv)
{
    static struct same_view v;

    if (argc >= 1 && same_text(argv[0], "county")) {
        reread = 1;
        say("NWR SAME: " COUNTIES_FILE " read again (the card's config folder)\n");
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "clear")) {
        taskENTER_CRITICAL();
        ask.clear = 1;
        taskEXIT_CRITICAL();
        say("NWR SAME: cleared\n");
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "tune")) {
        taskENTER_CRITICAL();
        ask.tune = 1;
        taskEXIT_CRITICAL();
        say("NWR SAME: stepping to the next NOAA weather channel\n");
        return CMD_OK;
    }
    if (argc >= 1)
        return CMD_USAGE;
    taskENTER_CRITICAL();
    v = view;
    taskEXIT_CRITICAL();
    say("NWR SAME: %s, %lu s of audio, %lu alerts, %lu EOM, %lu bad, %lu filtered, %d counties%s, tone %s\n",
        run_state < 0 ? "not started" : "receiving", (unsigned long)(v.audio_ms / 1000u),
        (unsigned long)v.c.alerts, (unsigned long)v.c.eoms, (unsigned long)v.c.discarded,
        (unsigned long)v.c.filtered, v.counties, county_found ? "" : " (no " COUNTIES_FILE ")", v.tone ? "on" : "off");
    for (int i = 0; i < v.n; i++) {
        char ev[SAME_EVENT_MAX];

        same_run_event_line(v.a[i].event, ev, sizeof ev);
        say("  %s%s %s  %u counties  exp %03u %02u:%02uz  %s\n", v.a[i].for_me ? "! " : "", ev, v.a[i].org,
            (unsigned)v.a[i].loc_count, (unsigned)v.a[i].exp_day, (unsigned)v.a[i].exp_hour,
            (unsigned)v.a[i].exp_min, v.a[i].text);
    }
    say("  lost: %lu audio samples, %lu messages overwritten; nothing is sent\n", (unsigned long)rx_feed_lost(),
        (unsigned long)v.c.msgs_lost);
    if (task)
        say("  the receiver's task: %lu bytes of its stack never used\n",
            (unsigned long)(uxTaskGetStackHighWaterMark(task) * sizeof(StackType_t)));
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "same", "[tune | county | clear]", 0,
      "NOAA Weather Radio SAME alerts: the warnings decoded; step the channel; read " COUNTIES_FILE "; clear (receive only)",
      cmd_same },
};

/* --------------------------------------------------------------- the app */

static void start(void)
{
    if (!task)
        xTaskCreate(same_task, "same", SAME_STACK, 0, 1, &task);
}

static void leaving(void)
{
    kit_rx_audio(KIT_RX_MAIN, 0);
}

static void info(void)
{
    say("NWR SAME: receive only; %s\n", run_state < 0 ? "not started" : "running");
}

const struct app_def app_def = {
    .name = "NWRSAME",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .card_ready = card_ready,
    .card_poll = card_poll,
    .gui_build = gui_build,
    .gui_tick = gui_tick,
    .leaving = leaving,
    .info = info,
    .keep_tune = 1,                     /* leave the radio on the weather channel for ShackBox */
};
