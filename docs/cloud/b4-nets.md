# NETS app (cloud/b4-nets)

Branch `cloud/b4-nets`, from `origin/beta4`. The beta.4 item "NETS app:
netfinder; what is on now and next, a touch tunes" (docs/cloud/BETA4_APPS.md,
docs/NEW_APPS_PLAN.md row 1).

**Not run on a radio.** Built and checked on the PC only (host tests and the
screen simulator); there is no `arm-none-eabi-gcc` on this machine, so the
ARM build (`python3 firmware/build.py`) did not run — see "Checks that did
not run".

## What it does

MENU > DIGITAL > NETS (page 4, Tools), a card app `APPS\NETS.BIN` on the
kit's page (apps/kit/kit_page.h), receive only. It reads the operator's net
list from `\SHACKBOX\CONFIG\NETS.CSV` (the library crates/netfinder, C
interface include/shackbox_netfinder.h; columns in docs/NETS.md) and shows:

- **LIST view**: the nets **On now**, then the **Next** meetings, each with
  its start in the radio's local time and in UTC (a `+1d`/`-1d` note when the
  UTC day differs), the frequency (MHz) and the mode. MULTI scrolls. The top
  line is the clock (local / UTC). With no GPS time yet it says "Waiting for
  the time (GPS)" and lists every net with its schedule text instead of
  computed times.
- **FILTER view**: a Day chooser (All, Today, each weekday) and a Band
  chooser (All, or 160m .. 23cm). The list shows only nets that match.
- **DETAILS view** (touch a net): name, frequency and band, mode, days, the
  start time in its own zone and the length, the time zone, the next start
  (local + UTC + weekday + band), offset/tone, net control, notes, and
  whether it is followed with its reminder. **TUNE** tunes the main receiver
  to the net (frequency + the nearest analog carrier mode for a DV/data net).

Days are counted in each net's own time zone, so a "Monday 20:00
America/New_York" net shows at the right local and UTC time anywhere. DST is
handled by the library. Joining a net **only tunes**: `struct sbx_net` has no
transmit field, the app links no `gen_tx`, and nothing here keys or sends.

Midnight-UTC wrap, nth-weekday-of-the-month nets, no clock, and a bad or
empty list are all handled (the library for the schedule; the app for the
no-clock and no/empty-file cases, which give a plain line, never a crash or a
blank page).

## Screens (simulator)

`src/build/sim/NETS-sim -o OUT sim/scripts/app_nets.txt` draws the LIST, a
net's DETAILS and the FILTER view from a made-up list (sim/fake_nets.c). All
three pass `fit` (nothing off-screen or overlapping). Looked at: the list
shows "On now" (highlighted) and "Next"; details shows every field with the
TUNE key; the filter shows Day/Band and updates the list.

## Files

New, all receive-only, no LVGL in the pure ones:

- `firmware/src/apps/nets/nets_band.{c,h}` — the band a frequency is in
  (pure).
- `firmware/src/apps/nets/nets_view.{c,h}` — the day/band filter, the
  local/UTC time of a meeting, the weekday, a net's days as text, the net
  mode name and the tune mode (pure).
- `firmware/src/apps/nets/nets_clock.{c,h}` — the app's clock (hand-over UTC +
  GPS), pure.
- `firmware/src/apps/nets/nets_card.{c,h}` — reads NETS.CSV into the library's
  list on the remote task; the clock and the local offset.
- `firmware/src/apps/nets/nets_ui.{c,h}` — the three LVGL views.
- `firmware/src/apps/nets/nets_app.c` — the `app_def` (kit_page shell), the
  GPS, the console `nets` command.
- `firmware/src/tests/test_nets.c` — the pure helpers' host test.
- `firmware/src/sim/fake_nets.c` — the simulator stand-in for the library
  (made-up K1ABC/N0CALL list; the real crate runs on the radio).
