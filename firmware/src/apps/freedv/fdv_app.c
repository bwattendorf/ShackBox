/* FREEDV.BIN: the app (apps/kit/app_kit.h, docs/FREEDV.md) around
 * VA3BPF's FreeDV (modes/fdv.c, codec2 1.3.0): its screen, its console
 * commands, the radio put in FreeDV (RADIO_FDV: USB, our DSP program's
 * receiver and modulator) and its modem task (fdv_run.h).
 *
 * Transmit is the operator's PTT on the radio, nothing here: radio.c asks
 * tx_guard as in ShackBox, so Transmit OFF, Max TX Power, the band plan,
 * the SWR trip, the time-out timer and FreeDV's bench lock
 * (tx_guard_fdv_locked, GEN_TX_BENCH_FDV 0) hold exactly as there. The
 * console's "gen_tx unlock freedv" (USB only, not saved) is the bench's. */
#define LOG_TAG "fdv"
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "kit_station.h"
#include "dials.h"
#include "dsp.h"
#include "keys.h"
#include "gen_tx.h"
#include "lib.h"
#include "log.h"
#include "lvgl.h"
#include "play_tx.h"
#include "radio.h"
#include "remote.h"
#include "settings.h"
#include "tx_guard.h"
#include "fdv.h"
#include "fdv_run.h"
#include "kit_qso.h"

/* ------------------------------------------------------------ the screen */

#define W 480
#define KEY_W 88
#define KEY_GAP 6
#define KEY_H 44
#define TUNE_HZ 10                      /* the main dial: Hz a count */

enum { K_700D, K_700E, K_1600, K_LOG, K_EXIT, K_N };
static const char *const key_text[K_N] = { "700D", "700E", "1600", "LOG", "EXIT" };

static struct {
    lv_obj_t *mode, *air, *freq, *sync, *snr, *heard, *us, *tx, *note;
    lv_obj_t *keys[K_N];
    char note_text[80];
} u;

static lv_obj_t *text(lv_obj_t *p, const lv_font_t *f, uint32_t colour, int x, int y)
{
    lv_obj_t *l = lv_label_create(p);

    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(colour), 0);
    lv_label_set_text(l, "");
    lv_obj_set_pos(l, x, y);
    return l;
}

static void note(const char *s)
{
    lv_snprintf(u.note_text, sizeof u.note_text, "%s", s);
    lv_label_set_text(u.note, u.note_text);
}

/* what the transmit side does now, in words */
static const char *tx_state(void)
{
    static char t[80];

    if (!tx_guard_enabled())
        return "Transmit OFF (ShackBox: SET > Function > Transmit): receive only";
    if (tx_guard_fdv_locked())
        return "TX locked (bench check first): receive only";
    lv_snprintf(t, sizeof t, "PTT sends FreeDV, at most %d %% power (Max TX Power, the build's ceiling)", tx_guard_ceiling());
    return t;
}

/* EXIT, on the screen or the radio's key */
static void leave_app(void)
{
    fdv_run_stop();                     /* nothing more to the SHARC, then back */
    note("Back to ShackBox");
    app_kit_exit();
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (k == K_EXIT) {
        leave_app();
        return;
    }
    if (k == K_LOG) {
        /* the call its text channel brought, if recent; else the call entry.
         * The confirm card keys nothing: FreeDV TX is the operator's PTT. */
        char heard[FDV_TEXT_LEN];
        uint32_t heard_ms, now = xTaskGetTickCount() * portTICK_PERIOD_MS;

        fdv_text_copy(&fdv_status, heard, &heard_ms);
        kit_qso_log(heard[0] && now - heard_ms < 60000 ? heard : "",
                    "FREEDV", radio_fdv_name(radio_fdv_mode()), "59", "59");
        return;
    }
    radio_set_fdv_mode(k);              /* K_700D.. are FDV_700D..: fdv.c opens it next */
}

