/* The screen simulator (docs/SIMULATOR.md): the radio's UI code on the PC,
 * 480 x 272 RGB565 as on the radio, for screenshots of UI work.
 *
 *   shackbox-sim [options] [SCRIPT ...]
 *
 *   SCRIPT          lines as the radio's console takes them ("ui key MENU",
 *                   "ui touch X Y [MS]", "ui dial MAIN 3"), and "wait MS",
 *                   "shot NAME.png", "utc ...", "pos ...", "radio HZ [MODE]",
 *                   "scope KHZ [FIX|CENTER]", "fpga ours|stock" (sim_command)
 *   -o DIR          where shots go (default: sim/out in the repository)
 *   -c DIR          the SD card's files (default: sim/card)
 *   -w, --window    a window (with SDL2): the mouse touches, the keys are
 *                   the radio's (docs/SIMULATOR.md), after the scripts
 *   -s N            the window N times the size (default 2)
 *   -v              the log and the console's answers on stderr
 *
 * This file is app/main.c's gui task, the remote task's card work and the
 * dsp task's loop, on one thread: sim_step() is 5 ms of the radio. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "picfile.h"
#include "dstar.h"
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "host.h"
#include "input.h"
#include "lv_port.h"
#include "remote.h"
#include "settings.h"
#include "web_kbd.h"
#include "web_kbd_lv.h"
#include "sim.h"
#include "menu_nav.h"
#include "radio.h"
#include "bt.h"
#include "aprs_rx.h"
#include "autoid_rx.h"
#include "apo.h"
#include "audio_ui.h"
#include "bbs.h"
#include "call_log.h"
#include "call_ui.h"
#include "dig_rx.h"
#include "dmm.h"
#include "display.h"
#include "display_ui.h"
#include "dtmf.h"
#include "dv_set_ui.h"
#include "dvmode_ui.h"
#include "ft8_rx.h"
#include "home.h"
#include "ids.h"
#include "ids_make.h"
#include "stn_card.h"
#include "dvdir_card.h"
#include "hs_card.h"
#include "chirp_file.h"
#include "scanner_file.h"
#include "memory.h"
#include "menu_ui.h"
#include "app_tiles.h"
#include "mpad.h"
#include "filpreset.h"
#include "passband.h"
#include "pic.h"
#include "radio_region.h"
#include "radio_ui.h"
#include "rec.h"
#include "replay.h"
#include "rpt_file.h"
#include "rptdir_file.h"
#include "rptlist.h"
#include "aprs_map_card.h"
#include "bug_card.h"
#include "capture.h"
#include "cfg_file.h"
#include "vmem.h"
#include "sdcard.h"
#include "splash.h"
#include "lang_card.h"
#include "track_card.h"
#include "emg_card.h"
#include "tuner.h"
#include "tuner_ui.h"
#include "gps.h"
#include "modes.h"
#include "voc_cmd.h"
#include "tx_guard.h"
#include "tx_enable.h"
#include "cp_call.h"
#include "cp_card.h"
#include "cp_list.h"
#include "cp_tune.h"
#include "duplex.h"
#include "txfreq.h"
#include "dsp_files.h"
#include "fpga_choice.h"
#include "ui_cmd.h"
#include "world_feed.h"
#include "world_file.h"
#include "maiden.h"
#include "heard.h"
#include "heard_run.h"
#include "shackbox_heard.h"
#include "pota_card.h"
#include "contest_card.h"
#include "scout_run.h"
#include "wspr_rx.h"
#include "call_rx.h"
#include "../modes/dstar.h"
#include "sd_paths.h"
#include "theme_card.h"
#include "menu_card.h"
#include "apps.h"
#include "handover.h"
#include "launch.h"
#include "hc_ui.h"
#include "world_card.h"
#include "timeset.h"
#include "utc_clock.h"
#include "shackbox_lookup.h"
#include "keys.h"
#include "morse_play.h"
#include "needed.h"


/* ------------------------------------------------------------- the card */

