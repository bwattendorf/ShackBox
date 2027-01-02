/* APP.BIN with LVGL on FreeRTOS: a debugging screen while the DSP starts,
 * then the radio's main screen (radio_ui.c, the widgets in src/ui); the
 * backlight from the light sensor, POWER held for 1 s switches off,
 * remote access over USB while it runs ("ui main|debug" switches screens).
 *
 *   gui     (priority 2, 1 while transmitting)  every LVGL call, the LCD and the backlight
 *   power   (priority 3)  the POWER key, switching off; the small encoders
 *   remote  (priority 1)  USB, the command line, the SD card, the watchdog
 *                         (src/rtos/remote_task.c)
 *   dsp     (priority 1)  at start: the FPGA and the main DSP
 *                         (drivers/dsp.c, docs/ic705/DSP_BOOT.md), then the
 *                         WFM broadcast receiver (drivers/radio.c): what the
 *                         dials and "fm" ask for
 *
 * If it hangs or faults, BOOT.BIN comes back in remote mode with why on
 * its screen (src/rtos/watchdog.c). */
#define LOG_TAG "app"
#include "dv_send.h"
#include "beep.h"
#include "meter.h"
#include "dv_send_ui.h"
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "heap.h"
#include "battery_est.h"
#include "charge_off.h"
#include "charger.h"
#include "nwp_note.h"
#include "ontime.h"
#include "dials.h"
#include "dsp.h"
#include "input.h"
#include "irq.h"
#include "lcd.h"
#include "lib.h"
#include "log.h"
#include "log_card.h"
#include "menu_ui.h"
#include "lv_port.h"
#include "theme.h"
#include "power.h"
#include "radio.h"
#include "tx_eq.h"
#include "cw_key.h"                     /* cw_key_wpm_start: the keyer's speed at start */
#include "bt.h"
#include "dig_rx.h"
#include "ft8_rx.h"
#include "aprs_rx.h"
#include "wspr_rx.h"
#include "autoid_rx.h"
#include "gps.h"
#include "refcal.h"
#include "radio_region.h"
#include "radio_ui.h"
#include "remote.h"
#include "remote_task.h"
#include "scope_rx.h"
#include "audio_pair.h"
#include "play_tx.h"
#include "voc_cmd.h"
#include "ui_cmd.h"
#include "scan_ui.h"
#include "call_rx.h"
#include "ids.h"
#include "ids_make.h"
#include "heard_run.h"
#include "lookup_net.h"
#include "stn_card.h"
#include "cp_card.h"
#include "cp_call.h"
#include "cp_list.h"
#include "cp_tune.h"
#include "dv_filter.h"
#include "dvdir_card.h"
#include "hs_card.h"
#include "call_log.h"
#include "chirp_file.h"
#include "scanner_file.h"
#include "memory.h"
#include "mpad.h"
#include "rpt_file.h"
#include "card_lists.h"
#include "rptdir_file.h"
#include "rptlist.h"
#include "kmem_file.h"
#include "capture.h"
#include "cfg_file.h"
#include "dtmf.h"
#include "sdcard.h"
#include "card_boot.h"
#include "sys_check.h"
#include "bug_card.h"
#include "splash.h"
#include "start_why.h"
#include "wdt.h"
#include "card_packs.h"
#include "lang_card.h"
#include "audio_ui.h"
#include "rec.h"
#include "replay.h"
#include "vmem.h"
#include "vmem_send.h"
#include "usb_tx.h"
#include "gen_tx.h"
#include "sweep_tx.h"
#include "tuner_run.h"
#include "pic.h"
#include "emg_card.h"
#include "web_ptt.h"
#include "pskrep.h"
#include "track_card.h"
#include "eebackup.h"
#include "update.h"
#include "upd_run.h"
#include "call_ui.h"
#include "dsp_files.h"
#include "display.h"
#include "display_ui.h"
#include "dv_set_ui.h"
#include "apo.h"
#include "batt_low.h"
#include "lang.h"
#include "dvmode_ui.h"
#include "filpreset.h"
#include "passband.h"
#include "settings.h"
#include "sublink.h"
#include "usb.h"
#include "watchdog.h"
#include "wifi.h"
#include "wifi_ui.h"
#include "web_kbd_lv.h"
#include "hotspot.h"
#include "nt.h"
#include "net_audio.h"
#include "netcon.h"
#include "web.h"
#include "bbs.h"
#include "dmm.h"
#include "home.h"
#include "station_feed.h"
#include "world_feed.h"
#include "world_file.h"
#include "aprs_map_card.h"
#include "hc_card.h"
#include "pota_card.h"
#include "contest_card.h"
#include "qso_log.h"
#include "needed_card.h"
#include "qso_ntp.h"
#include "scout_run.h"
#include "menu_ui.h"
#include "tx_guard.h"
#include "tx_leave.h"
#include "vox.h"                         /* VOX (#118): OFF at every start, its levels from the file */
#include "rx800.h"
#include "tx_enable.h"
#include "duplex.h"
#include "mod_in.h"
#include "txfreq.h"
#include "xvert_run.h"
#include "voice_radio.h"
#include "fpga_choice.h"
#include "fpga_start.h"
#include "../modes/rds.h"     /* (no -Imodes here: not the VFP's) */
#include "sd_paths.h"
#include "theme_card.h"
#include "menu_card.h"
#include "morse_play.h"
#include "startup_cw.h"
#include "setup_ui.h"
#include "civ_usb.h"
#include "usb_audio.h"
#include "app_tiles.h"
#include "apps.h"
#include "utc_clock.h"

#define APP_NAME "IC-705 LVGL 0.2 (FreeRTOS " tskKERNEL_VERSION_NUMBER ", LVGL 9.2.2)"
const char app_name[] = APP_NAME;      /* SET > Others (others_ui.h) */

#define C_BG     0x10141C
#define C_WHITE  0xEBEBEB
#define C_GREY   0x96A0AF
#define C_ACCENT 0xFFC83C
#define C_GREEN  0x78DC78
#define C_RED    0xFF5A5A

static struct {                         /* for "info" */
    volatile uint32_t frames, worst_ms, flush_ms, first_us;
} stats;

/* ----------------------------------------------------------------- gui */

static lv_obj_t *label(lv_obj_t *parent, int x, int y, const lv_font_t *font, uint32_t colour,
                       const char *text)
{
    lv_obj_t *l = lv_label_create(parent);

    lv_obj_set_pos(l, x, y);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(colour), 0);
    lv_label_set_text(l, text);
    return l;
}

/* The inputs: keys and touch into the log, every one onto the debugging
 * screen (@key: the last key or touch, @dials: the dials' totals), touch to
 * LVGL, dials and keys to the main screen when it shows (radio_ui.c) */
/* SET > Function > Auto Power OFF (apo.h): the last input, task ms (the
 * gui task); 1 asks power_task for the POWER key's power-off */
static uint32_t apo_last;
static volatile int apo_off;
/* the battery nearly empty (batt_low.h): 1 asks power_task for the same
 * power-off, before the chip browns out */
static volatile int batt_off;
/* what the FPGA's start says to the operator (fpga_choice.h), for the gui
 * task to show once; 0 none */
static const char *volatile fpga_start_note;
/* SET > Function > FPGA as it was when the files were read (card_ready):
 * the start goes by it, whatever the menu does meanwhile */
