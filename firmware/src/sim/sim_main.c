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
#include "hell_rx.h"
#include "home.h"
#include "ids.h"
#include "dvdir_card.h"
#include "hs_card.h"
#include "chirp_file.h"
#include "scanner_file.h"
#include "memory.h"
#include "menu_ui.h"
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
#include "cfg_file.h"
#include "vmem.h"
#include "sdcard.h"
#include "splash.h"
#include "lang_card.h"
#include "sstv_rx.h"
#include "navtex_rx.h"
#include "fox_card.h"
#include "track_card.h"
#include "acars_rx.h"
#include "emg_card.h"
#include "pocsag_rx.h"
#include "ais_rx.h"
#include "gps.h"
#include "modes.h"
#include "voc_cmd.h"
#include "tx_guard.h"
#include "tx_enable.h"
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
#include "sat_trk.h"
#include "pota_card.h"
#include "contest_card.h"
#include "scout_run.h"
#include "wspr_rx.h"
#include "call_rx.h"
#include "../modes/dstar.h"
#include "sd_paths.h"
#include "theme_card.h"
#include "wl_run.h"
#include "wlgw_run.h"
#include "apps.h"
#include "handover.h"
#include "hc_ui.h"
#include "world_card.h"
#include "timeset.h"
#include "shackbox_lookup.h"
#include "keys.h"
#include "morse_card.h"
#include "morse_play.h"

uint16_t *sim_fb;
static char out_dir[512] = "sim/out";

/* ------------------------------------------------------------- the card */

/* @dir's files (its IC-705\ and the rest) and the repository's card/
 * WORLD.MAP on a FAT32 image made with mkfs.fat and mtools, as the host
 * tests make theirs (tests/test_fat.c); the card is in RAM (host.c's
 * sd_read, sd_write) and nothing goes back to the folder */
static void card_load(const char *dir, const char *root)
{
    char img[] = "/tmp/shackbox-sim-XXXXXX", cmd[2048];
    int fd = mkstemp(img);
    uint8_t *image = 0;
    long size = 0;
    FILE *f;

    if (fd < 0)
        return;
    close(fd);
    snprintf(cmd, sizeof cmd,
             "rm -f %s && mkfs.fat -C -F 32 -s 1 %s 66000 >/dev/null && export MTOOLS_SKIP_CHECK=1 && "
             "mmd -i %s ::%s && (cd '%s' 2>/dev/null && [ -n \"$(ls -A)\" ] && mcopy -s -i %s * :: || true) && "
             "(mdir -i %s ::%s/%s >/dev/null 2>&1 || mcopy -i %s '%s/card/%s' ::%s/ 2>/dev/null || true)",
             img, img, img, SDP_OLD_HOME, dir, img, img, SDP_OLD_HOME, WMAP_FILE, img, root, WMAP_FILE, SDP_OLD_HOME);
    if (system(cmd) != 0 || !(f = fopen(img, "rb"))) {
        fprintf(stderr, "sim: no card (mkfs.fat and mtools make it: apt install dosfstools mtools)\n");
        unlink(img);
        return;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size > 0 && (image = malloc((size_t)size)) && fread(image, 1, (size_t)size, f) == (size_t)size) {
        host_card(image, (uint32_t)size);
        sim_card_present(1);
    }
    fclose(f);
    unlink(img);
}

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
    tx_guard_set_tot(s.tx_tot_min);
    tx_guard_load_region(s.tx_region);
    tx_enable_load(&s);
    duplex_load(&s);                    /* as main.c card_ready */
    txfreq_load(&s);
    tx_guard_set_bcl(tx_guard_bcl_of(s.bcl_on));
    dvmode_ui_load(&s);
    /* the FPGA's files as main.c reads them (SET > Function > FPGA): the
     * simulator starts on stock's; script "fpga ours" as if on Open705's */
    dsp_files_load(fpga_choice_try(fpga_choice_decode(s.fpga_choice), 1));
    sdp_start();
    splash_load();
    {
        int rebuild = lang_card_load();

        rebuild |= theme_card_start(&s);    /* SET > Display > Theme, as main.c */
        ui_cmd_started(rebuild);
    }
    call_log_load();
    memory_load();
    mpad_load();
    dtmf_load();
}

