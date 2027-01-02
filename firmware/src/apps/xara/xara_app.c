/* XARA.BIN: the app (apps/kit/app_kit.h) around XARA's session task
 * (xara.h): its screen, its console commands, its card queue (xara_q.h). */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "gen_tx.h"
#include "kit_radio.h"
#include "lib.h"
#include "lvgl.h"
#include "remote.h"
#include "sd_paths.h"
#include "tx_guard.h"
#include "xara.h"
#include "xara_q.h"
#include "xara_tx.h"

/* ------------------------------------------------------------ the screen */

#define W 480
#define KEY_W 88
#define KEY_H 44
#define ANYWAY_MS 600                   /* the key has said ANYWAY this long: not a press meant for what it said before */

enum { K_CONNECT, K_DISC, K_STOP, K_MODE, K_EXIT, K_N };
static const char *const key_text[K_N] = { "CONNECT", "DISC", "STOP", "MODE", "EXIT" };

static struct {
    lv_obj_t *title, *state, *peer, *mode_l, *bytes, *snr, *air, *note, *heap;
    lv_obj_t *keys[K_N];
    int mode;                           /* the next CONNECT's */
    int anyway, no_channel;             /* the CONNECT key says ANYWAY; the last session given up: as shown */
    uint32_t anyway_at;
    char note_text[64];
} u = { .mode = XARA_MODE_DEFAULT };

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

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    struct xara_q_config c;
    int r;

    switch (k) {
    case K_CONNECT:
        if (u.anyway) {                 /* the call held: the operator's own decision to call now */
            if (lv_tick_elaps(u.anyway_at) < ANYWAY_MS)
                break;
            r = xara_call_anyway();
            note(r == TXG_OK ? "Calling anyway" : tx_guard_why_text(r));
            break;
        }
        xara_q_config(&c);
        if (!c.target[0]) {
            note("No station to call: TARGET= in \\" SDP_NEW_HOME "\\" SDP_D_XARA "\\" XARA_CFG_FILE);
            break;
        }
        r = xara_connect(c.target, u.mode);
        note(r == TXG_OK ? "Calling" : r == TXG_LOCKED && xara_tx_locked() ? "TX locked (bench check first): receive only"
             : tx_guard_why_text(r));
        break;
    case K_DISC:
        xara_disconnect();
        note("Disconnecting");
        break;
    case K_STOP:
        xara_stop();
        note("Stopped");
        break;
    case K_MODE:
        u.mode = u.mode == 2300 ? 2750 : u.mode == 2750 ? 500 : 2300;
        xara_set_mode(u.mode);
        break;
    case K_EXIT:
        xara_stop();                    /* nothing on the air, then back */
        note("Back to ShackBox");
        app_kit_exit();
        break;
    }
}

