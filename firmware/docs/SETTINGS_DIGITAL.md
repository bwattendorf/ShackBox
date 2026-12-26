# Settings pass: data modes and every non-voice page

Branch `cloud/settings-digital2` (2026-12-20), the settings pass of
CLAUDE.md ("Settings pass for every mode"). Voice modes (SSB/AM/FM/WFM, DV
audio) are `cloud/settings-voice2`'s, not here.

Audit from reading the code on master b3469f4 (int16.3). Nothing here ran
on a radio. A setting that is saved but read by nothing counts as a bug.

**Where things are kept**

- `S nnn`: byte nnn of `struct settings` (`src/rtos/settings.h`,
  `\IC-705\SETTINGS.BIN`, docs/SETTINGS_MAP.md).
- `dig_cfg`: bytes 640..727, the first settings pass (cloud/settings-digital,
  renumbered in int16), read and written only by `app/dig_cfg.c`. That
  branch's code reached master in int16, its doc did not; this file is the
  doc for both passes.
- `dig_cfg2`: **new on this branch**, bytes **776..859 since int17**
  (800..883 on the branch, after its padding 728..799 for
  cloud/settings-voice2; renumbered at the int17 merge, the padding
  dropped: docs/SETTINGS_MAP.md), written only by `app/dig_cfg2.c`. The
  task's "bytes 600 and up" was taken by int16's renumbering before this
  branch started.
- card file: a file on the SD card (counts as saved).
- RAM: kept only while the radio is on, lost at every start.

## Data modes

