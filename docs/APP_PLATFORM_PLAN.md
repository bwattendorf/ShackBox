# App platform plan (beta.4, design only)

Status: plan, nothing built. Measured 2026-12-24 on bench-1223 7d419890 before the memory change (branch memmap, which in the end frees 786 KB: FT8 and RECORD rings, not the ~660 KB estimate used below). Bruce: the app platform waits for beta.4 (CLAUDE.md "APP PLATFORM IS BETA.4").

# Moving page features out of APP.BIN into card apps: measurements and plan

Measured 2026-12-24 on origin/bench-1223 (7d419890). APP.BIN and the ARM library were built in
a WSL build clone and relinked with `-Wl,-Map`. The clone and the ELF/map were deleted afterwards. The scripts and
the raw tables are in a WSL build clone mapsum.py, agg.py, ffi.py, feat.py, groups.py, per.txt, feat.txt
and groups.txt. 

This is design only: nothing in the repo was changed. As the coordinator noted, Bruce wants it held for
beta 4, done on a new branch, with a lot of radio testing.

## 0. Where APP.BIN stands

Code, data and .bss share one 6 MB region (0x20100000 .. the MMU table at 0x206fc000):

| | bytes |
|---|---|
| .text (code and rodata) | 2,788,276 |
| .data | 91,336 |
| .bss | 3,360,608 |
| **free** | **34,848** (the floor is 32,768) |

Other regions are not counted here because they don't limit the room: .lowram 982 KB, .bootgap 754 KB,
.highram 94 KB and .midbss 31 KB.

The biggest single items in the region are listed below. They are not page features, and most of them stay:

| item | bytes | note |
|---|---|---|
| FT8/FT4/WSPR shared receiver area (`rxmode_if::AREA`) | 910,520 | .bss |
| ft8_rx | 528 KB | mostly .bss |
| FreeRTOS heap | 295 KB | |
| rec.c buffers | 266 KB | |
| LVGL pool | 262 KB | |
| scope | 166 KB | |
| web.c | 100 KB | |
| voc_cmd (vocoder task) | 57 KB | |
| str_en (English strings) | 66 KB | |

rec.c, LVGL and the scope (about 660 KB) are already planned to move to the staging tail in the memory-map
change Bruce OK'd.

### How the numbers were attributed

- **C objects:** each kept input section (.text, .rodata, .data, .bss) was summed per object.
- **Rust:** sections were summed per staticlib member, and each member is one crate. The FFI crate
  (shackbox_modes) was split by module: the `<mode>_if` statics and the `sbx_<mode>_*` exports.
- **English strings:** each feature's keys in ui/lang/en.txt were counted by their prefix (NAVTEX_, SSTV_ ...),
  as text + NUL + a 4-byte pointer.
- **Shared code is counted once and in no feature:** rs:core 32.6 KB, libm 17 KB, compiler_builtins 12.7 KB,
  the FFI's global `G` (29.8 KB .data), dig_ui/dig_rx/dig_cfg, sstv_pic (the resampler), world_map/world_feed,
  morse_play (startup CW), hell_strip (autoid), LVGL, the ui/ widgets and fonts.
- **Accuracy:** a Rust generic instantiated by the FFI crate counts under its crate, and inlined code counts
  where it was inlined. Expect about ±10 %. The true figure for each batch is the RAM: line of a build with
  that batch removed.

## 1. Features: bytes freed if moved (main region), and what each needs

Column key:

- **total** = C objects + Rust crate(s) + FFI module + English strings.
- **bg?** = whether it must run in the background or alongside other pages.
- **TX** = transmits. In an app that still goes through gen_tx/tx_guard with its own TXG_SRC and bench lock, as
  JS8 does.