static volatile int fpga_choice_now;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static void show_input(lv_obj_t *key, lv_obj_t *dials)
{
    static int turned[DIAL_COUNT], first_said;
    struct input_event e;
    int turned_now = 0;

    for (;;) {                          /* the panel's, then the console's */
        if (input_get(&e)) {
            if (!e.from_start)          /* (a key stuck since the start is none) */
                tx_guard_operator();    /* a hand on the radio (tx_guard.h): not the console's */
        } else if (!ui_inject_get(&e)) {
            break;
        }
        if (!first_said) {              /* what ended the start-up greeting, if it did (startup_cw.h) */
            first_said = 1;
            if (e.type != INPUT_TOUCH)  /* never where */
                LOGI("first input since the start: %s %d", input_name(&e), e.value);
            else
                LOGI("first input since the start: the screen");
        }
        apo_last = now_ms();
        startup_cw_input(&e);           /* the start-up greeting: not, or no more (startup_cw.h) */
        if (display_ui_input(&e))       /* it only woke the screen saver */
            continue;
        beep_input(&e);                 /* SET > Function > Beep Level (beep.h) */
        radio_ui_input(&e);
        switch (e.type) {
        case INPUT_KEY:
            if (!wifi_ui_typing_secret())   /* a password on the keyboard: not even which key */
                log_write(LOG_DEBUG, "input", "key %s %s", input_name(&e), e.value ? "down" : "up");
            lv_label_set_text_fmt(key, "Key:  %s  %s", input_name(&e), e.value ? "down" : "up");
            break;
        case INPUT_DIAL:
            turned[e.id] += e.value;
            turned_now = 1;
            break;
        case INPUT_TOUCH:
            if (e.id != TOUCH_MOVE && !wifi_ui_typing_secret())    /* nor where */
                log_write(LOG_DEBUG, "input", "%s %u, %u", input_name(&e), e.x, e.y);
            lv_label_set_text_fmt(key, "Key:  %s  %u, %u", input_name(&e), e.x, e.y);
            lv_port_touch(e.id != TOUCH_UP, e.x, e.y);
            break;
        }
    }
    if (turned_now)
        lv_label_set_text_fmt(dials, "Dials:  MAIN %+d   PBT %+d   AF %+d   MULTI %+d",
                              turned[DIAL_MAIN], turned[DIAL_PBT], turned[DIAL_AF],
                              turned[DIAL_MULTI]);
}

static void battery_start_note(void);   /* with app_switch_off(), below */

