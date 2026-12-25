/* JT9.BIN: the app (apps/kit/app_kit.h) around the slotted weak-signal
 * receiver (weak_run.h): JT9. MSK144 and FST4W (ShackBox's own codes,
 * which decode no real on-air signal) are compiled out unless
 * WEAK_OWN_CODES is 1; then the MODE key steps through them as FT8's page
 * chooses its mode.
 *
 * Receive only: nothing here sends or keys, of any kind; the dial is the
 * operator's. The receive audio is the kit's feed (rx_feed.h); the slots
 * are cut by UTC (rx_clock.h: ShackBox's at the start, then the app's own
 * GPS), decoded at each slot's end on the app's own task. Started from
 * MENU 2 > DIGITAL > APPS (the card's app list); EXIT comes back. */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "gps.h"
#include "handover.h"
#include "kit_radio.h"
#include "kit_station.h"
#include "lib.h"
#include "remote.h"
#include "rx_clock.h"
#include "rx_feed.h"
#include "rx_ui.h"
#include "settings.h"
#include "timeset.h"
#include "weak_run.h"

#define POLL_MS    50
#define WEAK_STACK 40960                /* words: 160 KB (the decoders' working arrays; "weak" says what was never used) */
#define SHOWN      9                    /* decodes on the screen */

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

/* ------------------------------------------------------------ shared */

static struct rx_clock clk;             /* the task's */
static struct {
    struct weak_status st;
    struct weak_line line[SHOWN];
    int n_lines;
    uint64_t utc_ms;
    int clock_src;
    uint32_t lost;
} view;                                 /* the task's copy, under a critical section */
static struct {
    int mode, clear;                    /* asked: mode -1 none */
} ask = { -1, 0 };
static volatile int run_state;          /* 0 starting, 1 running, -1 refused */
static volatile int mode_refused;       /* JT9's area held elsewhere: said on the screen */
static TaskHandle_t task;

/* ------------------------------------------------------------- the task */

static void weak_task(void *arg)
{
    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library is hard-float */
    while (app_kit_radio_up() == 0)
        vTaskDelay(pdMS_TO_TICKS(100));
    if (rx_feed_start(weak_run_audio)) {
        run_state = -1;
        for (;;)
            vTaskDelay(portMAX_DELAY);
    }
    kit_rx_audio(KIT_RX_MAIN, rx_feed_sample);
    run_state = 1;
    mode_refused = weak_run_set_mode(WEAK_JT9) != 0;    /* JT9's area claimed */
    for (unsigned tries = 0;; tries++) {
        uint64_t utc;
        int src, mode, clear;

        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        taskENTER_CRITICAL();
        mode = ask.mode;
        clear = ask.clear;
        ask.mode = -1;
        ask.clear = 0;
        taskEXIT_CRITICAL();
        if (mode < 0 && mode_refused && tries % 20 == 0) {
            struct weak_status now;

            weak_run_status(&now);
            mode = now.mode;            /* the area held elsewhere: asked again each second */
        }
        if (mode >= 0)
            mode_refused = weak_run_set_mode(mode) != 0;
        if (clear)
            weak_run_clear();
        src = rx_clock_ms(&clk, &gps, now_ms(), &utc);
        weak_run_step(utc, rx_feed_written());  /* the slot's audio in; at its end, decoded */
        {
            struct weak_status st;
            struct weak_line l[SHOWN];
            int n;

            weak_run_status(&st);
            n = weak_run_lines(l, SHOWN);
            taskENTER_CRITICAL();
            view.st = st;
            memcpy(view.line, l, sizeof l);
            view.n_lines = n;
            view.utc_ms = utc;
            view.clock_src = src;
            view.lost = rx_feed_lost();
            taskEXIT_CRITICAL();
        }
    }
}

/* ------------------------------------------------------------ the screen */

enum { K_MODE, K_CLEAR, K_EXIT, K_N };
static const char *const key_names[K_N] = { "MODE JT9", "CLEAR", "EXIT" };