| feature | total | C (bss) | rust | ffi | str | bg? | TX | coupling in APP.BIN | app-kit needs |
|---|---|---|---|---|---|---|---|---|---|
| WINLINK + WL GW | 127,974 | 41,568 (2,116) | 33,791 | 50,652 | 1,963 | no (page) | yes (via ARDOP) | uses ARDOP; ui_cmd | Wi-Fi (CMS), launch args |
| ARDOP | 48,665 (+28 KB .highram) | 12,459 | 29,852 | 5,640 | 714 | no: the task is made when the page opens | yes | wl_run, ui_cmd "ardop" | audio feed, tx_guard ARDOP exception (in the kit already) |
| SSTV (rx/tx/pd/ui) | 83,569 | 64,296 (42,227) | 10,142 | 7,712 | 1,419 | no | yes | autoid opens it tuned; sstv_pic stays | audio feed (rxkit), card pictures, launch TUNE/tone |
| WEATHER | 72,662 | 8,984 | 52,158 | 10,868 | 652 | no (fetches only while open) | no | none | **Wi-Fi + TLS** |
| MORSE trainer | 60,173 (65,840 less morse_play) | 26,274 | 31,581 | 6,208 | 1,777 | no | no (speaker only) | startup_cw keeps morse_play | paddle/key input, sidetone |
| NAVTEX | 48,879 | 38,252 (27,425) | 8,026 | 1,752 | 849 | no (dig_rx_off on close) | no | dig_rx's NAVTEX branch, dig_cfg bytes | rxkit feed, dig_cfg read/write-back |
| WSPR (+MarsChat) | ~43,500 (47,812 less wspr_slot) | 21,892 | 16,173 | 9,052 | 695 | no (wspr_rx_on only with the page) | yes (beacon) | ft8_rx, pskrep_run, world_feed and heard_run read its spots | its own work area (app RAM), spots to a card file for pskrep/map |
| HELL (+feld_tx) | 45,462 | 33,495 (23,335) | 8,326 | 3,324 | 1,097 | no | yes | autoid (hell_strip stays), radio_ui hell_ui_tone/preset | rxkit, launch TUNE/tone |
| CONTEST | 44,455 | 26,235 | 10,517 | 5,820 | 1,883 | state kept in RAM across closes | no (macros go through the keyer) | pota_band | logbook out, top bar, card state |
| POTA | 43,802 | 27,923 | 7,658 | 6,220 | 2,001 | no | no | contest uses pota_band; dig_cfg bytes 680..715 | Wi-Fi (spots), logbook out |
| SAT | 44,172 | 38,233 | 4,244 | 716 | 979 | no (TRACK ends with the page) | no | none | radio_set in the app (exists), GPS (exists) |
| HAMCLOCK web feed | 37,185 | 15,136 | 19,185 | 2,864 | 0 | **yes** (web server) | no | web.c | stays; hamclock_page (11.5 KB) could be served from the card |
| CLOCK page (world_ui and its map) | ~22,000 of 34,668 | 30,366 (13,388) | 3,170 | 644 | 488 | no | no | world_map/world_feed stay (heard, scout, hc_feed) | none: HAMCLOCK.BIN already is the full map |
| EMERGENCY | 33,254 | 12,352 | 14,322 | 4,980 | 1,600 | the key detector runs on every page | no | radio_ui emg_ui_key | keep the detector in the base; Bruce to decide |
| ACARS | 32,174 | 17,286 (6,407) | 6,800 | 7,324 | 764 | no | no | dig_cfg | rxkit feed (AM audio) |
| BBS | 29,450 | 27,680 | 179 | 0 | 1,591 | **yes** (runs with the page closed; web page) | yes | pkt_link | stays |
| AIS | 25,194 | 13,999 | 5,312 | 4,952 | 931 | no | no (refuses keying while listening) | none | **discriminator feed** (voc_link_listen) |
| dPMR | 24,712 | 5,808 | 9,776 | 8,532 | 596 | no | no | none | discriminator feed |
| POCSAG | 21,682 | 11,436 | 2,779 | 6,544 | 923 | no | no | dig_cfg | discriminator feed |
| CHIRP import | 19,963 | 5,762 | 12,221 | 1,980 | 0 | no | no | memory_ui calls it | Setup/Import app; memories written as a card file APP.BIN reads |
| JT65 | 19,607 | 0 (inside ft8_rx) | 17,279 | 2,328 | 0 | inside the FT8 receive task | no | ft8_rx.c | moves into JT9.BIN (weak app) |
| DMM | 18,012 | 17,310 | 0 | 0 | 702 | no | no | none | Wi-Fi/UDP |
| FIELD DAY | 17,929 | 5,973 | 4,368 | 6,816 | 772 | no | no | none | Wi-Fi/UDP (fd_net), logbook out |
| PSK | 17,365 | 8,324 | 1,833 | 6,848 | 360 | no | yes | dig_rx psk_dec, autoid, radio_ui | rxkit, launch TUNE/tone |
| OLIVIA | 17,104 | 6,029 | 8,907 | 1,548 | 620 | no | yes | olivia_rx runs inside ft8_rx.c | rxkit |
| VOICE MEM | 16,885 | 11,821 | 3,018 | 1,388 | 658 | used while operating | yes | | **keep** |
| PICTURE | 16,703 | 16,310 | 0 | 0 | 393 | capture (pic_tap) **yes** | no | D-STAR vocoder task | only the viewer (pic_ui 4.1 KB) could move |
| RPT DIR / DR | 16,579 / 12,553 | | | | | DV operating core | DR yes | | **keep** |
| FOX | 15,358 | 14,512 | 0 | 0 | 846 | no | no | none | S-meter + scope level (kit dsp task has both), GPS |
| SWR / SWEEP | 13,776 | 12,648 | 0 | 0 | 1,128 | no | **yes** (sweep keys) | none | later; safety review |
| PRESETS, KMEM, PSKREPORTER, LOOKUP, SCOUT | 13.7 / 13.6 / 11.8 / 11.4 / 9.7 KB | | | | | launcher / keyer / background upload / shared / runs in background | | | | **keep** |
| RTTY | 10,485 | 4,681 | 3,474 | 1,860 | 470 | no | yes | dig_rx, autoid, radio_ui | rxkit |
| DTMF page, MPAD, SETUP WIZARD | 8.0 / 5.7 / 6.1 KB | | | | | | | home.c uses dtmf_det | small; the wizard goes to the Setup app |

