/* A program's own settings, in \IC-705\SETTINGS.BIN and SETTINGS.BAK on the
 * card (settings.c, docs/card.md) */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stddef.h>
#include <stdint.h>
#include "sd_paths.h"

/* fpga_choice's default (settings.c): FPGA_CHOICE_OURS, Open705's FPGA
 * (app/fpga_choice.h checks the two agree) */
#define FPGA_CHOICE_DEFAULT 1

/* A new field goes at the end, with its default in settings.c */
#define WIFI_ROOTS_ON 0x5a              /* wifi_roots: the owner said ON */
#define WIFI_ROOTS_OFF 0xa5             /* ... or OFF; anything else: not asked, ON */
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
    uint8_t scope_expd;                 /* the scope enlarged (EXPD); 0: normal, 2: over the soft keys too */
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
    /* MENU > DV > CS: D-STAR's call signs (app/dv_cs.h), each as the radio
     * header holds it, space padded, no NUL at the end; byte 0 a NUL: not
     * set (all 0, the default). Only kept: nothing transmits with them yet */
    char dv_ur[8];                      /* UR; not set: CQCQCQ */
    char dv_r1[8];                      /* R1, the access repeater + module; not set: DIRECT */
    char dv_r2[8];                      /* R2, its gateway (G); not set: DIRECT, or blank with R1 */
    char dv_my[8];                      /* MY; not set: ft8_call when it fits in 8 */
    char dv_note[4];                    /* MY's note (MY2) */
    /* SET > DV Set, DV Repeater Monitor Set; MENU > DV > DV A-RPLY, DTMF (app/dv_set.h, app/dtmf.h) */
    uint8_t dv_dsql;                    /* digital squelch: DV_DSQL_* (0 OFF) */
    uint8_t dv_rx_latest;               /* RX HISTORY: 1 only a caller's latest call kept; 0 all */
    uint8_t dv_rpt_shift;               /* DV Repeater Monitor: the input's shift, dv_rpt_shifts[] index */
    uint8_t dv_reply;                   /* Auto Reply: DV_REPLY_* (0 OFF); kept, nothing is sent */
    uint8_t dtmf_speed;                 /* DTMF speed: dtmf_speed_ms[] index (0 100 ms); nothing is sent */
    /* MENU > DV > DV GW (app/hotspot.h), receive only. LINK itself is not
     * kept: the link is made only when LINK is pressed */
    char hs_ref[7];                     /* the DExtra reflector, "XRF012"; "" none */
    uint8_t hs_mod;                     /* its module, 'A'..'Z'; 0: 'A' */
    char hs_host[40];                   /* its host, a name or IPv4; "": REFLECT.CSV's, else xreflector.net's */
    uint8_t bbs_ssid;                   /* MENU > PACKET > BBS: its call's SSID + 1; 0 the default, -1 (app/bbs.h) */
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
    /* the operator's transmit band plan (drivers/tx_guard.h TXG_SAVED_*,
     * tx_guard_load_region): 0 none chosen, the radio's own plan from its
     * destination code (app/radio_region.c), the default; 1 Japan's; 2 US;
     * 3 UK; 4 EU (CEPT common); 5 the narrowest ("tx region", SET >
     * Function > TX Band Plan). Anything else: none chosen. Byte 313 was
     * named padding, 0 in every file that has it, and files before it
     * (312 bytes) read 0. Until 2026-12-20, 0 meant the US plan: such a
     * file now gives an E radio its code's plan (the narrowest for a code
     * not recognised), never a wider one. A J radio is held to Japan's
     * plan whatever this says. */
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
     * TXG_SAVED_ON (0xA7) left ON, and ON again at the next start (Bruce,
     * 2026-12-26); anything else OFF, the default: 0 (files before it are
     * shorter than 345 bytes, a reset, no file), and 1, which builds up to
     * v0.6.0-beta.3 wrote while the switch still started OFF. ON
     * only if both files say so (settings.c); a copy loaded
     * (settings_copy_load): 0 */
    uint8_t tx_enable;
    /* SET > Function > Max TX Power, percent 1..100; 0 (files before it,
     * a reset) or out of range: TX_GUARD_MAX_POWER_DEFAULT (100 %) */
    uint8_t tx_max_pct;
    /* byte 346: Auto TX minutes until 2026-12-29 (taken out: no touch is asked
     * for to keep transmitting). Kept as it is saved, not used */
    uint8_t tx_auto_min;
    /* byte 347: padding, named so files saved from now hold 0 there */
    uint8_t pad347;
    /* SET > Function > FPGA, used at the next start (app/fpga_choice.h):
     * FPGA_CHOICE_OURS (1) Open705's design, FPGATEST.BIN; anything else
     * Stock. The default, FPGA_CHOICE_DEFAULT, is Open705's: a new card
     * and every file too short to hold the byte (344, 348 bytes) start on
     * it; a file that holds the byte keeps it, so a saved Stock (0) stays
     * Stock. Stock's still runs whenever ours cannot (app/main.c). */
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
     * quickly 5 (1) or 4 (2) times opens MENU > FIELD > EMERGENCY's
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
     * WEB_PTT_ON (1), and turned ON on the radio since this start
     * (web_ptt_start), lets the web page's PTT ask for transmit (still behind
     * Transmit, the console password and the gate); anything else OFF, the
     * default. Byte 399 was named padding, saved as 0; every file before
     * it is 399 bytes or shorter or holds 0 there, so it reads 0: OFF; so
     * does a reset */
    uint8_t web_ptt;
    /* MENU > FIELD > FIELD DAY (app/fd_net.h, docs/FIELDDAY.md): the
     * node last set (1..255; 0 none) and its highest own entry number, so
     * a restarted radio numbers its next contact after those the others
     * hold (sbx_fdnet_resume). Every file before them is 400 bytes or
     * shorter, so they are not there and read 0: none; so does a reset */
    uint8_t fd_node;
    uint8_t pad401[3];
    uint32_t fd_last;
    /* FUNCTION > COMP (SSB's speech compressor, upstream's; its level is
     * MULTI's comp): exactly 1 ON; anything else OFF, the default. Byte 408,
     * past Field Day's bytes 400..407 (the upstream-alc branch alone had it
     * at 400). Every file before it is 408 bytes or shorter, so
     * the byte is not there and reads 0: OFF; so does a reset */
    uint8_t comp_on;
    uint8_t pad409[3];                  /* to the struct's 4-byte end: saved as 0 */
    /* Upstream's (va3bpf/Open705 9bd89ef) CW keyer and status-bar battery
     * bytes. Upstream appends them to its own struct right after its
     * comp_on, where ShackBox has other fields: here they are renumbered
     * to bytes 412..421, past ShackBox's. Every file before them is 412
     * bytes or shorter, so they are not there and read 0: keyer_saved 0,
     * the keyer's defaults (radio_key's), and the battery as a
     * percentage; so does a reset.
     * the CW keyer (MENU > CW > KEY SET, FUNCTION BK-IN, MULTI BK-IN DELAY;
     * drivers/radio.c radio_key): used once keyer_saved is 1, else the
     * defaults (radio_key's) */
    uint8_t keyer_saved;                /* byte 412 */
    uint8_t key_type;                   /* 0 ELEC-KEY, 1 BUG-KEY, 2 STRAIGHT */
    uint8_t key_reverse;                /* 1: the paddle reversed */
    uint8_t key_iambic_a;               /* 1: Iambic A, 0 B */
    uint8_t key_ratio;                  /* the dash, dots x 10: 28..45 */
    uint8_t key_rise;                   /* the rise time, ms: 2, 4, 6, 8 */
    uint8_t key_side;                   /* the side tone's level, 0..100 % */
    uint8_t key_bkin;                   /* 1: BK-IN (semi break-in) */
    uint8_t key_delay;                  /* BK-IN's delay, dots x 10: 20..130 */
    uint8_t batt_bars;                  /* byte 421: the status bar's battery: 1 four bars, 0 the percentage */
    uint8_t pad422[2];                  /* to the struct's 4-byte end: saved as 0 */
    /* SET > DV Modes' transmit settings (modes/dv_tx.h), bytes 424..463
     * (412..451 on branch tx-dv; renumbered past upstream's keyer bytes in
     * int16, docs/SETTINGS_MAP.md): what a PTT sends once the mode's bench
     * lock is off. Every file before them is 424 bytes or shorter, so
     * they read 0: "not saved", the values upstream always sent (DMR TG
     * 91 CC 1, no contact; YSF DG-ID 0 to ALL; P25 NAC 293 TG 1; NXDN RAN
     * 1 group 1; M17 CAN 0 to ALL); so does a reset. Those marked + 1 keep
     * the value + 1; a value out of its range reads as the fixed one too
     * (dv_tx_load) */
    uint32_t dvtx_dmr_tg;               /* byte 424: DMR talk group 1..16776415; 0: 91 */
    uint32_t dvtx_dmr_contact;          /* DMR private call to this ID; 0: none, the group call */
    uint16_t dvtx_p25_nac;              /* P25 NAC + 1; 0: 0x293 */
    uint16_t dvtx_p25_tg;               /* P25 talk group 1..65535; 0: 1 */
    uint16_t dvtx_nxdn_grp;             /* NXDN group 1..65519; 0: 1 */
    uint8_t dvtx_dmr_cc;                /* DMR colour code + 1; 0: 1 */
    uint8_t dvtx_ysf_dgid;              /* YSF DG-ID + 1; 0: 0 */
    uint8_t dvtx_nxdn_ran;              /* NXDN RAN + 1; 0: 1 */
    uint8_t dvtx_m17_can;               /* M17 CAN + 1; 0: 0 */
    uint8_t pad442[2];                  /* saved as 0; a field added later may use them */
    char dvtx_ysf_dst[10];              /* YSF destination, NUL padded; all 0: ALL */
    char dvtx_m17_dst[9];               /* M17 destination, NUL padded; all 0: ALL */
    uint8_t pad463;                     /* byte 463, to the struct's 4-byte end: saved as 0 */
    /* MENU > DV > DV GW, the hotspot (app/hotspot.c, app/hs_core.h,
     * docs/HOTSPOT.md), bytes 464..615 (412..563 on branch hotspot;
     * renumbered past the keyer and DV TX bytes in int16,
     * docs/SETTINGS_MAP.md). Every file before them is 464 bytes or
     * shorter, so they are not there and read 0, as a reset does:
     * the network DExtra (what DV GW was before), no RF mode answered,
     * RELAY off, RF transmit off; nothing goes to a network or on the air
     * until the operator sets it. On/off bytes are on only when exactly 1. */
    uint8_t hsx_net;                    /* 464: hs_core.h HSN_*; 0: HSN_DEXTRA */
    uint8_t hsx_rf_modes;               /* 465: HSM_BIT()s the hotspot answers on RF; 0 none (bit 7: FM IN) */
    uint8_t hsx_relay;                  /* 466: exactly 1: RF calls to the network */
    uint8_t hsx_rf_tx;                  /* 467: exactly 1: network calls asked on the air (bench lock still holds) */
    uint32_t hsx_rx_hz;                 /* 468: the simplex frequency the handheld uses; 0 not set */
    uint32_t hsx_tg;                    /* 472: DMR talk group for calls from other modes and Terminal; 0 none;
                                           HSX_TG_PRIVATE set: a private call to that ID (a parrot's) */
    uint8_t hsx_cc;                     /* 476: DMR colour code 1..15; else 1 */
    uint8_t hsx_essid;                  /* 477: the DMR hotspot ID's suffix 0..99; else 0 */
    uint8_t hsx_tx_mode;                /* 478: HSM_* network calls go on the air in; else DMR */
    uint8_t hsx_tot_min;                /* 479: RF transmit time-out, minutes 1..2; else 2 (tx_guard cuts at 2 min) */
    char hsx_host[40];                  /* 480: the DMR master, YSF or M17 reflector; NUL-ended, "" none */
    uint16_t hsx_port;                  /* 520: 0: the protocol's own port */
    uint8_t hsx_mod;                    /* 522: M17 module 'A'..'Z'; else 'A' */
    uint8_t hsx_slot;                   /* 523: DMR network slot 1 or 2; else 2 */
    char hsx_pass[24];                  /* 524: DMR Homebrew password; NUL-ended; never logged or shown */
    char hsx_opts[64];                  /* 548: DMR Homebrew options (RPTO), as the network takes them */
    uint8_t hsx_hang_s;                 /* 612: hang time 1..20 s; else 3 */
    /* 613: exactly 1: the radio's GPS position goes to the DMR network
     * (its login's RPTC, rounded to 0.0001 degree), when the GPS has a fix;
     * anything else, the default and every older file: none (0, 0) */
    uint8_t hsx_pos;
    /* 614: exactly HSX_RF_AUTO (0x5A): the hotspot finds the handheld's RF
     * mode by itself (SETUP > RF > RF MODE: AUTO), stepping the one
     * receiver through the enabled modes between calls (app/hs_auto.c).
     * Anything else, the default and every older file: FIXED (the operator
     * sets the RF mode by hand, as the hotspot has always worked). */
    uint8_t hsx_rf_auto;
    /* 615: how many networks the hotspot links to at once (SETUP, third
     * page, NETWORKS; app/hs_nets.h): exactly HSX_LINKS_2 (0xB2) two,
     * exactly HSX_LINKS_3 (0xB3) three; anything else, the default and
     * every older file (named padding before, saved as 0): one, SETUP's
     * NET. The others' servers are the card's (HOTSPOT.TXT NET2=, NET3=). */
    uint8_t hsx_links;
    /* SET > Voice Modes (app/voice_set.h, docs/SETTINGS_VOICE.md), bytes
     * 616..634 (450..468 on cloud/settings-voice, with named padding
     * 400..449 there; renumbered past the hotspot's bytes in int16,
     * docs/SETTINGS_MAP.md). Every file before them is 616 bytes or
     * shorter, so they read 0: each mode's default, as before they were
     * kept. Receive side only: none of them reaches the transmit path.
     * 616..621: each mode's AGC in LSB, USB, CW, CW-R, RTTY, AM (RADIO_LSB
     * .. RADIO_AM): RADIO_AGC_* + 1; 0 or out of range: MID, the default */
    uint8_t vs_agc[6];
    /* 622..629: each mode's filter, LSB .. WFM (RADIO_LSB .. RADIO_WFM):
     * its index (0 the widest) + 1; 0, or one the radio cannot take: the
     * mode's default (radio.c filter_of) */
    uint8_t vs_filter[8];
    /* 630: NB, NR and auto notch as last left (VOICE_FUNC_* bits), put
     * back at the next start unless vs_funcs_start says OFF */
    uint8_t vs_funcs;
    /* 631: VOICE_START_OFF (1): NB, NR and notch OFF at every start;
     * anything else (0, the default): as they were left */
    uint8_t vs_funcs_start;
    /* 632..634: SET > DV Modes > dPMR (apps/dpmr/dpmr_ui.c): 1 voice muted (0,
     * the default: voice on); 1 inverted polarity (0 normal); the channel
     * 1..16 of dPMR446 (0 or out of range: as before, the frequency the
     * radio was on, else 1) */
    uint8_t dpmr_voice_off;
    uint8_t dpmr_invert;
    uint8_t dpmr_chan;
    /* bytes 635..639: padding, named so files saved from now hold 0 there */
    uint8_t pad635[5];
    /* bytes 640..727: the data-mode pages' own choices (app/dig_cfg.h,
     * docs/SETTINGS_DIGITAL.md; 600..687 on cloud/settings-digital, after
     * its named padding 400..599, renumbered past the voice modes' bytes
     * in int16, docs/SETTINGS_MAP.md), read and written only through
     * dig_cfg.c. 0 in every field: the page's default, as every older file
     * (640 bytes or shorter) and a reset read. Small numbers are an index + 1 or
     * DIG_CFG tri-states (0 default, 1 OFF, 2 ON) */
    uint16_t rtty_mark;                 /* 640 RTTY: the mark tone, Hz; 0 2125 */
    uint8_t rtty_shift;                 /* 642 .. dig_shift_hz[] index + 1; 0 170 Hz */
    uint8_t rtty_baud;                  /* 643 .. dig_baud_name[] index + 1; 0 45.45 */
    uint8_t rtty_rev;                   /* 644 .. REV, tri-state; 0 OFF */
    uint8_t rtty_usos;                  /* 645 .. unshift on space, tri-state; 0 ON */
    uint16_t cwd_pitch;                 /* 646 CW decoder: its pitch, Hz; 0 SET's CW pitch or 600 */
    uint8_t cwd_auto;                   /* 648 .. PITCH AUTO, tri-state; 0 ON */
    uint8_t psk_mode;                   /* 649 PSK: 1 PSK31, 2 PSK63; 0 PSK31 */
    uint16_t psk_hz;                    /* 650 .. the carrier, Hz; 0 1000 */
    uint8_t psk_afc;                    /* 652 .. AFC, tri-state; 0 ON */
    uint8_t psk_sql;                    /* 653 .. the squelch step + 1; 0 the decoder's own */
    uint16_t hell_tone;                 /* 654 Hell: the ink tone, Hz; 0 980 */
    uint8_t hell_mode;                  /* 656 .. HELL_FELD (1), HELL_FSK, HELL_FSKR; 0 Feld */
    uint8_t hell_contrast;              /* 657 .. contrast + 1; 0 1 */
    uint8_t hell_auto;                  /* 658 .. AUTO (hell_rx_auto), tri-state; 0 ON */
    uint8_t navtex_auto;                /* 659 NAVTEX: AUTO SAVE, tri-state; 0 as the receiver starts */
    uint32_t navtex_st_off;             /* 660 .. the stations hidden (bit 0 A); bits 26..28 the channels SCAN leaves out; 0 none */
    uint32_t navtex_su_off;             /* 664 .. the subjects hidden (bit 0 A); 0 none */
    uint8_t sstv_auto;                  /* 668 SSTV: AUTO SAVE, tri-state; 0 as the receiver starts */
    uint8_t acars_chan;                 /* 669 ACARS: acars_chan_hz[] index + 1; 0 the first */
    uint8_t acars_save;                 /* 670 .. SAVE to the card, tri-state; 0 as it starts */
    uint8_t ais_chan;                   /* 671 AIS: 2 channel B; anything else A */
    uint8_t ais_save;                   /* 672 .. SAVE, tri-state */
    uint8_t pocsag_baud;                /* 673 POCSAG: pocsag_bauds[] index + 1; 0 the first */
    uint8_t pocsag_save;                /* 674 .. SAVE, tri-state */
    uint8_t pad675;                     /* 675: padding, saved as 0 */
    uint32_t pocsag_ric;                /* 676 .. the RIC filter, 1..POCSAG_RIC_MAX; 0 every page */
    uint8_t pota_prog;                  /* 680 POTA: 2 SOTA, 3 WWFF; anything else POTA */
    uint8_t pota_side;                  /* 681 .. 2 the hunter's side; anything else the activator's */
    char pota_park[17];                 /* 682 .. our park, POTA_REF_MAX + 1, NUL-ended; "" none */
    char pota_summit[17];               /* 699 .. our summit, the same */
    uint8_t pad716[4];                  /* 716..719: padding, saved as 0 */
    uint8_t rptdir_range;               /* 720 RPT DIR: RANGE index + 1; 0 50 km */
    uint8_t rptdir_band;                /* 721 .. BAND index + 1; 0 all */
    uint8_t rptdir_ahead;               /* 722 .. AHEAD, tri-state; 0 OFF */
    uint8_t scout_slots;                /* 723 SCOUT: slots a band, 1..4; 0 its default */
    uint16_t scout_off;                 /* 724 .. the bands not ticked (bit i: band i); 0 all ticked */
    uint8_t kmem_cut;                   /* 726 KEYER: cut numbers + 1 (none, T/N, all); 0 none */
    uint8_t pad727;                     /* 727: padding, saved as 0 */
    /* SET > Display > Start-up Morse (app/startup_cw.h, bytes 728..759):
     * the greeting played in Morse on the speaker at power-up on December
     * 24 and 25 (local date), receive audio only. startup_cw: 1 OFF; 2 ON;
     * 0, the default (a new card, a reset, and every older file, 728
     * bytes or shorter, which does not have the byte) ON as well, Bruce's
     * wish (2026-12-18); kept apart from 2 so a later default can change
     * without touching a saved choice. startup_cw_text: the text, up to
     * 30 characters, NUL-ended and NUL-padded, capitals of the Morse set
     * and the token {MYCALL}, kept as typed (startup_cw_store: the call is
     * put in only when it plays, never written here); "" (all 0, older
     * files) the default, "HAPPY HOLIDAYS DE {MYCALL}". 760 bytes: still
     * a multiple of 4. */
    uint8_t startup_cw;                 /* 728 */
    char startup_cw_text[31];           /* 729..759 */
    /* bytes 760..775: SET > Voice Modes, the second pass (app/voice_set.h,
     * docs/SETTINGS_VOICE.md; branch cloud/settings-voice2, which had them
     * at 728..743: moved past the Start-up Morse bytes at the int17 merge,
     * docs/SETTINGS_MAP.md). Every file before them is 760 bytes or
     * shorter, so they read 0: each setting's default, as before they were
     * kept; so does a reset. None of them turns transmit on or raises the
     * power: TBW only shapes SSB's transmit audio inside the transmit path. */
    /* 760: exactly VOICE_WFM_MONO (1): WFM in mono on the phones; anything
     * else stereo, the default (drivers/radio.c radio_wfm_mono) */
    uint8_t vs_wfm_mono;
    /* 761: SSB's TX bandwidth (TBW): PASSBAND_TBW_* + 1; 0 or out of
     * range: MID, what was always sent (drivers/passband.h, radio_ssb_tbw) */
    uint8_t vs_ssb_tbw;
    uint8_t pad762[2];                  /* 762..763: padding, saved as 0 */
    /* 764..775: DMR's RX group list: talk groups heard besides dv_dmr_tg
     * (modes/dv_filter.h); 0 or over DVF_DMR_TG_MAX: none */
    uint32_t dv_dmr_tg_more[3];
    /* bytes 776..859: the second settings pass's data-page choices
     * (app/dig_cfg2.h, docs/SETTINGS_DIGITAL.md; 800..883 on
     * cloud/settings-digital2, after its padding for the voice pass: moved
     * to follow the voice pass's bytes at the int17 merge, the padding
     * dropped), read and written only through dig_cfg2.c; until now kept
     * while the radio is on and lost at every start. 0 in every field: the
     * page's default, as every older file (776 bytes or shorter) and a
     * reset read. None of them turns
     * anything on: no page starts a receiver, a timer or a transmission
     * from them */
    uint16_t ft8_off;                   /* 776 FT8: the TX offset, Hz 300..2600; 0 1500 */
    uint8_t ft8_mode;                   /* 778 .. FT8_M_* + 1; 0 FT8 */
    uint8_t olivia_mode;                /* 779 Olivia: the mode's index + 1; 0 the first (8/250) */
    uint16_t olivia_centre;             /* 780 .. the centre, Hz 300..2700; 0 1500 */
    uint16_t ardop_bw;                  /* 782 ARDOP: 200, 500, 1000 or 2000 Hz; 0 500 */
    char ardop_target[11];              /* 784 .. the station to call, NUL-ended; "" none */
    uint8_t wl_route;                   /* 795 Winlink: WL_ROUTE_* + 1; 0 CMS telnet */
    char wl_gw[11];                     /* 796 .. the ARDOP gateway's call, NUL-ended; "" none */
    uint8_t aprs_min;                   /* 807 APRS: TIMER's minutes offered, 5..60; 0 10 (the timer itself never starts from it) */
    uint32_t kmem_nr;                   /* 808 KEYER: NR, the next serial, 1..9999; 0 1 */
    /* 812..855 (836..879 on cloud/settings-digital2): APRS's beacon
     * (app/aprs_tx.c), set with the console's "aprs set" (USB only): what
     * a beacon says, never whether one is sent. 0 everywhere: what it
     * always sent, "-7", WIDE1-1,WIDE2-1, "/[", "ShackBox" */
    uint8_t aprs_ssid;                  /* 812 the SSID + 1 (0..15) when the call has none; 0 7 */
    uint8_t aprs_path;                  /* 813 dig_cfg2's paths[] index + 1; 0 the first */
    uint8_t aprs_sym;                   /* 814 dig_cfg2's symbols[] index + 1; 0 the first, "/[" */
    uint8_t pad815;                     /* 815: padding, saved as 0 */
    char aprs_comment[37];              /* 816 printable, NUL-ended, up to 36; "" "ShackBox" */
    /* 853, 854 the FT8 page's VIEW (app/ft8_list.h ft8_opt_read): its order
     * and filters; 0, 0 (every file before them, a reset): the newest
     * first, all shown. The screen only */
    uint8_t ft8_view[2];
    uint8_t pad855;                     /* 855: padding, saved as 0 */
    uint16_t navtex_center;             /* 856 NAVTEX: the tones' centre, Hz 385..1415; 0 1000 */
    uint8_t wlgw_band;                  /* 858 WL GATEWAYS: BAND filter's index + 1; 0 all bands */
    uint8_t wlgw_fam;                   /* 859 .. MODE filter's index + 1; 0 all modes */
    /* 860..863: MENU > MAPS > WEATHER (app/wx.h) and SET > Function >
     * PSKReporter (app/pskrep.h); int18 put the two branches' bytes (both
     * claimed 860) one after the other */
    uint8_t wx_units;                   /* 860 SBX_WX_UNIT_* bits, each set metric; 0 F, mph, inHg, mi */
    /* 861 SET > Function > PSKReporter (app/pskrep.h): PSKREP_SAVED_ON
     * (2) ON; anything else OFF, 0 the default (Bruce, 2026-12-22: OFF
     * until it is set up) and every file from before it. Nothing is sent
     * without our call, a locator and the Wi-Fi, whatever it says */
    uint8_t pskrep;
    /* 862 (cloud/my-call): one call for everything. DV My Station's call
     * (my_call, byte 280, read by every DV mode) follows SET > My Station's
     * call (ft8_call) unless the operator has set a DV call of their own.
     * 0 (every file before it, and a reset): following, so my_call is kept
     * as ft8_call's value (empty, or ft8_call when it is 8 characters or
     * fewer, a DV call being at most 8). Non-zero: the operator's own DV
     * call, kept in my_call until it is cleared, when it follows again (see
     * settings_dv_call_follow; the editor is menu_ui.c MY_CALL). An older
     * file whose my_call differs from ft8_call is read as an own call
     * (settings_dv_call_migrate) so a DV call set before this is not lost. */
    uint8_t dv_call_own;
    uint8_t pad863;                     /* 863: padding, saved as 0 */
    /* 864..871: SET > Voice Modes, the SHARC's receive options
     * (app/voice_set.h, drivers/rx_dsp.h, docs/SHARC_RX.md; branch
     * sharc-rx). Every file before them is 864 bytes or shorter, so they
     * read 0, each option's default; so does a reset. Receive only: none
     * of them reaches the transmitter or the power. */
    /* 864: WFM's de-emphasis: VOICE_DEEMPH_75 (1) 75 us, VOICE_DEEMPH_50
     * (2) 50 us; 0 or anything else by the radio's region (US 75 us, every
     * other plan 50 us) */
    uint8_t vs_wfm_deemph;
    /* 865..867: the noise blanker (stock's 24 word): LEVEL 865 (0 the default
     * 50 %, else the % + 1), WIDTH 866 (0 the default 50, else the width
     * + 1), DEPTH 867 (0 the default 8, else 1..10); anything out of range
     * reads the default */
    uint8_t vs_nb_level, vs_nb_width, vs_nb_depth;
    /* 868: the noise reduction's level (stock's 46 word): 0 the default 4,
     * else the level + 1 (0..15); anything out of range reads 4 */
    uint8_t vs_nr_level;
    /* 869: MULTI > MONITOR on (the transmit monitor, dsp/mon.h):
     * exactly 1 ON; 0 and anything else OFF. Its level is MULTI's monitor */
    uint8_t vs_monitor;
    /* 870 MENU > DV > DV GW > SETUP RF: XCODE (app/hs_xcode.h): exactly
     * HSX_XCODE_ON (0x5A) ON: network and RF calls of another voice codec
     * transcoded (D-STAR, P25, M17 to and from AMBE+2 and each other), and
     * so put on the air (only through tx_guard, TXG_SRC_HOTSPOT). Anything
     * else OFF: the default, a reset, every shorter file, the hs-transcode
     * branch's own files (its XCODE was 1 at byte 864) and any byte another
     * branch wrote here. If it moves at a merge, keep 0x5A as ON. */
    uint8_t hsx_xcode;
    /* 871 FreeDV's mode (modes/fdv.h FDV_*: 0 700D, 1 700E, 2 1600), as
     * FIL left it (upstream's va3bpf/Open705 #71 fdv_mode, which upstream
     * appends right after its batt_bars where ShackBox has other fields:
     * renumbered past ours; 864 on the upstream-1222 branch, moved to its
     * planned byte 871 at the merge with libs-1222). Every shorter file
     * reads 0: 700D; so does a reset. radio.c takes only FDV_* values,
     * anything else 700D. Only the receive/transmit sub-mode: FreeDV
     * transmit stays bench-locked (tx_guard) whatever it is */
    uint8_t fdv_mode;
    /* 872 SET > Function > 800 MHz RX (drivers/rx800.h): exactly RX800_ON
     * (0x5A) on; anything else OFF: the default, a reset, every shorter
     * file, and any byte another branch wrote here. Receive only: it never
     * turns transmit on, and the US cellular segments stay refused
     * whatever it says. If it moves at a merge, keep 0x5A as ON. */
    uint8_t rx800_on;
    /* 873 SET > Function > Heard Map (app/heard.h, branch heard-fetch):
     * exactly HEARD_SAVED_ON (0x5A) ON, the receiving stations that
     * reported our own call, fetched over Wi-Fi from wspr.live and
     * PSKReporter and drawn on the CLOCK map; anything else OFF, the
     * default (a new card, a reset, every shorter file, and the
     * heard-fetch branch's own files, whose Heard Map was 1 at byte 864).
     * Nothing is fetched without our call, a locator, the Wi-Fi and the
     * time, whatever it says; nothing transmits. If it moves at a merge,
     * keep 0x5A as ON. */
    uint8_t heard;
    uint8_t pad874[2];                  /* 874..875: padding, saved as 0 (struct a multiple of 4) */
    /* 876: FM/DV duplex, the DUP setting (drivers/duplex.h): exactly
     * DUP_SAVED_MINUS (0xD1) DUP-, exactly DUP_SAVED_PLUS (0xD2) DUP+;
     * anything else SIMPLEX: the default, a reset, every shorter file, and
     * any byte another branch wrote here. Changes where FM/DV voice
     * transmits (the TRANSMIT frequency, which tx_guard checks); never
     * turns transmit on. */
    uint8_t dup_dir;
    /* 877: the Auto Repeater (duplex.h): exactly DUP_AUTO_SAVED_OFF
     * (0xA0) OFF, exactly DUP_AUTO_SAVED_ON (0xA1) ON; anything else the
     * default, ON on the US band plan and OFF on every other */
    uint8_t dup_auto;
    /* 878..885: each band's offset, kHz: 10 m, 6 m, 2 m, 70 cm
     * (DUP_BAND_*); 0, or more than duplex_offset_max, the band's default
     * (100 kHz, 1 MHz, 600 kHz, 5 MHz) */
    uint16_t dup_offset_khz[4];
    uint8_t pad886[2];                  /* 886..887: padding, saved as 0 */
    /* 888 FM's tone mode (drivers/tone_sql.h): exactly TONE_SAVED_TONE
     * (0xC1) TONE, TONE_SAVED_TSQL (0xC2) TSQL, TONE_SAVED_DTCS (0xC3)
     * DTCS; anything else OFF: the default, a reset, every shorter file.
     * It changes only the sound of an FM transmission tx_guard allowed
     * (a sub-audible tone or code) and when FM's audio opens: it never
     * keys or turns transmit on. (952 on the ctcss branch; moved to the
     * free bytes after duplex's at the integration, 2026-12-23.) */
    uint8_t tone_mode;
    /* 889 the CTCSS tone, its index in tone_ctcss_dhz + 1 (1..50); 0 or
     * anything else 88.5 Hz. One tone for TONE and TSQL. */
    uint8_t tone_ctcss;
    /* 890..891 the DCS code, its octal digits' value (023 is DCS 023),
     * one of tone_dcs_codes; anything else 023 */
    uint16_t tone_dcs;
    /* 892 DCS reversed: exactly TONE_SAVED_INV (0x5A) R; anything else N */
    uint8_t tone_dcs_inv;
    uint8_t pad893[3];                  /* 893..895: padding, saved as 0 */
    /* 896..898 SET > Function > VOX GAIN 896, ANTI VOX 897 (each the %
     * + 1, 0..100) and VOX DELAY 898 (0.1 s steps + 1, 0..20: 0.0..2.0 s)
     * (drivers/vox.h, #118; 874..876 on the voxbk branch, moved after the
     * tone squelch's at the integration, 2026-12-23). 0 (every shorter
     * file, a reset) or anything out of range reads stock's default: 50 %,
     * 50 %, 0.2 s. VOX itself (ON/OFF) is never saved: OFF at every
     * start, whatever these say */
    uint8_t vox_gain, vox_anti, vox_delay;
    uint8_t pad899;                     /* 899: padding, saved as 0 */
    uint8_t ft8_log_ask;                /* 900 SET > Function "log FT8 without asking":
                                         * 1 ON (save a finished FT8/FT4 contact at once),
                                         * 0 OFF (the entry card asks; the default and
                                         * every older file). Read by app/ft8_ui.c; it
                                         * only logs a contact, never transmits */
    uint8_t needed_marks;               /* 901 SET > Function "Needed marks" (app/needed.h):
                                         * exactly NEEDED_SAVED_ON (0x5A) ON (flag needed
                                         * stations on every list; lends ~29 kB from the
                                         * heap while on); anything else OFF (the default,
                                         * a reset, every older file): no mark, no RAM.
                                         * Reads the logbook only; never transmits or tunes */
    uint8_t needed_sound;               /* 902 SET > Function "Needed sound" (needed.h):
                                         * exactly NEEDED_SAVED_ON (0x5A) ON (a short alert
                                         * for a new one); anything else OFF (the default).
                                         * Speaker only; never while transmitting */
    uint8_t hsx_tx_pct;                 /* 903 DV GW > SETUP > LINKS > TX POWER: the hotspot's
                                         * own power ceiling, percent (tx_guard.h
                                         * TX_GUARD_HOTSPOT_PCT): 1..100; 0 (the default, a
                                         * reset, every older file) and anything else 1 % */
    /* 904..911 the clock chip (app/utc_clock.h): its own time less UTC, in
     * seconds, as the GPS last showed it 904, and that UTC 908 (Unix
     * seconds). 908 outside 2025..2099 (0: every file before it, a reset):
     * not known, and the chip's time is not used. Only clocks and the
     * logbook's "check time" times read it: nothing that transmits */
    int32_t rtc_off;
    uint32_t rtc_off_at;
    /* 912..920 which server the hotspot's DMR passwords are for
     * (app/hs_pass.h): fingerprints (of its name and port, not of a password) of the
     * typed one's 912 and HOTSPOT.TXT's DMR_PASSWORD='s 916, 0 not bound
     * yet; and the network SERVER was set for 920, 0 not known. All 0 in
     * every older file: its passwords stay its present server's */
    uint32_t hsx_pass_srv;
    uint32_t hsx_card_srv;
    uint8_t hsx_host_net;
    /* 921: the tag (1..255, another at each change) of the LOGSEND.CFG that
     * this radio wrote last: LOG SEND's switches on a card count only while
     * the file has the same one; 0, or another: they are all OFF */
    uint8_t logsend_set;
    /* 922 SET > Function > Max TX Power (battery): percent 1..50 (5 W); 0
     * (every older file, a reset) or anything else 50, the most there is
     * on the battery whatever is saved (drivers/tx_guard.h
     * tx_guard_max_power_batt_of) */
    uint8_t tx_max_batt_pct;
    /* 923: SET > WLAN Set > Root certificates: WIFI_ROOTS_ON: public root
     * certificates written to the Wi-Fi module's storage and used for the
     * links that must be checked (wifi/wifi_roots.h). WIFI_ROOTS_OFF:
     * nothing written, none named. Anything else (the default, a reset,
     * every older file) as ON */
    uint8_t wifi_roots;
    /* 924..929 the code plug channel the radio is on (app/cp_tune.h): a
     * CRC-32 of it 924, its number 928 (0, every file before it and a
     * reset: none, the VFO). What a start picks again from CODEPLUG.BIN, if
     * it is there and still the same; every other field in the file is the
     * operator's own, never the channel's (settings_card). settings_set
     * never takes them from its copy, a settings copy loaded neither */
    uint32_t cp_crc;
    uint16_t cp_ch;
    /* 930, 931 MENU > TOOLS > TUNER (app/tuner.h): the antenna tuner's
     * type, exactly TUNER_SAVED_ATU10 (0xC5) the ATU-10, anything else OFF;
     * and the tune power, 0xE1..0xE3 1..3 W, anything else 2 W. 0, every
     * file before them and a reset: OFF, 2 W. They never key anything, and
     * the power is only ever a lower limit (tuner_pct) */
    uint8_t tuner_type, tuner_power;
    /* 932 SET > Function > Call Alert (app/call_alert.h ca_set_of): exactly
     * CA_SAVED_OFF (0xA0) OFF, exactly CA_SAVED_QUIET (0xA1) shown and
     * listed without the beep, anything else (0: every file before it, a
     * reset) ON. The screen and the speaker only: never transmits. Taken
     * from the end of the free range, as 933 was */
    uint8_t call_alert;
    /* 933 SET > Display > Language (app/lang_card.h): exactly
     * LANG_SAVED_CARD (0x5A) the card's LANG.TXT at the next start;
     * anything else (every file before it, a reset, another branch's
     * byte) English. Taken from the end of the free range, below the
     * sleep branch's 934..938 */
    uint8_t lang_card;
    /* 934..938 SET > Function's power save rows (app/sleep.h, issue
     * #127), taken from the END of the free range, before the setup
     * wizard's 939. Every file
     * before them is shorter or has 0 there, so they read 0: all OFF, as
     * a reset does; so does any value not listed (sleep_cfg_load). Sleep
     * 934: 0xB1..0xB5, the time's index + 1 (1, 2, 5, 10, 30 min); dim
     * 935: 0xD1..0xD3 (15, 30, 60 s); Wi-Fi 936, Bluetooth 937, GPS 938
     * off while asleep on the battery: exactly SLEEP_SAVED_ON (0x5A) ON.
     * Only the screen and those three modules: never transmit, the power
     * or the receiver */
    uint8_t sleep_code;
    uint8_t dim_code;
    uint8_t nap_wifi;
    uint8_t nap_bt;
    uint8_t nap_gps;
    /* 939 the first-run setup wizard (app/setup_wiz.h; the last byte of
     * the free range, so 900.. stay free): exactly SETUP_DONE_SAVED (0x5A)
     * seen (finished, skipped or left); anything else (every file before
     * it, a reset, another branch's byte) shows it at the next start, once.
     * It only opens a page: never turns transmit on or changes a plan */
    uint8_t setup_done;
    /* 940 dTX (XIT, drivers/txfreq.h): exactly TXF_SAVED_ON (0x5A) ON,
     * the transmitter moved by the RIT/dTX offset; anything else OFF: the
     * default, a reset, every shorter file and any byte another branch
     * wrote here. Moves where the operator's keying transmits (the
     * frequency tx_guard checks); never turns transmit on. The shared
     * offset itself is not saved (RIT's never was): 0 at each start */
    uint8_t dtx_on;
    /* 941 SPLIT (txfreq.h): exactly TXF_SAVED_ON (0x5A) ON, the
     * transmitter on split_hz; anything else OFF */
    uint8_t split_on;
    uint8_t pad942[2];                  /* 942..943: padding, saved as 0 */
    /* 944 .. SPLIT's transmit frequency, Hz (the other VFO); 0, or over
     * TXF_SPLIT_HZ_MAX, not set (SPLIT on starts it at the shown
     * frequency). tx_guard checks it at each key-up */
    uint32_t split_hz;
    /* 948 SET > Function > Busy Lockout (tx_guard.h tx_guard_set_bcl):
     * exactly TXG_BCL_SAVED_ON (0x5A) ON: in FM and the DV modes a key-up
     * is refused while the squelch is open or a call is received;
     * anything else OFF. Only ever refuses */
    uint8_t bcl_on;
    /* 949 SET > Function > 630 m Transmit (tx_guard.h tx_guard_set_630m):
     * exactly TXG_630M_SAVED_ON (0x5A) ON, anything else OFF */
    uint8_t m630_on;
    uint8_t pad950[2];                  /* 950..951: padding, saved as 0 */
    /* 952..971 SET > DV My Station > TX Message: D-STAR's 20-character
     * slow-data text message (modes/dstar.c), printable ASCII, space or
     * NUL padded, not NUL-ended when all 20 are used; all 0 (every
     * shorter file, a reset): none sent */
    char dstar_tx_msg[20];
    /* 972..1035 kept for the jobs of docs/cloud/RC1_JOBS.md, 4 bytes each,
     * so that no two branches take the same: job NN's fields replace its
     * own line, together 4 bytes, and no other. 0 (every file before it, a
     * reset) must be the default, and any value harmless. The file ends
     * after the last line in use (settings.c file_size) */
    /* 972..975: the beeps and the meters' peak (rc.3; job 01 used none) */
    uint8_t meter_hold_off;               /* 972: SET > Display > Meter Peak Hold: 1 is OFF, anything else ON */
    uint8_t beep_level;                   /* 973: SET > Function > Beep Level: 1..5 is 20..100 %, anything else OFF */
    uint8_t standby_beep;                 /* 974: SET > DV Set > Standby Beep: 1 is ON, anything else OFF */
    uint8_t needle_meter;                 /* 975: SET > Display > NEEDLE: 1 the needle meter, anything else the bar */
    /* 976..981: the VFO the radio is not on (rc.3, app/vfo_ab.h; jobs 02
     * and 03 used none) */
    uint32_t vfo_b_hz;                    /* 976: its frequency; 0 never set */
    uint8_t vfo_b_mode;                   /* 980: its mode + 1; 0 none */
    uint8_t vfo_sel;                      /* 981: 1: the radio is on VFO B, anything else A */
    uint8_t dprs_tx;                      /* 982: SET > DV My Station > Send Position (app/dprs_tx.h): DPRS_SAVED_ON is ON, anything else OFF */
    uint8_t pad_j03r;                     /* 983: reserved (0) */
    /* 984..987: job 04 (the station page's LOOK UP online, app/lookup_net.h) */
    uint8_t lookup_on;                    /* 984: LOOKUP_SAVED_ON is ON, anything else OFF */
    uint8_t pad_j04r[3];                  /* 985..987: job 04 reserved (0) */
    /* 988..991: job 05 (the DVRef lists fetched by the radio, app/dvref_cfg.h) */
    uint8_t dvref_auto;                   /* 988: DVREF_AUTO_ON is ON, anything else OFF */
    uint8_t dvref_lists;                  /* 989: which lists, a bit each; 0 none */
    uint8_t pad_j05r[2];                  /* 990..991: job 05 reserved (0) */
    /* 992..999 (jobs 06 and 07's lines): SCOPE SET (ui/scope_look.h), cross-band split */
    uint8_t scope_look[7];                /* 992..998: SLK_*, a byte each; 0 as it always was */
    uint8_t split_xband;                  /* 999: cross-band split (txfreq.h): 0x5A ON, 0x5B TRACK, else OFF */
    uint8_t batt_pack;                    /* 1000: the battery pack, for the time left: 0 BP-272, 1 BP-307 (battery_est.h) */
    uint8_t pic_alert;                    /* 1001: SET > Function > Picture Alert (app/pic_alert_ui.h): as call_alert */
    uint8_t pad_j08[2];                   /* 1002..1003: free */
    /* 1004..1007: the FILTER page's listening filters (app/rx_filter.h);
     * all 0, as every file before it: OFF, 1000 Hz, MID, flat */
    uint8_t rxf_notch;                    /* 1004: the manual notch's pitch / 20 Hz, 5..175; else 1000 Hz */
    uint8_t rxf_flags;                    /* 1005: RXF_F_* */
    uint8_t rxf_tone;                     /* 1006: bass + 6 in the high nibble, treble + 6 in the low; else 0 */
    uint8_t pad_j09r;                     /* 1007: reserved (0) */
    uint8_t wwff_ref[4];                  /* 1008..1011: our WWFF reference (pota.h pota_wwff_pack); 0 none */
    /* 1012..1015: job 11 (the APRS map, app/aprs_map_card.c) */
    uint8_t aprs_map;                     /* 1012: the APRS page opens on: 1 its map, anything else the list */
    uint8_t pad_j11r[3];                  /* 1013..1015: job 11 reserved (0) */
    uint8_t pad_j12[4];                   /* 1016..1019: job 12 (themes and packs, card_packs.c):
                                             [0] icon pack choice (0 built-in; the renderer's step),
                                             [1] 0 use a valid \SHACKBOX\FONTS pack, 1 built-in fonts only;
                                             [2],[3] free */
    uint8_t mic_eq;                       /* 1020: SET > Voice Modes' Mic EQ (app/mic_eq.h): 0 Flat, 1 Presence,
                                             2 Warm, 3 Custom (no gains yet: flat); anything else Flat */
    uint8_t mod_in;                       /* 1021: SET > Function > MOD Input (drivers/mod_in.h): 0x5A USB, else MIC */
    uint8_t pad_j13r[2];                  /* 1022..1023: job 13 reserved (0) */
    /* 1024 SET > Function > 4 m Transmit (tx_guard.h tx_guard_set_4m):
     * TXG_4M_SAVED_UK or _EU, ON in that plan; anything else OFF */
    uint8_t m4_on;
    uint8_t upd_beta;                     /* 1025 SET > Online Update's BETA BUILDS: 1 ON, anything else OFF */
    uint16_t wspr_hop;                    /* 1026 WSPR's HOP bands (app/wspr_hop.h wspr_hop_from_saved): 0 the ten HF bands */
    uint8_t pad_j15[4];                   /* 1028..1031: job 15 */
    /* 1032..1034 (job 16): SET > Function > TX Delay, one nibble a band
     * group (TXG_DLY_*: HF 0x0F of the first, 50 0xF0, 70, 144, 430):
     * 1..5 10 15 20 25 30 ms, anything else (every file before it, a
     * reset) OFF */
    uint8_t tx_delay[3];
    uint8_t us_class;                     /* 1035: SET > Function > US License Class (tx_guard.h TXG_CLASS_*): 0 none,
                                             1 Technician .. 4 Extra; anything else none */
    /* 1036..1079 SET > Tone Control/TBW > TX EQ (drivers/tx_eq.h): 1 ON,
     * anything else OFF; the profile; the user's bands, a 0 in tx_eq_hz and
     * tx_eq_q the band's default */
    uint8_t tx_eq_on, tx_eq_prof;
    uint8_t xvert_on;                     /* 1038: TXG_XV_SAVED_ON a transverter is on (app/xvert_run.c), anything else none */
    uint8_t tx_cessb;                     /* 1039: TX EQ's CESSB: 1 ON, anything else OFF (drivers/tx_eq.h) */
    uint16_t tx_eq_hz[10];                /* 1040 */
    int8_t tx_eq_gain[10];                /* 1060: half dB */
    uint8_t tx_eq_q[10];                  /* 1070: twentieths */
    /* 1080..1095 SCAN > SCANNER's SOURCE (app/scanner.h struct scanner_src,
     * scanner_saved_store): what is scanned, SCNR_SRC_* (0, every file
     * before it: SCANNER.CSV), and the band last typed: its mode
     * (RADIO_* + 1, 0 none), edges in Hz and step in thirds of a hertz */
    uint8_t scan_src, scan_band_mode;
    uint8_t pad_scan[2];                  /* reserved: saved as 0 */
    uint32_t scan_band_lo;                /* 1084 */
    uint32_t scan_band_hi;                /* 1088 */
    uint32_t scan_band_step3;             /* 1092 */
    /* 1096..1159 SET > Time Set > NTP Function (app/qso_ntp.h): the server the
     * owner chose or typed ("": none chosen), and ON exactly NTP_SAVED_ON (0,
     * every file before it, and any other value: OFF) */
    char ntp_host[63];
    uint8_t ntp_on;                       /* 1159 */
};
#define NTP_SAVED_ON 0x5A