static void gui_build(lv_obj_t *scr)
{
    u.title = text(scr, &lv_font_montserrat_20, 0xE8ECF4, 10, 6);
    lv_label_set_text(u.title, "XARA");
    u.state = text(scr, &lv_font_montserrat_20, 0x7FD1FF, 90, 6);
    u.air = text(scr, &lv_font_montserrat_20, 0x60FF80, 400, 6);
    u.peer = text(scr, &lv_font_montserrat_14, 0xE8ECF4, 10, 40);
    u.mode_l = text(scr, &lv_font_montserrat_14, 0xE8ECF4, 10, 62);
    u.bytes = text(scr, &lv_font_montserrat_14, 0xE8ECF4, 10, 84);
    u.snr = text(scr, &lv_font_montserrat_14, 0xE8ECF4, 10, 106);
    u.heap = text(scr, &lv_font_montserrat_14, 0x8890A0, 10, 128);
    u.note = text(scr, &lv_font_montserrat_14, 0xFFD060, 10, 160);
    lv_obj_set_width(u.note, W - 20);
    for (int k = 0; k < K_N; k++) {
        lv_obj_t *b = lv_button_create(scr), *l;

        lv_obj_set_size(b, KEY_W, KEY_H);
        lv_obj_set_pos(b, 6 + k * (KEY_W + 6), 272 - KEY_H - 6);
        if (k == K_STOP)
            lv_obj_set_style_bg_color(b, lv_color_hex(0xB02020), 0);
        l = lv_label_create(b);
        lv_label_set_text(l, key_text[k]);
        lv_obj_center(l);
        lv_obj_add_event_cb(b, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        u.keys[k] = b;
    }
    if (xara_tx_locked())
        note("TX locked (bench check first): receive only");
}

static const char *const state_text[] = {
    [XARA_OFF] = "no station (console: ft8 call CALL)", [XARA_NO_HEAP] = "not memory enough",
    [XARA_IDLE] = "listening", [XARA_CALLING] = "calling", [XARA_CONNECTED] = "connected",
    [XARA_ENDING] = "ending", [XARA_BENCH] = "bench",
};

static void gui_tick(void)
{
    struct xara_status s;
    struct kit_rx rx;
    char t[96];

    kit_rx_get(KIT_RX_MAIN, &rx);
    xara_get(&s);
    lv_label_set_text(u.state, s.wait == XARA_WAIT_BUSY ? "frequency in use: waiting"
                      : s.wait == XARA_WAIT_LISTEN ? "listening before the call"
                      : s.state >= 0 && s.state <= XARA_BENCH ? state_text[s.state] : "?");
    if (s.may_anyway != u.anyway) {
        u.anyway = s.may_anyway;
        u.anyway_at = lv_tick_get();
        lv_label_set_text(lv_obj_get_child(u.keys[K_CONNECT], 0), u.anyway ? "ANYWAY" : key_text[K_CONNECT]);
    }
    if (s.no_channel != u.no_channel) {
        u.no_channel = s.no_channel;
        if (u.no_channel)
            note("Not called: the frequency is in use");
    }
    lv_label_set_text(u.air, s.on_air ? "TX" : "RX");
    lv_obj_set_style_text_color(u.air, lv_color_hex(s.on_air ? 0xFF4040 : 0x60FF80), 0);
    lv_snprintf(t, sizeof t, "Us %s   Peer %s", s.call[0] ? s.call : "-",
             s.remote[0] ? s.remote : s.target[0] ? s.target : "-");
    lv_label_set_text(u.peer, t);
    lv_snprintf(t, sizeof t, "Mode HF %d Hz (next CONNECT %d)   %lu.%03lu MHz", s.mode, u.mode,
             (unsigned long)(rx.hz / 1000000u), (unsigned long)(rx.hz / 1000u % 1000u));
    lv_label_set_text(u.mode_l, t);
    lv_snprintf(t, sizeof t, "Bytes in %lu  out %lu  waiting %d   level %d", (unsigned long)s.rx_bytes,
             (unsigned long)s.tx_bytes, s.tx_pending, s.level);
    lv_label_set_text(u.bytes, t);
    lv_snprintf(t, sizeof t, "S/N %d.%d dB   frames %lu   CPU %lu ms/s", s.snr_db10 / 10,
             (s.snr_db10 < 0 ? -s.snr_db10 : s.snr_db10) % 10, (unsigned long)s.rx_frames,
             (unsigned long)s.ms_per_s);
    lv_label_set_text(u.snr, t);
    lv_snprintf(t, sizeof t, "Heap %lu KB, %lu used, peak %lu", (unsigned long)(s.heap_size >> 10),
             (unsigned long)(s.heap_used >> 10), (unsigned long)(s.heap_peak >> 10));
    lv_label_set_text(u.heap, t);
}

/* ----------------------------------------------------------- the console */

static const char *state_name(int s)
{
    return s >= 0 && s <= XARA_BENCH ? state_text[s] : "?";
}

static int cmd_xara(int argc, char **argv)
{
    struct xara_status s;
    struct xara_bench_result b;
    int ok;

    if (argc >= 1 && same_text(argv[0], "mode")) {
        int m = argc >= 2 ? (int)parse_number(argv[1], 10, &ok) : 0;

        if (argc < 2 || !ok || xara_set_mode(m))
            return CMD_USAGE;
        u.mode = m;
        say("XARA: HF %d Hz\n", m);
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "bench")) {
        int m = argc >= 2 ? (int)parse_number(argv[1], 10, &ok) : XARA_MODE_DEFAULT;
        int sec = argc >= 3 ? (int)parse_number(argv[2], 10, &ok) : 60;

        if (xara_bench(m, sec)) {
            say("error: bench refused (500, 2300 or 2750 Hz; 1 to %d s; not in a session)\n", XARA_BENCH_MAX_S);
            return CMD_OK;
        }
        say("XARA bench: %d s of noise through a %d Hz receiver; \"xara\" shows the result\n", sec, m);
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "stop")) {
        xara_stop();
        say("XARA: stopped\n");
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "send")) {
        int n = 0;

        for (int i = 1; i < argc; i++) {
            n += xara_send((const uint8_t *)argv[i], (int)strlen(argv[i]));
            n += xara_send((const uint8_t *)(i + 1 < argc ? " " : "\r"), 1);
        }
        say("XARA: %d bytes queued\n", n);
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "read")) {
        uint8_t d[128];
        int n;

        while ((n = xara_read(d, sizeof d)) > 0)
            remote_send(d, n);
        say("\n");
        return CMD_OK;
    }
    if (argc >= 1)
        return CMD_USAGE;
    xara_get(&s);
    xara_bench_get(&b);
    say("XARA: %s, HF %d Hz, us %s, peer %s\n", state_name(s.state), s.mode, s.call[0] ? s.call : "-",
        s.remote[0] ? s.remote : s.target[0] ? s.target : "-");
    say("  bytes in %lu out %lu waiting %d, level %d, S/N %d.%d dB, frames %lu, lost %lu samples\n",
        (unsigned long)s.rx_bytes, (unsigned long)s.tx_bytes, s.tx_pending, s.level, s.snr_db10 / 10,
        (s.snr_db10 < 0 ? -s.snr_db10 : s.snr_db10) % 10, (unsigned long)s.rx_frames, (unsigned long)s.lost);
    say("  receiver %lu ms a second of audio; heap %lu bytes, %lu used, peak %lu; stack %lu bytes never used\n",
        (unsigned long)s.ms_per_s, (unsigned long)s.heap_size, (unsigned long)s.heap_used,
        (unsigned long)s.heap_peak, (unsigned long)s.stack_free);
    if (s.wait != XARA_WAIT_NO)
        say("  the call waits: %s\n", s.wait == XARA_WAIT_BUSY ? "the frequency is in use" : "listening");
    say("  transmit: %s, %s%s; frames %d, underruns %d\n", tx_guard_enabled() ? "ON" : "OFF",
        xara_tx_locked() ? "locked (GEN_TX_BENCH_XARA 0)" : "unlocked",
        xara_tx_sound_built() ? "" : ", the ARM's audio compiled off (TX_AUDIO_ARM_ENABLED 0)",
        xara_tx_frames(), xara_tx_underruns());
    if (b.asked && !b.done)
        say("  bench: running\n");
    else if (b.done && b.ok)
        say("  bench: HF %d Hz, %lu ms of audio in %lu ms: %lu ms a second (heap peak %lu)\n", b.mode,
            (unsigned long)b.audio_ms, (unsigned long)b.cpu_ms, (unsigned long)b.ms_per_s,
            (unsigned long)b.heap_peak);
    else if (b.done)
        say("  bench: refused\n");
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "xara", "[mode HZ | bench [HZ [S]] | send TEXT | read | stop]", 0,
      "XARA: the session; HF 500/2300/2750; the receive-only timing; bytes", cmd_xara },
    { "gen_tx", "[unlock|lock xara]", 0,
      "the transmit locks; unlock xara for the bench (USB only, not saved, NOT bench-tested) (gen_tx.c)",
      gen_tx_cmd },
};

/* --------------------------------------------------------------- the app */

static void start(void)
{
    xara_start();
}

static void info(void)
{
    struct xara_status s;

    xara_get(&s);
    say("XARA: %s; heap %lu bytes (%lu used, peak %lu)\n", state_name(s.state), (unsigned long)s.heap_size,
        (unsigned long)s.heap_used, (unsigned long)s.heap_peak);
}

const struct app_def app_def = {
    .name = "XARA",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .card_ready = xara_q_ready,
    .card_poll = xara_q_poll,
    .gui_build = gui_build,
    .gui_tick = gui_tick,
    .leaving = xara_leaving,
    .info = info,
};