These must stay because they run in the background or carry safety:

- FT8/FT4 and FT8 background decode
- APRS beacon and digipeater
- scanner and SCAN
- hotspot and DV GW, and SCOUT
- DV voice: D-STAR, DMR, M17, YSF, P25/NXDN, the vocoders
- recording, replay and voice memories
- CW and the keyer, KMEM and its macros
- web, console and TCI
- BBS
- PICTURE capture
- PSK Reporter upload
- tx_guard, tx_enable, gen_tx
- online update
- the emergency key detector

## 2. Ranked: bytes freed per effort

Effort is S (one agent-day plus a radio check), M (2-3 days) or L (a week, or it needs a large kit gap first).

| # | move | KB freed | effort | batch | note |
|---|---|---|---|---|---|
| 1 | NAVTEX | 48.9 | S | 1 | rxkit already has the 16→12 kHz feed (apps6); the dig_rx NAVTEX branch is removed |
| 2 | SAT | 44.2 | S | 1 | no audio; card TLE files, GPS, radio_set |
| 3 | ACARS | 32.2 | S | 1 | |
| 4 | CLOCK → HAMCLOCK.BIN | ~22 | S | 1 | the tile starts HAMCLOCK; world_ui goes |
| 5 | FOX | 15.4 | S | 1 | |
| 6 | SSTV | 83.6 | M | 2 | TX through its own TXG_SRC/bench lock |
| 7 | MORSE trainer | 60.2 | M | 2 | needs paddle input and sidetone in the kit |
| 8 | HELL | 45.5 | M | 2 | TX |
| 9 | WSPR (+MarsChat) | 43.5 | M | 2 | TX beacon; spots to a card file for pskrep/map |
| 10 | ARDOP + WL GW (RF only) | ~90 | M | 2 | the Winlink CMS part needs Wi-Fi (batch 3) |
| 11 | CHIRP import (+ code plug import) into SETUP.BIN | 20 | M | 3 | |
| 12 | Winlink CMS | ~86 | L | 3 | needs Wi-Fi in the kit |
| 13 | WEATHER | 72.7 | L | 3 | needs Wi-Fi + TLS in the kit |
| 14 | AIS + POCSAG + dPMR | 71.6 | M, after the discriminator feed | 3 | |
| 15 | CONTEST + POTA + FIELD DAY ("OPS" app) | 106.2 | L | 3 | logbook out, Wi-Fi, state on the card, radio-kit top bar |
| 16 | DMM | 18 | M (after Wi-Fi) | 3 | |
| 17 | Setup app (wizard, ref cal, theme editor, eebackup manual run) | ~25 | M | 3 | needs the checked settings write-back (§7) |
| 18 | PSK + RTTY + OLIVIA ("TEXT" app) | 45 | L | later | dig_rx and ft8_rx have to be split; autoid opens them tuned |
| 19 | JT65 → JT9.BIN | 19.6 | M | later | ft8_rx.c |
| 20 | EMERGENCY page (the detector stays) | ~30 | M | later | Bruce's call: safety |
| 21 | SWR sweep | 13.8 | M | later | a transmit safety review (effort high) |
| — | web pages served from the card (hamclock_page, bbs_page, kbd_page) | ~25 | S-M | any | APP.BIN serves the files from \SHACKBOX\WEB |

