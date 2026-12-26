/* CWSKIM.BIN: the app (apps/kit/app_kit.h) around the CW skimmer
 * (skim_run.h): every CW signal in the passband decoded at once, the calls
 * heard calling spotted, the operator's wanted calls (\SHACKBOX\CONFIG\
 * SKIMCALL.TXT) an alert, and NEXT for the best signal not looked at yet.
 *
 * Receive only: no gen_tx, no app_tx, no keying of any kind; the dial is
 * the operator's (NEXT shows where a signal is, it does not tune). The
 * receive audio is the kit's feed (rx_feed.h), the skimmer runs on the
 * app's own task. Started from MENU 2 > DIGITAL > APPS (the card's app list), as
 * APPS; EXIT comes back to ShackBox. */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "fat.h"
#include "kit_launch.h"
#include "kit_qso.h"
#include "kit_radio.h"
#include "kit_station.h"
#include "lib.h"
#include "remote.h"
#include "rx_feed.h"
#include "rx_ui.h"
#include "sd_paths.h"
#include "skim_run.h"

#define POLL_MS    50
#define VIEW_MS    250                  /* the screen's copy made this often */
#define SKIM_STACK 8192                 /* words: 32 KB ("skim" says what was never used) */
#define CHAN_LINES 8
#define SPOT_LINES 8

/* ------------------------------------------------------------ shared */

/* under a critical section: the screen's copy and what it asks */
static struct skim_view view;
static struct {
    int clear, next, pause_flip;
    int watch_ready;                    /* the card's SKIMCALL.TXT read, for the task */
} ask;
static int paused;                      /* the task's: PAUSE, nothing fed */
static volatile int run_state;          /* 0 starting, 1 running, 2 paused, -1 the skimmer refused */
static struct skim_spot_line next_line; /* NEXT's answer (call "" none yet) */
static volatile int next_n;             /* NEXT asked this many times (the screen shows a new one) */

static char watch_text[SKIM_WATCH_MAX + 512];   /* SKIMCALL.TXT, sectors whole */
static int watch_len, watch_found;      /* its bytes; 1 found on the card */
static TaskHandle_t task;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* ------------------------------------------------------------- the task */

static void skim_task(void *arg)
{
    uint32_t last_view = 0;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library is hard-float */
    while (app_kit_radio_up() == 0)     /* the radio first: the settings read, the feed */
        vTaskDelay(pdMS_TO_TICKS(100));
    if (rx_feed_start(skim_run_audio) || skim_run_start()) {
        run_state = -1;
        for (;;)
            vTaskDelay(portMAX_DELAY);
    }
    kit_rx_audio(KIT_RX_MAIN, rx_feed_sample);
    run_state = 1;
    for (;;) {
        int clear, next, flip, watch;

        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        taskENTER_CRITICAL();
        clear = ask.clear;
        next = ask.next;
        flip = ask.pause_flip;
        watch = ask.watch_ready;
        ask.clear = ask.next = ask.pause_flip = ask.watch_ready = 0;
        taskEXIT_CRITICAL();
        if (watch)
            skim_run_watch(watch_text, watch_len);
        if (clear)
            skim_run_start();
        if (flip)
            paused = !paused;
        if (paused) {
            rx_feed_seek(rx_feed_written());    /* nothing heard while paused */
        } else {
            rx_feed_pump(rx_feed_written());    /* the skimmer fed (skim_run_audio) */
        }
        if (next) {
            struct skim_spot_line l;

            if (!skim_run_next(&l))
                memset(&l, 0, sizeof l);
            taskENTER_CRITICAL();
            next_line = l;
            taskEXIT_CRITICAL();
            next_n++;
        }
        run_state = paused ? 2 : 1;
        if (now_ms() - last_view >= VIEW_MS || clear || watch) {
            static struct skim_view v;

            last_view = now_ms();
            skim_run_view(&v);
            taskENTER_CRITICAL();
            view = v;
            taskEXIT_CRITICAL();
        }
    }
}

/* ------------------------------------------------------------- the card */