static struct {
    lv_obj_t *state, *mode, *clock, *slot, *note, *head, *rows[SHOWN], *keys[K_N];
} u;

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    int cur;

    taskENTER_CRITICAL();
    cur = view.st.mode;
    if (k == K_MODE)
        ask.mode = weak_run_next_mode(ask.mode >= 0 ? ask.mode : cur);
    else if (k == K_CLEAR)
        ask.clear = 1;
    taskEXIT_CRITICAL();
    if (k == K_EXIT)
        app_kit_exit();
}

static const char *mode_note(int mode)
{
#if !WEAK_OWN_CODES
    (void)mode;
    return "JT9 (K1JT), 60 s slots, sync tone searched 1000 to 2757 Hz audio. Receive only.";
#else
    return mode == WEAK_JT9 ? "JT9: the real JT9 (K1JT), sync tone searched 1000 to 2757 Hz audio. Receive only."
         : mode == WEAK_FST4W ? "FST4W-120: ShackBox's own code, NOT WSJT-X compatible: only ShackBox's own "
                                "encoding decodes. 1390 to 1610 Hz audio. Receive only."
         : "MSK144: ShackBox's own code, NOT WSJT-X compatible: only ShackBox's own encoding decodes. "
           "Pings in 15 s slots, 1400 to 1600 Hz. Receive only.";
#endif
}

/* a message tapped: the page of the station that sent it */
static int pick_row(intptr_t i, struct stn_open *o)
{
    struct weak_line l;
    struct kit_rx rx;
    uint64_t utc;
    int have;

    taskENTER_CRITICAL();
    l = view.line[i];
    have = i < view.n_lines;
    utc = view.utc_ms;
    taskEXIT_CRITICAL();
    if (!have || stn_in_text(l.text, o->q.call))
        return 0;
    kit_rx_get(KIT_RX_MAIN, &rx);
    o->h.have = o->h.has_snr = 1;
    o->h.snr = l.snr_db;
    o->h.hz = rx.hz + (uint32_t)(l.freq_dhz / 10);     /* USB: the audio above the dial */
    if (utc && l.slot_utc && utc / 1000u >= l.slot_utc)
        o->h.ago_s = (uint32_t)(utc / 1000u) - l.slot_utc;
    lv_snprintf(o->h.mode, sizeof o->h.mode, "%s", weak_run_name(l.mode));
    lv_snprintf(o->h.text, sizeof o->h.text, "%s", l.text);
    return 1;
}

static void gui_build(lv_obj_t *scr)
{
    lv_obj_t *t = rx_ui_label(scr, &lv_font_montserrat_20, RX_UI_FG, 8, 4, 0);

    lv_label_set_text(t, "JT9");
    u.state = rx_ui_label(scr, &lv_font_montserrat_20, RX_UI_GREEN, 84, 4, 0);
    u.mode = rx_ui_label(scr, &lv_font_montserrat_20, RX_UI_CYAN, 140, 4, 0);
    u.clock = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_DIM, 260, 9, 212);
    u.slot = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_FG, 8, 30, 464);
    u.note = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_AMBER, 8, 48, 464);
    lv_label_set_long_mode(u.note, LV_LABEL_LONG_WRAP);
    u.head = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_DIM, 8, 84, 464);
    lv_label_set_text(u.head, "UTC      dB   DT    Hz    message");
    for (int i = 0; i < SHOWN; i++)
        stn_touch(u.rows[i] = rx_ui_label(scr, &lv_font_montserrat_14, RX_UI_FG, 8, 102 + 15 * i, 464),
                  STN_TAP, pick_row, i);
    rx_ui_keys(scr, key_names, K_N, on_key, u.keys);
}

static void hms(char *o, size_t n, uint32_t unix_s)
{
    uint32_t d = unix_s % 86400u;

    lv_snprintf(o, n, "%02lu%02lu%02lu", (unsigned long)(d / 3600u), (unsigned long)(d / 60u % 60u),
                (unsigned long)(d % 60u));
}