/* the chip's watchdog asked for: byte 349 exactly 1, like Transmit (byte
 * 344); any other value (a damaged byte) leaves it off, so it cannot
 * reset the radio into the stock firmware */
static inline int settings_hw_wdt_on(const struct settings *s)
{
    return s->hw_wdt == 1;
}

/* the hotspot's XCODE (byte 870) ON: exactly this value, so no other
 * branch's byte and no older file (hs-transcode's own had 1 at 864) can
 * turn on a path that puts transcoded calls on the air */
#define HSX_XCODE_ON 0x5A
#define HSX_RF_AUTO 0x5A                /* hsx_rf_auto: AUTO; else FIXED */
#define HSX_LINKS_2 0xB2                /* hsx_links: two networks; else ... */
#define HSX_LINKS_3 0xB3                /* three; else one */
#define HSX_TG_PRIVATE 0x80000000u      /* older firmware reads it as out of range: none */
static inline uint32_t settings_hsx_tg_id(const struct settings *s)
{
    return s->hsx_tg & ~HSX_TG_PRIVATE;
}
static inline int settings_hsx_tg_private(const struct settings *s)
{
    return (s->hsx_tg & HSX_TG_PRIVATE) != 0;
}
static inline int settings_hsx_xcode_on(const struct settings *s)
{
    return s->hsx_xcode == HSX_XCODE_ON;
}
static inline int settings_hsx_rf_auto(const struct settings *s)
{
    return s->hsx_rf_auto == HSX_RF_AUTO;
}