Totals:

- **Batch 1:** about 163 KB.
- **Batch 2:** about 323 KB (with ARDOP/WL GW).
- **Batch 3:** about 400 KB.
- **Later:** about 110 KB.

If every movable page moved, about 1.0 MB of the region is freed, so free room goes from 34.8 KB to about
1.05 MB. Add the planned memory-map change (about 660 KB) and the base has **about 1.7 MB free** in the 6 MB
region.

APP.BIN's file (2.88 MB today) would lose about 0.8 MB, because .bss is not in the file. That makes start-up,
the return from an app and USB puts about 25 % faster, and the link quicker.

### Batches and the files they touch

Every batch has to edit menu_ui.c (a tile that starts an app), main.c (card_poll hooks), sim_main.c, the
Makefile and en.txt. So the batches go **one after another**, each on its own branch from the last, not in
parallel. Before any move, step 0 makes the tile-to-app table-driven, so that each later batch changes only one
table line in menu_ui.c.

- **Batch 0, the kit (new files only, plus apps.c and ui_cmd.c):** lib/launch.[ch], lib/ui_inject.[ch] (split
  out of ui_cmd.c), apps/kit additions (ui command, launch, radio kit from rxkit, tr() for apps, dig_cfg read),
  board.h (the launch-block address), and app tiles from a table.
- **Batch 1 (receive only, no Wi-Fi):** NAVTEX, SAT, ACARS, FOX, CLOCK. Files: navtex_*, sat_*, acars_*, fox_*,
  world_ui, and dig_rx.c (the NAVTEX branch).
- **Batch 2 (transmit through gen_tx, bench-locked):** SSTV, HELL, WSPR, MORSE, ARDOP + WL GW. Files: sstv_*,
  hell_*, feld_tx, wspr_*, morse_*, ardop*, wlgw_*. It also touches autoid_rx.c, radio_ui.c (the hell/psk hooks
  become launch-block calls), ft8_rx.c and pskrep_run.c (the WSPR hooks), and ui_cmd.c ("ardop").
- **Batch 3 (after Wi-Fi and the discriminator feed are in the kit):** Winlink CMS, WEATHER, AIS, POCSAG, dPMR,
  CONTEST/POTA/FD, DMM, the Setup app with CHIRP and code plug import.

## 3. App-kit gaps and their one-time cost

All of these are in the app image (apps have megabytes); "APP.BIN" means bytes added to APP.BIN.

