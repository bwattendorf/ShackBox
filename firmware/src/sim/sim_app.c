/* The screen simulator for a card app (docs/SIMULATOR.md, "Card apps"):
 * the app's own sources and the kit's page (apps/kit/kit_page.c) on the
 * PC, with the made-up radio, receivers and card ShackBox's simulator has.
 *
 *   build/sim/NAVTEX-sim [-o DIR] [-c DIR] [-v] [-f HZ MODE] [-a KEY=VALUE] SCRIPT ...
 *
 * It is the app kit's main program (apps/kit/app_kit.c) on one thread:
 * ShackBox's hand-over and launch block first (14.074 MHz USB, or -f's; the -a
 * arguments), then the app's hooks as the kit calls them. EXIT ends in
 * "app EXIT", with what the app hands back, and the simulator goes on with
 * the last screen. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "kit_keys.h"
#include "board.h"
#include "charger.h"
#include "gps.h"
#include "handover.h"
#include "host.h"
#include "input.h"
#include "kit_launch.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "kit_station.h"
#include "kit_ui.h"
#include "kit_wifi.h"
#include "lang_card.h"
#include "launch.h"
#include "lib.h"
#include "lv_port.h"
#include "lvgl.h"
#include "radio.h"
#include "remote.h"
#include "scope_rx.h"
#include "sd_paths.h"
#include "settings.h"
#include "sim.h"
#include "ui_inject.h"
#include "stn_ui.h"
#include "wifi.h"

static int exiting, gone;

/* apps/kit/app_kit.c's, here */
void app_kit_exit(void) { exiting = 1; }
int app_kit_exiting(void) { return exiting; }
int app_kit_radio_up(void) { return radio.hz != 0; }

/* the RAM a card app may borrow (apps/kit/app_kit.c lends BOOT.BIN's spare
 * here): one fixed block, enough for an app that reads a log (AWARDS) */
int app_kit_spans(struct app_kit_span *out, int max)
{
    static uint8_t pool[640 * 1024];

    if (max < 1 || !out)
        return 0;
    out[0].at = pool;
    out[0].len = sizeof pool;
    out[0].what = "sim pool";
    return 1;
}

/* drivers' and the console's, which a card app calls and the PC has no need of */
void gps_init(void) { }                 /* the made-up GPS runs already (sim_common.c) */
void play_poll(void) { }                /* the sound's ring: fake_radio.c's clock */
void radio_key_poll(void) { }           /* no paddle */

/* apps/kit/kit_wifi.c on the made-up Wi-Fi (fake_hw.c: off, but with
 * SIM_ANSWER, a file its connections answer with) */
void kit_wifi_start(void)
{
    if (getenv("SIM_ANSWER"))
        wifi_set_on(1);
}
void kit_wifi_card(void) { }
void kit_wifi_leave(void) { }
void kit_wifi_off(void) { }
int kit_wifi_cmd(int argc, char **argv) { return CMD_OK; }
void kit_roots_get(struct kit_roots *out)
{
    memset(out, 0, sizeof *out);
}

void kit_net_get(struct kit_net *out)
{
    struct wifi_status w;

    wifi_status(&w);
    out->on = w.on;
    out->joined = w.on && w.state == WIFI_CONNECTED;
}

/* the way back: what ShackBox would take */
static void leave(void)
{
    struct launch_out o;
    struct handover h;
    struct kit_rx r;

    gone = 1;
    if (app_def.leaving)
        app_def.leaving();
    if (app_def.keep_tune && !kit_rx_get(KIT_RX_MAIN, &r) && r.up)
        kit_out_tuned(KIT_RX_MAIN, r.hz, r.mode);
    settings_flush();
    handover_peek(HANDOVER, &h);
    launch_out_get(LAUNCH_OUT(LAUNCH_BLOCK), handover_seq(HANDOVER), &o);
    fprintf(stderr, "app EXIT: hz %lu mode %d page %d log %d msg \"%s\"\n",
            (unsigned long)(o.has_tuned ? o.tuned.hz : h.hz), (o.has_tuned && o.tuned.mode ? o.tuned.mode : h.mode) - 1,
            h.page, o.n_log, o.msg);
    for (int i = 0; i < o.n_log; i++) {         /* the contacts the app's LOG key handed back */
        char t[LAUNCH_LOG_MAX + 2];
        int n = launch_out_log(LAUNCH_OUT(LAUNCH_BLOCK), handover_seq(HANDOVER), i, t, sizeof t - 1);

        if (n > 0)
            fprintf(stderr, "app LOG: %.*s\n", n, t);
    }
}