static void gui_tick(void)
{
    struct weak_status st;
    struct weak_line l[SHOWN];
    int n, src, state = run_state;
    uint64_t utc;
    char t[128], a[12];

    taskENTER_CRITICAL();
    st = view.st;
    memcpy(l, view.line, sizeof l);
    n = view.n_lines;
    utc = view.utc_ms;
    src = view.clock_src;
    taskEXIT_CRITICAL();
    lv_label_set_text(u.state, state < 0 ? "ERROR" : state ? "RX" : "...");
    lv_obj_set_style_text_color(u.state, lv_color_hex(state > 0 ? RX_UI_GREEN : RX_UI_AMBER), 0);
    lv_label_set_text(u.mode, weak_run_name(st.mode));
    lv_snprintf(t, sizeof t, "MODE %s", weak_run_name(st.mode));
    rx_ui_key_text(u.keys[K_MODE], t);
    if (utc) {
        hms(a, sizeof a, (uint32_t)(utc / 1000u));
        lv_snprintf(t, sizeof t, "%s UTC  %s", a,
                    src == RX_T_GPS ? "GPS" : src == RX_T_HELD ? "GPS lost: held" : "ShackBox's (no GPS yet)");
    } else {
        lv_snprintf(t, sizeof t, "no UTC: needs the GPS");
    }
    lv_label_set_text(u.clock, t);
    lv_obj_set_style_text_color(u.clock, lv_color_hex(src == RX_T_GPS ? RX_UI_DIM : RX_UI_AMBER), 0);
    if (state < 0) {
        lv_snprintf(t, sizeof t, "not started: no 12 kHz receive audio");
    } else if (mode_refused) {
        lv_snprintf(t, sizeof t, "JT9 refused: another receiver holds the work area");
    } else if (!utc) {
        lv_snprintf(t, sizeof t, "waiting for UTC (the slots are cut by the clock)");
    } else {
        uint32_t into, per = weak_run_period_s(st.mode);

        weak_run_slot_of(st.mode, utc, &into);
        if (st.in_slot)
            lv_snprintf(t, sizeof t, "slot %lu s of %lu; %lu slots decoded, %d in the last; %lu messages",
                        (unsigned long)(into / 1000u), (unsigned long)per, (unsigned long)st.slots, st.last_n < 0 ? 0 : st.last_n,
                        (unsigned long)st.decodes);
        else
            lv_snprintf(t, sizeof t, "waiting for the next whole slot: %lu s (%lu s slots)",
                        (unsigned long)(per - into / 1000u), (unsigned long)per);
    }
    lv_label_set_text(u.slot, t);
    lv_label_set_text(u.note, mode_note(st.mode));
    for (int i = 0; i < SHOWN; i++) {
        if (i >= n) {
            lv_label_set_text(u.rows[i], i == 0 ? "(nothing decoded yet)" : "");
            continue;
        }
        hms(a, sizeof a, l[i].slot_utc);
        lv_snprintf(t, sizeof t, "%s  %+3d  %+2d.%d  %4ld  %s%s", a, l[i].snr_db, l[i].dt_ds / 10,
                    (l[i].dt_ds < 0 ? -l[i].dt_ds : l[i].dt_ds) % 10, (long)(l[i].freq_dhz / 10), l[i].text,
                    l[i].mode != st.mode ? (l[i].mode == WEAK_JT9 ? "  (JT9)" : l[i].mode == WEAK_FST4W ? "  (FST4W)" : "  (MSK144)") : "");
        lv_label_set_text(u.rows[i], t);
    }
}

/* ----------------------------------------------------------- the console */