| gap | today | add once | cost in each app | APP.BIN |
|---|---|---|---|---|
| `ui` command | none: the selftest takes "unknown command: ui" as a crash (§5) | see §5 | ~2.5 KB | 0 (refactor) |
| launch block in/out | the handover holds only hz, mode, page, app name, utc, tx | see §6 | ~1.5-2 KB | +4.5-5 KB |
| language tables | apps have no tr(); KIT_SRC has no ui/lang.c | ui/lang.c + lang_card.c + lang_font.c, and a per-app English table that tools/lang.py makes from the app's key prefixes; the card's translation file is read for those keys only | ~7.5 KB + its strings | the moved strings are freed |
| ShackBox look (fonts, entry, popup, smeter) | rx_ui (apps6) gives a title, labels and a key row with the LVGL fonts | link the needed ui/ files: fonts ~42 KB, smeter, entry, popup, softkeys ~8 KB | 10-50 KB | 0 |
| page settings (dig_cfg bytes) | settings_get reads the settings file; dig_cfg.c is not in the kit | add dig_cfg.c/dig_cfg2.c (4.4 KB) to KIT_SRC | 4.4 KB | 0 |
| settings write-back | none: apps never write settings (by design) | OUT tag SETTINGS (§7), whitelisted and checked by APP.BIN | — | +1.5 KB |
| receive audio at 12 kHz | rxkit/rx_feed (apps6) | merge apps6's rxkit | ~2 KB + ring | 0 |
| FM discriminator feed (AIS, POCSAG, dPMR) | only in APP.BIN's vocoder task (voc_link_listen) | a kit hook from the SHARC's discriminator words to an app callback; tx_guard_set_rx_page while listening | ~3 KB | 0 |
| Wi-Fi + TLS | none (KIT_SRC has no wifi/) | wifi/nwp, wifi.c, netcon, tcp_stream/tcp_client, udp_*, simplelink, https_get; join with the saved settings; the module's state across the hand-over needs care | ~110-130 KB (netcon's 42 KB .bss) | 0 |
| paddle/straight key + sidetone (MORSE) | the kit has the panel keys and dials only | the keyer input lines and cw_sidetone | ~1-2 KB | 0 |
| logbook append | apps would have to write ADIF themselves | OUT tag LOG; APP.BIN appends through its logbook | 0 | (in the +4.5 KB) |
| card files, GPS, radio_set, gen_tx/tx_guard, screenshots ("shot" is in remote/console.c, so it works in apps) | already there | — | — | — |

## 4. (A) Base radio: what stays in APP.BIN

**The core:**

- tuning, bands, modes, filters, memories, MPAD, presets, SCAN
- the scope and S-meter, meters/SWR display
- tx_guard, tx_enable, gen_tx, Max TX Power, TOT, the band plan and every transmit-safety path
- settings and the SET pages of §8(a)
- the logbook (call_log, log_ui)
- Wi-Fi, web, console, TCI, Bluetooth, USB audio/CAT
- the background jobs: FT8/FT4 and their background decode, APRS beacon/digipeater, scanner, hotspot/DV GW,
  SCOUT, every DV voice mode and the vocoders, recording/replay and voice memories, the CW keyer/KMEM/macros,
  BBS/packet, PICTURE capture, PSK Reporter upload, HOME automation, online update
- the emergency key detector
- MENU and the APPS launcher

**Size:** about 5.2 MB of the region used after every move; about 4.6 MB used and ~1.7 MB free once the
memory-map change is in as well.

**Order to get there:**

1. The memory-map change (already planned).
2. Batch 0, the kit.
3. Batch 1.
4. Batch 2.
5. Wi-Fi and the discriminator feed in the kit.
6. Batch 3.
7. The later items, one at a time.

Each step is its own branch, with a failing-first test, the self-test, and a radio check (TX moves: dummy
load, 1 %, Bruce at the bench).

## 5. Self-test impact, and minimal `ui` in apps

**Today:** an app has no `ui`. ui_selftest.py's `cmd()` reads "unknown command: ui" as "APP.BIN crashed", runs
`run` and so starts APP.BIN again, killing the app. BOOT.BIN also answers that way while it is between programs.
So no tile that starts an app can be self-tested, and the test would break any app it touched.

Screenshots already work in apps: `shot` is in remote/console.c, which the kit links.

**Minimal kit support (about 2.5 KB in each app, nothing new in APP.BIN):**

- Move ui_cmd.c's inject ring (`inject_put`, `ui_inject_get`, `same_name`, the key and dial names, the
  touch/key/dial parsing) into lib/ui_inject.c, shared by APP.BIN and the kit. The kit's gui task takes the
  injected events as it takes the panel's (into LVGL's input, then app_def.input).
- The kit registers `ui` with these forms:
  - `ui touch X Y [MS]`, `ui key NAME` and `ui dial NAME N`, as APP.BIN has them.
  - `ui page` answers `page NAME[, popup]`. NAME comes from a new `app_def.page_name()`, which defaults to
    app_def.name (so NAVTEX.BIN answers "page NAVTEX", the same as the page did) and can give a view
    ("HAMCLOCK LOOKUP").
  - `ui open NAME` calls `app_def.ui_open(name)` if the app has views; otherwise it answers "MENU 1 ..." so
    that has_open() still works.
  - Anything else answers "ui: in app NAME".