/* app/main.c's card_ready(): the remote task, once the card is open */
static void card_ready(void)
{
    struct settings s;

    settings_get(&s);
    memcpy(bt_prefer, s.bt_addr, sizeof bt_prefer);
    radio_audio_out = s.bt_out <= 3 ? s.bt_out : 0;
    if (s.bt_off)
        bt_stop();
    display_load(s.lcd_light, s.saver_min);
    radio_ssb_hpf = passband_hpf_hz(s.ssb_hpf);
    radio_ssb_lpf = passband_lpf_hz(s.ssb_lpf);
    radio_rx_soft = s.rx_soft & (PASSBAND_SOFT_SSB | PASSBAND_SOFT_CW);    /* SET > Function */
    for (int m = 0; m < FILP_MODES; m++)        /* the FILTER popup's presets: not valid, stock */
        for (int f = 0; f < 3; f++)
            radio_fil_preset[m][f] = filp_slot_ok(m, s.fil_preset[m][f]) ? s.fil_preset[m][f] : 0;
    for (int m = 0; m < FILP_MODES; m++)        /* PBT, as left; not valid: none */
        radio_pbt[m] = radio_pbt_ok(m) && passband_shift_ok(s.pbt[m] * PASSBAND_SHIFT_STEP)
                           ? s.pbt[m] * PASSBAND_SHIFT_STEP : 0;
    radio_want_passband = 1;
    apo_load(s.apo_min);
    tx_guard_set_tot(tx_guard_tot_of(s.tx_tot_min));
    tx_guard_load_region(s.tx_region);
    tx_enable_load(&s);
    duplex_load(&s);                    /* as main.c card_ready */
    txfreq_load(&s);
    cp_tune_load(&s, 0);
    tx_guard_set_bcl(tx_guard_bcl_of(s.bcl_on));
    tx_enable_remember(&s);             /* Transmit as left, last, as main.c */
    dvmode_ui_load(&s);
    /* the FPGA's files as main.c reads them (SET > Function > FPGA): the
     * simulator starts on stock's; script "fpga ours" as if on Open705's */
    dsp_files_load(fpga_choice_try(fpga_choice_decode(s.fpga_choice), 1));
    sdp_start();
    splash_load();
    {
        int rebuild = lang_card_load_if(lang_card_chosen(s.lang_card));    /* as main.c */

        rebuild |= theme_card_start(&s);    /* SET > Display > Theme, as main.c */
        menu_card_start();              /* MENU.TXT, as main.c */
        ui_cmd_started(rebuild);
    }
    call_log_load();
    memory_load();
    mpad_load();
    dtmf_load();
}

/* script "fpga ours|stock": as if the start had ended on that FPGA
 * (app/main.c dsp_task), with its note */
static void fpga_started(int ours)
{
    struct settings s;
    const char *note;

    settings_get(&s);
    radio_fpga_ours = ours;
    tx_guard_test_fpga(ours);
    fpga_choice_start(ours ? FPGA_OURS : fpga_choice_decode(s.fpga_choice), 1, ours, 0, &note);
    if (note)
        radio_ui_toast(note);
}

/* app/main.c's card_poll(): the remote task's turn with the card */
static void card_poll(void)
{
    settings_poll();
    ids_make_poll();
    ids_poll();
    stn_card_poll();                    /* the station look-up every page asks (stn_card.h) */
    cp_card_poll();                     /* CODEPLUG.BIN, and MENU > DV > CODE PLUG's lists, as main.c */
    cp_call_poll();
    cp_list_poll();
    cp_tune_open();
    hs_card_poll();                     /* the hotspot map's STATIONS.CSV and LOOKUP.CSV, when asked (hs_card.h) */
    dvdir_card_poll();                  /* DV GW SETUP's LIST: DVDIR.BIN while the page is open (dvdir_card.h) */
    call_log_poll();
    memory_poll();
    chirp_file_poll();
    theme_card_poll();
    menu_card_poll();
    scanner_file_poll(sim_ms);
    mpad_poll();
    rpt_file_poll();
    rptdir_file_poll();
    rptlist_poll();
    aprs_map_card_poll();               /* the street map behind the APRS radar (aprs_map_card.h) */
    cfg_file_poll();
    bug_card_poll();                    /* the bug report, when asked (bug_card.h) */
    capture_poll();                     /* SET > Function > Screen Capture (capture.h) */
    vmem_card_poll();
    dtmf_poll();
    sdcard_poll();
    rec_poll();
    pic_poll();
    bbs_card_poll();
    track_card_poll(sim_ms);
    emg_card_poll();
    home_card_poll();
    dmm_poll();
    world_file_poll();
    pota_card_poll();
    contest_card_poll();
    apps_card_poll();
}

/* ------------------------------------------------------------ the loop */

/* app/main.c's audio_sample(): the receive audio to whoever takes it */
static void audio_sample(int16_t s)
{
    ft8_rx_sample(s);
    dig_rx_sample(s);
    aprs_rx_sample(s);
    audio_ui_sample(s);
    rec_sample(s);
    home_sample(s);                     /* WSPR reads FT8's ring (ft8_rx.h) */
    autoid_rx_sample(s);
    replay_sample(s);
    vmem_sample(s);
}

/* app/main.c's show_input(), without the debugging screen */
static void inputs(void)
{
    struct input_event e;

    while (ui_inject_get(&e)) {
        if (display_ui_input(&e))
            continue;
        radio_ui_input(&e);
        if (e.type == INPUT_TOUCH)
            lv_port_touch(e.id != TOUCH_UP, e.x, e.y);
    }
    sim_dvpic_poll();
    web_kbd_lv_poll(xTaskGetTickCount() * portTICK_PERIOD_MS);   /* as the gui task's loop */
}

/* the HamClock app (apps/hamclock/hc_ui.h), shown by the "hamclock" script
 * command. The simulator does not run the real BOOT.BIN -> app path (that
 * is the radio's, docs/APPS.md); it mounts the app's screen on a fresh
 * LVGL screen with made-up data, so its map and LOOKUP view can be
 * screenshotted and EXIT shown to return to ShackBox. */
static int sim_hc_active;
static lv_obj_t *sim_hc_screen, *sim_hc_prev;