static void gui_build(lv_obj_t *scr)
{
    lv_label_set_text(text(scr, &lv_font_montserrat_20, 0xE8ECF4, 10, 6), "FreeDV");
    u.mode = text(scr, &lv_font_montserrat_20, 0x7FD1FF, 100, 6);
    u.air = text(scr, &lv_font_montserrat_20, 0x60FF80, 420, 6);
    u.freq = text(scr, &lv_font_montserrat_20, 0xE8ECF4, 10, 38);
    u.sync = text(scr, &lv_font_montserrat_20, 0x606878, 10, 72);
    u.snr = text(scr, &lv_font_montserrat_20, 0xE8ECF4, 110, 72);
    u.heard = text(scr, &lv_font_montserrat_20, 0x7FD1FF, 250, 72);
    stn_touch_text(u.heard);
    u.us = text(scr, &lv_font_montserrat_14, 0x8890A0, 10, 106);
    u.tx = text(scr, &lv_font_montserrat_14, 0xFFD060, 10, 128);
    u.note = text(scr, &lv_font_montserrat_14, 0xFFD060, 10, 160);
    lv_obj_set_width(u.tx, W - 20);
    lv_obj_set_width(u.note, W - 20);
    for (int k = 0; k < K_N; k++) {
        lv_obj_t *b = lv_button_create(scr), *l;

        lv_obj_set_size(b, KEY_W, KEY_H);
        lv_obj_set_pos(b, 6 + k * (KEY_W + KEY_GAP), 272 - KEY_H - 6);
        l = lv_label_create(b);
        lv_label_set_text(l, key_text[k]);
        lv_obj_center(l);
        lv_obj_add_event_cb(b, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        u.keys[k] = b;
    }
    note("Starting the radio");
}

static void gui_tick(void)
{
    struct settings s;
    struct fdv_run_stats r;
    char t[64];
    int m = radio_fdv_mode(), sync = fdv_status.sync;
    uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;

    fdv_run_get(&r);
    lv_label_set_text(u.mode, radio_fdv_name(m));
    lv_label_set_text(u.air, radio_tx.on ? "TX" : "RX");
    lv_obj_set_style_text_color(u.air, lv_color_hex(radio_tx.on ? 0xFF4040 : 0x60FF80), 0);
    lv_snprintf(t, sizeof t, "%lu.%03lu.%03lu MHz  %s", (unsigned long)(radio.hz / 1000000u),
                (unsigned long)(radio.hz / 1000u % 1000u), (unsigned long)(radio.hz % 1000u),
                radio.mode == RADIO_FDV ? "USB" : "not in FreeDV");
    lv_label_set_text(u.freq, t);
    lv_label_set_text(u.sync, "SYNC");
    lv_obj_set_style_text_color(u.sync, lv_color_hex(sync ? 0x60FF80 : 0x606878), 0);
    if (sync)
        lv_snprintf(t, sizeof t, "SNR %d dB", fdv_status.snr);
    else
        t[0] = 0;
    lv_label_set_text(u.snr, t);
    /* the call sign its text channel brought, for a minute */
    {
        char heard[FDV_TEXT_LEN];
        uint32_t heard_ms;

        fdv_text_copy(&fdv_status, heard, &heard_ms);  /* whole (#107) */
        lv_label_set_text(u.heard, heard[0] && now - heard_ms < 60000 ? heard : "");
    }
    settings_get(&s);
    s.my_call[sizeof s.my_call - 1] = 0;
    lv_snprintf(t, sizeof t, "Us %s (sent in the text channel)", s.my_call[0] ? s.my_call : "- (SET > My Station)");
    lv_label_set_text(u.us, t);
    lv_label_set_text(u.tx, tx_state());
    for (int k = 0; k <= K_1600; k++)   /* the three mode keys: the chosen one lit */
        lv_obj_set_style_bg_color(u.keys[k], lv_color_hex(k == m ? 0x2E6E86 : 0x30343C), 0);
    if (app_kit_radio_up() < 0)
        note("The DSP did not start: EXIT to ShackBox");
    else if (app_kit_radio_up() > 0 && radio.mode != RADIO_FDV)
        note(radio_fdv_here && !dsp_from_sd ? "FreeDV needs ShackBox's DSP program (DSPPROG.BIN on the card)"
             : "FreeDV cannot be used on this frequency");
    else if (app_kit_radio_up() > 0)
        note("Main dial: tune; AF: volume; 700D / 700E / 1600: the FreeDV mode");
}

static int af_now(void)
{
    return radio_want_volume >= 0 ? radio_want_volume : radio.volume;
}

/* the main dial tunes (USB, TUNE_HZ a count), AF the volume */
static int input(const struct input_event *e)
{
    if (e->type == INPUT_KEY && e->id == KEY_EXIT) {
        if (e->value)
            leave_app();
        return 1;
    }
    if (e->type != INPUT_DIAL)
        return 0;
    if (e->id == DIAL_MAIN) {
        uint32_t hz = radio.hz + (uint32_t)(e->value * TUNE_HZ);

        if (radio_can_tune(hz))
            radio_request(hz, -1);
        return 1;
    }
    if (e->id == DIAL_AF) {
        int v = af_now() + e->value * 4;

        radio_want_volume = v < 0 ? 0 : v > 255 ? 255 : v;
        return 1;
    }
    return 0;
}

/* ----------------------------------------------------------- the radio */

/* the dsp task, once the radio runs: into FreeDV where ShackBox left it */
static void radio_up(void)
{
    if (radio_mode_ok(RADIO_FDV, radio.hz))
        radio_set(radio.hz, RADIO_FDV);
    else
        LOGW("FreeDV refused on %lu Hz (our DSP program: %d)", (unsigned long)radio.hz, dsp_from_sd);
}

static void on_radio_poll(void)
{
    play_poll();                        /* the speech's ring to the SHARC (play_tx.c), as main.c's loop */
}

/* ----------------------------------------------------------- the console */

static int cmd_fdv(int argc, char **argv)
{
    struct fdv_run_stats r;
    char heard[FDV_TEXT_LEN];

    if (argc >= 1) {
        int m;

        for (m = 0; m < FDV_MODES; m++)
            if (same_text(argv[0], radio_fdv_name(m)))
                break;
        if (m == FDV_MODES)
            return CMD_USAGE;
        radio_set_fdv_mode(m);
    }
    fdv_run_get(&r);
    fdv_text_copy(&fdv_status, heard, 0);
    say("FreeDV %s: %s, SNR %d dB, text \"%s\"; radio %s, %lu Hz\n", radio_fdv_name(radio_fdv_mode()),
        fdv_status.sync ? "sync" : "no sync", fdv_status.snr, heard,
        radio.mode == RADIO_FDV ? "in FreeDV" : "NOT in FreeDV", (unsigned long)radio.hz);
    say("  samples %lu received, %lu microphone, %lu lost; %lu sent%s\n", (unsigned long)r.rx,
        (unsigned long)r.mic, (unsigned long)r.lost, (unsigned long)r.tx_out, r.transmitting ? ", transmitting" : "");
    say("  modem task's stack: at least %lu bytes free so far (of %d)\n", (unsigned long)r.stack_free,
        FDV_STACK * 4);
    say("  modem: %lu blocks (most %lu us), %lu speech, %lu syncs, %lu texts, %lu dry; "
        "tx %lu frames (most %lu us), peak %d, text \"%s\"; %d open failures, %lu blocks refused (no heap room)\n",
        (unsigned long)fdv_stats.rx_frames, (unsigned long)fdv_stats.rx_max_us, (unsigned long)fdv_stats.speech,
        (unsigned long)fdv_stats.syncs, (unsigned long)fdv_stats.texts, (unsigned long)fdv_stats.play_under,
        (unsigned long)fdv_stats.tx_frames, (unsigned long)fdv_stats.tx_max_us, fdv_stats.tx_peak,
        fdv_stats.tx_text, fdv_stats.open_fail, (unsigned long)fdv_stats.alloc_refused);
    say("  transmit: %s\n", tx_state());
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "fdv", "[700D|700E|1600]", 0, "FreeDV: the modem, the samples; choose its mode", cmd_fdv },
    { "gen_tx", "[unlock|lock freedv]", 0,
      "the transmit locks; unlock freedv for the bench (USB only, not saved, NOT bench-tested) (gen_tx.c)",
      gen_tx_cmd },
};

/* --------------------------------------------------------------- the app */

static void start(void)
{
    radio_fdv_here = 1;                 /* the modem is here: RADIO_FDV may be chosen */
    fdv_run_start();
}

static void leaving(void)
{
    fdv_run_stop();
}

static void info(void)
{
    say("FreeDV %s, %s; transmit: %s\n", radio_fdv_name(radio_fdv_mode()),
        fdv_status.sync ? "sync" : "no sync", tx_state());
}

const struct app_def app_def = {
    .name = "FreeDV",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .gui_build = gui_build,
    .gui_tick = gui_tick,
    .input = input,
    .radio_up = radio_up,
    .radio_poll = on_radio_poll,
    .leaving = leaving,
    .info = info,
    .station = &kit_station,            /* the call heard tapped: its station's page */
};