- `app_def` gains two pointers at its end (page_name, ui_open). Apps are rebuilt with the kit, so nothing old
  breaks.
- BOOT.BIN, while it is starting a program, answers `ui` with "ui: starting APPS\NAME.BIN" (or APP.BIN),
  not "unknown command".

**Selftest changes, for its owner (I did not edit the file):**

- `recover()` only when BOOT.BIN says "stopped", not "starting".
- After touching an app tile, poll `ui page` for up to 30 s until it answers.
- After the app's EXIT, poll again until APP.BIN answers (`page DIGITAL`).
- Each app tile costs about 10-20 s in a test run (two program loads), so about 20 moved tiles add 4-7 min a
  run.
- An app may give its own checks through `ui page` views.

## 6. Launch block (into and out of an app)

**What exists today.** `struct handover` (lib/handover.h, RAM_HANDOVER 0x209C0200, 256 bytes reserved, about
48 used) is written by apps.c go() and read back at return (apps_back_take: hz, mode, page). It holds:

- magic, version 2, size, CRC-32
- hz, mode, page
- tx: the #109 carry of Transmit / TX on Test FPGA, RAM only, which Bruce OK'd on 12-23
- app[13]
- utc

Apps use it as follows:

- HAMCLOCK and rxkit/JT9 handover_peek it for the UTC.
- The kit takes the tx byte once.
- XARA, FREEDV, HAMCLOCK and JS8 read my call and grid with settings_get() from the card, because the
  hand-over carries no station info.
- The only way to start an app is MENU > DIGITAL > APPS (apps_start); there is no `app` console or web command.
- Nothing comes back from an app except "go back to the page you left".
- HAMCLOCK's LOOKUP-of-a-call is a console command (`hc`), not a launch argument.

**New: a launch block beside the hand-over.**

The struct handover keeps its role and its tx byte. That byte is the existing #109 carry; nothing about
transmit goes in the new block.

**Where:** 4 KB at 0x209E8000 (board.h calls 0x209E8000-0x209EFFFF "32 KB unused"; it is above the kit's
lent HIGH span, which ends at 0x209E8000, and outside BOOT.BIN's and the staging area's reach). It is split into
IN (1 KB, APP.BIN → app) and OUT (3 KB, app → APP.BIN). The address is reserved in board.h and both app.ld
files, and a build check (as boot_gap.py does) fails if anything links there.

**Each half:**

- **Header:** magic "SBXI"/"SBXO", u16 version, u16 used, u32 seq (equal to the hand-over's, so a stale block
  is ignored), and a u32 CRC-32 of the payload.
- **Payload:** TLV records (u8 tag, u8 len, data). An unknown tag is skipped by its length, so an old app with a
  new APP.BIN, and a new app with an old one, both work. A bad magic, CRC or seq means the whole half is
  ignored.
- **Timing:** IN is written by apps.c go() just after handover_put; OUT is cleared by the kit at start. Both
  are taken once.

**IN tags:**

| tag | content |
|---|---|
| ACTION | text: "start", "view=LOOKUP" |
| SOURCE | menu, console, web, autoid, preset |
| TUNE | u32 hz, u8 mode, u8 filter, u8 data-mode |
| TONE | audio Hz, shift, reverse, baud (autoid's result) |
| STATION | call, grid, name, DMR ID, P25 ID/NAC, NXDN ID/RAN, D-STAR suffix |
| LANG | code + file |
| UNITS | byte |
| THEME | id |
| ARGS | key=value text, up to ~600 bytes |

**OUT tags:**

| tag | content | how APP.BIN uses it |
|---|---|---|
| TUNED | hz, mode, filter | the radio's frequency at return, used in place of the hand-over's if radio_can_tune/radio_mode_ok |
| LOG | ADIF fields as text: CALL, QSO_DATE, TIME_ON, BAND, FREQ, MODE, RST_S/R, GRIDSQUARE, NAME, COMMENT; several records in up to ~2.5 KB | appended through the logbook, each checked (call syntax, date) |
| MSG | ≤ 64 bytes | shown on the status line for a few seconds |
| NEXT | "page NAME" or "app NAME [args]" | only one hop; an app→app chain is refused after one, so no loops |
| SETTINGS | §7, Setup app only | |

**Rules:**

- Apps read station info and settings but can't change them through the block (SETTINGS is accepted only from
  SETUP.BIN, and only whitelisted fields).
