# SETTINGS.BIN: the byte map (int17)

`\IC-705\SETTINGS.BIN` and `SETTINGS.BAK` (`src/rtos/settings.c`): a
20-byte header (`"IC705SET"`, u16 version, u16 size, u32 count, u32
CRC-32), then `struct settings` (`src/rtos/settings.h`). int17 writes
**version 3**, 1160 bytes of data (1180 with the header; the file buffer is
1536 bytes, checked at build time; 1160 is a multiple of 4). Of the jobs'
block at its end, 972..1035, only what is in use is written: the file ends
after the last 4-byte line that is not all 0, and with none in use it is
beta.2 to beta.4's 972 (992 with the header), which reads the block 0 (see
"Going back" below). Before xitbcl's
bytes 940..971 (dTX, SPLIT, Busy Lockout, D-STAR's TX message) it wrote
888 (908 with the header): such a file reads them 0, all OFF and no
message; nor the tone squelch's 888..895 (branch ctcss, whose own
layout had them at 952..959: moved here at the integration, 2026-12-23),
which read 0: OFF, 88.5 Hz, 023 N; nor VOX's 896..898 (branch voxbk, 874..876
there: moved here at the integration), which read 0, each its default. Before FM/DV duplex's bytes 876..887 it wrote 876 (896 with the
header): such a file reads them 0, SIMPLEX, the Auto Repeater's default
and each band's default offset. Before the
800 MHz option's byte 872 it wrote 864 (884 with the header); the SHARC's
receive options (sharc-rx, 864..869) read 0 from such a file, each its default. int17 itself
wrote 860 (the same version 3, before WEATHER's byte 860 and PSKReporter's
861 were appended: such a file reads both 0, US units and PSKReporter OFF; until 2026-12-22 a 0 here meant ON).
int16 wrote version 2, 728 bytes. With rx800-fix (the 800 MHz receive
option's byte at 872) the data is 876 bytes (896 with the header), still
version 3: files of 864 or more read whole up to their own size, the rest 0.

| Bytes | What | Where it came from | Older file / reset reads |
|---|---|---|---|
| 0..399 | the common layout (radio, screen, the transmit band plan 313 (below), Transmit 344 (0xA7 = left ON since 2026-12-26; anything else, older builds' 1 too, OFF), Max TX Power 345, 346 not used (Auto TX minutes until 2026-12-29), FPGA 348 (default Open705's, 1; a file's own byte kept), watchdog 349, Web PTT 399 ...) | master | as before |
| 400..411 | FIELD DAY node and last entry (400..407), FUNCTION > COMP (408), padding | master | 0: none, COMP OFF |
| 412..423 | upstream's CW keyer and battery bars (va3bpf 9bd89ef), padding 422..423 | upstream-1218, renumbered past ours | 0: the keyer's defaults, battery as % |
| 424..463 | SET > DV Modes' transmit settings (DMR TG/contact/CC, YSF DG-ID/destination, P25 NAC/TG, NXDN RAN/group, M17 CAN/destination) | tx-dv (412..451 there) | 0: the values upstream always sent |
| 464..615 | MENU > DV > DV GW, the hotspot: network, RF modes, RELAY, RF TX, frequency, TG, CC, ESSID, TX mode, time-out, server, port, module, slot, password (524, never logged or shown), options, hang time 612, POSITION 613 (exactly 1: GPS), RF MODE 614 (exactly 0x5A: AUTO; else FIXED), NETWORKS 615 (exactly 0xB2 two, 0xB3 three; else one; the servers of the second and third are the card's HOTSPOT.TXT) | hotspot (412..563 there) | 0: DExtra, nothing answered, RELAY and RF TX off, no position, FIXED RF mode, one network |
| 616..639 | SET > Voice Modes: each mode's AGC (616..621) and filter (622..629), NB/NR/notch as left (630), at start (631), dPMR voice/polarity/channel (632..634), padding 635..639 | cloud/settings-voice (450..468 there) | 0: each mode's default |
| 640..727 | the data pages' own choices (RTTY, CW decoder, PSK, Hell, NAVTEX (its SCAN channels in 660, bits 26..28), SSTV, ACARS, AIS, POCSAG, POTA, RPT DIR, SCOUT, KEYER cut), app/dig_cfg.h | cloud/settings-digital (600..687 there) | 0: each page's default |
| 728..759 | SET > Display > Start-up Morse: 728 OFF (1) / ON (2; 0, the default, ON too), 729..759 its text (30 characters, NUL-ended, {MYCALL} kept as a token; "" the default "HAPPY HOLIDAYS DE {MYCALL}"), app/startup_cw.h | xmas-morse | 0: ON, the default text (plays on Dec 24-25 only) |
| 760..775 | SET > Voice Modes, second pass: WFM mono (760, exactly 1), SSB TX bandwidth (761, TBW + 1; 0 MID), padding 762..763, DMR RX group list (764..775, three more talk groups) | cloud/settings-voice2 (728..743 there) | 0: stereo, MID, no extra talk groups |
| 776..811 | the data pages' second pass (app/dig_cfg2.h): FT8 TX offset 776 and mode 778, Olivia mode 779 and centre 780, ARDOP bandwidth 782 and target 784..794, Winlink route 795 and ARDOP gateway 796..806 (never the password), APRS TIMER minutes 807, KEYER NR 808..811 | cloud/settings-digital2 (800..835 there) | 0: each page's default |
| 812..855 | APRS beacon words (console `aprs set`): SSID 812, path 813, symbol 814, padding 815, comment 816..852; 853, 854 the FT8 page's VIEW (`ft8_view`, app/ft8_list.h: 0, 0 the newest first, all shown; the top bit, no flags and countries); padding 855 | cloud/settings-digital2 (836..879 there) | 0: the frame as always sent (-7, WIDE1-1,WIDE2-1, `/[`, "ShackBox") |
| 856..859 | NAVTEX tone centre 856, WL GATEWAYS BAND 858 and MODE 859 filters | cloud/settings-digital2 (880..883 there) | 0: 1000 Hz, all bands, all modes |
| 860..863 | MENU > MAPS > WEATHER's units 860 (`SBX_WX_UNIT_*` bits, each set metric; docs/WEATHER.md), SET > Function > PSKReporter 861 (app/pskrep.h: 2 ON, anything else OFF; until 2026-12-22 it was 0 ON, 1 OFF), DV call follows My Station 862 (`dv_call_own`: 0 following, non-zero the operator's own DV call; see below), padding 863 | int17-pages (860) and pskreporter-send (which had PSKReporter at 860; int18 moved it to 861); cloud/my-call (862, was the first padding byte) | 0: F, mph, inHg, mi; PSKReporter OFF (Bruce's default since 2026-12-22: off until it is set up); the DV call follows My Station |
| 864..867 | SET > Voice Modes, the SHARC's receive options (docs/SHARC_RX.md): WFM de-emphasis 864 (1 75 us, 2 50 us, anything else AUTO: by the region), the noise blanker's LEVEL 865 and WIDTH 866 (the value + 1, 0..100) and DEPTH 867 (1..10) | sharc-rx | 0: AUTO (75 us on the US plan, 50 us elsewhere); NB LEVEL 50 %, WIDTH 50, DEPTH 8 (stock's 24077F80) |
| 868..869 | SET > Voice Modes, NR's level 868 (the level + 1, 0..15; docs/SHARC_RX.md), the transmit monitor 869 (exactly 1 ON; its level MULTI's `monitor`) | sharc-rx | 0: level 4, stock's default (46000004); monitor OFF |
| 870..871 | DV GW > SETUP > RF > XCODE 870 (`hsx_xcode`: exactly `HSX_XCODE_ON` 0x5A ON, anything else OFF; other-codec hotspot calls transcoded and so put on the air through tx_guard, docs/HOTSPOT.md "Transcoding"), FreeDV's sub-mode 871 (`fdv_mode`, modes/fdv.h FDV_*: 0 700D, 1 700E, 2 1600; FIL in FreeDV, console `voc fdv`; radio_fdv_mode takes only 0..2, anything else 700D; only which modem: FreeDV transmit stays bench-locked in tx_guard; upstream-1222 had it at 864, moved 2026-12-22 at its merge, `test_settings` `test_fdv_mode_byte`) | hs-transcode (864 there, ON as 1; moved 2026-12-22 at its merge with libs-1222) | 0: OFF (nothing transcoded, other-codec calls refused as before; P25 not a TX MODE). The hs-transcode branch's own files (868 bytes, 1 at 864) read OFF too |
| 872..875 | SET > Function > 800 MHz RX 872 (drivers/rx800.h: exactly 0x5A ON, anything else OFF; only read by an `RX800=1` build), SET > Function > Heard Map 873 (`heard`, app/heard.h: exactly `HEARD_SAVED_ON` 0x5A ON, anything else OFF; who heard our call, fetched over Wi-Fi, receive only), padding 874..875 | cloud/rx800-build (864 there; moved 2026-12-22 by the review, rx800-fix); Heard Map: cloud/heard-fetch (864 there, ON as 1; moved 2026-12-22 at its merge with libs-1222) | 0: OFF. The heard-fetch branch's own files (868 bytes, 1 at 864) read Heard Map OFF (`test_settings` `test_heard_byte`) |
| 876..887 | FM/DV duplex (drivers/duplex.h): the DUP setting 876 (exactly `DUP_SAVED_MINUS` 0xD1 DUP-, exactly `DUP_SAVED_PLUS` 0xD2 DUP+; anything else SIMPLEX), the Auto Repeater 877 (exactly 0xA0 OFF, exactly 0xA1 ON, anything else the default: ON on the US plan, OFF elsewhere), each band's offset in kHz 878..885 (u16 each: 10 m, 6 m, 2 m, 70 cm; 0 or over the band's most, its default 100 kHz, 1 MHz, 600 kHz, 5 MHz), padding 886..887. Only where FM/DV voice transmits: tx_guard judges the transmit frequency | duplex (2026-12-23, on bench-1223) | 0: SIMPLEX, the Auto Repeater's default, the default offsets (`test_duplex` `saved`, `test_settings` `test_dup_bytes`) |
| 888..895 | FM's tone squelch (drivers/tone_sql.h, docs/TONE_SQUELCH.md; FUNCTION > TONE, MULTI's TONE in FM, console `tone`): the mode 888 (exactly 0xC1 TONE, 0xC2 TSQL, 0xC3 DTCS; anything else OFF), the CTCSS tone 889 (its index + 1, 1..50; anything else 88.5 Hz), the DCS code 890..891 (u16, the code's octal value, one of the 104; anything else 023), DCS reversed 892 (exactly 0x5A R, anything else N), padding 893..895. Changes only the sound of an FM transmission tx_guard allowed and when FM's audio opens; never keys | ctcss (952..959 there; moved at the integration, 2026-12-23) | 0: OFF, 88.5 Hz, 023 N (`test_settings` `test_tone_bytes`; the xitbcl layout's files had 0 here) |
| 896..899 | SET > Function > VOX GAIN 896 and ANTI VOX 897 (the % + 1, 0..100), VOX DELAY 898 (0.1 s steps + 1, 0..20), drivers/vox.h; anything out of range reads the default. VOX itself is never saved (OFF at every start). Padding 899 | voxbk (#118, 2026-12-23; 874..876 there, moved after the tone squelch's at the integration) | 0: stock's 50 %, 50 %, 0.2 s (`test_settings` `test_vox_bytes`; the voxbk branch's own files, VOX at 874..876, read the defaults, their 876 SIMPLEX) |
| 900..900 | SET > Function "Log FT8 without asking" (`ft8_log_ask`, app/ft8_ui.c): 1 ON (a finished FT8/FT4 contact saved to the log at once), 0 OFF (the one-touch entry card asks first; the default and every older file). Taken from the START of the free range. Only logs a contact: never transmits, the power or the band plan | cloud/b4-log-entry (2026-12-25) | 0: OFF, the card asks (`test_settings`) |
| 901..901 | SET > Function "Needed marks" (`needed_marks`, app/needed.h): exactly `NEEDED_SAVED_ON` 0x5A ON (flag needed stations on every list; ~38 kB lent from the heap while on), anything else OFF (the default, a reset, every older file: no mark, no RAM). Taken from the START of the free range. Reads the logbook only: never transmits or tunes | cloud/b4-log-needed (2026-12-25) | 0: OFF (`test_settings` `test_needed_bytes`) |
| 902..902 | SET > Function "Needed sound" (`needed_sound`, needed.h): exactly `NEEDED_SAVED_ON` 0x5A ON (a short alert for a new one), anything else OFF (the default). Speaker only; never while transmitting | cloud/b4-log-needed (2026-12-25) | 0: OFF (`test_settings` `test_needed_bytes`) |
| 903..903 | DV GW > SETUP > LINKS > TX POWER (`hsx_tx_pct`, tx_guard.h): the hotspot's own power ceiling, 1..100 %; 0 and anything else 1 %. Never above Max TX Power | b4-rc-voc (2026-12-26) | 0 (1 %) |
| 904..911 | the clock chip (app/utc_clock.h): its own time less UTC, seconds, as the GPS last showed it (`rtc_off`, i32, 904), and that UTC (`rtc_off_at`, Unix seconds, u32, 908). 908 outside 2025..2099: not known, the chip's time is not used. Read by the clocks shown, the logbook ("check time") and the start-up Morse; by nothing that transmits | clock-chip (2026-12-25) | 0: not known until the GPS has a fix once |
| 912..920 | the hotspot's DMR passwords, which server each is for (app/hs_pass.h): fingerprints of the server's name and port (never of a password; the low bit 1: typed for it, not sent yet) for the one typed in SETUP (`hsx_pass_srv`, u32, 912) and HOTSPOT.TXT's `DMR_PASSWORD=` (`hsx_card_srv`, u32, 916), and the network SERVER was set for (`hsx_host_net`, 920) | hotspot-wire (2026-12-26) | 0: not bound, the passwords are the present server's, as before (`test_hs_pass`) |
| 921..921 | the tag of the LOGSEND.CFG this radio wrote last (`logsend_set`), 1..255, another at each change: LOG SEND's switches on a card count only while the file has the same tag; 0 or another: they are all OFF whatever the card says. Never read as a power (`test_settings` `test_batt_power`) | logsend-radio (2026-12-26) | 0: OFF (`test_logsend_flow`) |
| 922..922 | SET > Function > Max TX Power (Batt) (`tx_max_batt_pct`, tx_guard.h): the ceiling without external DC, 1..50 % (50 % is 5 W); 0 and anything else 50 %. Never above Max TX Power (345) | b4-txsafe (2026-12-26) | 0: 50 %, the most there is (`test_settings` `test_batt_power`) |
| 923..923 | SET > WLAN Set > Root certificates (`wifi_roots`, wifi/wifi_roots.h): exactly `WIFI_ROOTS_ON` 0x5A ON (six public root certificates written to the Wi-Fi module's own storage, and the one for its host used on a link that must be checked), anything else OFF (the default): nothing is written and none is used. Never read as a power (`test_batt_power`) | b4-lotw-root (2026-12-26) | 0: OFF (`test_wifi_roots`) |
| 924..927 | a CRC-32 of the code plug channel the radio is on (`cp_crc`, u32, app/cp_tune.h): at a start the channel is picked again only if CODEPLUG.BIN still has it unchanged. Read only with `cp_ch` | codeplug-radio (2026-12-25) | 0 (`test_settings` `test_cp_bytes`) |
| 928..929 | the code plug channel the radio is on (`cp_ch`, u16): 1..10000; anything else none, the operator's own VFO. The file has the VFO's own frequency, mode and settings beside it, never the channel's (`settings_card`), and it never gives a transmit: Transmit is byte 344's alone, and nothing keys by itself at a start. `settings_set` never changes the two; a saved copy of the settings has 0 | codeplug-radio (2026-12-25) | 0: the VFO (every older file, `test_settings` `test_cp_bytes`) |
| 930..930 | MENU > TOOLS > TUNER, the antenna tuner's type (`tuner_type`, app/tuner.h): exactly `TUNER_SAVED_ATU10` 0xC5 the ATU-10, anything else OFF. It never keys anything: TUNE is locked in this build (docs/TUNER_ATU10.md) | rc2-atu10 (2026-12-27) | 0: OFF (`test_settings` `test_tuner_bytes`) |
| 931..931 | the tune power (`tuner_power`, app/tuner.h): 0xE1..0xE3 1..3 W; anything else 2 W. Only ever a lower limit: RF POWER, Max TX Power and the battery's limit hold too (`tuner_pct`) | rc2-atu10 (2026-12-27) | 0: 2 W (`test_settings` `test_tuner_bytes`) |
| 932..932 | SET > Function > Call Alert (`call_alert`, app/call_alert.h `ca_set_of`): exactly `CA_SAVED_OFF` 0xA0 OFF, exactly `CA_SAVED_QUIET` 0xA1 shown and listed without the beep, anything else ON. The screen and the speaker only, never transmits. Taken from the end of the free range | b4-call-alert (2026-12-26) | 0: ON (`test_settings` `test_call_alert_byte`) |
| 933..933 | SET > Display > Language (`lang_card`, app/lang_card.h): exactly `LANG_SAVED_CARD` 0x5A the card's `\IC-705\LANG.TXT` from the next start; anything else English. Taken from the end of the free range, below the sleep branch's 934..938 | b3fix (2026-12-24) | 0: English (every older file, a reset) |
| 934..938 | SET > Function's power save rows (app/sleep.h, issue #127): Sleep 934 (`sleep_code`: 0xB1..0xB5, the time's index + 1, 1/2/5/10/30 min), Dim 935 (`dim_code`: 0xD1..0xD3, 15/30/60 s), Wi-Fi 936, Bluetooth 937 and GPS 938 off while asleep on the battery (`nap_wifi`, `nap_bt`, `nap_gps`: exactly `SLEEP_SAVED_ON` 0x5A ON); any other value OFF. Taken from the END of the free range (before the wizard's 939) so 900.. stay free. Only the screen and those three modules: never transmit, the power or the receiver | sleep (2026-12-24) | 0: all OFF, nothing changes for a file from before (`test_settings` `test_sleep_bytes`, `test_sleep`) |
| 939..939 | the first-run setup wizard seen (`setup_done`, app/setup_wiz.h; SET > Setup Wizard): exactly `SETUP_DONE_SAVED` 0x5A seen (finished, skipped or left), anything else shows it once at the next start. Taken from the END of the free range so 900.. stay free. Only opens a page: never turns transmit on, changes the power or widens the band plan | setup-wizard (2026-12-24) | 0: not seen, so every older file shows the wizard once (`test_settings` `test_setup_done_byte`) |
| 940..951 | dTX / XIT 940 (`dtx_on`, drivers/txfreq.h: exactly `TXF_SAVED_ON` 0x5A ON, anything else OFF; the RIT/dTX offset itself is not saved), SPLIT 941 (`split_on`, the same rule), padding 942..943, SPLIT's TX frequency 944..947 (`split_hz`, Hz; 0 or over 470 MHz not set; read only with SPLIT ON, and SPLIT turned on starts it at the shown frequency unless it is in the same band), SET > Function > Busy Lockout 948 (`bcl_on`, drivers/tx_guard.h: exactly `TXG_BCL_SAVED_ON` 0x5A ON; only refuses), padding 949..951 | xitbcl (2026-12-23, issues #119 and #121) | 0: dTX, SPLIT and Busy Lockout OFF, no split frequency (`test_settings` `test_xitbcl_bytes`) |
| 952..971 | SET > DV My Station > TX Message 952..971 (`dstar_tx_msg`: D-STAR's 20-character slow-data message, printable ASCII, NUL or space padded, not NUL-ended when full) | xitbcl (2026-12-23, issue #123) | 0: no message (the slow data carries the header only, as before) |
| 972..972 | SET > Display > Meter Peak Hold (`meter_hold_off`): 1 OFF, anything else ON | rc.3 (2026-12-28) | 0 (`test_settings` `test_job_block`) |
| 973..973 | SET > Function > Beep Level (`beep_level`, app/beep.h): 1..5 is 20..100 %, anything else OFF | rc.3 (2026-12-28) | 0 (`test_settings` `test_job_block`) |
| 974..974 | SET > DV Set > Standby Beep (`standby_beep`, app/beep.h): 1 ON, anything else OFF | rc.3 (2026-12-28) | 0 (`test_settings` `test_job_block`) |
| 975..975 | SET > Display > NEEDLE (`needle_meter`): 1 the needle meter on the main screen, anything else the bar | rc.3 (2026-12-28) | 0 (`test_settings` `test_job_block`) |
| 976..979 | the VFO the radio is not on, its frequency in Hz (`vfo_b_hz`, app/vfo_ab.h): 0 never set; one the radio cannot tune reads as that | rc.3 (2026-12-28) | 0 (`test_settings` `test_job_block`) |
| 980..980 | its mode + 1 (`vfo_b_mode`); 0 none | rc.3 (2026-12-28) | 0 (`test_settings` `test_job_block`) |
| 981..981 | `vfo_sel`: 1 the radio is on VFO B, anything else A | rc.3 (2026-12-28) | 0 (`test_settings` `test_job_block`) |
| 982..982 | SET > DV My Station > Send Position (`dprs_tx`, app/dprs_tx.h): ON only for `DPRS_SAVED_ON` (0x5A); 0 (the default, every older file, a reset) and any other value OFF. No position is in the settings | rc.3 (2026-12-29) | 0 (`test_settings` `test_job_block`, `test_dprs_tx`) |
| 983..983 | reserved (`pad_j03r`), 0 | rc.3 (2026-12-28) | 0 (`test_settings` `test_job_block`) |
| 984..984 | job 04 (`lookup_on`): SET > Function > Call Lookup, the station page's LOOK UP online (app/lookup_net.h). ON only for `LOOKUP_SAVED_ON` (0x5A); 0 (the default, every older file, a reset) and any other value OFF. No login is in the settings: LOOKUP.TXT on the card | rc1-04-call-lookup (2026-12-26) | 0 (`test_settings` `test_job_block`, `test_lookup_net`) |
| 985..987 | job 04 reserved (`pad_j04r`): saved as 0, a damaged value harmless | rc1-04-call-lookup (2026-12-26) | 0 (`test_settings` `test_job_block`) |
| 988..988 | job 05 (`dvref_auto`): the on-radio DVRef refresh master switch. ON only for `DVREF_AUTO_ON` (0xB4, app/dvref_cfg.h); 0 (the default, every older file, a reset) and any other value OFF. A new outbound service, OFF by default (docs/SERVICES.md). | rc1-05-pskrep-lists (2026-12-26) | 0 (`test_settings` `test_job_block`, `test_dvref_cfg`) |
| 989..989 | job 05 (`dvref_lists`): which DVRef lists to refresh, a bit per `dvdir::refresh::List` (0 YSF, 1 DMR, 2 M17, 3 P25, 4 NXDN); high bits ignored. 0 = none (safe even with the master ON). | rc1-05-pskrep-lists (2026-12-26) | 0 (`test_dvref_cfg`) |
| 990..991 | job 05 (`pad_j05r`): reserved, 0 | rc1-05-pskrep-lists (2026-12-26) | 0 (`test_settings` `test_job_block`) |
| 992..998 | SCOPE SET (`scope_look`, `ui/scope_look.h` `SLK_*`), a byte each: color gain (-4..8), waterfall speed, palette, spectrum height, average, trace, peak hold; 0 as it always was, a value out of range the default | rc.3 (2026-12-28) | 0 (`test_settings` `test_job_block`) |
| 999..999 | cross-band split (`split_xband`, `drivers/txfreq.h`): `5A` ON, `5B` TRACK, anything else OFF | rc.3 |
| 1000..1000 | the battery pack (`batt_pack`, app/battery_est.h): 0 BP-272, 1 BP-307 | rc.3 | 0 (`test_settings` `test_job_block`) |
| 1001..1001 | SET > Function > Picture Alert (`pic_alert`, app/pic_alert_ui.h; read as 932, `ca_set_of`): exactly `CA_SAVED_OFF` 0xA0 OFF, exactly `CA_SAVED_QUIET` 0xA1 shown without the beep, anything else ON. The screen and the speaker only, never transmits | rc.3 | 0: ON (`test_settings` `test_pic_alert_byte`) |
| 1002..1003 | free (`pad_j08`): saved as 0 | b4-stockrest (2026-12-26) | 0 |
| 1004..1007 | `pad_j09` (job 09, Presets): not used. Presets, including their mode settings, live in `\SHACKBOX\CONFIG\PRESETS.TXT` on the card, not in the settings; this stays 0 | b4-stockrest (2026-12-26) | 0 (`test_settings` `test_job_block`) |
| 1008..1011 | kept for job 10 of docs/cloud/RC1_JOBS.md (`pad_j10`): its fields replace this line, together 4 bytes; saved as 0, a damaged value harmless | b4-stockrest (2026-12-26) | 0 (`test_settings` `test_job_block`) |
| 1012..1012 | `aprs_map`: the APRS page opens on its map, 1, else on the list (`aprs_map_card.c`, console `aprs map on\|off`); until rc.3 the street map behind the radar, 1 ON | cloud/rc1-11-street-map (2026-12-26) | 0 (`test_settings` `test_job_block`) |
| 1013..1015 | kept for job 11 of docs/cloud/RC1_JOBS.md (`pad_j11r`): spare, 3 bytes; saved as 0, a damaged value harmless | b4-stockrest (2026-12-26) | 0 (`test_settings` `test_job_block`) |
| 1016..1019 | job 12 themes and packs (`pad_j12`, `app/card_packs.c`): [0] icon pack choice (0 built-in icons, the only value this release — the icon renderer is the next step); [1] UI font pack, 0 use a valid `\SHACKBOX\FONTS` pack if present, 1 built-in fonts only; [2..3] free. Each byte saved as 0 by default, a damaged value harmless | cloud/rc1-12-themes-packs (2026-12-26) | 0 (`test_card_packs`, `test_job_block`) |
| 1020..1020 | job 13 of docs/cloud/RC1_JOBS.md (`mic_eq`): byte 1020 is the microphone EQ preset (0 Flat, 1 Presence, 2 Warm, 3 Custom), SET > Voice Modes (app/mic_eq.c); 0 default, a damaged value is Flat | rc1-13-mic-eq (2026-12-26) | 0 (`test_settings` `test_job_block`) |
| 1021..1021 | SET > Function > MOD Input (`mod_in`, drivers/mod_in.h): `5A` USB, the PC's sound with the PTT; anything else MIC | rc.3 | 0: MIC |
| 1022..1023 | job 13 (`pad_j13r`): reserved, 0 | rc1-13-mic-eq (2026-12-26) | 0 (`test_settings` `test_job_block`) |
| 1024..1027 | 1024 SET > Function > 4 m Transmit (`m4_on`, drivers/tx_guard.h: 0x5A ON in the UK plan, 0xA5 ON in Europe's, anything else OFF); 1025 SET > Online Update > BETA BUILDS (`upd_beta`: 1 ON, anything else OFF); 1026..1027 WSPR's HOP bands (`wspr_hop`, app/wspr_hop.h: the ticks XOR the default) | rc.3 | 0: OFF; the ten HF bands |
| 1028..1031 | kept for job 15 of docs/cloud/RC1_JOBS.md (`pad_j15`): its fields replace this line, together 4 bytes; saved as 0, a damaged value harmless | b4-stockrest (2026-12-26) | 0 (`test_settings` `test_job_block`) |
| 1032..1035 | SET > Function > TX Delay (`tx_delay`, 1032..1034; job 16 of docs/cloud/RC1_JOBS.md): one nibble a band group, HF the low one of 1032, 50 its high one, 70 and 144 in 1033, 430 the low one of 1034; 1..5 are 10, 15, 20, 25, 30 ms, anything else OFF; the high nibble of 1034 and 1035 (`pad_j16`) saved as 0. With one on, beta.0 to beta.4 refuse the file ("Going back") | b4-stockrest (2026-12-26) | 0: OFF |
| 1036..1037 | SET > Tone Control/TBW > TX EQ (`tx_eq_on` 1036: 1 ON; `tx_eq_prof` 1037: 0 the user's, 1 N6MUD; drivers/tx_eq.h) | rc.4 (2026-12-29) | 0: OFF (`test_tx_eq`) |
| 1038..1038 | SET > Function > Transverter (`xvert_on`, app/xvert_run.h): `TXG_XV_SAVED_ON` (0x5A) one was on, so nothing transmits after a start until ACCEPT or OFF; anything else none | rc.4 (2026-12-29) | 0: none (`test_xvert_run`) |
| 1039..1039 | SET > Tone Control/TBW > TX EQ > CESSB (`tx_cessb`: 1 ON; drivers/tx_eq.h; locked) | rc.3 (2026-12-30) | 0: OFF (`test_tx_eq`) |
| 1040..1079 | TX EQ's own bands (`tx_eq_hz` 1040, `tx_eq_gain` 1060 in half dB, `tx_eq_q` 1070 in twentieths, ten each; drivers/tx_eq.h) | rc.4 (2026-12-29) | 0: flat (`test_tx_eq`) |
| 1080..1095 | SCAN > SCANNER's SOURCE (`scan_src` 1080: 0 SCANNER.CSV, 1 the memories, 2 the band, 3 and on a built-in set; `scan_band_mode` 1081, RADIO_* + 1; 1082..1083 reserved, 0; the band's edges in Hz 1084 and 1088, its step in thirds of a hertz 1092; app/scanner.h) | #261 (2027-01-01) | 0: SCANNER.CSV, no band (`test_scanner_src`) |
| 1096..1159 | SET > Time Set > NTP Function (`ntp_host` 1096..1158: the server chosen or typed, "" none; `ntp_on` 1159: 0x5A ON, anything else OFF; app/qso_ntp.h) | #306 (2027-01-02) | 0: OFF, no server (`test_udp_ntp`) |

Jobs 17 to 22 of docs/cloud/RC1_JOBS.md keep their state in a card file,
not in these bytes: **job 17 (JS8 inbox and relay)** keeps its notes in
`\SHACKBOX\CONFIG\JS8INBOX.BIN` (app/js8_inbox.c) and its relay switch in RAM, OFF
at every start, so it takes no settings byte.


**Merge order for the bytes after 863 (2026-12-22):** rx800-fix keeps its
byte at 872 with a distinctive ON value (0x5A), so it collides with none of
the others and no other branch's byte can read as ON. hs-transcode merged
second, at 870 (the Forward plan's byte), also with 0x5A as its only ON
value (XCODE puts transcoded calls on the air), so its own branch's files
(XCODE 1 at 864) and every other branch's read it OFF (`test_settings`
`test_xcode_byte`, `test_hs_set`). sharc-rx (864..869) and FreeDV (864 on upstream-1222, now 871)
moved to their Forward plan bytes when they merged, each with an old-file
test like `test_rx800_byte`; Heard Map (864 on heard-fetch) went to 873
with 0x5A as ON. If 870 or
872 ever has to move, keep 0x5A as the ON value.

The cloud branches' named padding (their `pad400`, and
cloud/settings-digital2's `pad728[72]` left for the voice pass) is not
taken: their fields follow the ones before them directly. Renumbered once,
at the int17 merge; nothing overlaps (`test_settings` checks every
offset and the size, and `tools/test_settings_bytes.py` checks that every
field's documented byte is where the compiler puts it, that offsets never
go backward, and that this table's ranges tile `0..size-1` with the
declared size).

## Forward plan: bytes 864 and up (not yet in master)

The struct ends at byte 863; **864 is the first free byte**. Several
in-flight branches each append a field there, so without one plan a merge
would put two different fields at 864. This is the agreed allocation and
the merge order. It is a plan, not the master layout: none of these fields
is in `struct settings` yet, and `src/rtos/settings.h`'s own byte map and
`test_settings_bytes.py` stay at size 864 until a branch lands and this
section's rows move up into the table above.

Merge order and final bytes (each branch is renumbered to the byte here,
in this order, so the ones already pushed do not need editing until they
are merged):

1. **sharc-rx** (SHARC receive-audio DSP settings; keeps 864..869, it is
   first):
   - `864` WFM de-emphasis (75 µs default / 50 µs)
   - `865` NB level, `866` NB depth, `867` NB width
   - `868` NR level
   - `869` MULTI monitor level
2. **hs-transcode** (hotspot cross-mode): `870` XCODE (cross-mode
   transcode; its branch had it at 864). MERGED at 870 (2026-12-22, with
   libs-1222): ON only as 0x5A (`HSX_XCODE_ON`), in the table above
3. **rx800** (merged first, from rx800-fix): `872` `rx800_on`, ON only
   as 0x5A (the 851.0-861.494 MHz receive-only option); 864..871 stay
   padding until the branches above land
4. **freedv** (FreeDV): `871` `fdv_mode` (its branch has it at 864,
   renumber to 871)

Then one padding block `873..875` to the struct's 4-byte end, so the final
size is **876** (version stays 3, a longer layout: an older or shorter
file zero-fills the new bytes, so each reads its OFF/default).

As of 2026-12-22 only `cloud/rx800-build` is pushed to origin and claims
byte 864; sharc-rx, hs-transcode and freedv-app are described by Bruce but
not yet on origin, so their field names above are provisional. When each
lands, the laptop renumbers that branch's bytes to the slot here (it never
reuses a lower byte, so no older file is misread), moves the field into the
table and into `settings.h`, bumps the declared size, and keeps
`test_settings_bytes.py` green.

### ON values that must be distinctive

A new byte past the current end reads 0 (OFF/default) from every older or
shorter file, so a plain `1`-means-ON byte is safe against older files. The
risk is a **cross-branch** file: a card saved by one branch's build has
that branch's field at the byte, which the merged build reads as whatever
field the plan put there. For anything that enables transmit or receive
outside the normal bands, use a distinctive ON value (e.g. `0x5A`), not
`1`, so a stray byte from a different field cannot switch it on:

- `rx800_on` (opens 470..900 MHz receive): at the merge, change its ON
  value from `RX800_ON = 1` to `0x5A`. Its branch writes byte 864 = 1; in
  the merged layout byte 864 is sharc-rx's WFM de-emphasis (a harmless
  receive-audio value), and `rx800_on` is at 871, which no current file
  has, so it reads 0 = off. The distinctive value guards against any later
  reshuffle as well. The US cellular segments (824..849, 869..894 MHz) stay
  blocked in `rx800.c` whatever the byte says.
- XCODE (`hsx_xcode`, 870): ON only as 0x5A (`HSX_XCODE_ON`). It does
  enable a transmit path (other-codec network calls transcoded and put on
  the air, P25 as a TX MODE; still only through `tx_guard`,
  TXG_SRC_HOTSPOT, and the bench lock), so it takes the distinctive value
  too: the hs-transcode branch's own files (1 at 864), a stray `1` from any
  branch and a full 0xFF file all read OFF (`test_xcode_byte`).
- `fdv_mode` and the sharc-rx audio bytes do **not** enable transmit or
  out-of-band receive (FreeDV keys only through `tx_guard`), so a plain
  `1`/index ON value is fine for them. A `cloud/rx800-build` card
  (868 bytes, byte 864 = 1) loaded on the merged build reads that `1` as
  WFM de-emphasis = 1 (50 µs), which is benign.

### Byte 862: the DV call follows My Station (cloud/my-call)

One call for everything (Bruce). DV My Station's call (`my_call`, byte
280, read by every DV mode) follows SET > My Station's call (`ft8_call`)
unless the operator has set a DV call of their own. `dv_call_own` 0 (every
file before it, and a reset): following, so `settings_set` keeps `my_call`
equal to `ft8_call` when that is a DV call (1 to 8 characters; a DV call
is at most 8), else empty. Non-zero: the operator's own DV call, kept in
`my_call` until it is cleared, when it follows again. The DV My Station
page (menu_ui.c MY_CALL) shows which (`from My Station` / `own`), starts
its editor empty while following, and sets the flag from what is entered
(a call is own; cleared, it follows). An older file has no byte 862 (reads
0): `settings_dv_call_migrate` keeps a `my_call` that differs from the
followed `ft8_call` as the operator's own, so a DV call set before this is
not lost; one equal to it, or empty, follows. The byte was the first of
the two padding bytes at 862..863; it is cloud/my-call's, renumbered if it
clashes at the merge. Tests: `test_settings` `test_dv_call` (follow, edit,
clear, own-equals-My-Station, save/read, old file distinct and equal,
empty My Station).

### Byte 313: the transmit band plan

Its meaning changed with tx-region-plans (int17): 0 is now "none chosen,
the radio's own plan from its destination code" (an E radio gets its
code's plan, the narrowest for a code not recognised); 1 Japan, 2 US,
3 UK, 4 EU (CEPT common), 5 the narrowest; anything else none chosen.
Until int17, 0 meant the US plan. Every older file has 0 there (it was
named padding before, and files before it are shorter), so an older file
gives a US radio the US plan as before and never gives any radio a plan
wider than before (`test_tx_guard`: "an old settings file ... never the
US one for a radio whose code says otherwise"). A J radio keeps Japan's
plan whatever the byte says.

## Versions

- **Version 1**: every build before int16 and every test branch. Those
  branches put different fields from byte 412 or 424 on (tx-dv's DV TX,
  the hotspot's, the voice branch's dPMR bytes at 466..468, where int16
  has the hotspot's RELAY and RF TX). So int16 reads a version 1 file
  only to byte 423 (`V1_KEEP`): the common layout and upstream's keyer;
  every field from 424 on starts at its default, Transmit as the file
  has it (OFF unless it was saved ON at 344, exactly as before).
  A hotspot-branch file's own bytes 412..423 do land in the keyer's
  fields (read as the file has them; nothing there keys or turns
  transmit on).
- **Version 2**: int16's layout (728 bytes), and branches that appended
  their own bytes at 728 with other meanings (cloud/settings-voice2 744,
  cloud/settings-digital2 884 bytes). int17 reads a version 2 file only
  to byte 727 (`V2_KEEP`), int16's whole layout, except a file of exactly
  760 bytes (`V2_MORSE`, the xmas-morse branch: its 728..759 are the
  Start-up Morse bytes exactly as here). Every field after that starts at
  its default; Transmit, Max TX Power and byte 313 as the file has them.
- **Version 3**: int17's layout, read whole. A later, longer layout is
  read up to our own size.
- **Builds before sharc-rx** read this 872-byte file as a later, longer
  layout of version 3, up to their own 864 bytes: everything but the
  SHARC's receive options (864 on), which they do not have.
- **Older builds and int17's file**: the size is 864 (int17 wrote 860;
  the two bytes after it, WEATHER's units and PSKReporter's, read 0 from
  such a file: US units, ON). int17 reads this file whole up to its own
  860 bytes (a later, longer layout of version 3), so going back keeps
  every setting but those two. The int17-pages and pskreporter-send
  branches each wrote an 864-byte file with their own byte at 860; neither
  was ever loaded on a radio (only int17's 860-byte file was), so int18
  reads such a file as its own layout (their 860 as the units, 861 as
  PSKReporter's; any value there is safe: units only, or a sending switch
  that still needs our call, a locator and the Wi-Fi). int16 reads any
  version from 2 on whole up to its own 728 bytes, which are laid out the
  same, so going back to int16 keeps its settings (the int17-only ones are
  lost). Builds whose buffer was 512 bytes refuse it (too big) and start
  on their defaults, Transmit OFF.

**Coming from Open705** (VA3BPF's releases, or the Sebradio fork): their
`SETTINGS.BIN` has the same mark, version 1, and the same bytes 0..128, but
other fields after them (the fork's CTCSS choice at 313 is our band plan
choice). `settings.c` `is_open705` knows such a file by its size (156, 212,
216, 224, 240, 260, 292, 332) or, at 312 and 316, which early ShackBox builds
wrote too, by its call sign. It keeps 0..128, the call, note, DMR, P25 and
NXDN IDs, RDS, the keyer and the battery display, and puts every other field
at its default: no band plan chosen, Transmit OFF, COMP OFF. A 312-byte file
with no call sign set is still read as ours (`test_settings`
`test_open705_file`).

**Going back** from a build with the jobs' block: beta.0 to beta.4 have a
1024-byte buffer and refuse a longer file (over 1004 bytes of data).

- Nothing of the block in use, or only lines 01 to 08: they read the file
  as before and, except beta.0, save the newer bytes back.
- A line from 09 on in use (not 0): both files are refused, so the older
  build starts on its defaults, Transmit OFF, and its saves replace the
  files. Before going back, put those settings on their defaults, or keep a
  copy of SETTINGS.BIN on the PC. Card apps built before this block do the
  same: the apps of one release go together.

Each job says in its own row what its line holds and that 0 is its default.
942..943 stay free (930..931 are the antenna tuner's since 2026-12-27).

Tests: `src/tests/test_settings.c` (every offset and the size;
`test_pskrep_byte`: int17's 860-byte version 3 file, a full-size file of
0xFF, older files of versions 1 and 2, the reset, OFF saved and read back; old files
of 0, 116, 344, 399, 400, 408, 412, 424, 464, 616, 640, 727, 728, 760
and 776 bytes, version 1 and 2, full of 0xFF where it matters, read with
the new fields 0 and Transmit not ON (`test_startup_cw_bytes`,
`test_voice2_fields`, `test_dig2_bytes`, `test_wx_units_byte`, which
also reads int17's 860-byte version 3 file); `test_sharc_rx_bytes`: version
1, 2 and 3 files up to 864 bytes and a version 2 file of 884, full of 0xFF,
read byte 864 as 0; `test_versions`: a voice-branch
and a hotspot-branch version 1 file, int16's version 2 file, version 2
files of 729..884 bytes (the cloud branches' among them) read to 728,
the 760-byte one with its Start-up Morse bytes, a version 3 file read
whole, and the version saved), `test_dig_cfg`, `test_dig_cfg2`,
`test_voice_set`, `test_dv_filter`, `test_hs_set`, `test_fpga_choice`
(the struct's size), `test_tx_guard` (byte 313), and
`tools/test_settings_bytes.py` (the layout parsed from `settings.h` against
every field's documented byte and against this file's table and size).