/* SKIMCALL.TXT once: the watch list for the task (the remote task, the card's owner) */
static void read_watch(void)
{
    uint32_t dir, cl, size;

    watch_found = 0;
    watch_len = 0;
    if (!sdp_find(SDP_CONFIG, SKIM_WATCH_FILE, &dir, &cl, &size)) {
        if (size > SKIM_WATCH_MAX)
            size = SKIM_WATCH_MAX;      /* the first part only */
        if (!fat_load(cl, size, (uint8_t *)watch_text, sizeof watch_text / 512 * 512)) {
            watch_len = (int)size;
            watch_found = 1;
        }
    }
    taskENTER_CRITICAL();
    ask.watch_ready = 1;
    taskEXIT_CRITICAL();
}

static void card_ready(void)
{
    read_watch();
}

static volatile int reread;

static void card_poll(void)
{
    if (reread) {
        reread = 0;
        read_watch();
    }
}

/* ------------------------------------------------------------ the screen */

enum { K_NEXT, K_CLEAR, K_PAUSE, K_WATCH, K_LOG, K_EXIT, K_N };
static const char *const key_names[K_N] = { "NEXT", "CLEAR", "PAUSE", "WATCH", "LOG", "EXIT" };

static struct {
    lv_obj_t *state, *dial, *counts, *chan[CHAN_LINES], *spot[SPOT_LINES], *note, *keys[K_N];
    int next_seen;
} u;

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    taskENTER_CRITICAL();
    if (k == K_NEXT)
        ask.next = 1;
    else if (k == K_CLEAR)
        ask.clear = 1;
    else if (k == K_PAUSE)
        ask.pause_flip = 1;
    taskEXIT_CRITICAL();
    if (k == K_WATCH)
        reread = 1;
    if (k == K_LOG) {                   /* the picked station (NEXT) onto the confirm card; keys nothing */
        struct skim_spot_line nl;

        taskENTER_CRITICAL();
        nl = next_line;
        taskEXIT_CRITICAL();
        kit_qso_log(nl.call, "CW", "", "599", "599");   /* no NEXT yet: the call entry opens */
    }
    if (k == K_EXIT)
        app_kit_exit();
}

/* a spot tapped: its station's page, with what was heard of it */
static int pick_spot(intptr_t i, struct stn_open *o)
{
    struct skim_spot_line s;
    struct kit_rx rx;
    uint32_t audio_ms;
    int have;

    taskENTER_CRITICAL();
    s = view.spot[i];
    have = i < view.n_spots;
    audio_ms = view.audio_ms;
    taskEXIT_CRITICAL();
    if (!have || !s.call[0])
        return 0;
    kit_rx_get(KIT_RX_MAIN, &rx);
    lv_snprintf(o->q.call, sizeof o->q.call, "%s", s.call);
    o->h.have = o->h.has_snr = 1;
    o->h.snr = (int16_t)(s.snr_ddb / 10);
    o->h.hz = skim_run_rf(rx.hz, rx.mode, rx.cw_pitch, s.offset_dhz);
    o->h.ago_s = (audio_ms - s.t_ms) / 1000u;
    lv_snprintf(o->h.mode, sizeof o->h.mode, "CW");
    lv_snprintf(o->h.text, sizeof o->h.text, "%u wpm", (unsigned)((s.wpm_x10 + 5) / 10));
    return 1;
}

static void gui_build(lv_obj_t *scr)
{
    lv_obj_t *t = rx_ui_label(scr, &lv_font_montserrat_20, RX_UI_FG, 8, 4, 0);

    lv_label_set_text(t, "CW SKIMMER");
    u.state = rx_ui_label(scr, &lv_font_montserrat_20, RX_UI_GREEN, 180, 4, 0);
    u.dial = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_CYAN, 250, 9, 222);
    u.counts = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_DIM, 8, 32, 464);
    for (int i = 0; i < CHAN_LINES; i++)
        u.chan[i] = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_FG, 8, 52 + i * 19, 282);
    for (int i = 0; i < SPOT_LINES; i++)
        stn_touch(u.spot[i] = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_FG, 298, 52 + i * 19, 176),
                  STN_TAP, pick_spot, i);
    u.note = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_AMBER, 8, 206, 464);
    rx_ui_keys(scr, key_names, K_N, on_key, u.keys);
    lv_label_set_text(u.note, "Receive only. Tune a CW band in CW/USB; NEXT shows where.");
}