/* every 100 ms, as the gui task's */
static void tenth(void)
{
    struct settings set;
    char t[64];

    if (sim_hc_active) {
        sim_hw_poll();                  /* the app's own GPS (when the script switches it on) */
        hc_ui_tick();
        return;                         /* the app owns the screen now */
    }
    sim_hw_poll();
    if (sim_ms % 1000 == 0)
        utc_clock_poll();               /* once a second, as main.c: the clock chip */
    display_ui_tick();
    scout_run_poll();
    splash_poll();
    settings_get(&set);
    dv_set_ui_apply(&set);
    radio_region_poll(sim_ms);
    world_feed_poll();
    switch (ui_request) {
    case UI_REQ_MAIN:   radio_ui_show(); break;
    case UI_REQ_DEMO:   radio_ui_demo(1); break;
    case UI_REQ_NODEMO: radio_ui_demo(0); break;
    case UI_REQ_HISTORY: radio_ui_show(); call_ui_history_open(); break;
    case UI_REQ_DASH: radio_ui_show(); call_ui_dash_open(); break;
    }
    ui_request = UI_REQ_NONE;
    if (ui_layout_state == UI_LAYOUT_WANTED) {
        char *text = ui_layout_text;    /* from the heap (ui_cmd.h); 0 the built-in one */

        theme_card_take();
        radio_ui_layout(text, ui_layout_result, sizeof ui_layout_result);
        ui_layout_text = 0;
        vPortFree(text);
        ui_layout_state = UI_LAYOUT_DONE;
    }
    if (radio_ui_shown())
        radio_ui_update();
    if (tx_guard_note(t, sizeof t))
        menu_ui_note(t);
}

void sim_step(void)
{
    inputs();
    lv_timer_handler();
    if (sim_ms % 2 == 0)
        morse_play_tick();              /* as main.c's dsp_task, every 2 ms */
    if (sim_ms % 10 == 0) {
        struct settings set;

        sim_radio_poll();
        settings_get(&set);
        replay_poll(set.replay_len);    /* as main.c's dsp_task */
        morse_play_poll();
        vmem_poll();
    }
    if (sim_ms % 20 == 0)
        card_poll();
    if (sim_ms % 100 == 0)
        tenth();
    {   /* a receive-only page's listener in a digital voice mode: the
           discriminator at 24 kHz (120 samples in 5 ms), noise of about
           1 kHz RMS (5 units a Hz), as the vocoders' task would hand it */
        static const struct dv_listen *started;     /* its receiver started, as voc_cmd.c's listen_run() does */
        const struct dv_listen *l = voc_link_listener();

        if (!l)
            started = 0;
        if (l && RADIO_MODE_DV(radio.mode)) {
            static uint32_t seed = 12345;
            int16_t x[120];

            if (l != started) {
                started = l;
                l->rx_start();
            }

            for (int i = 0; i < 120; i++) {
                seed = seed * 1103515245u + 12345u;
                x[i] = (int16_t)((int32_t)(seed >> 16 & 0x3FFF) - 0x2000);
            }
            l->rx_samples(x, 120);
        }
    }
    if (sim_audio_on()) {               /* 16 kHz: 80 samples in 5 ms */
        int32_t utc = ft8_rx_utc_ms();

        for (uint32_t i = 0; i < 80; i++)
            audio_sample(sim_next_sample(i, utc));
    }
    sim_tasks_run();
    sim_ms += 5;
}

void sim_run(uint32_t ms)
{
    for (uint32_t until = sim_ms + ms; (int32_t)(sim_ms - until) < 0; )
        sim_step();
}

/* --------------------------------------------------------- the script */

/* EXIT from the HamClock app: back to ShackBox's screen */
static void sim_hc_exit(void)
{
    if (sim_hc_prev)
        lv_screen_load(sim_hc_prev);
    if (sim_hc_screen) {
        hc_ui_closed();
        lv_obj_delete(sim_hc_screen);
        sim_hc_screen = 0;
    }
    sim_hc_active = 0;
    {
        struct handover back;

        handover_take(HANDOVER, &back); /* ShackBox's way back takes it */
    }
    printf("app EXIT: back to ShackBox\n");
}

/* made-up stations and a made-up cached lookup record, so the map and the
 * LOOKUP view show something without a card (fictional calls and places,
 * repo convention) */
