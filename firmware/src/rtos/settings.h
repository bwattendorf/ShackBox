/* A program's own settings, in \IC-705\SETTINGS.BIN and SETTINGS.BAK on the
 * card (settings.c, docs/card.md) */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdint.h>
#include "sd_paths.h"

/* A new field goes at the end, with its default in settings.c */
struct settings {
    uint32_t starts;                    /* times the program started with the card */
    /* the lvgl program's receiver, as it was left */
    uint32_t hz;                        /* the station; 0: none saved */
    uint8_t af, rf, sql;                /* AF gain, RF gain, squelch, 0..255 */
    uint8_t rx_saved;                   /* 1: af, rf and sql hold values */
    uint16_t scope_khz;                 /* the band scope's span, kHz across; 0: none saved */
    uint8_t mode;                       /* the mode with hz: RADIO_* + 1; 0: none saved (WFM) */
    uint8_t band_mode[15];              /* each band key's last mode, RADIO_* + 1; 0 none */
    uint32_t band_hz[15];               /* ... and frequency; 0: the key's default */
    uint8_t scope_fix;                  /* the band scope: 0 CENTER, 1 FIX */
    uint8_t ts_off;                     /* 1: TS off (10 Hz steps); 0: on, as at first */
    uint8_t ts[8];                      /* each mode's TS (RADIO_*): the step's index + 1; 0 default */
    /* the MULTI popup's settings, kept for when transmit is done */
    uint8_t multi_saved;                /* 1: the values below hold values; 0: the defaults */
    uint8_t rf_power, mic_gain;         /* % */
    uint8_t comp;                       /* COMP level 0..10 */
    uint8_t monitor;                    /* % */
    uint8_t key_wpm;                    /* KEY SPEED 6..48 */
    uint8_t tpf;                        /* RTTY TPF: 1 on */
    uint16_t cw_pitch;                  /* Hz, 300..900 */
    /* the digital voice modes */
    uint8_t call_show;                  /* who is calling: app/call_ui.h CALL_SHOW_*, 0 OFF */
    /* the padding at the end of the layout before bt_af (bytes 113..115):
     * files saved then hold whatever it had, so it is not used */
    uint8_t old_padding[3];
    /* the Bluetooth headset's own AF gain, 0..255 (radio_bt_volume) */
    uint8_t bt_af;
    /* bytes 117..119 were the struct's padding after bt_af: files saved
     * then hold whatever it had there, so they are not used */
    uint8_t old_padding2[3];
    uint8_t gps_off;                    /* 1: the GNSS receiver switched off (GPS page) */
    int8_t utc_offset_q;                /* the clock's offset from UTC, quarter hours (-56..56; SET > Time Set) */
    /* bytes 122..123 were padding: files saved then hold whatever it had */
    uint8_t old_padding3[2];
    /* the reference oscillator's trim (radio_ref_trim) + 1, as the
     * calibration against a time station left it (SET > Function > REF
     * Adjust); 0: none saved, the default */
    uint16_t ref_trim;
    /* bytes 126..127 are padding again: a field added later starts at 128 */
    uint8_t scope_expd;                 /* the scope enlarged (EXPD); 0: normal */
    uint8_t scope_view;                 /* ui_scope_show: 0 both, 1 spectrum, 2 waterfall, 3 3D */
    uint8_t charge_off;                 /* 1: no charging while on (charger.c); 0 as stock's default */
    /* byte 131 was the padding after charge_off: files saved then hold
     * whatever it had, so it is not used */
    uint8_t old_padding4;
    /* the band scope's scale (ui/scope_scale.h): REF in dB (-20..20), and
     * the grid's dB a row; 0: 10, the DSP's own 60 dB */
    int8_t scope_ref;
    uint8_t scope_db_row;
    uint8_t scan_hold;                  /* SCAN: 1 ends on a signal; 0 goes on after it (scan.h) */
    char ft8_call[12];                  /* FT8: our call (app/ft8_tx.h), "" none */
    char ft8_grid[6];                   /* ... our grid, 4 characters, when the GPS has no fix */
    uint8_t bt_off;                     /* SET > Bluetooth Set: 1 the module off (app/bt_ui.h) */
    uint8_t bt_out;                     /* ... AF output, radio_audio_out: 0 auto, 1 speaker, 2 headset, 3 both */
    uint8_t bt_addr[6];                 /* ... the headset to connect (bt_prefer), all 0 the first */
    uint8_t lcd_light;                  /* SET > Display: the backlight, 0 AUTO, else % + 1 (app/display.h) */
    uint8_t saver_min;                  /* ... the screen saver, minutes: 0 OFF, 15, 30, 60 */
    uint8_t ssb_hpf;                    /* SET > Tone Control/TBW: SSB RX HPF, Hz / 100, 0 OFF (drivers/passband.h) */
    uint8_t ssb_lpf;                    /* ... SSB RX LPF, Hz / 100, 0 OFF */
    uint8_t dial_fast_off;              /* SET > Function > MAIN Dial Auto TS: 1 OFF; 0 ON, as at first */
    uint8_t apo_min;                    /* ... Auto Power OFF, minutes: 0 OFF, 30, 60, 90, 120 (app/apo.h) */
    /* bytes 165..167 were the struct's padding after apo_min: files saved
     * then hold whatever it had there, so they are not used */
    uint8_t old_padding5[3];
    /* SET > DV Modes: the receive filters (modes/dv_filter.h); 0 each,
     * the default, lets every call through, as before there were filters */
    uint32_t dv_dmr_tg;                 /* DMR: group calls to this talk group only; 0 any */
    uint16_t dv_p25_nac;                /* P25: the NAC + 1; 0 any */
    uint8_t dv_dmr_cc;                  /* DMR: the colour code + 1; 0 any */
    uint8_t dv_dmr_ts;                  /* DMR: the timeslot, 1 or 2; 0 both */
    uint8_t dv_ysf_dgid;                /* YSF: the DG-ID, 1..99; 0 all */
    uint8_t dv_nxdn_ran;                /* NXDN: the RAN, 1..63; 0 any */
    uint8_t dv_m17_can;                 /* M17: the CAN + 1; 0 any */
    /* byte 179 is padding: files saved from now hold whatever it has, so a
     * field added later starts at 180 */
    uint8_t pad179;                     /* byte 179: see above */
    /* MENU > CS: D-STAR's call signs (app/dv_cs.h), each as the radio
     * header holds it, space padded, no NUL at the end; byte 0 a NUL: not
     * set (all 0, the default). Only kept: nothing transmits with them yet */
    char dv_ur[8];                      /* UR; not set: CQCQCQ */
    char dv_r1[8];                      /* R1, the access repeater + module; not set: DIRECT */
    char dv_r2[8];                      /* R2, its gateway (G); not set: DIRECT, or blank with R1 */
    char dv_my[8];                      /* MY; not set: ft8_call when it fits in 8 */
    char dv_note[4];                    /* MY's note (MY2) */
    /* SET > DV Set, DV Repeater Monitor Set; MENU > DV A-RPLY, DTMF (app/dv_set.h, app/dtmf.h) */
    uint8_t dv_dsql;                    /* digital squelch: DV_DSQL_* (0 OFF) */
    uint8_t dv_rx_latest;               /* RX HISTORY: 1 only a caller's latest call kept; 0 all */
    uint8_t dv_rpt_shift;               /* DV Repeater Monitor: the input's shift, dv_rpt_shifts[] index */
    uint8_t dv_reply;                   /* Auto Reply: DV_REPLY_* (0 OFF); kept, nothing is sent */
    uint8_t dtmf_speed;                 /* DTMF speed: dtmf_speed_ms[] index (0 100 ms); nothing is sent */
    /* MENU > HOTSPOT (app/hotspot.h), receive only. LINK itself is not
     * kept: the link is made only when LINK is pressed */
    char hs_ref[7];                     /* the DExtra reflector, "XRF012"; "" none */
    uint8_t hs_mod;                     /* its module, 'A'..'Z'; 0: 'A' */
    char hs_host[40];                   /* its host, a name or IPv4; "": the reflector's xreflector.net name */
    uint8_t bbs_ssid;                   /* MENU > DIGITAL > BBS: its call's SSID + 1; 0 the default, -1 (app/bbs.h) */
    /* bytes 270..271 were the struct's padding after bbs_ssid: files saved
     * then hold whatever it had there, so they are not used */
    uint8_t old_padding6[2];
    /* the scope's 3D view: 1 the plain look (the levels as the other views
     * have them); 0, the default, the auto look: over each line's noise
     * floor, with the peak trace (ui_scope_set_auto); the AUTO / PEAK chip
     * switches it. Bytes 273..275 are padding: a field added later starts
     * at 276. */
    uint8_t scope3d_plain;
    /* bytes 273..275 were the struct's padding after scope3d_plain: files
     * saved then hold whatever it had there, so they are not used */
    uint8_t old_padding7[3];
    uint8_t tx_tot_min;                 /* SET > Function > Time-Out Timer, minutes 1..30; 0 the default, 3 (tx_guard.h) */
    /* bytes 277..279 were the struct's padding after tx_tot_min: files
     * saved then hold whatever it had there, so they are not used */
    uint8_t old_padding8[3];
    /* SET > My Station (app/menu_ui.c): who we are on the air; empty or 0
     * is not set, and the modes that need it do not transmit. (Upstream
     * has these from byte 132; here they come after our own fields, so the
     * files saved before keep their layout: my_call starts at 280.) */
    char my_call[9];                    /* D-STAR, M17, YSF: up to 8 characters, NUL-ended */
    char my_note[5];                    /* D-STAR's MY2 (the call sign's note): up to 4 */
    /* bytes 294..295 are padding before dmr_id: files saved from now hold
     * whatever it has, so they are not used */
    uint8_t old_padding9[2];
    uint32_t dmr_id;                    /* 1 .. 16776415 */
    uint32_t p25_id;                    /* the P25 unit ID, 1 .. 16777215 */
    uint16_t nxdn_id;                   /* 1 .. 65519 */
    uint8_t rds_off;                    /* 1: no RDS line in WFM (SET > Function); files before it: 0, on */
    /* byte 307 was the struct's padding after rds_off: files saved then
     * hold whatever it had there, so it is not used */
    uint8_t old_padding10;
    /* SET > Display > Start screen: 1 OFF; 0 ON, the default, as files
     * before it read (app/splash.h) */
    uint8_t splash_off;
    /* bytes 309..311: padding, named so files saved from now hold 0 there;
     * a field added later may use them */
    uint8_t pad309[3];
    /* SET > Function > FT8 in Background: 1 ON, FT8 / FT4 decoded with the
     * FT8 page closed (app/ft8_bg.h); 0 OFF, the default, as files before
     * it (312 bytes) read */
    uint8_t ft8_bg;
    /* the transmit band plan's region (drivers/tx_guard.h TXG_REGION_*):
     * 0 the US plan, the default; 1 Japan's ("tx region"). Byte 313 was
     * named padding, 0 in every file that has it, and files before it
     * (312 bytes) read 0: the US plan, as before. A J radio is held to
     * Japan's plan whatever this says. */
    uint8_t tx_region;
    /* SET > Time Set > UTC Offset Mode: 1 Auto (GPS), the time zone and its
     * DST from the GPS position (app/tz_clock.h); anything else Manual,
     * utc_offset_q, the default. Byte 314 was named padding, 0 in every
     * file that has it, and files before it (312 bytes) read 0: Manual, as
     * before. Only the choice is kept: no position or zone. */
    uint8_t utc_auto;
    /* SET > Function > Mode Labels on Scope: 1 ON, the mode detector's
     * guesses labelled on the band scope (app/autoid.h); 0 OFF, the
     * default. Byte 315 was named padding, 0 in every file that has it,
     * and files before it (312 bytes) read 0: OFF. The last free byte of
     * the 316: fields added later go after it (the file grows, and older,
     * shorter files read them as 0). */
    uint8_t scope_labels;
    /* SET > Function > SSB / CW Filter Shape: drivers/passband.h's
     * PASSBAND_SOFT_SSB, PASSBAND_SOFT_CW bits set for SOFT; 0, the
     * default, SHARP, as files before it (316 bytes) read and as the
     * receive filter always was */
    uint8_t rx_soft;
    /* bytes 317..319: padding, named so files saved from now hold 0 there;
     * a field added later may use them */
    uint8_t pad317[3];
    /* the FILTER popup: the width each of FIL1..3 is set to, in LSB, USB,
     * CW, CW-R, RTTY and AM (RADIO_LSB .. RADIO_AM, bytes 320..337): a
     * drivers/filpreset.h preset's index + 1; 0, the default, the stock
     * filter, as files before it (320 bytes) read. Not valid: 0. */
    uint8_t fil_preset[6][3];
    /* PBT: each mode's passband shift in LSB, USB, CW, CW-R, RTTY
     * (RADIO_LSB .. RADIO_RTTY, bytes 338..342), in drivers/passband.h's
     * PASSBAND_SHIFT_STEP (50 Hz), within +-PASSBAND_SHIFT_MAX; 0, the
     * default, none, as files before it (320 bytes) read. Byte 343 (AM,
     * which has no PBT) stays 0. Not valid: 0. */
    int8_t pbt[6];
    /* SET > Function > Transmit (drivers/tx_guard.h, app/tx_enable.h):
     * TXG_ENABLE_ON (1) ON; anything else OFF, the default. Every file
     * saved before it is shorter than 345 bytes, so the byte is not there
     * and reads 0: OFF; so does a reset (no file, the defaults) */
    uint8_t tx_enable;
    /* SET > Function > Max TX Power, percent 1..100; 0 (files before it,
     * a reset) or out of range: 1 %, TX_GUARD_MAX_POWER_DEFAULT */
    uint8_t tx_max_pct;
    /* bytes 346..347: padding, named so files saved from now hold 0 there */
    uint8_t pad346[2];
    /* SET > Function > FPGA, used at the next start (app/fpga_choice.h):
     * FPGA_CHOICE_OURS (1) Open705's test design, FPGATEST.BIN; anything
     * else Stock, the default, as every older file (344, 348 bytes) reads */
    uint8_t fpga_choice;
    /* the chip's own watchdog (drivers/wdt.h): 1 on, kicked by the
     * program's watchdog interrupt; 0 off, the default. Every file saved
     * before it is shorter than 350 bytes, so the byte is not there and
     * reads 0: off; so does a reset. The console's "wdt" */
    uint8_t hw_wdt;
    /* SET > Function > Instant Replay (app/replay.h): the seconds of
     * receive audio kept, 10, 20, 30 or 60; anything else OFF, the default.
     * Byte 350 was named padding, saved as 0; files before it (350 bytes)
     * do not have it: OFF */
    uint8_t replay_len;
    /* byte 351: padding, named so files saved from now hold 0 there */
    uint8_t pad351;
    /* SCAN > SCANNER (app/scanner.h, struct scanner_saved): the groups
     * turned off and the lockouts, put back at the next start only on the
     * list they were made on. scan_lock_sig: the signature of the list
     * scan_lock[] is of (bit i, scan_lock[i / 8] & 1 << i % 8: channel i
     * locked out); scan_group_sig: of the group names scan_groups_off
     * (bit g: group g off) is of; 0 nothing saved. Every file before them
     * is 352 bytes or shorter, so they read 0: the scanner as its file
     * says, as before */
    uint16_t scan_lock_sig;
    uint16_t scan_group_sig;
    uint8_t scan_groups_off;
    uint8_t scan_lock[25];
    /* SET > Function > Emergency Key (app/emg.h EMG_KEY_*): CALL pressed
     * quickly 5 (1) or 4 (2) times opens MENU > DIGITAL > EMERGENCY's
     * confirm screen; anything else OFF, the default. Byte 382 was named
     * padding, saved as 0; files before it (382 bytes or shorter) read 0:
     * OFF */
    uint8_t emg_key;
    /* byte 383: padding, named so files saved from now hold 0 there */
    uint8_t pad383;
    /* SET > Function > CI-V USB (app/civ_usb.h, docs/CIV.md): 1 ON, the
     * CI-V port next to the console on the USB cable; anything else OFF,
     * the default. Every file before it is 384 bytes or shorter, so the
     * byte is not there and reads 0: OFF; so does a reset */
    uint8_t civ_usb;
    /* SET > Function > CI-V Address: 01..DF; 0 (files before it, a reset)
     * or anything else: A4, the IC-705's (app/civ.h civ_addr_of) */
    uint8_t civ_addr;
    /* SET > Function > USB Audio (app/usb_audio.h, docs/USB_AUDIO.md): 1
     * ON, the receive audio to the PC as a USB sound card; anything else
     * OFF, the default. Every file before it is 386 bytes or shorter, so
     * the byte is not there and reads 0: OFF; so does a reset */
    uint8_t usb_audio;
    /* SET > Display > Theme (ui/theme_set.h, docs/THEMES.md): 0 Classic,
     * 1 Night, 2 High contrast, 3 Phosphor, 4 the card's theme named in
     * theme_card; anything else Classic. Byte 387 was named padding, saved
     * as 0; files before it are 387 bytes or shorter or have 0 there, so it
     * reads 0: Classic */
    uint8_t theme;
    /* bytes 388..395: the card theme's name, \SHACKBOX\THEMES\<name>.THM,
     * up to 8 characters (A-Z 0-9 _ -), 0-padded; for theme 4 only. Files
     * before it are shorter: it reads empty */
    char theme_card[8];
    /* SET > Function > GPS Logger (app/track_log.h, docs/TRACK.md): 1 ON,
     * the GPS track kept on the card; anything else OFF, the default.
     * Every file before it is 396 bytes or shorter, so the byte is not
     * there and reads 0: OFF; so does a reset */
    uint8_t track_on;
    /* SET > Function > GPS Log Interval: 0 Auto (a point when the radio
     * moved or turned, a heartbeat while parked), 1..5 every 1, 5, 10, 30
     * or 60 s (TRACK_INTERVALS); anything else Auto */
    uint8_t track_iv;
    /* SET > Function > GPS Log Format: 1 CSV; anything else GPX, the
     * default */
    uint8_t track_fmt;
    /* SET > Function > Web PTT (app/web_ptt.h, docs/WEB_PTT.md): exactly
     * WEB_PTT_ON (1) lets the web page's PTT ask for transmit (still behind
     * Transmit, the console password and the gate); anything else OFF, the
     * default. Byte 399 was named padding, saved as 0; every file before
     * it is 399 bytes or shorter or holds 0 there, so it reads 0: OFF; so
     * does a reset */
    uint8_t web_ptt;
    /* bytes 400..599: kept for the voice modes' settings (SET for SSB, AM,
     * FM, WFM and the digital voice modes, from byte 450; another branch,
     * docs/SETTINGS_VOICE.md) and named so files saved from now hold 0
     * there. Files before them are 400 bytes and read 0: as before */
    uint8_t pad400[200];
    /* bytes 600..687: the data-mode pages' own choices (app/dig_cfg.h,
     * docs/SETTINGS_DIGITAL.md), read and written only through dig_cfg.c.
     * 0 in every field: the page's default, as every older file (400 bytes
     * or shorter) and a reset read. Small numbers are an index + 1 or
     * DIG_CFG tri-states (0 default, 1 OFF, 2 ON) */
    uint16_t rtty_mark;                 /* 600 RTTY: the mark tone, Hz; 0 2125 */
    uint8_t rtty_shift;                 /* 602 .. dig_shift_hz[] index + 1; 0 170 Hz */
    uint8_t rtty_baud;                  /* 603 .. dig_baud_name[] index + 1; 0 45.45 */
    uint8_t rtty_rev;                   /* 604 .. REV, tri-state; 0 OFF */
    uint8_t rtty_usos;                  /* 605 .. unshift on space, tri-state; 0 ON */
    uint16_t cwd_pitch;                 /* 606 CW decoder: its pitch, Hz; 0 SET's CW pitch or 600 */
    uint8_t cwd_auto;                   /* 608 .. PITCH AUTO, tri-state; 0 ON */
    uint8_t psk_mode;                   /* 609 PSK: 1 PSK31, 2 PSK63; 0 PSK31 */
    uint16_t psk_hz;                    /* 610 .. the carrier, Hz; 0 1000 */
    uint8_t psk_afc;                    /* 612 .. AFC, tri-state; 0 ON */
    uint8_t psk_sql;                    /* 613 .. the squelch step + 1; 0 the decoder's own */
    uint16_t hell_tone;                 /* 614 Hell: the ink tone, Hz; 0 980 */
    uint8_t hell_mode;                  /* 616 .. HELL_FELD (1), HELL_FSK, HELL_FSKR; 0 Feld */
    uint8_t hell_contrast;              /* 617 .. contrast + 1; 0 1 */
    uint8_t hell_auto;                  /* 618 .. AUTO (hell_rx_auto), tri-state; 0 ON */
    uint8_t navtex_auto;                /* 619 NAVTEX: AUTO SAVE, tri-state; 0 as the receiver starts */
    uint32_t navtex_st_off;             /* 620 .. the stations hidden (bit 0 A); 0 none */
    uint32_t navtex_su_off;             /* 624 .. the subjects hidden (bit 0 A); 0 none */
    uint8_t sstv_auto;                  /* 628 SSTV: AUTO SAVE, tri-state; 0 as the receiver starts */
    uint8_t acars_chan;                 /* 629 ACARS: acars_chan_hz[] index + 1; 0 the first */
    uint8_t acars_save;                 /* 630 .. SAVE to the card, tri-state; 0 as it starts */
    uint8_t ais_chan;                   /* 631 AIS: 2 channel B; anything else A */
    uint8_t ais_save;                   /* 632 .. SAVE, tri-state */
    uint8_t pocsag_baud;                /* 633 POCSAG: pocsag_bauds[] index + 1; 0 the first */
    uint8_t pocsag_save;                /* 634 .. SAVE, tri-state */
    uint8_t pad635;                     /* 635: padding, saved as 0 */
    uint32_t pocsag_ric;                /* 636 .. the RIC filter, 1..POCSAG_RIC_MAX; 0 every page */
    uint8_t pota_prog;                  /* 640 POTA: 2 SOTA; anything else POTA */
    uint8_t pota_side;                  /* 641 .. 2 the hunter's side; anything else the activator's */
    char pota_park[17];                 /* 642 .. our park, POTA_REF_MAX + 1, NUL-ended; "" none */
    char pota_summit[17];               /* 659 .. our summit, the same */
    uint8_t pad676[4];                  /* 676..679: padding, saved as 0 */
    uint8_t rptdir_range;               /* 680 RPT DIR: RANGE index + 1; 0 50 km */
    uint8_t rptdir_band;                /* 681 .. BAND index + 1; 0 all */
    uint8_t rptdir_ahead;               /* 682 .. AHEAD, tri-state; 0 OFF */
    uint8_t scout_slots;                /* 683 SCOUT: slots a band, 1..4; 0 its default */
    uint16_t scout_off;                 /* 684 .. the bands not ticked (bit i: band i); 0 all ticked */
    uint8_t kmem_cut;                   /* 686 KEYER: cut numbers + 1 (none, T/N, all); 0 none */
    uint8_t pad687;                     /* 687: padding, saved as 0 */
};