/* "14.025.30" for @hz, "" for 0 */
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
    static struct skim_view v;
    struct skim_spot_line nl;
    char t[96], f[24];
    int state = run_state, nn = next_n;
    struct kit_rx rx;

    kit_rx_get(KIT_RX_MAIN, &rx);
    taskENTER_CRITICAL();
    v = view;
    nl = next_line;
    taskEXIT_CRITICAL();
    lv_label_set_text(u.state, state < 0 ? "ERROR" : state == 2 ? "PAUSED" : state ? "RX" : "...");
    lv_obj_set_style_text_color(u.state, lv_color_hex(state == 1 ? RX_UI_GREEN : RX_UI_AMBER), 0);
    rx_ui_key_text(u.keys[K_PAUSE], state == 2 ? "RESUME" : "PAUSE");
    freq_text(f, sizeof f, rx.hz);
    lv_snprintf(t, sizeof t, "%s  %s", f,
                rx.mode == KIT_CW ? "CW" : rx.mode == KIT_CWR ? "CW-R" : rx.mode == KIT_USB ? "USB"
                : rx.mode == KIT_LSB ? "LSB" : "not CW/SSB");
    lv_label_set_text(u.dial, t);
    lv_snprintf(t, sizeof t, "Signals %d  Spots %lu  Alerts %lu  Watch %d  %lu s heard", v.n_chan,
                (unsigned long)v.spots, (unsigned long)v.alerts, v.watch, (unsigned long)(v.audio_ms / 1000u));
    lv_label_set_text(u.counts, t);
    for (int i = 0; i < CHAN_LINES; i++) {
        if (i < v.n_chan) {
            const struct skim_chan_line *c = &v.chan[i];
            int n = (int)strlen(c->text);

            lv_snprintf(t, sizeof t, "%4ld Hz %2u wpm %s", (long)((c->offset_dhz + 5) / 10), (unsigned)((c->wpm_x10 + 5) / 10),
                        c->text + (n > 22 ? n - 22 : 0));
            lv_label_set_text(u.chan[i], t);
            lv_obj_set_style_text_color(u.chan[i], lv_color_hex(c->keying ? RX_UI_FG : RX_UI_DIM), 0);
        } else {
            lv_label_set_text(u.chan[i], i == 0 ? (state > 0 ? "listening..." : "") : "");
        }
    }
    for (int i = 0; i < SPOT_LINES; i++) {
        if (i < v.n_spots) {
            const struct skim_spot_line *s = &v.spot[i];
            uint32_t rf = skim_run_rf(rx.hz, rx.mode, rx.cw_pitch, s->offset_dhz);

            freq_text(f, sizeof f, rf);
            lv_snprintf(t, sizeof t, "%s%s %s", s->alert ? "! " : "", s->call, f);
            lv_label_set_text(u.spot[i], t);
            lv_obj_set_style_text_color(u.spot[i], lv_color_hex(s->alert ? RX_UI_AMBER : RX_UI_FG), 0);
        } else {
            lv_label_set_text(u.spot[i], i == 0 ? "no spots yet" : "");
            lv_obj_set_style_text_color(u.spot[i], lv_color_hex(RX_UI_DIM), 0);
        }
    }
    if (state < 0) {
        lv_label_set_text(u.note, "The skimmer did not start (no 12 kHz audio): EXIT and tell us.");
    } else if (nn != u.next_seen) {
        u.next_seen = nn;
        if (nl.call[0]) {
            freq_text(f, sizeof f, skim_run_rf(rx.hz, rx.mode, rx.cw_pitch, nl.offset_dhz));
            lv_snprintf(t, sizeof t, "NEXT: %s at %s (%ld Hz), %ld dB, %u wpm", nl.call, f,
                        (long)((nl.offset_dhz + 5) / 10), (long)(nl.snr_ddb / 10), (unsigned)((nl.wpm_x10 + 5) / 10));
        } else {
            lv_snprintf(t, sizeof t, "NEXT: nothing spotted yet");
        }
        lv_label_set_text(u.note, t);
    } else if (v.last_alert.call[0] && v.alerts) {
        freq_text(f, sizeof f, skim_run_rf(rx.hz, rx.mode, rx.cw_pitch, v.last_alert.offset_dhz));
        lv_snprintf(t, sizeof t, "ALERT: %s (watch list) at %s, %ld dB", v.last_alert.call, f,
                    (long)(v.last_alert.snr_ddb / 10));
        lv_label_set_text(u.note, t);
    } else {                            /* the tip, and whether the watch list was found */
        lv_label_set_text(u.note, watch_found ? "Receive only. Tune a CW band in CW/USB; NEXT shows where."
                                              : "Receive only. No SKIMCALL.TXT (watch list) on the card.");
    }
}