/* made-up reports of our own call into @sp (6): how many */
static int sim_heard_me(sbx_heard_spot *sp, int32_t *own_lat, int32_t *own_lon, int64_t *fetched)
{
    /* receiver call, grid, source; all invented (our own call W1BAW
     * is allowed in the repo, grids are made up) */
    static const struct { const char *call, *grid; int src; } r[] = {
        { "K9XYZ", "EM59", SBX_HEARD_SRC_WSPR_LIVE },   { "G0ABC", "IO91", SBX_HEARD_SRC_PSKREPORTER },
        { "DL1ABC", "JO62", SBX_HEARD_SRC_PSKREPORTER }, { "JA1ABC", "PM95", SBX_HEARD_SRC_WSPR_LIVE },
        { "VK3ABC", "QF22", SBX_HEARD_SRC_PSKREPORTER }, { "PY2ABC", "GG66", SBX_HEARD_SRC_WSPR_LIVE },
    };
    int64_t as_of = utc_clock_unix() ? utc_clock_unix() : 1766412000;    /* just fetched */
    int i, n = 0;

    for (i = 0; i < (int)(sizeof r / sizeof r[0]); i++) {
        int32_t lat, lon;

        if (maiden_pos(r[i].grid, &lat, &lon))
            continue;
        memset(&sp[n], 0, sizeof sp[n]);
        sp[n].lat_e6 = lat;
        sp[n].lon_e6 = lon;
        sp[n].time_utc = as_of - (int64_t)i * 60;   /* newest first */
        sp[n].has_time = 1;
        sp[n].source = (uint8_t)r[i].src;
        sp[n].freq_hz = i % 2 ? 14074000 : 7038600;
        sp[n].has_snr = 1;
        sp[n].snr_db = (int8_t)(3 - 5 * i);
        sp[n].dist_m = maiden_geo_km(42500000, -71000000, lat, lon) * 1000;
        snprintf(sp[n].call, sizeof sp[n].call, "%s", r[i].call);
        snprintf(sp[n].grid, sizeof sp[n].grid, "%s", r[i].grid);
        n++;
    }
    if (maiden_pos("FN42", own_lat, own_lon))
        *own_lat = 42000000, *own_lon = -71500000;
    *fetched = as_of;
    return n;
}

static const char sim_hc_stations[] =
    "K1ABC,FN42\n"
    "W1AW,FN31pr\n"
    "VK3ABC,QF22\n"
    "JA1ABC,PM95\n"
    "G0ABC,IO91\n"
    "ZL1ABC,RF73\n"
    "LU1ABC,GF05\n";
static uint8_t sim_hc_lookup[SBX_LOOKUP_CACHE_LEN];
/* WORLD.MAP from the simulator's card, into buffers of its own as the
   app's (hamclock_app.c read_map) */
static uint8_t sim_hc_map_file[WCARD_ROOM] __attribute__((aligned(4)));
static uint8_t sim_hc_map_px[WMAP_BYTES];
static struct wmap_info sim_hc_map_info;

static void sim_hc_open(void)
{
    struct sbx_lookup_rec r;
    struct handover h;
    uint32_t map_size;
    int len, m;

    /* as APPS START (app/apps_ui.c, apps.c): the hand-over with
       ShackBox's UTC; then, as the app's start (hamclock_app.c), a new
       program whose own GPS has no time yet (the script's "gps on" is
       that GPS getting it), the clock from the hand-over */
    handover_put(HANDOVER, 14074000, 2, 69, SDP_APP_HAMCLOCK, timeset_unix(&gps, lv_tick_get()));
    gps_set_on(0);
    if (!handover_peek(HANDOVER, &h))
        h.utc = 0;
    hc_ui_set_start_utc(h.utc, lv_tick_get());
    /* the card's files: on the radio the remote task's card_ready may hand
       them over before the GUI task builds the screen, so here before */
    hc_ui_set_stations(sim_hc_stations);
    {
        static sbx_heard_spot sp[6];
        int32_t lat, lon;
        int64_t as_of;
        int n = sim_heard_me(sp, &lat, &lon, &as_of);

        hc_ui_set_heard(sp, n, 1, lat, lon, as_of);
    }
    m = wcard_load(sim_hc_map_file, sizeof sim_hc_map_file, sim_hc_map_px, &sim_hc_map_info, &map_size);
    hc_ui_set_land(m == WCARD_OK ? sim_hc_map_px : 0, &sim_hc_map_info, wcard_note(m));

    memset(&r, 0, sizeof r);
    r.source = SBX_LOOKUP_QRZ;
    r.fetched = h.utc ? h.utc - 2 * 3600 : 0;     /* UTC (Unix seconds), as the cache keeps it: 2 h ago */
    strcpy(r.call, "K1ABC");
    strcpy(r.name, "Example Ham");
    strcpy(r.qth, "Anytown");
    strcpy(r.state, "RI");
    strcpy(r.country, "United States");
    strcpy(r.grid, "FN42");
    r.dxcc = 291;
    r.cq = 5;
    r.itu = 8;
    len = sbx_lookup_cache_pack(&r, sim_hc_lookup, sizeof sim_hc_lookup);
    hc_ui_set_lookup(sim_hc_lookup, len > 0 ? (uint32_t)len : 0);
    hc_ui_lookup_call("");              /* as the app: no call until a station is tapped */

    sim_hc_prev = lv_screen_active();
    sim_hc_screen = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(sim_hc_screen, lv_color_hex(0x0A0E16), 0);
    hc_ui_build(sim_hc_screen, sim_hc_exit);
    lv_screen_load(sim_hc_screen);
    sim_hc_active = 1;
    hc_ui_tick();
}