- `firmware/sim/scripts/app_nets.txt` — the simulator script.
- `firmware/src/include/shackbox_netfinder.h` — copied from
  crates/shackbox-ffi/include (the firmware's copy of the FFI header).

Registered (one commit, "Register NETS"): `firmware/build.py` (APPS),
`firmware/src/apps/pages.mk` (PAGE_APPS, NETS_PAGE, PAGE_INC), app_tiles.c,
menu_nav.{c,h} (P_NETS, the DIGITAL Tools tile, the name "NETS"), menu_ui.c
(I_NETS icon with its own drawing + digi_icon), sd_paths.{c,h} (SDP_APP_NETS,
SDF_NETS, NETS_FILE), the language files and the generated str_id.h/str_en.c.

## Test results (exact)

PC, this machine:

- `test_nets` (host): **61 checks, 0 failed**.
- `crates/netfinder` (`cargo test -p netfinder --release`): all pass
  (22 + 15 + 4 tests, 0 failed).
- `shackbox-ffi` net interface (`cargo test -p shackbox-ffi net`): the
  net_if tests pass (7, 0 failed).
- `tools/test_menu_tiles.py` (icons + sections): **461 checks, 0 failed** —
  NETS has its own icon (I_NETS), shared with no other tile, and is in one
  DIGITAL section (Tools).
- `tools/test_sd_paths.py`: **193 checks, 0 failed**.
- `tools/test_lang.py`: **3403 checks, 0 failed**; `lang.py gen --check` ok.
- `tools/test_build_apps.py`: **67 checks, 0 failed**.
- `tools/test_apps_page.py`: **6 checks, 0 failed**.
- `tools/test_tx_paths.py`: **52786 checks, 0 failed** — NETS adds no
  transmit path.
- `tools/test_stack_depth.py`: **108 checks, 0 failed**.
- `tools/test_sim_apps.py --only NETS`: **24 checks, 0 failed**.
- `tools/test_sim_all_pages.py`: **1162 checks, 0 failed** — NETS opens in
  ShackBox (`ui page` = NETS), its shot is not blank, EXIT goes to DIGITAL,
  and the warm run passes.
- `cargo fmt -p netfinder --check` clean; `cargo clippy -p netfinder
  --release` clean.
- The whole simulator builds with gcc (shackbox-sim and every app sim,
  including NETS-sim), which compiles all of the app's C.

## Memory and stack

Static buffers in the app (ARM figures not measured — no ARM build here):
`nets_card.c` lends the library ~10 kB from a 12 kB static `work` buffer and
streams the file through a 4 kB `chunk` buffer (≈ 16 kB .bss total), plus the
UI state. No FreeRTOS heap is used (an app has none). The app adds no task
(no decoder), so no new task stack; `test_stack_depth.py` passes. `RAM_MARGIN`
and every stack margin are untouched.

## Kit calls and settings

- Kit calls used, all existing: `kit_rx_tune`, `kit_rx_get`/the mode map
  (nets_view `nets_kit_mode` → KIT_*), `kit_note`, the kit page shell. **No
  new kit call was added.**
- **No new settings byte.** The list is the app's own card file
  (`NETS.CSV`); `SDF_NETS` was added to sd_paths for it.
- Network: **none.** Nothing connects to any service.

## What is not done

- Not run on a radio (the main gap).
- `TZ_RADIO` ("LOCAL"/"RADIO") nets are timed with the radio's **current**
  UTC offset (rule = none). For near-term "on now / next" this is correct;
  a far-future LOCAL meeting that crosses a DST change could be off by an
  hour. Named zones keep their own DST (the library), so prefer a named zone
  or a fixed offset in NETS.CSV for anything far ahead.
- The list is **read-only** on the radio: no editing a net, toggling follow,
  or the "a net is on now, join?" reminder pop-ups (the library's
  `sbx_net_events`/`sbx_net_next_event` exist for a later net-reminder
  feature). Follow and the reminder minutes are shown from the CSV.
- The TUNE key tunes frequency and mode only; it does not set the repeater
  offset or CTCSS tone (those are shown in the details).

## Checks that did not run (not a pass)

- `python3 firmware/build.py` (the ARM build of NETS.BIN and APP.BIN): **did
  not run** — no `arm-none-eabi-gcc` on this machine. The simulator's gcc
  build compiled all of the app's C instead.
- The full `make -C firmware/src test` has 78 pre-existing environmental
  failures here, none involving NETS: 162 FAT/card-image checks need
  `mkfs.vfat` (dosfstools + mtools, not installable here); `test_card_check`
  and `test_bug_report` need a PC build of `libshackbox_modes.a`;
  `test_meter_draw` and `test_layout_mem` stop with status 86 (an external
  tool). `test_nets` itself passes.
- `cargo test --workspace --release` did not finish within the time budget
  (compile time); no Rust was changed, and netfinder and the FFI net
  interface were run on their own (above).

## Radio test steps (for Bruce)

1. Build the card with NETS.BIN (`python3 firmware/build.py`), copy it to
   `\IC-705\APPS`. Put a `NETS.CSV` (docs/NETS.md example, all made-up) in
   `\SHACKBOX\CONFIG`.
2. MENU > DIGITAL (page 4, Tools) > NETS. Check the tile's icon and that it
   opens; with no NETS.CSV it should say there is no list, not crash.
3. With a GPS fix: the top line shows the local/UTC clock; "On now" and
   "Next" list the right nets at the right local and UTC times. Compare a
   known named-zone net (e.g. an ET evening net) against the clock.
4. MULTI scrolls the list. FILTER: Day and Band narrow it. Touch a net →
   details; **TUNE** tunes the main receiver to it (check it lands on the
   frequency and mode, and that ShackBox returns there on EXIT).
5. Confirm NETS never keys: Transmit may stay OFF throughout; nothing in the
   app asks the transmit guard (the `nets` console word reports "nothing is
   sent").
6. Edge cases: an empty NETS.CSV, a file with a few bad rows (the `nets`
   console word reports the skipped count), no GPS time (the "Waiting for the
   time" list of every net), and a net on a band outside the receiver (TUNE
   should refuse with "Off the bands", not crash).