static void gui_task(void *arg)
{
    static const uint32_t note_colours[] = { 0, C_ACCENT, C_GREEN, C_RED };
    static const uint32_t dsp_colours[] = { C_GREY, C_ACCENT, C_GREEN, C_RED };
    lv_obj_t *scr, *debug_scr, *rule, *uptime, *link, *dials, *key, *usb, *note, *dsp[DSP_LINES], *fm;
    uint32_t fm_hz = 0;
    int fm_volume = -1;
    uint32_t dsp_seq = 0;
    enum usb_state shown = USB_OPEN + 1;
    TickType_t last = xTaskGetTickCount();
    uint32_t tenths = 0;
    unsigned received = 0;
    char text[56];
    int kind;

    /* runs shackbox-modes' code (built hard-float: VFP, NEON), the pages' calls into it; without
       this its VFP registers are not saved on a switch (tools/test_task_fp.py) */
    portTASK_USES_FLOATING_POINT();
    lv_port_init();
    scr = debug_scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(C_BG), 0);
    /* a debugging screen: the board's state, then the DSP start-up */
    label(scr, 24, 10, &ui_font_bold_28, C_WHITE, "IC-705  LVGL");
    uptime = label(scr, 300, 18, &lv_font_montserrat_14, C_ACCENT, "Uptime:  00:00:00");
    rule = lv_obj_create(scr);
    lv_obj_set_pos(rule, 24, 48);
    lv_obj_set_size(rule, LCD_W - 48, 2);
    lv_obj_set_style_bg_color(rule, lv_color_hex(C_GREY), 0);
    lv_obj_set_style_border_width(rule, 0, 0);
    lv_obj_set_style_radius(rule, 0, 0);
    label(scr, 24, 54, &lv_font_montserrat_14, C_GREY,
          "Running from " SDP_IN_OLD(SDP_APP) " on FreeRTOS " tskKERNEL_VERSION_NUMBER ", LVGL 9.2.2");
    link = label(scr, 24, 72, &lv_font_montserrat_14, C_GREY, "");
    dials = label(scr, 24, 90, &lv_font_montserrat_14, C_WHITE,
                  "Dials:  MAIN +0   PBT +0   AF +0   MULTI +0");
    key = label(scr, 24, 108, &lv_font_montserrat_14, C_ACCENT, "Key:  -");
    usb = label(scr, 24, 126, &lv_font_montserrat_14, C_GREY, "");
    note = label(scr, 200, 126, &lv_font_montserrat_14, C_GREY, "");
    label(scr, 24, 150, &lv_font_montserrat_14, C_WHITE, "DSP start-up");
    for (int i = 0; i < DSP_LINES; i++)
        dsp[i] = label(scr, 30, 168 + 18 * i, &lv_font_montserrat_14, C_GREY, "");
    fm = label(scr, 24, 236, &ui_font_bold_28, C_GREY, "");
    radio_ui_create();
    radio_ui_show();                    /* the first frame is the radio's screen */
    {   /* dark until the start screen is read, or known not to be there
         * (splash.h): the picture is then the first thing lit, never
         * after the main screen; SPLASH_WAIT_MS at most */
        TickType_t from = xTaskGetTickCount();

        while (splash_hold(splash_settled(), (uint32_t)(xTaskGetTickCount() - from) * portTICK_PERIOD_MS))
            vTaskDelay(pdMS_TO_TICKS(20));
        if (!splash_settled())
            LOGW("the start screen not read within %d ms: the screen lit without it", SPLASH_WAIT_MS);
        splash_poll();                  /* the picture, if read, over the first frame */
    }
    {
        struct handover h;

        /* back from an app: the page it was started from, a folder on the
         * tile page with its tile, a list on the row that started it */
        if (apps_back(&h))
            menu_ui_back_from_app(h.page, h.app);
        {
            const char *m = apps_back_msg();    /* what it says at its end (launch.h MSG) */

            if (m[0])
                menu_ui_note(m);
        }
    }

    {
        uint32_t t = ticks();

        lv_refr_now(0);                 /* the first frame in place, then light */
        stats.first_us = (ticks() - t) / (TICKS_PER_MS / 1000);
    }
    {
        uint32_t from = ticks() / TICKS_PER_MS;

        lcd_on((const void *)FB);       /* the sub-CPU reset and started too (sublink_start) */
        splash_lit();                   /* a start screen read from now on is not shown (splash.h) */
        radio_note_sub_start(from);     /* when, against radio_init's LO init (radio.h) */
    }
    lv_label_set_text_fmt(link, "Sub-CPU link: %u/%u frames acknowledged",
                          sublink_stats()->acked, sublink_stats()->sent);
    if (!sublink_stats()->acked) {      /* reset and started, and still silent */
        LOGE("the sub-CPU does not answer (0/%u frames): no keys, no backlight control",
             sublink_stats()->sent);
        lv_obj_set_style_text_color(link, lv_color_hex(C_RED), 0);
        ui_request = UI_REQ_DEBUG;      /* the screen that says so, not a dead radio */
    }

    input_dials_drop();                 /* turns read before the screen was up: nobody's */
    for (;;) {
        uint32_t t = ticks(), ms;

        show_input(key, dials);
        web_kbd_lv_poll(now_ms());      /* the web keyboard's keys into the focused field */
        lv_timer_handler();
        ms = (ticks() - t) / TICKS_PER_MS;
        if (ms > stats.worst_ms)
            stats.worst_ms = ms;
        stats.frames++;
        stats.flush_ms = lv_port_flush_ms();
        upd_run_alive(UPD_ALIVE_SCREEN);

        if (xTaskGetTickCount() - last >= pdMS_TO_TICKS(100)) {
            last += pdMS_TO_TICKS(100);
            display_ui_tick();          /* the backlight, as SET > Display says */
            dv_send_badge();            /* the auto reply's ON badge, on every screen (LVGL: this task's only) */
            scout_run_poll();           /* Scout's hops and decodes, its page open or not (scout_run.h) */
            splash_poll();              /* the start screen, read from the card: shown, then gone */
            startup_cw_poll(now_ms());  /* SET > Display > Start-up Morse, once the radio is up (startup_cw.h) */
            /* the web page's PTT: stopped when the Wi-Fi task stops polling,
               or by the radio's own PTT or any key (web_ptt.h) */
            web_ptt_watch(xTaskGetTickCount() * portTICK_PERIOD_MS, tx_guard_touches());
            if (radio_tx.on || !apo_min)    /* never while transmitting; counted from when set */
                apo_last = now_ms();
            else if (apo_due(apo_min, apo_last, now_ms()) && !apo_off) {
                log_write(LOG_INFO, "power", "Auto Power OFF: %d min with no input", apo_min);
                apo_off = 1;
            }
            if (sublink_stats()->received != received) {
                received = sublink_stats()->received;
                lv_label_set_text_fmt(link, "Sub-CPU link: %u/%u frames acknowledged, %u received",
                                      sublink_stats()->acked, sublink_stats()->sent, received);
            }
            if (++tenths % 10 == 0) {
                uint32_t s = xTaskGetTickCount() / configTICK_RATE_HZ;
                struct settings set;

                settings_get(&set);     /* charging while on, as SET (or "charger") says */
                charger.enabled = !set.charge_off;
                charger.transmitting = radio_tx.on;
                charger_poll();         /* the source, the charger's limits, the CHARGE LED */
                battery_start_note();
                utc_clock_poll();       /* the clock chip, on the same bus (utc_clock.h) */
                /* the pack time-left estimate (battery_est.h, #86): the
                 * charger's ADC and the transmit flag, once a second */
                battery_est_pack(set.batt_pack);        /* BP-272, or BP-307 as SET > Battery says */
                battery_est_feed(now_ms(), charger.ok, charger_power(), charger_no_battery(),
                                 charger.vbat_mv, charger.vbus_mv, charger.idchg_ma, charger.iin_ma,
                                 radio_tx.on);
                {   /* the battery (batt_low.h): said when low, switched off before it browns out */
                    static struct batt_low batt;
                    int mv = radio_vd_mv;

                    switch (batt_low_step(&batt, mv, radio_tx.on)) {
                    case BATT_WARN:
                        LOGW("battery low: %d.%02d V", mv / 1000, mv % 1000 / 10);
                        radio_ui_toast(tr(STR_LOWBATT_WARN));
                        break;
                    case BATT_CLEAR:
                        LOGI("battery no longer low: %d.%02d V", mv / 1000, mv % 1000 / 10);
                        break;
                    case BATT_OFF:
                        LOGE("battery %d.%02d V: switching off before it is too low to run",
                             mv / 1000, mv % 1000 / 10);
                        radio_ui_toast(tr(STR_LOWBATT_OFF));
                        batt_off = 1;   /* power_task: the POWER key's power-off */
                        break;
                    default:
                        break;
                    }
                }
                dv_set_ui_apply(&set);  /* SET > DV Set's squelch and our call, to the D-STAR receiver */
                station_feed_poll();    /* the station page's lists, while one asks */
                world_feed_poll();      /* the stations heard, for the world map (world_feed.h) */

                lv_label_set_text_fmt(uptime, "Uptime:  %02u:%02u:%02u",
                                      (unsigned)(s / 3600 % 100), (unsigned)(s / 60 % 60),
                                      (unsigned)(s % 60));
            }
            if (usb_state() != shown) {
                shown = usb_state();
                lv_label_set_text_fmt(usb, "USB:  %s", usb_state_name(shown));
                lv_obj_set_style_text_color(usb, lv_color_hex(shown == USB_OPEN ? C_GREEN : C_GREY), 0);
            }
            if (dsp_status.seq != dsp_seq) {
                dsp_seq = dsp_status.seq;
                for (int i = 0; i < DSP_LINES; i++) {
                    lv_label_set_text(dsp[i], dsp_status.line[i]);
                    lv_obj_set_style_text_color(dsp[i], lv_color_hex(dsp_colours[dsp_status.state[i]]), 0);
                }
            }
            radio_sub_apply();          /* the sub-CPU's part of tuning */
            radio_region_poll(now_ms());    /* E or J, once the sub-CPU has reported (radio_region.h) */
            setup_ui_poll(now_ms());    /* the first-run setup wizard, once, when the radio is up (setup_ui.h) */
            switch (ui_request) {
            case UI_REQ_MAIN:   radio_ui_show(); break;
            case UI_REQ_DEBUG:  lv_screen_load(debug_scr); break;
            case UI_REQ_DEMO:   radio_ui_demo(1); break;
            case UI_REQ_NODEMO: radio_ui_demo(0); break;
            case UI_REQ_HISTORY: radio_ui_show(); call_ui_history_open(); break;
            case UI_REQ_DASH: radio_ui_show(); call_ui_dash_open(); break;
            }
            ui_request = UI_REQ_NONE;
            if (ui_layout_state == UI_LAYOUT_WANTED) {         /* "ui reload", start-up */
                char *text = ui_layout_text;    /* the file's, from the heap; 0 the built-in one */

                theme_card_take();      /* the theme the settings name, read at start (theme_card.h) */
                radio_ui_layout(text, ui_layout_result, sizeof ui_layout_result);
                ui_layout_text = 0;
                vPortFree(text);        /* the layout built has its own copy (layout.c) */
                __asm__ volatile("" ::: "memory");
                ui_layout_state = UI_LAYOUT_DONE;
            }
            if (radio_ui_shown())
                radio_ui_update();
            {   /* a transmit refused or stopped by a safeguard (tx_guard.h) */
                char t[64];

                if (tx_guard_note(t, sizeof t))
                    menu_ui_note(t);
            }
            if (card_boot_note && radio_ui_shown()) {   /* a fake or failing SD card, once (card_boot.h) */
                radio_ui_toast(card_boot_note);
                card_boot_note = 0;
            }
            if (radio_ui_shown()) {     /* a part of the radio that failed at the start, once (sys_check.h) */
                const char *sc = sys_check_start_note(now_ms());

                if (sc)
                    radio_ui_toast(sc);
            }
            if (fpga_start_note && radio_ui_shown()) {  /* the FPGA's start, once (fpga_choice.h) */
                radio_ui_toast(fpga_start_note);
                fpga_start_note = 0;
            }
            if (radio.hz != fm_hz || radio.volume != fm_volume) {
                fm_hz = radio.hz;
                fm_volume = radio.volume;
                lv_label_set_text_fmt(fm, "WFM  %lu.%01lu MHz    AF %d", (unsigned long)(fm_hz / 1000000),
                                      (unsigned long)(fm_hz / 100000 % 10), fm_volume);
                lv_obj_set_style_text_color(fm, lv_color_hex(C_GREEN), 0);
            }
            if ((kind = remote_note(text, sizeof text))) {
                lv_label_set_text(note, text);
                lv_obj_set_style_text_color(note, lv_color_hex(note_colours[kind]), 0);
            }
        }
        if (radio_ui_shown())
            scan_ui_turn();             /* a scan running: on as soon as the readings say (scan_look.h) */
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

/* the receive audio (scope_rx.h), every 16 kHz sample, the radio task:
 * to the web page as it comes (left and right in WFM stereo, web.c), and
 * one mono sample per 1A word to FT8, APRS and the rest (audio_pair.h:
 * in stereo (L + R) / 2, the right channel never a sample of its own) */
static struct audio_pair audio_lr;

static void audio_mono(int16_t s)
{
    ft8_rx_sample(s);                   /* FT8's ring: WSPR reads it too (ft8_rx.h) */
    dig_rx_sample(s);
    aprs_rx_sample(s);
    audio_ui_sample(s);                 /* MENU > RADIO > AUDIO */
    rec_sample(s);                      /* MENU > RADIO > RECORD */
    home_sample(s);                     /* MENU > TOOLS > HOME: DTMF (nothing until opened) */
    autoid_rx_sample(s);                /* the scope's mode labels (SET > Function) */
    replay_sample(s);                   /* instant replay's store (SET > Function), while ON */
    usb_audio_sample(s);                /* SET > Function > USB Audio, while ON (usb_audio.h) */
    vmem_sample(s);                     /* MENU > RADIO > VOICE MEM, recording */
    hotspot_fm_sample(s);               /* MENU > DV > DV GW > SETUP > FM IN, while it may (hs_fm.h) */
}

/* the DSP's probe (radio_src_stream), 48 kHz, the radio task: a voice
 * memory from the microphone; the PC's level while its sound is on the air */
static void probe_sample(int16_t s)
{
    nt_mic_sample(s);                   /* MENU > DV > DV GW > TERM, talking (nt.h) */
    na_mic_sample(s);                   /* AllStar or EchoLink, talking (net_audio.h) */
    vmem_mic_sample(s);
    usb_tx_probe_sample(s);
}

static void audio_sample(int16_t s)     /* a 1A word: mono, or stereo's left */
{
    int16_t m;

    web_audio_sample(s);
    if (audio_pair_left(&audio_lr, s, &m))
        audio_mono(m);
}

static void audio_right(int16_t s)      /* a 17 word: stereo's right */
{
    int16_t m;

    web_audio_right(s);
    if (audio_pair_right(&audio_lr, s, &m))
        audio_mono(m);
}

static void info(void)
{
    say("Heap: %lu bytes (%lu of them after BOOT.BIN), %lu free, at least %lu free since the start\n",
        (unsigned long)heap_total(), (unsigned long)heap_in_gap(),
        (unsigned long)xPortGetFreeHeapSize(), (unsigned long)xPortGetMinimumEverFreeHeapSize());
    say("LVGL: the whole screen in %lu us; %lu rounds, the slowest %lu ms, %lu ms copying to the LCD\n",
        stats.first_us, stats.frames, stats.worst_ms, stats.flush_ms);
    say("V/UHF LO: UNLK (P0_4) %s at %lu Hz%s; sub-CPU radio inits asked %u\n",
        radio_pll_unlk() ? "high" : "low", (unsigned long)radio.hz,
        radio.hz < 25000000 ? " (LO off below 25 MHz)" : "", sublink_stats()->radio_inits);
    eebackup_info();                    /* the EEPROM backup this boot (eebackup.h) */
    log_card_info();                    /* the log on the card (log_card.h) */
    {
        uint8_t a;
        uint32_t frames, ng;
        int on = civ_usb_state(&a, &frames, &ng);

        say("CI-V USB: %s, address %02X; %lu frames, %lu NG\n", on ? "ON" : "OFF", a,
            (unsigned long)frames, (unsigned long)ng);
    }
    {
        struct usb_audio_info u;
        const struct usb_stats *st = usb_stats();

        usb_audio_get(&u);
        say("USB Audio: %s%s; %lu packets, %lu samples to the PC, %lu stream starts; dropped %lu (full) "
            "%lu (stall), %lu underruns\n", u.on ? "ON" : u.refused ? "OFF (no room)" : "OFF",
            u.streaming ? ", streaming" : "", (unsigned long)u.packets, (unsigned long)u.samples,
            (unsigned long)st->audio_starts, (unsigned long)u.full_drops, (unsigned long)u.stall_drops,
            (unsigned long)u.underruns);
    }
}

/* --------------------------------------------------------------- power */

static const char *battery_fed(void)
{
    int p = charger_power();

    return p == CHARGER_ON_DC ? "DC in" : p == CHARGER_ON_USB ? "USB in" : "on the battery";
}

/* once, at the charger's second reading: the battery as the radio comes
 * on, to set against "switching off"'s line in the log before it: what
 * the battery lost while the radio was off (#243) */
static void battery_start_note(void)
{
    static int said;

    if (said || !charger.ok || charger.polls < 2 || (radio_vd_mv < 0 && charger.polls < 10))
        return;
    said = 1;
    /* two readings: the charger's (64 mV steps) and AN7's (about 9 mV) */
    log_write(LOG_INFO, "power", "battery at the start: %d mV (AN7 %d mV), %d %%, %s", charger.vbat_mv,
              radio_vd_mv, charger_percent(), battery_fed());
}

void app_switch_off(void)
{
    tx_leave_for_good();                /* the transmitter off first, and no key-up in the seconds this takes */
    gps_off_wait(6000);                 /* the GNSS receiver stopped and saved, as stock */
    bt_off_wait(2500);                  /* the BT module told and off first, as stock */
    hotspot_off_wait(1000);             /* the reflector told: unlinked (if the hotspot ran) */
    wifi_off_wait(3000);                /* the Wi-Fi module stopped (sl_Stop), as stock */
    upd_run_off_wait(15000);            /* an online update's card write: its file whole (upd_run.h) */
    vTaskSuspendAll();                  /* nobody else draws or touches USB now */
    radio_tx_force_off(0);              /* and nobody watches the transmitter any more: before the card's work */
    charger_switch_off();               /* the CHARGE LED off; charge_off_run lights it again if it charges */
    watchdog_stop();                    /* the remote task stops too; POWER may stay held */
    if (nwp_off_now())                  /* the Wi-Fi task did not get to it in its 3 s: off all the same (#243) */
        LOGW("the Wi-Fi module was still running: switched off now");
    if (!remote_busy() && !upd_working()) {     /* not with the card mid-write */
        settings_save();
        wifi_file_poll();               /* a Wi-Fi change not yet on the card */
        memory_flush();                 /* a memory channel just written */
        mpad_flush();                   /* ... or a memo */
        dtmf_flush();                   /* ... or a DTMF channel */
        rec_flush();                    /* a recording: ended and kept */
        pic_flush();                    /* a D-STAR capture: the same */
        track_card_flush();             /* the GPS track: written, its file closed */
        upd_run_leaving();              /* a version on trial ended as it should (upd_run.h) */
        log_write(LOG_INFO, "power", "switching off: battery %d mV (AN7 %d mV), %d %%, %s", charger.vbat_mv,
                  radio_vd_mv, charger_percent(), battery_fed());
        log_card_save_all(2000);        /* the log's last lines (log_card.h) */
    }
    for (int i = 0; i < LCD_W * LCD_H; i++)
        FB[i] = 0;
    usb_stop();
    charge_off_run();                   /* off; with USB or DC in, the battery and its LED looked after */
}

/* "boot", "restart" (remote task): the Wi-Fi module stopped, left
 * powered for the next program (wifi.c, stop); a network client hears
 * what was said until then */
void app_leaving(void)
{
    cp_tune_close();                    /* no code plug pick in the seconds this takes */
    settings_save();
    hotspot_off_wait(1000);             /* the reflector told: unlinked */
    watchdog_feed();                    /* rtos/remote_task.c leaving(): after each step */
    wifi_leave_wait(3000);
    watchdog_feed();
    wifi_file_poll();
    memory_flush();
    mpad_flush();
    dtmf_flush();
    rec_flush();
    pic_flush();
    track_card_flush();
    upd_run_leaving();                  /* a version on trial ended as it should (upd_run.h) */
    watchdog_feed();
    log_card_save_all(2000);            /* the log's last lines (log_card.h) */
}

/* While it transmits, the gui task shares the time with the tasks that make
 * what goes out (dsp, voc) and watch over it (radio_poll), instead of
 * holding them up: a page drawn for 0.1 s and more cut a hole into a DV
 * transmission. From the power task, above it: also in the middle of a page. */
static TaskHandle_t gui_handle;

static void gui_share(void)
{
    static int shared;
    int want = radio_tx.on;             /* once keyed: tx_on waits for this task to tell the sub-CPU */

    if (want != shared && gui_handle) {
        shared = want;
        vTaskPrioritySet(gui_handle, want ? 1 : 2);
    }
}

static void power_task(void *arg)
{
    TickType_t held = 0;

    /* runs shackbox-modes' code (built hard-float: VFP, NEON), the track log's end on switching off; without
       this its VFP registers are not saved on a switch (tools/test_task_fp.py) */
    portTASK_USES_FLOATING_POINT();
    while (power_key())                 /* still held from the press that woke us */
        vTaskDelay(pdMS_TO_TICKS(20));
    for (;;) {
        gui_share();
        vTaskDelay(1);                  /* 1 ms: the encoders' every step */
        dials_sample();
        scope_arm();                    /* above the gui task: the DSP's stream goes on */
        if (!power_key())
            held = 0;
        else if (!held)
            held = xTaskGetTickCount();
        else if (xTaskGetTickCount() - held >= pdMS_TO_TICKS(1000))
            app_switch_off();
        if (apo_off)                    /* SET > Function > Auto Power OFF: as the key */
            app_switch_off();
        if (batt_off)                   /* the battery nearly empty (batt_low.h): the same */
            app_switch_off();
    }
}

/* ----------------------------------------------------------------- dsp */

/* settings_update's: the receiver as the dials left it */
static int put_dials(struct settings *s, void *arg)
{
    (void)arg;
    if (tx_guard_cp_vfo() && !hotspot_tuned())
        radio_ui_remember(s);           /* the station, its mode, its band key: the VFO's */
    s->af = radio.volume;
    s->bt_af = (uint8_t)radio.bt_volume;
    s->rf = radio.rf_gain;
    s->sql = radio.sql;
    s->scope_khz = (uint16_t)radio.scope_khz;
    s->scope_fix = (uint8_t)radio.scope_fix;
    s->rx_saved = 1;
    duplex_store_dir(s);                /* with the frequency: after REV each is wrong without the other */
    return 1;
}

/* the DSP's words while a page is drawn and the dsp task waits: 340 ms,
 * over twice the longest wait seen on the radio, 147 ms (scope_rx.h) */
static uint32_t stream_ring[32768] __attribute__((aligned(32)));

/* After the screen is up: the whole DSP start-up, its steps shown by the
 * gui task; then the receiver, tuned to 102.1 MHz (a station that
 * comes in on the user's radio), and from then on whatever
 * the dials and "fm" ask for. Busy-waits, so at the remote task's priority
 * (time-sliced, the watchdog keeps being fed). */
static void dsp_task(void *arg)
{
    const struct dsp_image *fpga, *prog;
    int started;

    /* its loop runs gen_tx_poll: the AUDIO modes' start and samples and
       every mode's stop, shackbox-modes' code, built hard-float (VFP,
       NEON); without this its registers are not saved on a switch
       (tools/test_tx_fp.py) */
    portTASK_USES_FLOATING_POINT();
    bt_init();                         /* Bluetooth: its task, at the same time as */
    bt_start();                         /* the DSP's start (it needs nothing of it) */
    gps_init();                         /* the GNSS receiver: the same */
    wifi_init();                        /* Wi-Fi: as WIFI.TXT says, once the card is read */
    dsp_files_wait(5000, &fpga, &prog);  /* FPGA.BIN, DSPPROG.BIN if on the card */
    {
        struct settings s;              /* the card is read: GPS on or off as left */

        settings_get(&s);
        gps_set_on(!s.gps_off);
        if (s.ref_trim)                 /* the reference's calibrated trim, before */
            radio_ref_trim(s.ref_trim - 1);  /* radio_init() starts its PWM with it */

    }
    radio_tx_check = menu_ui_tx_missing;        /* who we are (SET > DV My Station) */
    radio_dmr_cc = dvf_dmr_codes;               /* a code plug channel's COLOR CODE FREE */
    radio_tx_cc = cp_tune_sends_cc;             /* ... and the color code that sends */
    radio_tx_dv = cp_tune_sends;                /* what a DV key-up sends, for a code plug channel's */
    {
        const char *note;

        started = fpga_start(fpga_choice_now, fpga, prog, 0, &note) == DSP_OK;  /* SET > Function > FPGA's design,
                                                                                   else stock's (fpga_start.h) */
        if (note)
            fpga_start_note = note;     /* the gui task shows it */
    }
    if (!started) {
        eebackup_hold = 0;              /* no radio: the EEPROM backup may start */
        LOGE("the DSP did not start: the debugging screen shows why");
        ui_request = UI_REQ_DEBUG;      /* its red lines, not a radio screen that looks frozen */
    }
    if (started) {
        struct settings s;

        /* where the radio was left (SETTINGS.BIN; the card was read
         * before dsp_files_wait returned), else the stock AF gain */
        settings_get(&s);
        radio_init();
        radio_volume(s.rx_saved ? s.af : 0x36);
        radio_bt_volume(s.bt_af);       /* the headset's (stock's 0x33 if none saved) */
        radio_mic_gain = s.multi_saved ? s.mic_gain : 50;
        radio_comp_level = s.multi_saved ? s.comp : 5;
        radio_comp_on = s.comp_on == 1;         /* OFF unless turned on in FUNCTION */
        /* FM's tone squelch (drivers/tone_sql.h, settings 888..892): each
         * byte checked, OFF / 88.5 Hz / 023 N unless saved */
        tone_cfg_load(&radio_tone, s.tone_mode, s.tone_ctcss, s.tone_dcs, s.tone_dcs_inv);
        radio_key.wpm = cw_key_wpm_start(s.multi_saved, s.key_wpm);   /* 0 or out of range: 20 */
        radio_key.pitch = s.multi_saved ? s.cw_pitch : 600;
        /* each in its range, else radio_key's default: a file saved by an
         * older program can hold keyer_saved (then its padding) and not
         * the rest [HW: ratio, rise, side tone, delay all 0] */
        if (s.keyer_saved) {
            radio_key.type = s.key_type <= 2 ? s.key_type : 0;
            radio_key.reverse = s.key_reverse & 1;
            radio_key.iambic_a = s.key_iambic_a & 1;
            if (s.key_ratio >= 28 && s.key_ratio <= 45)
                radio_key.ratio10 = s.key_ratio;
            if (s.key_rise >= 2 && s.key_rise <= 8)
                radio_key.rise_ms = s.key_rise;
            if (s.key_side <= 100 && (s.key_side || s.key_ratio))
                radio_key.side = s.key_side;    /* 0 a choice only with the rest there */
            radio_key.bkin = s.key_bkin & 1;
            if (s.key_delay >= 20 && s.key_delay <= 130)
                radio_key.delay10 = s.key_delay;
        }
        /* VOX (#118, drivers/vox.h): OFF, whatever the file says (ON is
         * never saved); VOX GAIN, ANTI VOX and VOX DELAY from bytes
         * 896..898, each its default when 0 or out of range */
        vox_init();
        vox_set_gain(vox_gain_of(s.vox_gain));
        vox_set_anti(vox_anti_of(s.vox_anti));
        vox_set_delay(vox_delay_of(s.vox_delay));
        radio_tx_power = s.multi_saved ? s.rf_power : 100;  /* RF POWER as the MULTI popup shows it */
        if (s.rx_saved) {
            radio.rf_gain = s.rf;       /* goes out with radio_set() */
            radio_sql(s.sql);
        }
        {
            struct handover h;
            uint32_t hz = radio_ui_start_hz();
            int mode = radio_ui_start_mode();

            /* back from an app: the frequency and mode left (the settings
               have them too, unless their save failed); a code plug channel
               is picked again from the VFO (cp_tune.h) */
            if (apps_back(&h) && !cp_tune_homing() && radio_can_tune(h.hz) && h.mode && radio_mode_ok(h.mode - 1, h.hz)) {
                hz = h.hz;
                mode = h.mode - 1;
            }
            voice_radio_keep(&s);       /* each mode's AGC and filter as saved (SET > Voice Modes) */
            radio_set(hz, mode);
            voice_radio_funcs(&s);      /* NB, NR, notch as left */
            if (radio.hz >= 25000000) { /* the V/UHF LO in use: its lock line, once it had time */
                vTaskDelay(pdMS_TO_TICKS(300));
                LOGI("V/UHF LO at the start: UNLK (P0_4) %s, %lu Hz, sub-CPU radio inits asked %u",
                     radio_pll_unlk() ? "high" : "low", (unsigned long)radio.hz,
                     sublink_stats()->radio_inits);
            }
        }
        scope_ring(stream_ring, sizeof stream_ring / sizeof stream_ring[0]);
        scope_start();
        /* the span left, else stock's in WFM: +-25 kHz */
        radio_scope_span(s.scope_khz ? s.scope_khz : 50);
        radio_scope_fix(s.scope_fix);
        eebackup_hold = 0;              /* the radio is up: the EEPROM backup may start */
        for (;;) {
            for (int k = 0; k < 5; k++) {      /* the paddle every 2 ms */
                vTaskDelay(pdMS_TO_TICKS(2));
                radio_key_poll();
                morse_play_tick();  /* MENU > CW > MORSE: the paddle and touch keys sampled */
            }
            radio_poll();
            upd_run_alive(UPD_ALIVE_RADIO);
            if (radio_ptt_held())
                morse_play_cut();       /* the start-up greeting (startup_cw.h) ends at the PTT */
            voice_radio_poll();         /* SET > Voice Modes: its requests, the AGC / filters / NB kept */
            scope_poll();
            play_poll();                /* experiment: DCR_PLAY (play_tx.c) */
            call_rx_poll(xTaskGetTickCount() * portTICK_PERIOD_MS);
            /* what the dials did, into the settings: saved a few seconds
             * after the last change (settings_poll) */
            settings_get(&s);
            replay_poll(s.replay_len);  /* instant replay: its store as set, its playback fed */
            pskrep_poll(xTaskGetTickCount() * portTICK_PERIOD_MS, &s);     /* PSKReporter's spots, once a second (pskrep.h) */
            morse_play_poll();          /* MENU > CW > MORSE: its side tone fed (speaker only) */
            vmem_poll();                /* voice memories: recorded, played (while the page is open) */
            gen_tx_poll();              /* the shared transmit path (gen_tx.h): moved on, fed, ended */
            sweep_poll();               /* the antenna sweep (sweep_tx.h): a step on, or its end */
            tuner_run_poll();           /* the TUNE key's carrier (tuner_run.h) */
            dv_send_poll(xTaskGetTickCount() * portTICK_PERIOD_MS);    /* D-STAR's memory send, auto reply */
            vmem_send_dv_feed();        /* the memory sent in D-STAR (vmem_send.h) */
            /* a code plug channel's frequency is not the VFO's (cp_tune.h),
             * nor where the hotspot's RF MODE AUTO has the radio (hs_tune.h) */
            if (radio.hz && ((tx_guard_cp_vfo() && !hotspot_tuned() && (s.hz != radio.hz || s.mode != radio.mode + 1)) || s.af != radio.volume ||
                             s.bt_af != radio.bt_volume || s.rf != radio.rf_gain || s.sql != radio.sql ||
                             s.scope_khz != radio.scope_khz || s.scope_fix != radio.scope_fix ||
                             s.dup_dir != duplex_dir_saved() || !s.rx_saved))
                settings_update(put_dials, 0);  /* these only: @s is older than what a page (or a code
                                                   plug pick) may have saved since */
        }
    }
    for (;;)                            /* vTaskDelete is not built in */
        vTaskDelay(portMAX_DELAY);
}

/* ---------------------------------------------------------------- main */

/* the remote task, once the card is open: what the other tasks want of it */
static void card_ready(void)
{
    struct settings s;
    int restarting;

    ontime_arrive(ONTIME_TO_SHACKBOX);  /* a PC's time, back from a card app (ontime.h) */
    settings_get(&s);                   /* SET > Bluetooth Set, as saved (bt_ui.c) */
    memcpy(bt_prefer, s.bt_addr, sizeof bt_prefer);
    radio_audio_out = s.bt_out <= 3 ? s.bt_out : 0;
    if (s.bt_off)
        bt_stop();
    display_load(s.lcd_light, s.saver_min);     /* SET > Display (display_ui.c) */
    radio_ssb_hpf = passband_hpf_hz(s.ssb_hpf);     /* SET > Tone Control/TBW (tone_ui.c) */
    radio_ssb_lpf = passband_lpf_hz(s.ssb_lpf);
    {
        struct tx_eq eq;                /* SET > Tone Control/TBW > TX EQ */

        tx_eq_get(&s, &eq);
        tx_eq_use(&eq);
        tx_cessb_on = s.tx_cessb == 1;
    }
    radio_rx_soft = s.rx_soft & (PASSBAND_SOFT_SSB | PASSBAND_SOFT_CW);    /* SET > Function */
    for (int m = 0; m < FILP_MODES; m++)        /* the FILTER popup's presets: not valid, stock */
        for (int f = 0; f < 3; f++)
            radio_fil_preset[m][f] = filp_slot_ok(m, s.fil_preset[m][f]) ? s.fil_preset[m][f] : 0;
    for (int m = 0; m < FILP_MODES; m++)        /* PBT, as left; not valid: none */
        radio_pbt[m] = radio_pbt_ok(m) && passband_shift_ok(s.pbt[m] * PASSBAND_SHIFT_STEP)
                           ? s.pbt[m] * PASSBAND_SHIFT_STEP : 0;
    radio_want_passband = 1;
    apo_load(s.apo_min);
    tx_guard_set_tot(tx_guard_tot_of(s.tx_tot_min));     /* SET > Function > Time-Out Timer (tx_guard.h) */                /* SET > Function > Auto Power OFF (apo.h) */
    tx_guard_load_region(s.tx_region);  /* "tx region": the operator's band plan, if chosen (tx_guard.h) */
    tx_enable_load(&s);                 /* SET > Function > Transmit: OFF until tx_enable_remember below; Max TX
                                           Power: 100 % unless saved */
    duplex_load(&s);                    /* FM/DV duplex: DUP-/DUP+, Auto Repeater, the offsets (duplex.h);
                                           after the region (Auto's default is the US band plan's) */
    radio_ui_vfo_load(&s);              /* the other VFO (vfo_ab.h) */
    xvert_run_load(&s);                 /* a transverter was on: its page says so (xvert_run.h) */
    txfreq_load(&s);                    /* dTX and SPLIT, OFF unless saved (txfreq.h) */
    mod_in_load(s.mod_in);              /* SET > Function > MOD Input: MIC unless saved (mod_in.h) */
    cp_tune_load(&s, apps_back_moved());        /* the code plug channel the radio was on: nothing keys until it is
                                           picked again, or known gone (cp_tune.h) */
    tx_guard_set_630m(s.m630_on == TXG_630M_SAVED_ON);      /* SET > Function > 630 m Transmit, OFF unless saved */
    tx_guard_set_class(s.us_class);     /* SET > Function > US License Class: only narrows */
    tx_guard_set_4m(s.m4_on);           /* SET > Function > 4 m Transmit, OFF unless saved for the plan in force */
    tx_guard_set_bcl(tx_guard_bcl_of(s.bcl_on));    /* SET > Function > Busy Lockout, OFF unless saved */
#ifdef SBX_RX800
    rx800_load(s.rx800_on);             /* SET > Function > 800 MHz RX: OFF unless saved (rx800.h) */
#endif
    dvmode_ui_load(&s);                 /* SET > DV Modes: the receive filters (dvmode_ui.h) */
    civ_usb_load(&s);                   /* SET > Function > CI-V USB, before usb_init() (civ_usb.h) */
    usb_audio_load(&s);                 /* SET > Function > USB Audio, before usb_init() (usb_audio.h) */
    /* first: the dsp task waits for it. FPGATEST.BIN only when SET >
     * Function > FPGA says so (settings_load ran before this: remote_task.c) */
    fpga_choice_now = fpga_choice_decode(s.fpga_choice);
    dsp_files_load(fpga_choice_try(fpga_choice_now, 1));
    card_boot_check();                  /* a fake-capacity card named, before anything writes it; reads only (card_boot.h) */
    sdp_start();                        /* \SHACKBOX and its folders, where missing (sd_paths.h) */
    restarting = upd_run_start();       /* a cut online update mended (and a restart) before anything else
                                           writes the card (upd_run.h); nothing taken when none */
    if (!restarting) {
        /* Transmit as the operator left it, last: after all that holds a
           key-up, and after the update's start work, which refuses to put
           an old version back while Transmit is ON (upd_run.c). The
           settings again: the menu may have changed them meanwhile */
        settings_get(&s);
        tx_enable_remember(&s);
        if (tx_guard_enabled())
            LOGW("Transmit ON, as the operator left it (SET > Function)");
    }
    ui_meter_hold = s.meter_hold_off != 1;      /* SET > Display > Meter Peak Hold (meter.h) */
    sdp_move();                         /* \IC-705's MEMORY.CSV and the like, once, into \SHACKBOX\CONFIG */
    splash_load();                      /* SPLASH.BMP: the gui task shows it (splash.h) */
    {
        int rebuild = lang_card_load_if(lang_card_chosen(s.lang_card));    /* LANG.TXT if chosen (lang_card.h) */
        uint32_t fonts_dir = 0, icons_dir = 0;

        rebuild |= theme_card_start(&s);    /* SET > Display > Theme (theme_card.h) */
        sdp_new_dir(SDP_FONTS, &fonts_dir); /* a UI font pack, icon packs (card_packs.h): after the */
        sdp_new_dir(SDP_ICONS, &icons_dir); /* language font, which wins; a damaged pack is ignored */
        card_packs_start(&s, fonts_dir, icons_dir);
        ui_cmd_started(rebuild);        /* then LAYOUT.JSN; the screen built again if either changed it */
    }
    menu_card_start();                  /* MENU.TXT, the operator's own MENU (menu_card.h) */
    call_log_load();
    wifi_file_load();
    memory_load();
    mpad_load();
    dtmf_load();                        /* MENU > TOOLS > DTMF (dtmf.h) */
}

/* the remote task's turn, as the card's owner: ID lookups, the RX HISTORY */
static void card_poll(void)
{
    log_card_poll(xTaskGetTickCount() * portTICK_PERIOD_MS);   /* the log to the card (log_card.h) */
    ids_make_poll();                    /* DV GW > SETUP > LINKS > IDs: IDS.BIN from USER.CSV, when asked (ids_make.h) */
    ids_poll();
    stn_card_poll();                    /* the station look-up every page asks (stn_card.h) */
    lookup_net_poll();                  /* the station page's LOOK UP, when asked (lookup_net.h; OFF by default) */
    heard_run_poll(xTaskGetTickCount() * portTICK_PERIOD_MS);  /* SET > Function > Heard Map (heard_run.h; OFF by default) */
    cp_card_poll();                     /* CODEPLUG.BIN: a new one opened and checked, a part a turn (cp_card.h) */
    cp_call_poll();                     /* the callers asked of the code plug (cp_call.h) */
    cp_list_poll();                     /* MENU > DV > CODE PLUG: its lists, when asked (cp_list.h) */
    cp_tune_open();                     /* still here: no other program started (cp_tune.h) */
    hs_card_poll();                     /* the hotspot map's STATIONS.CSV and LOOKUP.CSV, when asked (hs_card.h) */
    dvdir_card_poll();                  /* DV GW SETUP's LIST: DVDIR.BIN while the page is open (dvdir_card.h) */
    call_log_poll();
    wifi_file_poll();
    memory_poll();
    chirp_file_poll();                  /* MENU > RADIO > MEMORY: CHIRP.CSV IMPORT and EXPORT, when asked */
    theme_card_poll();                  /* SET > Display > Theme: the card's themes, when asked */
    menu_card_poll();                   /* MENU's EDIT: the menu written, when asked */
    scanner_file_poll(xTaskGetTickCount() * portTICK_PERIOD_MS);   /* SCAN > SCANNER: its list and log (nothing until opened) */
    mpad_poll();
    rpt_file_poll();                    /* MENU > DV > DV MEMORY: RPT.CSV, when asked */
    rptdir_file_poll();                 /* MENU > DV > RPT DIR: REPEATER.CSV, when asked */
    card_lists_poll();                  /* the LISTS page: what lists are on the card, when asked */
    rptlist_poll();                     /* MEMORY > SAVE TO REPEATERS: a line into it */
    vmem_card_poll();                   /* MENU > RADIO > VOICE MEM: its files, when asked */
    kmem_file_poll();                   /* MENU > CW > CW MEM: KEYER.TXT, when asked */
    cfg_file_poll();                    /* a page's \SHACKBOX\CONFIG file (PRESETS.TXT ...), when asked */
    capture_poll();                     /* SET > Function > Screen Capture: the screen to the card, when asked (capture.h) */
    bug_card_poll();                    /* the bug report, when asked (bug_card.h) */
    dsp_files_poll();                   /* SET > Function > FPGA: FPGATEST.BIN looked for again, when asked */
    dtmf_poll();
    sdcard_poll();                      /* SET > SD Card's jobs */
    rec_poll();                         /* MENU > RADIO > RECORD: the recording to the card */
    pic_poll();                         /* MENU > DV > PICTURE: D-STAR calls with data to the card */
    bbs_card_poll();                    /* MENU > PACKET > BBS: its mail (nothing until opened) */
    emg_card_poll();                    /* MENU > FIELD > EMERGENCY: its files, the net log (nothing until opened) */
    track_card_poll(xTaskGetTickCount() * portTICK_PERIOD_MS); /* SET > Function > GPS Logger: the track (nothing while OFF) */
    home_card_poll();                   /* MENU > TOOLS > HOME: HOME.CSV (nothing until opened) */
    dmm_poll();                         /* MENU > TOOLS > DMM: the bridge, its log (nothing until opened) */
    world_file_poll();                  /* MENU > MAPS > CLOCK: WORLD.MAP while the page is open */
    aprs_map_card_poll();               /* APRS radar's street map: \SHACKBOX\MAPS while the overlay is on (aprs_map_card.h) */
    hc_card_poll(world_feed_now());     /* the HamClock web page: WORLD.MAP while browsers ask, SWPC files (hc_card.h) */
    pota_card_poll();                   /* MENU > FIELD > POTA: contacts, spots, the queue */
    civ_usb_poll();                     /* the CI-V port, when ON (civ_usb.h) */
    usb_audio_poll();                   /* USB audio: the feed while the PC streams (usb_audio.h) */
    contest_card_poll();                /* MENU > FIELD > CONTEST: the log read, appended, exported */
    qso_log_poll();                     /* the one whole-radio logbook: BOOK\LOG.ADI appended, the read side (qso_log.h) */
    qso_ntp_poll();                     /* network time for the logbook, when on (qso_ntp.h; off by default) */
    needed_card_poll();                 /* the needed flags' store: BOOK\NEEDED.BIN loaded/rebuilt (needed_card.h) */
    apps_card_poll();                   /* MENU > TOOLS > APPS: the list, START (nothing until opened) */
    eebackup_poll();                    /* the EEPROMs to \IC-705, once the radio is up (eebackup.h) */
    upd_run_poll();                     /* SET > Online Update's CHECK, DOWNLOAD, INSTALL, GO BACK (upd_run.h) */
    upd_run_confirm_tick();             /* H1: keep a core install once its trial has run cleanly a while */
}


int main(void)
{
    ticks_start();
    log_init(0);                        /* first: BOOT.BIN's log goes on */
    LOGI("%s", APP_NAME);
    heap_start();                       /* before anything is allocated (rtos/heap.c) */
    {   /* why it started, in words (start_why.h): read only, nothing cleared */
        char why[256];

        start_why_text_at(why, sizeof why, power_wake_factor(), power_wake_sources(), wdt_flags(),
                          power_rails_are_on());
        LOGI("%s", why);
    }
    apps_back_take();                   /* back from an app (apps.h): where we were, taken once */
    battery_est_init();                 /* the pack time-left estimator (battery_est.h), fed by gui_task */
    power_init();
    /* the radio's rails before anything that needs them, as stock (power.h):
     * the DSP's start reads the image flash on them, and lcd_on() comes
     * only once the start screen is read (splash.h) */
    LOGI("%s", power_rails_on() ? "radio rails (PWRS) on now: they were off (a cold start)"
                          : "radio rails (PWRS) already on (left on by BOOT.BIN or the run before)");
    power_led(1);
    irq_init();

    radio_region_begin();               /* first: no keying until the region is known (radio_region.h) */
    input_start();                      /* before the tasks: it reads the EEPROM */
    eebackup_hold = 1;                  /* no EEPROM backup until the radio has started */
    xTaskCreate(gui_task, "gui", 8192, 0, 2, &gui_handle);
    xTaskCreate(power_task, "power", 1280, 0, 3, 0);    /* 2008 bytes deep of 5120: switching off saves (tools/stack_depth.py) */
    xTaskCreate(dsp_task, "dsp", 2048, 0, 1, 0);       /* 5284 bytes deep at a D-STAR key-up (tools/stack_depth.py, Makefile DSP_VIA) */
    pic_init();                         /* D-STAR calls with data kept (pic.c), before the radio runs */
    dv_send_init();                     /* its bench switches, before the voc task and the pages (dv_send.h) */
    voc_start();                        /* the vocoders' task (voc_cmd.c) */
    refcal_init();                      /* the reference's calibration (refcal.c) */
    ft8_rx_init();                      /* FT8 receive, idle until its page asks (ft8_rx.c) */
    remote_task_extend(ui_commands, ui_n_commands, card_ready);
    remote_task_poll(card_poll);
    remote_add_link(&netcon_link);      /* the command line on the network too */
    for (int i = 0; i < WEB_BROWSERS; i++)
        remote_add_link(&web_links[i]); /* and on the web page */
    web_set_input(ui_remote_input);
    scope_audio_sample = audio_sample;  /* the receive audio: the web page, FT8, APRS */
    scope_audio_right = audio_right;    /* WFM stereo's right channel (upstream's 17 word) */
    scope_probe_sample = probe_sample;  /* the DSP's probe: the microphone, the PC's level */
    rds_start();                        /* WFM's RDS (modes/rds.c) */
    scope_rds_sample = rds_sample;
    remote_task_start(APP_NAME, info);
    vTaskStartScheduler();
    vAssertCalled(__FILE__, __LINE__);
    return 0;
}