int sim_command(char *line)
{
    char *argv[12], *p;
    int argc;

    for (p = line; *p; p++)
        if (*p == '\r' || *p == '\n' || *p == '#') {
            *p = 0;
            break;
        }
    /* "webkbd TEXT": keys from the web keyboard's page (web_kbd.h), the
     * rest of the line, with \r Enter, \b Backspace, \e Esc, \l and \R
     * the cursor, \\ itself */
    if (!strncmp(line, "webkbd ", 7)) {
        uint8_t k[WEB_KBD_PUT_MAX];
        int n = 0;

        for (p = line + 7; *p && n < WEB_KBD_PUT_MAX; p++) {
            int c = (uint8_t)*p;

            if (c == '\\' && p[1]) {
                p++;
                c = *p == 'r' ? WK_ENTER : *p == 'b' ? WK_BACK : *p == 'e' ? WK_ESC
                    : *p == 'l' ? WK_LEFT : *p == 'R' ? WK_RIGHT : (uint8_t)*p;
            }
            k[n++] = (uint8_t)c;
        }
        if (web_kbd_put(k, n, xTaskGetTickCount() * portTICK_PERIOD_MS)) {
            fprintf(stderr, "sim: webkbd: no room\n");
            return -1;
        }
        sim_step();
        return 0;
    }
    if (!(argc = sim_split(line, argv, 12)))
        return 0;
    if (same_text(argv[0], "fit") && argc == 2 && same_text(argv[1], "dots")) {
        sim_fit_dots();
        return 0;
    }
    if (same_text(argv[0], "drag") && argc == 5) {    /* drag 200 120 80 60: a finger from here to there, in half a second */
        int x = atoi(argv[1]), y = atoi(argv[2]), dx = atoi(argv[3]) - x, dy = atoi(argv[4]) - y;

        ui_inject_put(INPUT_TOUCH, TOUCH_DOWN, 0, x, y);
        for (int i = 1; i <= 10; i++) {
            sim_run(50);
            ui_inject_put(INPUT_TOUCH, TOUCH_MOVE, 0, x + dx * i / 10, y + dy * i / 10);
        }
        sim_run(50);
        ui_inject_put(INPUT_TOUCH, TOUCH_UP, 0, x + dx, y + dy);
        return 0;
    }
    if (same_text(argv[0], "dvraw") && argc == 4) {   /* dvraw FILE 0 40: a call PICTURE kept heard again, from % to % of it */
        static uint8_t raw[1 << 20];
        FILE *f = fopen(argv[1], "rb");
        long len = f ? (long)fread(raw, 1, sizeof raw, f) : 0, from = atol(argv[2]), to = atol(argv[3]);

        if (f)
            fclose(f);
        if (len < PIC_MAGIC_LEN || memcmp(raw, PIC_RAW_MAGIC, PIC_MAGIC_LEN)) {
            fprintf(stderr, "sim: dvraw: not a RAW file: %s\n", argv[1]);
            return -1;
        }
        for (long o = PIC_MAGIC_LEN; o + 2 <= len && o + 2 + raw[o + 1] <= len; o += 2 + raw[o + 1])
            if (o * 100 >= from * len && o * 100 < to * len && dstar_tap && raw[o] != PIC_R_LOST) {
                dstar_tap(raw[o], raw + o + 2, raw[o + 1]);
                sim_run(20);
            }
        return 0;
    }
    if (same_text(argv[0], "cptexts") && argc <= 2) {
        sim_cp_texts(argc == 2 ? argv[1] : 0);
        return 0;
    }
    /* tuner ptt SWR MW: the operator's own carrier on MENU > TOOLS > TUNER, a made-up reading (SWR x 10, mW) more
     * each time; tuner ptt off: let go. Nothing transmits */
    if (same_text(argv[0], "tuner") && argc >= 3 && same_text(argv[1], "ptt") &&
        (argc == 4 || (argc == 3 && same_text(argv[2], "off")))) {
        tuner_ui_sim_key(argc == 4 ? atoi(argv[2]) : 0, argc == 4 ? atoi(argv[3]) : -1);
        sim_step();
        return 0;
    }
    if (same_text(argv[0], "tuner") && argc == 2) {   /* tuner NAME: MENU > TOOLS > TUNER so, from made-up readings */
        static const struct {
            const char *name;
            int state, why;
        } as[] = {
            { "idle", TUNER_IDLE, 0 }, { "asked", TUNER_ASKED, 0 }, { "waiting", TUNER_CARRIER, 0 },
            { "working", TUNER_CARRIER, TUNER_W_TUNED }, { "settled", TUNER_SETTLED, TUNER_W_TUNED },
            { "done", TUNER_DONE, TUNER_W_TUNED }, { "good", TUNER_DONE, TUNER_W_GOOD },
            { "poor", TUNER_DONE, TUNER_W_POOR }, { "nopower", TUNER_NO_POWER, TUNER_W_LOW },
            { "nostart", TUNER_TIMEOUT, TUNER_W_NO_START }, { "long", TUNER_TIMEOUT, TUNER_W_LONG },
            { "stopped", TUNER_STOPPED, TUNER_W_TOUCH }, { "moved", TUNER_STOPPED, TUNER_W_MOVED },
            { "cut", TUNER_CUT, TUNER_W_PROTECT }, { "stuck", TUNER_CUT, TUNER_W_STUCK },
            { "txoff", TUNER_REFUSED, TUNER_W_TX_OFF }, { "band", TUNER_REFUSED, TUNER_W_BAND },
            { "weak", TUNER_REFUSED, TUNER_W_WEAK }, { "nocarrier", TUNER_REFUSED, TUNER_W_NO_CARRIER },
        };

        for (unsigned i = 0; i < sizeof as / sizeof as[0]; i++)
            if (same_text(argv[1], as[i].name)) {
                tuner_ui_sim(as[i].state, as[i].why);
                sim_step();
                return 0;
            }
        fprintf(stderr, "sim: tuner: no state %s\n", argv[1]);
        return -1;
    }
    if (same_text(argv[0], "cpch") && argc == 2) {
        if (sim_cp_channel(atoi(argv[1]))) {
            fprintf(stderr, "sim: cpch: not picked\n");
            return -1;
        }
        sim_step();
        return 0;
    }
    if (same_text(argv[0], "card") && argc == 2) {    /* card gone: no write taken; card back */
        static uint32_t dir;

        if (!dir)
            dir = ic705_dir;
        ic705_dir = same_text(argv[1], "gone") ? 0 : dir;
        return 0;
    }
    {
        int r = sim_common(argc, argv);     /* wait, shot, utc, pos, gps, radio, audio ... (sim_common.c) */

        if (r <= 0)
            return r;
    }
    if (same_text(argv[0], "dprs") && argc == 3) {    /* dprs AE5PL $$CRCCE3E,AE5PL-T>...: a D-STAR position */
        if (dstar_pos_text(same_text(argv[1], "-") ? "" : argv[1], argv[2]) < 1) {
            fprintf(stderr, "sim: dprs: no position taken (CRC or format)\n");
            return -1;
        }
        sim_step();
        return 0;
    }
    if (same_text(argv[0], "ft8done") && argc == 1) {  /* a finished FT8 contact for the LOG path (ft8_ui.c) */
        void fake_ft8q_done(void);

        fake_ft8q_done();
        sim_step();
        return 0;
    }
    if (same_text(argv[0], "cwtext") && argc >= 2) {   /* cwtext CQ DE K1ABC K: the CW decoder hears it */
        void fake_cw_text(const char *text);
        char line[160] = "";

        for (int i = 1; i < argc; i++)
            snprintf(line + strlen(line), sizeof line - strlen(line), "%s%s", i > 1 ? " " : "", argv[i]);
        fake_cw_text(line);
        return 0;
    }
    if (same_text(argv[0], "rx") && argc == 1) {        /* where the receiver is, for the scripts' checks */
        fprintf(stderr, "rx %lu\n", (unsigned long)radio.hz);
        return 0;
    }
    if (same_text(argv[0], "multi") && argc == 1) {    /* what the MULTI popup set, for test_sim_monitor.py */
        struct settings st;

        settings_get(&st);
        fprintf(stderr, "sim: multi rf %d monitor %d level %d transmit %d\n", st.rf_power, st.vs_monitor, st.monitor,
                tx_guard_enabled());
        return 0;
    }
    if (same_text(argv[0], "needsound")) {              /* needsound: SET's Needed Sound ON; needsound ?: what it played */
        struct settings st;

        if (argc == 1) {
            settings_get(&st);
            st.needed_sound = NEEDED_SAVED_ON;
            settings_set(&st);
        }
        fprintf(stderr, "sim: needed sound %lu\n", (unsigned long)morse_play_stats.texts);
        return 0;
    }
    if (same_text(argv[0], "dvheard") && argc >= 2) {  /* dvheard K1ABC [RPT1 [RPT2]]: a D-STAR call ended (RX HISTORY) */
        struct call_entry e;
        struct settings st;

        memset(&e, 0, sizeof e);
        settings_get(&st);
        e.start = st.starts;
        e.at_s = world_feed_now();
        e.mode = CALL_DSTAR;
        e.len_s = 5;
        snprintf(e.text[CALL_T_SRC], sizeof e.text[CALL_T_SRC], "%s", argv[1]);
        for (int i = 2; i < argc && i < 4; i++)
            snprintf(e.text[i == 2 ? CALL_T_RPT1 : CALL_T_RPT2], sizeof e.text[0], "%s", argv[i]);
        call_log_add(&e);
        sim_step();
        return 0;
    }
    if (same_text(argv[0], "heard") && argc == 1) {   /* made-up "who heard my call" spots on the CLOCK map */
        static sbx_heard_spot sp[6];
        int32_t own_lat, own_lon;
        int64_t as_of;
        int n = sim_heard_me(sp, &own_lat, &own_lon, &as_of);

        heard_run_feed(sp, n, 1, own_lat, own_lon, as_of);
        sim_step();
        return 0;
    }
    if (same_text(argv[0], "busy") && argc >= 2) {  /* busy 155100000 ...: the squelch open there only; busy all */
        uint32_t hz[8];
        int n = 0;

        if (same_text(argv[1], "all")) {
            sim_busy(-1, hz);
            return 0;
        }
        for (int i = 1; i < argc && n < 8; i++)
            if (!same_text(argv[i], "none"))
                hz[n++] = (uint32_t)atol(argv[i]);
        sim_busy(n, hz);
        return 0;
    }
    if (same_text(argv[0], "dvcall") && (argc == 2 || argc >= 3)) {  /* dvcall SRC DST [group] [crypt]; dvcall off */
        int group = 0, crypt = 0;

        if (argc == 2) {
            sim_dvcall(0, 0, 0, 0, 0);
            return 0;
        }
        for (int i = 3; i < argc; i++) {
            group |= same_text(argv[i], "group");
            crypt |= same_text(argv[i], "crypt");
        }
        sim_dvcall(1, (uint32_t)atol(argv[1]), (uint32_t)atol(argv[2]), group, crypt);
        return 0;
    }
    if (same_text(argv[0], "heard") && argc >= 4) {   /* heard dmr 3027527 91 [net]; heard dstar VA3BPF CQCQCQ [msg TEXT] */
        static const struct { const char *name; int mode; } M[] = {
            { "dstar", CALL_DSTAR }, { "dmr", CALL_DMR }, { "ysf", CALL_YSF }, { "p25", CALL_P25 },
            { "nxdn", CALL_NXDN96 }, { "m17", CALL_M17 },
        };
        int net = argc >= 5 && same_text(argv[4], "net"), msg = argc >= 6 && same_text(argv[4], "msg");

        for (unsigned i = 0; i < sizeof M / sizeof M[0]; i++)
            if (same_text(argv[1], M[i].name)) {
                sim_heard(M[i].mode, argv[2], argv[3], msg ? argv[5] : "", net);
                return 0;
            }
        goto usage;
    }
    if (same_text(argv[0], "callme") && argc >= 2) {  /* callme dstar Q0ABC [crypt] [net]; callme off: call alert */
        static const struct { const char *name; int mode; } M[] = {
            { "dstar", CALL_DSTAR }, { "dmr", CALL_DMR }, { "ysf", CALL_YSF }, { "p25", CALL_P25 },
            { "nxdn", CALL_NXDN96 }, { "m17", CALL_M17 },
        };
        int crypt = 0, net = 0;

        if (same_text(argv[1], "off")) {
            sim_dvcall(0, 0, 0, 0, 0);
            return 0;
        }
        for (int i = 3; i < argc; i++) {
            crypt |= same_text(argv[i], "crypt");
            net |= same_text(argv[i], "net");
        }
        for (unsigned i = 0; argc >= 3 && i < sizeof M / sizeof M[0]; i++)
            if (same_text(argv[1], M[i].name)) {
                sim_callme(M[i].mode, argv[2], crypt, net);
                return 0;
            }
        goto usage;
    }
    if (same_text(argv[0], "detect") && (argc == 3 || argc == 4)) {   /* detect 3 1000 170 */
        sim_detect(atoi(argv[1]), atoi(argv[2]), argc == 4 ? atoi(argv[3]) : 0);
        return 0;
    }
    if (same_text(argv[0], "ptt") && argc == 1) {     /* the mic PTT pressed: what tx_guard says */
        tx_guard_set_ptt_lock(0);
        radio_tx_ask(1, TXG_SRC_MIC);
        sim_run(20);
        return 0;
    }
    if (same_text(argv[0], "sub") && argc == 2) {     /* sub E|J|none: before 1 s */
        if (same_text(argv[1], "none"))
            sim_sub_region(0);
        else if (same_text(argv[1], "E") || same_text(argv[1], "J"))
            sim_sub_region(argv[1][0] & ~0x20);
        else
            goto usage;
        return 0;
    }
    /* "nav": for the all-pages test (tools/test_sim_all_pages.py), from the
     * radio's own table (app/menu_nav.c), on stderr: a "nav name NAME|PAGE|
     * BACK" line for each name `ui open` takes (PAGE: the page it opens,
     * BACK: where EXIT goes from it), then a "nav page PAGE" line for each
     * page there is, so a page without a name to open it by shows */
    /* "hamclock [open|map|lookup|exit]": the HamClock app's screen, with
     * made-up data (no BOOT.BIN here; docs/cloud/hamclock-app.md) */
    if (same_text(argv[0], "hamclock")) {
        const char *w = argc >= 2 ? argv[1] : "open";

        if (same_text(w, "open")) {
            if (!sim_hc_active)
                sim_hc_open();
        } else if (!sim_hc_active) {
            fprintf(stderr, "sim: hamclock: open it first\n");
            return -1;
        } else if (same_text(w, "map")) {
            hc_ui_view(0);
        } else if (same_text(w, "lookup")) {
            hc_ui_view(1);
        } else if (same_text(w, "toobig") && argc == 3) {
            /* as the app's card_ready finding a STATIONS.CSV too big */
            hc_ui_set_stations(0);
            hc_ui_stations_too_big((uint32_t)atol(argv[2]), 8191);
        } else if (same_text(w, "nomap")) {
            /* as the app's card_ready finding no WORLD.MAP */
            hc_ui_set_land(0, 0, wcard_note(WCARD_NOFILE));
        } else if (same_text(w, "state")) {
            char t[600];

            hc_ui_state(t, sizeof t);
            printf("hamclock: %s\n", t);
        } else if (same_text(w, "exit")) {
            struct input_event e = { .type = INPUT_KEY, .id = KEY_EXIT, .value = 1 };

            if (!hc_ui_input(&e))
                sim_hc_exit();
        } else {
            goto usage;
        }
        return 0;
    }
    /* "appback FILE PAGE": as the radio starts after app FILE has ended,
     * started from PAGE (a `ui open` name): main.c's way back */
    if (same_text(argv[0], "appback") && argc >= 3) {
        const struct app_tile *t = app_tile_at(app_tile_of(argv[1]));
        char name[48] = "";
        enum page from;
        int n = 0, sub;

        for (int i = 2; i < argc && n < (int)sizeof name - 1; i++)
            n += snprintf(name + n, sizeof name - n, "%s%s", i > 2 ? " " : "", argv[i]);
        if (!t || (from = menu_nav_find(name, &sub)) == P_NONE)
            goto usage;
        /* the page in the hand-over, as the app's page puts it there (app_go.c) */
        menu_ui_back_from_app(app_tile_from(t->page, from), argv[1]);
        sim_step();
        return 0;
    }
    if (same_text(argv[0], "nav") && argc == 1) {
        for (int i = 0; menu_nav_open_name(i); i++) {
            int sub, back_sub;
            enum page p = menu_nav_find(menu_nav_open_name(i), &sub);
            enum page back = menu_nav_back_at(p, &back_sub);

            fprintf(stderr, "nav name %s|%s|%s\n", menu_nav_open_name(i), menu_nav_name_at(p, sub),
                    menu_nav_name_at(back, back_sub));
        }
        for (int p = P_NONE + 1; p < P_N; p++)
            fprintf(stderr, "nav page %s\n", menu_nav_name((enum page)p));
        return 0;
    }
    if (same_text(argv[0], "fpga") && argc == 2) {    /* fpga ours|stock: what the start ended on */
        if (same_text(argv[1], "ours") || same_text(argv[1], "stock"))
            fpga_started(same_text(argv[1], "ours"));
        else
            goto usage;
        return 0;
    }
    /* the radio's own commands (app/ui_cmd.c): ui, call, ft8 ... */
    for (int i = 0; i < ui_n_commands; i++)
        if (same_text(argv[0], ui_commands[i].name)) {
            /* its answer onto stderr with -v, as the console would show it */
            if (argc - 1 < ui_commands[i].min_args ||
                ui_commands[i].run(argc - 1, argv + 1) == CMD_USAGE) {
                fprintf(stderr, "sim: usage: %s %s\n", ui_commands[i].name, ui_commands[i].args);
                return -1;
            }
            sim_step();                 /* the gui task takes it */
            return 0;
        }
usage:
    fprintf(stderr, "sim: not understood: %s (docs/SIMULATOR.md, Scripts)\n", argv[0]);
    return -1;
}