/* remote_task.h: the program again; the simulator only says so */
void remote_task_restart(void)
{
    printf("restart asked\n");
}

/* MENU > DIGITAL > APPS's START (app/apps.c): no BOOT.BIN here, so it
 * says so and stays, as the radio does when BOOT.BIN cannot be loaded */
struct handover sim_handover;
void remote_task_run_app(const char *file)
{
    printf("app %s asked\n", file);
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
    fpga_choice_start(ours ? FPGA_OURS : fpga_choice_decode(s.fpga_choice), 1, ours, &note);
    if (note)
        radio_ui_toast(note);
}

/* app/main.c's card_poll(): the remote task's turn with the card */
static void card_poll(void)
{
    settings_poll();
    ids_poll();
    hs_card_poll();                     /* the hotspot map's STATIONS.CSV and LOOKUP.CSV, when asked (hs_card.h) */
    dvdir_card_poll();                  /* DV GW SETUP's LIST: DVDIR.BIN while the page is open (dvdir_card.h) */
    call_log_poll();
    memory_poll();
    chirp_file_poll();
    theme_card_poll();
    morse_card_poll();
    scanner_file_poll(sim_ms);
    mpad_poll();
    rpt_file_poll();
    rptdir_file_poll();
    cfg_file_poll();
    vmem_card_poll();
    dtmf_poll();
    sdcard_poll();
    rec_poll();
    pic_poll();
    bbs_card_poll();
    sstv_rx_poll();
    navtex_rx_poll();
    fox_card_poll(sim_ms);
    track_card_poll(sim_ms);
    acars_rx_poll();
    emg_card_poll();
    pocsag_rx_poll();
    ais_rx_poll();
    home_card_poll();
    dmm_poll();
    world_file_poll();
    sat_file_poll();
    pota_card_poll();
    contest_card_poll();
    wl_poll();
    wlgw_poll();
    apps_card_poll();
}

/* ------------------------------------------------------------ the loop */