static int cmd_weak(int argc, char **argv)
{
    struct weak_status st;
    struct weak_line l[SHOWN];
    int n, src;
    uint64_t utc;
    uint32_t lost;

    if (argc >= 2 && same_text(argv[0], "mode")) {
        int m = same_text(argv[1], "msk144") ? WEAK_MSK144 : same_text(argv[1], "jt9") ? WEAK_JT9
              : same_text(argv[1], "fst4w") ? WEAK_FST4W : -1;

        if (m < 0)
            return CMD_USAGE;
        if (m != WEAK_JT9 && !WEAK_OWN_CODES) {
            say("weak: %s is not in this build (JT9 only: ShackBox's own %s decodes no real signal)\n",
                weak_run_name(m), weak_run_name(m));
            return CMD_OK;
        }
        taskENTER_CRITICAL();
        ask.mode = m;
        taskEXIT_CRITICAL();
        say("weak: %s from the next whole slot\n", weak_run_name(m));
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "clear")) {
        taskENTER_CRITICAL();
        ask.clear = 1;
        taskEXIT_CRITICAL();
        say("weak: the decodes cleared\n");
        return CMD_OK;
    }
    if (argc >= 1)
        return CMD_USAGE;
    taskENTER_CRITICAL();
    st = view.st;
    memcpy(l, view.line, sizeof l);
    n = view.n_lines;
    utc = view.utc_ms;
    src = view.clock_src;
    lost = view.lost;
    taskEXIT_CRITICAL();
    say("weak: %s, %s; UTC %s; %lu slots decoded, %lu messages; %lu audio samples lost; nothing is sent\n",
        weak_run_name(st.mode), run_state < 0 ? "not started" : st.in_slot ? "taking a slot" : "waiting for a slot",
        !utc ? "not known" : src == RX_T_GPS ? "GPS" : src == RX_T_HELD ? "GPS held" : "ShackBox's",
        (unsigned long)st.slots, (unsigned long)st.decodes, (unsigned long)lost);
    for (int i = 0; i < n; i++) {
        char a[12];

        hms(a, sizeof a, l[i].slot_utc);
        say("  %s %s %s%d dB %c%d.%d s %ld.%ld Hz %s\n", a, weak_run_name(l[i].mode),
            l[i].snr_db < 0 ? "" : "+", l[i].snr_db, l[i].dt_ds < 0 ? '-' : '+',
            (l[i].dt_ds < 0 ? -l[i].dt_ds : l[i].dt_ds) / 10, (l[i].dt_ds < 0 ? -l[i].dt_ds : l[i].dt_ds) % 10, (long)(l[i].freq_dhz / 10), (long)(l[i].freq_dhz % 10),
            l[i].text);
    }
    if (task)
        say("  the decoders' task: %lu bytes of its stack never used\n",
            (unsigned long)(uxTaskGetStackHighWaterMark(task) * sizeof(StackType_t)));
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "weak", WEAK_OWN_CODES ? "[mode msk144|jt9|fst4w | clear]" : "[clear]", 0,
      "JT9: the decodes, the clock (receive only)", cmd_weak },
};

/* --------------------------------------------------------------- the app */

/* before the scheduler: ShackBox's UTC from the hand-over, the GPS task */
static void start(void)
{
    struct handover h;

    rx_clock_start(&clk, handover_peek(HANDOVER, &h) ? h.utc : 0, 0);
    gps_init();
    if (!task)
        xTaskCreate(weak_task, "weak", WEAK_STACK, 0, 1, &task);
}

static void card_ready(void)
{
    struct settings s;

    settings_get(&s);
    gps_set_on(!s.gps_off);             /* as ShackBox keeps it (SET > GPS) */
}

static void leaving(void)
{
    kit_rx_audio(KIT_RX_MAIN, 0);
}

static void info(void)
{
    say("JT9: receive only; %s\n", run_state < 0 ? "not started" : "running");
}

const struct app_def app_def = {
    .name = "JT9",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .card_ready = card_ready,
    .gui_build = gui_build,
    .gui_tick = gui_tick,
    .leaving = leaving,
    .info = info,
    .station = &kit_station,            /* a message tapped: its station's page */
};