| Mode / page | Setting | Where set | Default | Saved | Read by | Missing / note |
|---|---|---|---|---|---|---|
| RTTY | mark tone | waterfall / MULTI | 2125 Hz | dig_cfg S 640 | RX, rtty_tx | |
| | shift 170/200/425/850 | SHIFT key | 170 | dig_cfg S 642 | RX, TX | |
| | baud 45.45/50/75 | BAUD key | 45.45 | dig_cfg S 643 | RX, TX | |
| | REV | key | OFF | dig_cfg S 644 | RX, TX | |
| | unshift on space | key | ON | dig_cfg S 645 | RX | |
| | TPF | MULTI | OFF | S `tpf` | radio | |
| | TX macros / CQ text | nowhere | | | | missing |
| CW decoder | pitch | waterfall / MULTI | SET's CW pitch, else 600 | dig_cfg S 646 | decoder | |
| | PITCH AUTO | key | ON | dig_cfg S 648 | decoder | |
| | squelch, WPM lock, LOCK/Q | nowhere | | | | missing (ideas list) |
| CW keyer | type, paddle reverse, iambic A/B, ratio, rise, side tone, BK-IN, delay | MENU > KEYER SET, FUNCTION, MULTI | radio_key's | S 412..420 (upstream) | radio.c | |
| | KEY SPEED, pitch | MULTI | 20 WPM / 600 | S `key_wpm`, `cw_pitch` | radio.c | |
| PSK | PSK31/63/125 | MODE | 31 | dig_cfg S 649 | RX, TX | PSK125 built (job 02): the MODE key cycles 31/63/125; byte 649 widened (1/2/3), old files keep 31/63 |
| | carrier | waterfall / MULTI | 1000 Hz | dig_cfg S 650 | RX, TX | |
| | AFC | key | ON | dig_cfg S 652 | RX | |
| | squelch step | key | decoder's own | dig_cfg S 653 | RX | |
| Hell | tone | waterfall / MULTI | 980 | dig_cfg S 654 | RX, TX | |
| | FELD / FSK / FSK-R | MODE | FELD | dig_cfg S 656 | RX, TX | FSK shift fixed 245 Hz |
| | contrast | key | 1 | dig_cfg S 657 | drawing | |
| | AUTO | key | ON | dig_cfg S 658 | RX | |
| Olivia | mode (8/250 .. 16/1000) | MODE key | 8/250 | **RAM** -> dig_cfg2 (built here) | RX, olivia_tx | |
| | centre | MULTI / CENTRE | 1500 Hz | **RAM** -> dig_cfg2 (built here) | RX, TX | squelch/sync threshold: missing |
| WEFAX | LPM, IOC, carrier, shift, auto start, save | - | - | - | - | **no firmware page**: library only. Needs a page first (laptop) |
| SSTV | AUTO SAVE | key | as RX starts | dig_cfg S 668 | RX | |
| | SEND mode | MULTI at SEND | - | picked each time | sstv_tx | RX mode lock, slant trim, TX overlay: missing |
| FT8 / FT4 / JT65 | my call | SET > My Station, `ft8 call` | "" | S `ft8_call` | FT8, WSPR, APRS, BBS, ARDOP, Winlink, XARA, contest, hotspot, sweep ID | two "my call" fields: ft8_call vs DV my_call (laptop decision) |
| | my grid | SET > My Station, `ft8 grid` | "" (GPS grid) | S `ft8_grid` | FT8, WSPR, Winlink, CLOCK, SAT, RPT DIR | |
| | TX offset | tap the waterfall scale, `ft8 offset` | 1500 Hz | **RAM** -> dig_cfg2 (built here) | ft8_tx | |
| | FT8 / FT4 / JT65 | MODE key | FT8 | **RAM** -> dig_cfg2 (built here) | RX, TX | |
| | CQ slot even / odd / auto | `ft8 slot`, FT8 page open | auto | **mode_cfg S 976 (built, job 02)** | ft8_tx (begin) | shapes a CQ only; answering keeps the turn opposite theirs |
| | CQ tries | `ft8 tries N`, FT8 page open | 5 | **mode_cfg S 977 (built, job 02)** | ft8_tx (begin) | 1..5, fewer only; never above tx_guard's FT8 try limit |
| | FT8 in Background | SET > Function | OFF | S `ft8_bg` | ft8_bg | |
| JT9 | - | - | - | - | - | not in the firmware |
| WSPR | call, grid | the FT8 ones | | S `ft8_call/grid` | wspr_tx | |
| | reported power | nowhere: from Max TX Power | 40 dBm at 100 % | - | wspr_tx | right by design |
| | TX offset | `wspr offset HZ`, WSPR page open | 1500 | **mode_cfg S 978 (built, job 02)** | wspr_tx (start) | 1400..1600 Hz (WSPR's window); only the tone offset of a press the operator makes |
| APRS | call | the FT8 call | | S `ft8_call` | aprs_tx | |
| | SSID | nowhere: APRS_TX_SSID 7 | 7 | - | aprs_tx | built here (dig_cfg2, page key not yet: console `aprs set`) |
| | path | nowhere: "WIDE1-1,WIDE2-1" | | - | aprs_tx | built here (dig_cfg2) |
| | symbol | nowhere: "/[" | | - | aprs_tx | built here (dig_cfg2) |
| | comment | nowhere: "ShackBox" | | - | aprs_tx | built here (dig_cfg2) |
| | beacon minutes 5..60 | TIMER key | 10 | **RAM** -> dig_cfg2 (built here) | aprs_timer | |
| | fixed position (no GPS) | nowhere | | | | missing: beacon refused without a fix |
| | SmartBeaconing | nowhere | | | | library only; missing |
| Packet (pkt) | conns/h, conn min, idle, keyed s/h, rest, PACLEN, window | BBS SET view, `bbs set` | 4, 10, 2, 60, 60, 128, 2 | card BBS\BBS.CFG (CRC) | pkt_link, pkt_auto | refused, not clamped |
| | TXDELAY, persistence, slot time, T3, modulo 128 | nowhere (constants) | 45 flags, 63, 100 ms, 2 min, off | - | pkt_csma, pkt_link | missing (laptop: on-air timing, bench first) |
| BBS | SSID | SSID key | 1 | S `bbs_ssid` | bbs, pkt_link | |
| | AUTO | key | OFF at every start (by design) | not saved, on purpose | pkt_link | |
| | MON | key | ON | RAM | bbs | |
| | band lock | nowhere (97.221 table) | | - | tx_guard | by design |
| | welcome text, mailbox size, forwarding | nowhere | | | | missing |
| Digipeater | on/off, alias, WIDEn-N limit, dedupe, band lock | - | - | - | - | **not wired in the firmware** (library only) |
| ARDOP | target call | CALL key | "" | **RAM** -> dig_cfg2 (built here) | ardop_connect | |
| | bandwidth 200..2000 | BW key | 500 | **RAM** -> dig_cfg2 (built here) | ardop_connect | |
| | FEC mode, leader, CW ID | nowhere | | | | missing |
| XARA | TARGET, MODE | card XARA.TXT (PC only); MODE key, `xara mode` | "", 2300 | card XARA.TXT (the key's change RAM only) | xara | on-radio target entry: missing (app image, laptop) |
| Winlink | call, grid | the FT8 ones | | S | wl_run | |
| | password | PASS key | "" | **RAM only, by design** (never saved, never logged) | session | stays so |
| | route (telnet / ARDOP) | ROUTE key | telnet | **RAM** -> dig_cfg2 (built here) | wl_run | |
| | gateway call | key | "" | **RAM** -> dig_cfg2 (built here) | ARDOP route | |
| | API key, auto refresh, refresh hours | WL GATEWAYS > SETUP | "", OFF, 24 | card WINLINK.TXT | wl_http, wlgw_run | |
| | gateway BAND/MODE filters | keys | all | **RAM** -> dig_cfg2 (built here) | list | |
| POCSAG | baud | key | first | dig_cfg S 673 | RX | |
| | RIC filter | key | every page | dig_cfg S 676 | RX | |
| | SAVE | key | RX's own | dig_cfg S 674 | RX | |
| | channel DAPNET / found | key | found | RAM | tune | typed frequency: missing |
| AIS | channel A/B, SAVE | keys | A, RX's | dig_cfg S 671/672 | RX | |
| ACARS | channel (6), SAVE | keys | 131.550, RX's | dig_cfg S 669/670 | tune, RX | user channel list: missing |
| NAVTEX | station / subject filters | page | all | dig_cfg S 660/664 | list | |
| | AUTO SAVE | key | RX's | dig_cfg S 659 | RX | |
| | tone centre | TUNE / MULTI | 1000 | **RAM** -> dig_cfg2 (built here) | RX | |
| | 490 / 518 / 4209.5 kHz preset | nowhere | | | | missing |
| Scanner | channel list | card SCANNER.CSV (or memories) | | card | scanner | |
| | groups off, lockouts | page keys | none | S 352..381 | scanner | |
| | resume 2 s, priority 2 s, busy skip 60 s | nowhere (constants) | | | | missing |
| Morse trainer | keyer, WPM, Farnsworth, weight, pitch, volume, Koch lesson, group min/max, charset, echo repeats/speed-up/step/after, game speed | its SET tab | the library's | card \SHACKBOX\MORSE\TRAINER.SET (+ PROGRESS.BIN) | morse_run | KIND and FILE pick: not saved (unconfirmed) |
| Start-up Morse | OFF/ON, text | - | - | - | - | **not built** (cloud/xmas-morse has the library sidetone; the firmware hook is the laptop's) |

## Every other page

| Page | Setting | Where set | Default | Saved | Read by | Missing / note |
|---|---|---|---|---|---|---|
| CLOCK / HamClock | grid | My Station | "" | S `ft8_grid` | world_ui, hc_feed | |
| | UTC offset, Auto (GPS) | SET > Time Set | Manual 0 | S `utc_offset_q`, `utc_auto` | tz_clock | |
| | solar data | card files KP/F107/XRAY.JSN ... | | card (read only) | hc_card | no fetch; station age fixed 1 h |
| SCOUT | slots 1..4, bands | keys | 2, all | dig_cfg S 723/724 | scout | FT8 only |
| SAT | TRACK | key | off | RAM, off at page close (by design) | sat_trk | |
| | elements, satellites | card TLE.TXT, SATS.TXT | | card | sat_list | min elevation, Doppler trim: missing |
| FOX | bearing, map range | dial, MULTI | | RAM | fox_ui | reading period fixed 1 s |
| Instant replay | length OFF/10/20/30/60 | SET > Function | OFF | S 350 | replay | complete |
| CHIRP | file | fixed CHIRP.CSV | | - | chirp | nothing to set |
| RPT DIR | range, band, AHEAD | keys | 50 km, all, OFF | dig_cfg S 720..722 | rptdir | |
| GPS / logger | GPS on, logger, interval, format | GPS page, SET > Function | on, OFF, Auto, GPX | S `gps_off`, 396..398 | gps, track | complete |
| Voice memories | - | - | 8 clips, 20 s | - | vmem | names, repeat interval: missing |
| Keyer memories | texts | card KEYER.TXT (PC) | library's | card | kmem | on-radio edit: missing |
| | CUT | key | none | dig_cfg S 726 | kmem | |
| | NR (contest serial) | key | 1 | **RAM** -> dig_cfg2 (built here) | kmem | |
| DV GW / hotspot | DExtra ref, module, host | DV GW keys | "", A, | S `hs_ref/hs_mod/hs_host` | hotspot | |
| | network, server, port, slot, CC, ESSID, frequency, M17 module, position, TG, options | SETUP | DExtra, ..., none | S 464..613 | hs_net, hotspot | |
| | password | SETUP (masked); HOTSPOT.TXT DMR_PASSWORD overrides; each only to its own server (the first it is sent to); 4 to 23 characters | "" | S 524 (never logged), 912..920 whose | hs_net, hs_pass | |
| | **RF modes per DV mode (465), RELAY (466), RF TX (467), TX mode (478), RF time-out (479), hang time (612)** | **nowhere** | 0 | S 465..479, 612 | **nothing reads them** | **bug: saved, read by nothing**. The RF side (hs_route_rf/net) has no caller. RF-transmit wiring: laptop, bench-locked |
| | TX frequency / offset | nowhere: TX = RX | | | | missing |
| | P25, NXDN networks; YSF room/DG-ID; static TG list; manual location; Wi-Fi network choice | nowhere (OPTS text only for TGs) | | | | missing |
| | callsign | My Station | | `ft8_call` (not `my_call`) | hotspot | two-call question |
| Network Terminal | TERM, talk timeout | key; none | off; 3 min | RAM; constant | nt | unlock console only (by design) |
| CI-V / USB audio | CI-V USB, address, USB Audio | SET > Function | OFF, A4, OFF | S 384..386 | civ_usb, usb_audio | transceive, audio level/rate: missing |
| AUDIO page | span, ref, time, notch | keys | | RAM | audio_ui | not done |
| Wi-Fi / web | WLAN, SSID, password | SET > WLAN Set | | card WIFI.TXT | wifi | |
| | console on, console password, name, power save, TCI | WIFI.TXT only | ON, "", IC705, OFF | card | wifi, netcon | no on-radio editor; one network only; no console password: web page and port 7050 closed |
| | Web PTT | SET > Function | OFF | S 399, but OFF at every start until turned ON by hand | web_ptt | |
| Themes / display | backlight, saver, start screen, theme, card theme, battery bars | SET > Display, Battery | AUTO, OFF, ON, Classic, -, % | S | display, status bar | Meter Peak Hold, Opening Message shown "not yet" |
| SD / logs | save / load copy | SET > SD Card | | SETBAK.BIN | settings | log level / on-off: missing |
| FPGA | choice | SET > Function | Open705's (1) | S 348 | main | note: CLAUDE.md's plan said Stock default; master's comment says Open705's on purpose |
| | TX on Test FPGA | SET > Function | refused | RAM until restart (by design) | tx_guard | not asked for the release's own design |
| | chip watchdog | console `wdt` | off | S 349 | wdt | |
| Transmit | Transmit | SET > Function | OFF | S 344 (0xA7 = left ON) | tx_guard | **audited only, not changed** |
| | Max TX Power | SET > Function | 100 % | S 345 | tx_guard | default raised to 100 % for v0.6.0 (Bruce, 2026-12-24); a saved value is kept |
| | Time-Out Timer, region, PTT Lock | SET > Function | 3 min, US, OFF each start | S 276, 313; RAM | tx_guard | audited only |
| Antenna sweep | range, steps, power, ID WPM | nowhere (compile time) | 25 pts, 5 % cap, 20 WPM | - | sweep_tx | missing; bench-locked, laptop |
| D-STAR DR | UR, R1, R2, MY, note | DR keys, MENU > CS | CQCQCQ, DIRECT | S 180..211 | dr_ui | duplex/offset: missing |
| Awards / log sync | - | - | - | - | - | not in the firmware |
| Emergency | key | SET > Function | OFF | S 382 | emg | nets/battery: card CSV |
| Field Day | node | key | none | S 400..407 | fd | UDP port fixed 52705 |
| Contest | kind, exchange, power | keys | | card CONTEST.TXT | contest | Cabrillo header fields: missing |
| DMM | host/port | DMM.TXT | 192.168.4.1:7060 | card | dmm | alarm limits: RAM only |

## Built on this branch

All through `app/dig_cfg2.c` (bytes 776..859 since int17; 800..883 on
the branch, with 728..799 named padding for cloud/settings-voice2). Every field 0 in an older file or after a reset =
the page's old default; a damaged or out-of-range byte reads as the
default; writing touches no byte outside 776..859 (tested against every
other byte, Transmit, Max TX Power and Web PTT included). Values out of
range are **refused, not clamped** (the default is kept).

| Page | Now saved | How set | Notes |
|---|---|---|---|
| FT8 / FT4 / JT65 | TX offset (300..2600 Hz), page mode | waterfall scale tap, `ft8 offset`, MODE key | put back when the page first opens after a start (until then FT8 in Background runs FT8, as it always did); saved on every change and when the page closes |
| Olivia | mode (6), centre (300..2700 Hz) | MODE, CENTRE, MULTI | read each time the page opens |
| ARDOP | bandwidth (200/500/1000/2000), target call | BW, CALL | target kept only if a plain call (A-Z 0-9 '-', up to 10); restored at first open; CONNECT still the operator's touch |
| Winlink | route (CMS telnet / ARDOP), ARDOP gateway call | ROUTE, gateway entry | **never the password** (wl_run.c keeps it in RAM only, unchanged); an ARDOP route opens ARDOP's receiver with the page, as it already did within a run |
| APRS | TIMER's minutes offered (5..60) | TIMER entry | only the number shown in the entry: the timer never starts by itself; ENT is still the operator's start behind tx_guard and the bench lock |
| APRS | beacon SSID (0..15), path (4 fixed choices), symbol (7 fixed), comment (36 printable, no `|` `~`) | console `aprs [set ssid N\|path N\|symbol N\|comment TEXT]`, USB only | only the frame's words. All 0 = exactly the old frame (-7, WIDE1-1,WIDE2-1, `/[`, "ShackBox"). No free-text path (nobody can set WIDE7-7). Transmit OFF still refuses with every word set (test_aprs_tx) |
| KEYER | NR (1..9999) | NR key | restored at first open |
| NAVTEX | tone centre (385..1415 Hz) | waterfall touch, MULTI, TUNE | read each time the page opens |
| WL GATEWAYS | BAND and MODE filters | the list's keys | read each time the page opens |

Files: `src/app/dig_cfg2.[ch]`, `src/rtos/settings.h` (776..859; 800..883 on the branch),
`src/tests/test_dig_cfg2.c` (new), `test_settings.c` (`test_dig2_bytes`:
files of 0, 344, 400, 640 and 728 bytes, version 1 and 2, full of 0xFF,
read 800..883 as 0 and Transmit OFF; a full save and read back),
`test_aprs_tx.c` (`station_words`), `test_dig_cfg.c` and
`test_fpga_choice.c` (layout constants moved: the struct is 884 bytes),
`tools/mk_dig2_settings.py` + `sim/scripts/dig2_settings.txt` (each page
opens with saved choices in the simulator).

Safety: no transmit default or check changed. Transmit (344), Max TX
Power (345), the Time-Out Timer, the SWR trip, the watchdog and tx_guard
are untouched; nothing here starts a receiver, timer or transmission.
No secret is stored (the Winlink password stays RAM-only; nothing logs a
setting's value except the console's own `aprs` answer).

## Remaining for the laptop

Bugs (saved but read by nothing, or not wired):

1. **Hotspot**: `hsx_rf_modes` (465), `hsx_relay` (466), `hsx_rf_tx`
   (467), `hsx_tx_mode` (478), `hsx_tot_min` (479), `hsx_hang_s` (612)
   are saved and reset-safe but have no UI and no reader; hs_core's
   `hs_route_rf/net` has no caller in the firmware. Wiring them is RF
   transmit work (bench-locked, the laptop's).
2. **Two "my call" fields**: `ft8_call` (SET > My Station) is used by FT8,
   WSPR, APRS, BBS, ARDOP, Winlink, XARA, contest, hotspot, sweep ID and
   KEYER; `my_call` / `dv_my` by DV. Nothing keeps them in step. Needs
   Bruce's decision (one call, or a copy-across prompt).
3. **Digipeater**: library only, not wired in the firmware: no on/off,
   alias, WIDEn-N limit, dedupe time.
4. **WEFAX**: no firmware page yet (library only).
5. **Start-up Morse**: not built (library sidetone on cloud/xmas-morse);
   needs SET > Display > Start-up Morse OFF/ON + text.

Missing settings, most-used first (none needs a library change):

- FT8: manual even/odd slot and CQ try count: **built, job 02**
  (`ft8 slot`, `ft8 tries`, mode_cfg S 976/977). Still missing: nothing
  of these two.
- WSPR: TX offset: **built, job 02** (`wspr offset`, mode_cfg S 978).
  Still missing: an interval/percentage (left: it would start a
  transmission on a timer, so it waits for the bench).
- PSK125: **built, job 02** (the MODE key; dig_cfg byte 649 widened).
- APRS: an on-radio page for SSID/path/symbol/comment (console only
  today: the APRS page has no free key; a SET key or SET > APRS menu);
  a fixed position when there is no GPS fix; SmartBeaconing.
- NAVTEX: the 518/490/4209.5 kHz choice is the radio's frequency (TUNE),
  not a setting; nothing more needed unless Bruce wants a start channel.
- POCSAG: a typed frequency; ACARS: a user channel list.
- ARDOP: FEC mode, leader, CW ID; XARA: on-radio TARGET entry (app image).
- Packet: TXDELAY, persistence, slot time, T3 (constants; on-air timing,
  bench first).
- Scanner: resume, priority and busy-skip times (constants).
- Hotspot: TX frequency/offset (TX = RX now), P25 and NXDN networks, YSF
  room/DG-ID, static TG list (only via OPTS), manual location, Wi-Fi
  network choice.
- Wi-Fi: on-radio editor for console password, name, power save, TCI;
  more than one saved network.
- SAT: minimum elevation, Doppler trim. FOX: reading period.
- Voice memories: clip names, repeat interval. KEYER: on-radio text edit.
- Antenna sweep: range, step count (compile time, bench-locked).
- D-STAR DR: duplex/offset. Contest: Cabrillo header fields.
- DMM: alarm limits (RAM). SD/logs: log level. CI-V: transceive; USB
  audio: level and rate. AUDIO page: span/ref/time/notch (RAM).
- Awards and log sync: not in the firmware.

Merge notes:

- **Renumbered at the int17 merge** (776..859, docs/SETTINGS_MAP.md;
  the notes below are the branch's): this branch's 728..879 and
  cloud/settings-voice2's bytes were made at the same time. Whichever
  lands second moves past the other's (settings.h, dig_cfg2.h
  `DIG_CFG2_FIRST/END`, `test_dig_cfg2` layout, `test_settings`
  `test_dig2_bytes` sizes, `test_fpga_choice`, SETTINGS_MAP.md,
  mk_dig2_settings.py).
- The file is 904 bytes with the header (buffer 1024; checked at build).
- Nothing here ran on a radio. On the radio: change each, restart (warm
  and cold), check the page opens as left; `aprs` on the USB console.

## Job 02 (rc1-02-mode-settings, 2026-12-26)

A line-by-line pass of this file against the code for v1.0.0-rc.1. Built
the named missing mode settings that fit job 02's bytes and are receive-
side or shape only an operator-started transmission (docs/cloud/rc1-02-mode-settings.md):

- FT8 CQ slot (even/odd/auto) and CQ tries: mode_cfg S 976/977, in ft8_tx's
  begin(); set by `ft8 slot` / `ft8 tries` and restored at the FT8 page's
  open. Tries only fewer than 5, never above tx_guard's limit.
- WSPR TX offset: mode_cfg S 978, in wspr_tx's start(); `wspr offset HZ`,
  restored at the WSPR page's open. 1400..1600 Hz.
- PSK125: psk_dec gains the 125-baud path; the PSK page's MODE key cycles
  31/63/125; dig_cfg byte 649 widened (old files keep 31/63).

Stale lines above corrected to match the code. No transmit check, lock or
default was changed; the FT8/WSPR settings only shape a transmission the
operator starts on the page, behind gen_tx/tx_guard (both still bench-
locked). Not in scope here (receive DV, voice pass / job 19, needs the
radio): D-STAR numeric code squelch (only CSQL today, dv_set.c) and the
P25 RX talk-group filter.

## Status

2026-12-20, cloud/settings-digital2. Checks that ran here:

- `make -C firmware/src test` (the whole host suite, C and Python):
  **2,725,637 checks, 0 failed** on the final tree. On untouched master
  the same run gave 2,352,070 checks, 71 failed: all 71 from tools this
  container lacked at first (mkfs.vfat, mtools; installed, then test_fat,
  test_transfer and test_replay pass).
- `test_dig_cfg2` 346,788 checks (layout, defaults, round trips, refusals,
  every byte value and 20,000 random fills in range, nothing written
  outside 800..883, Transmit/Max TX Power/Web PTT untouched).
- `test_settings` 6,480 (`test_dig2_bytes`: older files of 0..728 bytes,
  version 1 and 2, full of 0xFF, read the new bytes as 0, Transmit OFF).
- `test_aprs_tx` with the stand-in library (200 checks) **and** with the
  PC build of shackbox-modes (203 checks): the beacon with `aprs set`'s
  words decoded back through the library's own modem
  (`K1ABC-9>APZ705,WIDE2-2:=4221.00N/07104.00WRPortable 5W`); the
  default beacon decodes exactly as before. Transmit OFF still refuses.
- The screen simulator (`make sim SDL=0`, no warnings) with
  `tools/mk_dig2_settings.py` + `sim/scripts/dig2_settings.txt`: FT8 (FT4,
  TX 1820 Hz), OLIVIA (32/1000 at 1620 Hz), ARDOP (N0CALL-5, 1000 Hz),
  WINLINK (ARDOP to N0GW-10), KEYER (NR 057), NAVTEX (1200 Hz) and WL
  GATEWAYS (20 m, ARDOP) each opened with the saved choice; `aprs` and
  `aprs set` answered as designed, bad values refused.

Not run: the ARM build of APP.BIN (no arm-none-eabi toolchain here), so
the RAM margin and stack-depth checks did not run; nothing on a radio; the
write path from a page to the card was checked only through
`dig_cfg2_store` (the simulator's card is an in-memory image).