/* ----------------------------------------------------------- the console */

static int cmd_skim(int argc, char **argv)
{
    static struct skim_view v;

    if (argc >= 1 && same_text(argv[0], "next")) {
        taskENTER_CRITICAL();
        ask.next = 1;
        taskEXIT_CRITICAL();
        say("CW skimmer: NEXT asked (shown on the screen)\n");
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "clear")) {
        taskENTER_CRITICAL();
        ask.clear = 1;
        taskEXIT_CRITICAL();
        say("CW skimmer: cleared\n");
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "watch")) {
        reread = 1;
        say("CW skimmer: " SKIM_WATCH_FILE " read again (the card's config folder)\n");
        return CMD_OK;
    }
    if (argc >= 1)
        return CMD_USAGE;
    taskENTER_CRITICAL();
    v = view;
    taskEXIT_CRITICAL();
    say("CW skimmer: %s, %lu s of audio, %d signals, %lu spots, %lu alerts, %d calls watched%s\n",
        run_state < 0 ? "not started" : run_state == 2 ? "paused" : "receiving", (unsigned long)(v.audio_ms / 1000u),
        v.n_chan, (unsigned long)v.spots, (unsigned long)v.alerts, v.watch,
        watch_found ? "" : " (no " SKIM_WATCH_FILE ")");
    for (int i = 0; i < v.n_chan; i++)
        say("  %5ld Hz %3u wpm %4ld dB  %s\n", (long)((v.chan[i].offset_dhz + 5) / 10),
            (unsigned)((v.chan[i].wpm_x10 + 5) / 10), (long)(v.chan[i].snr_ddb / 10), v.chan[i].text);
    for (int i = 0; i < v.n_spots; i++)
        say("  spot %s%s %ld Hz %ld dB %u wpm at %lu s\n", v.spot[i].call, v.spot[i].alert ? " (ALERT)" : "",
            (long)((v.spot[i].offset_dhz + 5) / 10), (long)(v.spot[i].snr_ddb / 10),
            (unsigned)((v.spot[i].wpm_x10 + 5) / 10), (unsigned long)(v.spot[i].t_ms / 1000u));
    say("  lost: %lu audio samples, %lu spots; nothing is sent\n", (unsigned long)rx_feed_lost(), (unsigned long)v.lost);
    if (task)
        say("  the skimmer's task: %lu bytes of its stack never used\n",
            (unsigned long)(uxTaskGetStackHighWaterMark(task) * sizeof(StackType_t)));
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "skim", "[next | clear | watch]", 0,
      "CW skimmer: the signals and spots; NEXT; clear; read SKIMCALL.TXT again (receive only)", cmd_skim },
};

/* --------------------------------------------------------------- the app */

static void start(void)
{
    if (!task)
        xTaskCreate(skim_task, "skim", SKIM_STACK, 0, 1, &task);
}

static void leaving(void)
{
    kit_rx_audio(KIT_RX_MAIN, 0);
}

static void info(void)
{
    say("CW skimmer: receive only; %s\n", run_state < 0 ? "not started" : "running");
}

const struct app_def app_def = {
    .name = "CWSKIM",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .card_ready = card_ready,
    .card_poll = card_poll,
    .gui_build = gui_build,
    .gui_tick = gui_tick,
    .leaving = leaving,
    .info = info,
    .station = &kit_station,            /* a spot tapped: its station's page */
};