void sim_step(void)
{
    struct input_event e;

    while (ui_inject_get(&e)) {
        if (app_def.station && app_def.station->input(&e))
            ;
        else if (app_def.shell)
            app_def.shell->input(&e);
        else if (kit_key_leaves(&e, app_def.input ? app_def.input(&e) : 0))
            app_kit_exit();
        if (e.type == INPUT_TOUCH)
            lv_port_touch(e.id != TOUCH_UP, e.x, e.y);
    }
    if (app_def.shell)
        app_def.shell->pass();
    lv_timer_handler();
    if (app_def.radio_tick)
        app_def.radio_tick();
    if (sim_ms % 10 == 0) {
        sim_radio_poll();
        if (app_def.radio_poll)
            app_def.radio_poll();
    }
    if (sim_ms % 20 == 0 && !gone) {
        settings_poll();
        if (app_def.shell)
            app_def.shell->card_turn();
        if (app_def.station)
            app_def.station->card_turn();
        if (app_def.card_poll)
            app_def.card_poll();
        if (exiting && !(app_def.card_busy && app_def.card_busy()))
            leave();
    }
    if (sim_ms % 100 == 0) {
        sim_hw_poll();
        if (sim_ms % 1000 == 0)
            charger_poll();             /* once a second, as app_kit.c: the made-up battery on the status bar */
        if (app_def.gui_tick)
            app_def.gui_tick();
    }
    if (scope_rx_sample && RADIO_MODE_DV(radio.mode))   /* the discriminator, 24 kHz: noise */
        for (int i = 0; i < 120; i++) {
            static uint32_t seed = 12345;

            seed = seed * 1103515245u + 12345u;
            scope_rx_sample(SCOPE_TAG_RX, (int16_t)((int32_t)(seed >> 16 & 0x3FFF) - 0x2000));
        }
    if (sim_audio_on())                 /* 16 kHz: 80 samples in 5 ms */
        for (uint32_t i = 0; i < 80; i++) {
            int16_t s = sim_next_sample(i, -1);

            kit_rx_sample(KIT_RX_MAIN, s);
            if (app_def.audio_sample)
                app_def.audio_sample(s);
        }
    sim_tasks_run();
    sim_ms += 5;
}

void sim_run(uint32_t ms)
{
    for (uint32_t until = sim_ms + ms; (int32_t)(sim_ms - until) < 0; )
        sim_step();
}

int sim_command(char *line)
{
    char *argv[12], *p;
    int argc, r;

    for (p = line; *p; p++)
        if (*p == '\r' || *p == '\n' || *p == '#') {
            *p = 0;
            break;
        }
    if (!(argc = sim_split(line, argv, 12)))
        return 0;
    if ((r = sim_common(argc, argv)) <= 0)
        return r;
    if (same_text(argv[0], "ui") && argc >= 2) {
        r = kit_ui_cmd(argc - 1, argv + 1);
        sim_step();
        if (r == CMD_OK)
            return 0;
    }
    if (same_text(argv[0], "rx") && argc == 1) {        /* where the receiver is, for the scripts' checks */
        struct kit_rx rx;

        kit_rx_get(KIT_RX_MAIN, &rx);
        fprintf(stderr, "rx %lu\n", (unsigned long)rx.hz);
        return 0;
    }
    if (same_text(argv[0], "stn") && argc == 2) {       /* "stn page": as ShackBox's (stn_ui_say); "stn CALL": the kit's one call */
        if (same_text(argv[1], "page"))
            stn_ui_say();
        else
            kit_station_open(argv[1]);
        return 0;
    }
    for (int i = 0; i < app_def.n_commands; i++)
        if (same_text(argv[0], app_def.commands[i].name) &&
            app_def.commands[i].run(argc - 1, argv + 1) != CMD_USAGE) {
            sim_step();
            return 0;
        }
    fprintf(stderr, "sim: not understood: %s (docs/SIMULATOR.md, Card apps)\n", argv[0]);
    return -1;
}