/* the chip's watchdog asked for: byte 349 exactly 1, like Transmit (byte
 * 344); any other value (a damaged byte) leaves it off, so it cannot
 * reset the radio into the stock firmware */
static inline int settings_hw_wdt_on(const struct settings *s)
{
    return s->hw_wdt == 1;
}

/* the remote task, once the card is open: the newer good file, or the
 * defaults; counts this start */
void settings_load(void);
/* the settings into the older file; 0 or an E_ code. When the program
 * stops (switching off, "boot"), from the task that owns the card or with
 * the others stopped. */
int settings_save(void);
void settings_get(struct settings *s);  /* any task */
/* any task; a change is saved SAVE_DELAY_MS after the last one
 * (settings_poll), and when the program stops */
void settings_set(const struct settings *s);
/* the remote task, between transfers: a change left alone that long
 * goes to the card */
void settings_poll(void);
#define SETTINGS_SAVE_DELAY_MS 5000
void settings_info(void);               /* a line for "info" */

/* A copy kept apart (SET > SD Card), in the files' layout; the remote
 * task. _save: the settings now into it, 0 or an E_ code (E_UNUSABLE: a
 * file of that name that is not a settings file, left alone). _load: the
 * copy becomes the settings and is saved; from then on, until the program
 * starts again, changes are not taken (the running radio's would go over
 * it). 0 or an E_ code (E_NOFILE: no copy). */
int settings_copy_save(void);
int settings_copy_load(void);
int settings_held(void);                /* 1: the copy was loaded, used at the next start */

#endif