- Nothing about transmit permission is in the block.
- Unknown fields are ignored both ways.
- A bad checksum means the block is ignored.

**Console and web use the same block:**

- Console: `app NAME [tune HZ [MODE]] [k=v ...]`, for example `app JT9 tune 14.078 USB`.
- Web: `/api/app?name=JT9&tune=14078000&mode=USB`, behind the web login as the PTT page is.
- Both build IN through the same function as the tile, then apps_start.

**Size:**

- APP.BIN about 4.5-5 KB: lib/launch.c TLV reader/writer ~1.2 KB (it reuses lib crc32), IN fill ~0.8 KB, OUT
  apply ~1.5 KB, console `app` ~0.8 KB, web endpoint ~0.6 KB.
- Kit about 1.5-2 KB: reader, writer, `kit_launch_tune()`/`kit_launch_arg()`/`kit_log_add()`.

**Which existing apps would use which fields:**

| app | IN | OUT |
|---|---|---|
| XARA | STATION (my call, replacing settings_get), TUNE, ARGS (peer, bandwidth) | LOG, MSG, TUNED |
| HAMCLOCK | STATION (grid/call), UNITS, THEME, LANG, ARGS view=LOOKUP call=X (replaces the `hc` console path) | TUNED or NEXT (a spot tapped: tune, open FT8) |
| JS8 | STATION, TUNE (the JS8 dial) | LOG, TUNED, MSG |
| CWSKIM | TUNE (band segment), ARGS (WPM range) | TUNED (a spotted call clicked) + NEXT "page CW" |
| WEFAX | TUNE (the station), ARGS (station/"start") | MSG (picture saved) |
| JT9 | STATION, TUNE | LOG, TUNED |
| FREEDV | STATION (text channel), TUNE | TUNED |
| moved pages | the TONE tag (autoid → SSTV/HELL/PSK/RTTY). POTA/CONTEST use LOG; SAT uses TUNED. | |

## 7. Settings write-back (Setup app)

Apps can only read settings today, and that should stay so for every app except SETUP.BIN.