/* app/main.c's audio_sample(): the receive audio to whoever takes it */
static void audio_sample(int16_t s)
{
    ft8_rx_sample(s);
    dig_rx_sample(s);
    aprs_rx_sample(s);
    hell_rx_sample(s);
    audio_ui_sample(s);
    rec_sample(s);
    sstv_rx_sample(s);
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

/* the receive audio from a file (script line "audio FILE"): 16-bit
 * little-endian mono at 16 kHz, the feed's own rate, in place of the
 * made-up audio until it ends; 0 none */
static FILE *audio_file;

static int16_t next_sample(uint32_t i, int32_t utc)
{
    uint8_t b[2];

    if (audio_file) {
        if (fread(b, 1, 2, audio_file) == 2)
            return (int16_t)(b[0] | b[1] << 8);
        fclose(audio_file);
        audio_file = 0;
    }
    return sim_audio_sample(i, utc < 0 ? -1 : (int)(utc + i / 16));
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
        if (sim_is_9700())
            sim_9700_poll();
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
            audio_sample(next_sample(i, utc));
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

int sim_shot(const char *name)
{
    char path[1024];

    lv_refr_now(0);
    if (name[0] == '/')
        snprintf(path, sizeof path, "%s", name);
    else
        snprintf(path, sizeof path, "%s/%s", out_dir, name);
    if (sim_png_write(path, sim_fb, LCD_W, LCD_H)) {
        fprintf(stderr, "sim: %s: %s\n", path, strerror(errno));
        return -1;
    }
    printf("shot %s\n", path);
    return 0;
}

static int split(char *s, char **argv, int max)
{
    int n = 0;

    while (*s && n < max) {
        while (*s == ' ' || *s == '\t')
            *s++ = 0;
        if (!*s)
            break;
        argv[n++] = s;
        while (*s && *s != ' ' && *s != '\t')
            s++;
    }
    return n;
}

/* "ui touch X Y MS": held for MS of the radio's time, as the panel would */
static int touch_held(char **argv)
{
    char line[64];

    snprintf(line, sizeof line, "touch down %s %s", argv[1], argv[2]);
    if (!ui_remote_input(line))
        return -1;
    sim_run((uint32_t)atoi(argv[3]));
    snprintf(line, sizeof line, "touch up %s %s", argv[1], argv[2]);
    ui_remote_input(line);
    return 0;
}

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
    if (!(argc = split(line, argv, 12)))
        return 0;
    if (same_text(argv[0], "wait") && argc == 2) {
        sim_run((uint32_t)atoi(argv[1]));
        return 0;
    }
    if (same_text(argv[0], "shot") && argc == 2)
        return sim_shot(argv[1]);
    if (same_text(argv[0], "fit") && argc == 1) {     /* fit: the layout now checked (fit.c) */
        sim_fit();
        return 0;
    }
    if (same_text(argv[0], "utc") && argc == 3) {     /* utc 2026-12-16 14:46:55 */
        struct tm tm = { 0 };

        if (sscanf(argv[1], "%d-%d-%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday) != 3 ||
            sscanf(argv[2], "%d:%d:%d", &tm.tm_hour, &tm.tm_min, &tm.tm_sec) != 3)
            goto usage;
        tm.tm_year -= 1900;
        tm.tm_mon -= 1;
        sim_set_utc((int64_t)timegm(&tm));
        sim_hw_poll();
        return 0;
    }
    if (same_text(argv[0], "dprs") && argc == 3) {    /* dprs AE5PL $$CRCCE3E,AE5PL-T>...: a D-STAR position */
        if (dstar_pos_text(same_text(argv[1], "-") ? "" : argv[1], argv[2]) < 1) {
            fprintf(stderr, "sim: dprs: no position taken (CRC or format)\n");
            return -1;
        }
        sim_step();
        return 0;
    }
    if (same_text(argv[0], "dvheard") && argc == 2) {  /* dvheard K1ABC: a D-STAR call ended (RX HISTORY) */
        struct call_entry e;
        struct settings st;

        memset(&e, 0, sizeof e);
        settings_get(&st);
        e.start = st.starts;
        e.at_s = world_feed_now();
        e.mode = CALL_DSTAR;
        e.len_s = 5;
        snprintf(e.text[CALL_T_SRC], sizeof e.text[CALL_T_SRC], "%s", argv[1]);
        call_log_add(&e);
        sim_step();
        return 0;
    }
    if (same_text(argv[0], "pos") && argc == 3) {     /* pos 41.714 -72.727 */
        sim_set_position((int32_t)(atof(argv[1]) * 1e6), (int32_t)(atof(argv[2]) * 1e6));
        return 0;
    }
    if (same_text(argv[0], "heard") && argc == 1) {   /* made-up "who heard my call" spots on the CLOCK map */
        /* receiver call, grid, source; all invented (our own call W1BAW
         * is allowed in the repo, grids are made up) */
        static const struct { const char *call, *grid; int src; } r[] = {
            { "K9XYZ", "EM59", SBX_HEARD_SRC_WSPR_LIVE },   { "G0ABC", "IO91", SBX_HEARD_SRC_PSKREPORTER },
            { "DL1ABC", "JO62", SBX_HEARD_SRC_PSKREPORTER }, { "JA1ABC", "PM95", SBX_HEARD_SRC_WSPR_LIVE },
            { "VK3ABC", "QF22", SBX_HEARD_SRC_PSKREPORTER }, { "PY2ABC", "GG66", SBX_HEARD_SRC_WSPR_LIVE },
        };
        sbx_heard_spot sp[6];
        int32_t own_lat, own_lon;
        int64_t as_of = 1766412000;     /* a fixed "fetched at" so the spots are fresh */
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
            sp[n].freq_hz = 14074000;
            snprintf(sp[n].call, sizeof sp[n].call, "%s", r[i].call);
            snprintf(sp[n].grid, sizeof sp[n].grid, "%s", r[i].grid);
            n++;
        }
        if (maiden_pos("FN42", &own_lat, &own_lon))
            own_lat = 42000000, own_lon = -71500000;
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
    if (same_text(argv[0], "fox") && (argc == 3 || argc == 2)) {     /* fox 41.716 -72.722, or fox off */
        if (argc == 3)
            sim_fox(1, atof(argv[1]), atof(argv[2]));
        else
            sim_fox(0, 0, 0);
        return 0;
    }
    if (same_text(argv[0], "gps") && argc == 2) {     /* gps off: no fix, no time; gps on */
        gps_set_on(same_text(argv[1], "on"));
        return 0;
    }
    if (same_text(argv[0], "radio") && (argc == 2 || argc == 3)) {  /* radio 7074000 USB */
        static const char *const modes[RADIO_MODES] = {
            "LSB", "USB", "CW", "CW-R", "RTTY", "AM", "FM", "WFM",
            "DV", "DMR", "YSF", "P25", "M17", "NXDN48", "NXDN96", "FDV",
        };
        int mode = -1;

        for (int m = 0; argc == 3 && m < RADIO_MODES; m++)
            if (same_text(argv[2], modes[m]))
                mode = m;
        if (atol(argv[1]) <= 0 || (argc == 3 && mode < 0))
            goto usage;
        radio_request((uint32_t)atol(argv[1]), mode);
        sim_run(20);
        return 0;
    }
    if (same_text(argv[0], "scope") && (argc == 2 || argc == 3)) {  /* scope 1000 FIX */
        if (atoi(argv[1]) <= 0)
            goto usage;
        radio_want_scope_khz = atoi(argv[1]);
        if (argc == 3)
            radio_want_scope_fix = same_text(argv[2], "FIX");
        sim_run(20);
        return 0;
    }
    if (same_text(argv[0], "audio") && argc == 2) {   /* audio pd120.raw, or audio off */
        if (audio_file)
            fclose(audio_file);
        audio_file = 0;
        if (same_text(argv[1], "off"))
            return 0;
        if (!(audio_file = fopen(argv[1], "rb"))) {
            fprintf(stderr, "sim: audio: %s not opened\n", argv[1]);
            return -1;
        }
        return 0;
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
    if (same_text(argv[0], "nav") && argc == 1) {
        for (int i = 0; menu_nav_open_name(i); i++) {
            int digi;
            enum page p = menu_nav_find(menu_nav_open_name(i), &digi);

            fprintf(stderr, "nav name %s|%s|%s\n", menu_nav_open_name(i), menu_nav_name(p),
                    menu_nav_name(menu_nav_back(p)));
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
    if (same_text(argv[0], "echo")) {
        for (int i = 1; i < argc; i++)
            printf("%s%s", argv[i], i + 1 < argc ? " " : "\n");
        return 0;
    }
    if (same_text(argv[0], "rx")) {                   /* rx [sat on|off]: with -r ic9700 */
        if (sim_9700_rx(argc, argv))
            goto usage;
        return 0;
    }
    /* the IC-9700's keys by its own names: "ui key M/S [hold]" */
    if (sim_is_9700() && same_text(argv[0], "ui") && argc >= 3 && same_text(argv[1], "key")) {
        int key, hold = argc == 4 && same_text(argv[3], "hold");
        int r = argc == 3 || hold ? sim_9700_key(argv[2], hold, &key) : -1;

        static char name[24];

        if (r < 0)
            goto usage;
        if (r) {
            sim_step();
            return 0;
        }
        /* one ShackBox knows: on to "ui key" by the 705's name for it */
        snprintf(name, sizeof name, "%s", key_name((enum key)key));
        for (char *s = name; *s; s++)
            if (*s == ' ')
                *s = '_';
        argv[2] = name;
        argc = 3;
    }
    if (same_text(argv[0], "ui") && argc == 5 && same_text(argv[1], "touch"))
        return touch_held(argv + 1) ? (fprintf(stderr, "sim: ui touch X Y MS: X, Y on the screen\n"), -1) : 0;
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

static int run_script(const char *file)
{
    char line[512];
    int n = 0, bad = 0;
    FILE *f = fopen(file, "r");

    if (!f) {
        fprintf(stderr, "sim: %s: %s\n", file, strerror(errno));
        return -1;
    }
    while (fgets(line, sizeof line, f)) {
        n++;
        if (sim_command(line)) {
            fprintf(stderr, "sim: %s:%d: stopped\n", file, n);
            bad = 1;
            break;
        }
    }
    fclose(f);
    return bad ? -1 : 0;
}

/* ----------------------------------------------------------------- main */

/* the repository: three up from src/build/sim/shackbox-sim */
static void find_root(char *root, size_t n)
{
    ssize_t k = readlink("/proc/self/exe", root, n - 1);

    if (k <= 0) {
        snprintf(root, n, ".");
        return;
    }
    root[k] = 0;
    for (int up = 0; up < 4; up++) {
        char *slash = strrchr(root, '/');

        if (slash)
            *slash = 0;
    }
}

static void mkdirs(const char *dir)
{
    char p[512];

    snprintf(p, sizeof p, "%s", dir);
    for (char *s = p + 1; *s; s++)
        if (*s == '/') {
            *s = 0;
            mkdir(p, 0755);
            *s = '/';
        }
    mkdir(p, 0755);
}

static void usage(void)
{
    fprintf(stderr, "usage: shackbox-sim [-r ic705|ic9700] [-o DIR] [-c CARD] [-w] [-s SCALE] [-v] [SCRIPT ...]\n"
                    "  (docs/SIMULATOR.md)\n");
    exit(2);
}

int main(int argc, char **argv)
{
    char root[512], card[600];
    const char *scripts[16];
    int n_scripts = 0, window = 0, scale = 2, bad = 0;

    find_root(root, sizeof root);
    snprintf(out_dir, sizeof out_dir, "%s/sim/out", root);
    snprintf(card, sizeof card, "%s/sim/card", root);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc)
            snprintf(out_dir, sizeof out_dir, "%s", argv[++i]);
        else if (!strcmp(argv[i], "-c") && i + 1 < argc)
            snprintf(card, sizeof card, "%s", argv[++i]);
        else if (!strcmp(argv[i], "-s") && i + 1 < argc)
            scale = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-w") || !strcmp(argv[i], "--window"))
            window = 1;
        else if (!strcmp(argv[i], "-r") && i + 1 < argc) {
            i++;
            if (!strcmp(argv[i], "ic9700"))
                sim_desc = &radio_desc_ic9700;
            else if (strcmp(argv[i], "ic705"))
                usage();
        } else if (!strcmp(argv[i], "-v"))
            sim_verbose = 1;
        else if (argv[i][0] == '-' || n_scripts == 16)
            usage();
        else
            scripts[n_scripts++] = argv[i];
    }
    if (scale < 1 || scale > 8)
        usage();
    mkdirs(out_dir);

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
    card_load(card, root);
    card_open();
    settings_load();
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
    if (sim_is_9700())
        sim_9700_start();
    sim_run(500);                       /* the first frames, the layout from the card */

    for (int i = 0; i < n_scripts && !bad; i++)
        bad = run_script(scripts[i]) != 0;
    if (window && !bad)
        bad = sim_window(scale) != 0;
    else if (!n_scripts && !window)
        fprintf(stderr, "sim: nothing to do: give a script, or -w for the window\n");
    return bad;
}