int main(int argc, char **argv)
{
    char root[512], card[600];
    const char *scripts[16];
    int n = 0, bad = 0, mode = RADIO_USB;
    uint32_t hz = 14074000;
    struct launch_in in;

    sim_root(root, sizeof root);
    snprintf(sim_out, sizeof sim_out, "%s/sim/out", root);
    snprintf(card, sizeof card, "%s/sim/card", root);
    launch_in_init(&in);
    in.source = LAUNCH_SRC_MENU;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc)
            snprintf(sim_out, sizeof sim_out, "%s", argv[++i]);
        else if (!strcmp(argv[i], "-c") && i + 1 < argc)
            snprintf(card, sizeof card, "%s", argv[++i]);
        else if (!strcmp(argv[i], "-a") && i + 1 < argc)
            bad |= launch_in_add_arg(&in, argv[++i]);
        else if (!strcmp(argv[i], "-f") && i + 2 < argc) {
            static const char *const m[] = { "LSB", "USB", "CW", "CW-R", "RTTY", "AM", "FM", "WFM" };

            hz = (uint32_t)atol(argv[++i]);
            for (mode = 7, i++; mode >= 0 && strcmp(argv[i], m[mode]); mode--)
                ;
            bad |= mode < 0;
        } else if (!strcmp(argv[i], "-v"))
            sim_verbose = 1;
        else if (!strcmp(argv[i], "-l"))
            sim_card_lang = 1;
        else if (argv[i][0] == '-' || n == 16)
            bad = 1;
        else
            scripts[n++] = argv[i];
    }
    if (bad || !n) {
        fprintf(stderr, "usage: %s-sim [-o DIR] [-c CARD] [-v] [-l] [-f HZ MODE] [-a KEY=VALUE] SCRIPT ...\n", app_def.name);
        return 2;
    }
    sim_mkdirs(sim_out);
    sim_fb = mmap((void *)RAM_FB, LCD_W * LCD_H * 2, PROT_READ | PROT_WRITE,
                  MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (sim_fb != (void *)RAM_FB) {
        fprintf(stderr, "sim: the frame buffer's address 0x%08lx is taken\n", (unsigned long)RAM_FB);
        return 1;
    }
    sim_set_position(41714000, -72727000);      /* FN31pr, as ShackBox's simulator */

    handover_put(HANDOVER, hz, mode + 1, 1, SDP_APP_FOX, 1766412000u);
    handover_set_seq(HANDOVER, 77);
    launch_clear(LAUNCH_OUT(LAUNCH_BLOCK));
    launch_in_put(LAUNCH_IN(LAUNCH_BLOCK), 77, &in);
    kit_launch_take();
    if (app_def.shell)
        app_def.shell->start();
    if (app_def.start)
        app_def.start();
    sim_card_load(card, root);
    card_open();
    settings_load();
    sim_choose_lang();
    {
        struct settings s;              /* a card app honours the card's language too */

        settings_get(&s);
        lang_card_load_if(lang_card_chosen(s.lang_card));
    }
    sdp_start();
    if (app_def.shell)
        app_def.shell->card();
    if (app_def.card_ready)
        app_def.card_ready();
    lv_port_init();
    if (app_def.shell)
        app_def.shell->first(lv_screen_active());
    else if (app_def.gui_build)
        app_def.gui_build(lv_screen_active());
    sim_radio_start();
    radio_request(hz, mode);         /* where ShackBox was */
    sim_run(500);
    for (int i = 0; i < n && !bad; i++)
        bad = sim_script(scripts[i]) != 0;
    return bad;
}