- The OUT tag SETTINGS carries (u16 field id, u8 len, value) items.
- APP.BIN has a whitelist table (id → settings offset, size, min/max or check function, the SET page's setter),
  about 6 bytes a field.
- At start, after handover_take and before any page is built, APP.BIN applies each item through the same checks
  the SET page uses.
- It **refuses** Transmit, TX on Test FPGA, Max TX Power, TOT, Auto TX minutes, the band-plan region and every
  other transmit field. Those stay base-only.
- It saves the settings file once (APP.BIN stays its only writer) and shows "Setup: N changed, M refused" on the
  status line.
- If the CRC is bad, nothing is applied.
- Size: about 1.5 KB in APP.BIN plus the table (~0.4 KB).
- Bulk imports go as files APP.BIN already reads (MEMORY.CSV, the ID lists) rather than as settings: CHIRP to
  MEMORY.CSV, and the code plug to its card files.

## 8. MENU and SET pages

Measured C size per page (strings excluded):

**(a) Stays in the base** (everyday, safety, or needed to recover from a bad setting or get back to the card):

| page | bytes | note |
|---|---|---|
| Function list | inside menu_ui.c | Transmit, Max TX Power, TOT, Auto TX minutes, TX on Test FPGA, Emergency key |
| Tone | 1,667 | |
| My Station | 3,325 | |
| DV Set | 3,661 | |
| DV Rpt Mon | 2,131 | |
| QSO/RX Log | 1,489 | |
| Connectors | 1,647 | |
| Display, without the theme editor | ~12,000 of 18,014 | the language choice is here |
| Time | 13,911 | 9.9 KB of it is the tz table, needed by the clock |
| Bluetooth | 7,776 | |
| WLAN | 5,328 | |
| SD Card | 5,504 | |
| Others | 2,035 | |
| Battery | 3,913 | |
| DV Modes | 9,883 | |
| DV My Station | 8,489 | |
| Voice Modes | 4,680 | |
| GPS page | 5,976 | |
| Meter | 3,156 | |
| Keyer set/macros | 2,288 | |
| FPGA choice | 969 | recovery |
| dig_cfg | 4,381 | |
| Online Update | 21,901 C + 20,887 rust + 2.8 KB strings | it is the fix path, so it stays for now |

**(b) Could live in SETUP.BIN:**

| item | bytes | note |
|---|---|---|
| Setup Wizard | 4,798 + 1,320 strings | at first start, APP.BIN starts SETUP.BIN if it is on the card |
| Ref calibration | 10,379 | its ref_trim goes back through SETTINGS |
| Theme editor | theme_set 6,000 + theme_card | |
| EEPROM backup, manual run | 5,535 | only if the automatic first-start backup is kept in the base |
| CHIRP import | 19,963 | |
| code plug / ID import | not on bench-1223 | it is on branch `codeplug`; it can go straight into the app |
| certificates for Wi-Fi (#108) | future | |
| key/knob mapping | future | |

This frees about 45 KB (about 50 KB with eebackup).

**MENU** is the launcher, so it stays:

| part | bytes | could load from the card? |
|---|---|---|
| menu_ui + menu_nav | 34.4 KB | the tile pictures are drawn in code inside menu_ui.c, not bitmaps; moving them to a card file (\SHACKBOX\ICONS.BIN) might save 5-10 KB of drawing code |
| tiles.c | 0.5 KB | |
| apps launcher | 10 KB | |

Worth more than the icons: generate the app tiles from the card's APPS list (apps.c already reads each image's
header: name, version). A moved page then needs no code in APP.BIN at all, only a table line naming its .BIN. A
tile whose app is missing is greyed with "not on the card".

## 9. (B) Radio kit: the shared look for every app

**What the kit offers today:**

- app_kit.c: the gui, power, remote and dsp tasks; radio_set to ShackBox's frequency; radio_poll/scope_poll;
  gen_tx_poll; app_def callbacks; EXIT; app_kit_spans; settings_get; FAT; GPS; screenshots.
- apps6's apps/rxkit:
  - rx_ui: title line, labels, a key row, colours
  - rx_feed: 16→12 kHz ring
  - rx_clock: UTC from the hand-over then the GPS

**What is missing:**

- a standard top bar: frequency (freq_36 font), mode/filter, S-meter (ui/smeter.c), and the Transmit
  OFF/ON/locked state from tx_enable/tx_guard (the same words as the base's status bar)
- dial-to-tune: MAIN dial → radio_set steps through the base's own radio calls, with band limits from
  radio_can_tune. Nothing new is needed in drivers.
- a small scope strip, 480×40, from the scope words the kit's dsp task already polls. ShackBox's ui/scope.c
  (176 KB, plus 150 KB .lowram) is too big; a strip is about 3 KB of code plus a 38 KB buffer in the app's RAM.
- the standard status line (MSG) and EXIT key position
- the theme colours from the THEME tag

**Size:** about 12-15 KB of code + ~10 KB of fonts + ~40 KB of buffers, all in the app; 0 in APP.BIN.

**How the existing apps move onto it:**

| app | change |
|---|---|
| CWSKIM, WEFAX, JT9 | already on rxkit; add `rk_top()` and `rk_scope()`, and replace their own title line |
| JS8, XARA | their pages keep their bodies; the top bar replaces their title rows |
| HAMCLOCK | full-screen map; the top bar is a toggle, hidden by default |
| FREEDV | the top bar + its own meters |

**How it ties to the launch block and `ui`:**

- The top bar's frequency starts from IN TUNE (or the hand-over).
- What the operator tuned in the app goes back as OUT TUNED.
- The status line shows OUT MSG at return.
- `ui page`/`ui key`/`ui dial` work on the top bar and the scope strip the same way in every app, so one set of
  self-test checks (top bar shows the frequency; MAIN dial moves it; EXIT goes back) runs in every app.