/* byte 933 (lang_card): the card's language chosen, exactly this value */
#define LANG_SAVED_CARD 0x5A
/* byte 939 (setup_done): the setup wizard seen, exactly this value */
#define SETUP_DONE_SAVED 0x5A

/* the remote task, once the card is open: the newer good file, or the
 * defaults; counts this start */
void settings_load(void);
/* any task: 1 once settings_load has read the card (its file, or the
 * defaults for none) and the settings hold it; 0 before, and with no card */
int settings_ready(void);
/* any task's, or 0: the settings as the file is to have them, called on the
 * copy about to be written (never in one loaded: settings_held), in a
 * critical section. app/cp_tune.c's: on a code plug channel the operator's
 * own, not the channel's */
extern void (*volatile settings_card)(struct settings *s);
/* the settings into the older file; 0 or an E_ code. When the program
 * stops (switching off, "boot"), from the task that owns the card or with
 * the others stopped. */
int settings_flush(void);                /* settings_save if a change is not on the card yet: an app going back */
int settings_save(void);
void settings_get(struct settings *s);  /* any task */
/* any task; a change is saved SAVE_DELAY_MS after the last one
 * (settings_poll), and when the program stops */
void settings_set(const struct settings *s);
/* Any task: @n bytes of the settings from byte @off into @dst, under
 * settings_get's lock: one field read without a whole struct settings
 * (960 bytes) on the caller's stack or kept static for it. Bytes past the
 * struct are not read. SETTINGS_FIELD names the field, its size checked
 * against @dst's at compile time: SETTINGS_FIELD(fd_node, &node). */