/* ----------------------------------------------------------------- main */

static void usage(void)
{
    fprintf(stderr, "usage: shackbox-sim [-o DIR] [-c CARD] [-w] [-s SCALE] [-v] [-l] [SCRIPT ...]\n"
                    "  (docs/SIMULATOR.md)\n");
    exit(2);
}

int main(int argc, char **argv)
{
    char root[512], card[600];
    const char *scripts[16];
    int n_scripts = 0, window = 0, scale = 2, bad = 0;

    sim_root(root, sizeof root);
    snprintf(sim_out, sizeof sim_out, "%s/sim/out", root);
    snprintf(card, sizeof card, "%s/sim/card", root);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc)
            snprintf(sim_out, sizeof sim_out, "%s", argv[++i]);
        else if (!strcmp(argv[i], "-c") && i + 1 < argc)
            snprintf(card, sizeof card, "%s", argv[++i]);
        else if (!strcmp(argv[i], "-s") && i + 1 < argc)
            scale = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-w") || !strcmp(argv[i], "--window"))
            window = 1;
        else if (!strcmp(argv[i], "-v"))
            sim_verbose = 1;
        else if (!strcmp(argv[i], "-l"))
            sim_card_lang = 1;
        else if (argv[i][0] == '-' || n_scripts == 16)
            usage();
        else
            scripts[n_scripts++] = argv[i];
    }
    if (scale < 1 || scale > 8)
        usage();
    sim_mkdirs(sim_out);

    /* the frame buffer where the radio has it (board.h, RAM_FB): lv_port.c
     * as it is draws into it */
    sim_fb = mmap((void *)RAM_FB, LCD_W * LCD_H * 2, PROT_READ | PROT_WRITE,
                  MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (sim_fb != (void *)RAM_FB) {
        fprintf(stderr, "sim: the frame buffer's address 0x%08lx is taken\n", (unsigned long)RAM_FB);
        return 1;
    }
    sim_set_position(41714000, -72727000);      /* FN31pr */

    /* the remote task's start: the card, the settings, the files */
    radio_region_begin();               /* as main.c: no keying until known */
    sim_card_load(card, root);
    card_open();
    settings_load();
    sim_choose_lang();
    card_ready();
    /* the gui task's: the main screen first */
    lv_port_init();
    radio_ui_create();
    radio_ui_show();
    splash_poll();                      /* as main.c: the start screen over the first frame */
    lv_refr_now(0);
    splash_lit();
    /* the other tasks, the radio where it was left */
    pic_init();
    ft8_rx_init();
    sim_radio_start();
    sim_run(500);                       /* the first frames, the layout from the card */

    for (int i = 0; i < n_scripts && !bad; i++)
        bad = sim_script(scripts[i]) != 0;
    if (window && !bad)
        bad = sim_window(scale) != 0;
    else if (!n_scripts && !window)
        fprintf(stderr, "sim: nothing to do: give a script, or -w for the window\n");
    return bad;
}