void settings_read(size_t off, void *dst, size_t n);
#define SETTINGS_FIELD(field, dst) do { \
        _Static_assert(sizeof *(dst) == sizeof ((struct settings *)0)->field, \
                       "SETTINGS_FIELD: " #field " and its copy differ in size"); \
        settings_read(offsetof(struct settings, field), (dst), sizeof *(dst)); \
    } while (0)
/* Any task: @fn(the settings, @arg) under settings_get's lock, a
 * read-modify-write without a copy of the struct. @fn returns nonzero when
 * it changed something: saved then as after settings_set. It must be short
 * and call nothing (interrupts are off). The DV call then follows as after
 * settings_set; while the copy is held (settings_held) @fn is not called
 * and nothing changes, as settings_set takes nothing then. */
void settings_update(int (*fn)(struct settings *s, void *arg), void *arg);
/* the remote task, between transfers: a change left alone that long
 * goes to the card */
void settings_poll(void);
#define SETTINGS_SAVE_DELAY_MS 5000
void settings_info(void);               /* a line for "info" */

/* One call for everything (docs/SETTINGS_MAP.md byte 862). While the DV
 * call follows (!@s->dv_call_own), set @s->my_call, the call the DV modes
 * read, to @s->ft8_call when that is a DV call (1 to 8 characters), else
 * "". Does nothing when the operator owns the DV call. settings_set runs
 * it, so the mirror holds after any change to either call. */
void settings_dv_call_follow(struct settings *s);
/* At load, decide an older file's dv_call_own (which read 0 for want of
 * the byte): a non-empty my_call that differs from the followed ft8_call
 * was the operator's own DV call, so it is kept (dv_call_own := 1); else
 * the call follows. Then settings_dv_call_follow. */
void settings_dv_call_migrate(struct settings *s);

/* A copy kept apart (SET > SD Card), in the files' layout; the remote
 * task. _save: the settings now into it, 0 or an E_ code (E_UNUSABLE: a
 * file of that name that is not a settings file, left alone). _load: the
 * copy becomes the settings and is saved; from then on, until the program
 * starts again, changes are not taken (the running radio's would go over
 * it). 0 or an E_ code (E_NOFILE: no copy). */
int settings_copy_save(void);
int settings_copy_load(void);
/* SET > Others > Reset: every setting back to its fresh-install default,
 * Transmit OFF (it can never leave it ON), the start count kept. Saved at
 * the remote task's next turn. RAM only, so always 0. Any task. */
int settings_reset(void);
/* A file sent by the console's "put", @size bytes at @file, before it is
 * written: a good settings file, whatever its name, has its Transmit turned
 * OFF (1; the CRC made again), so that nobody away from the radio turns it
 * ON through the card. The rest of it stays; anything else is left, 0. */
int settings_put(uint8_t *file, uint32_t size);         /* remote/settings_put.c */
#define SETTINGS_HEADER 20              /* the file: "IC705SET", version, data size, count, CRC-32 */
int settings_held(void);                /* 1: the copy was loaded, used at the next start */

#endif
