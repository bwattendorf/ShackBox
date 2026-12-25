# cloud/b4-app-same — NWRSAME.BIN: NOAA Weather Radio SAME alert card app

A receive-only card app that wraps the SAME / EAS receiver from
`origin/cloud/nwr-same` (`crates/nwrsame`, `crates/shackbox-ffi/src/
nwrsame_if.rs`, `include/shackbox_nwrsame.h`; 47 CFR 11.31) and shows the
warnings NOAA Weather Radio and the Emergency Alert System send: the
event, the counties, and when each expires. Nothing transmits; nothing
connects to a server.

Branch: `cloud/b4-app-same` from `origin/beta4`. The library was brought in
by merging `origin/cloud/nwr-same`.

## What it does

- **MENU 2 > DIGITAL page 5 (More decoders) > NWR SAME**, or DIGITAL > APPS.
  Its own tile and icon (a warning triangle with broadcast waves); EXIT
  comes back to where it was opened. A missing `NWRSAME.BIN` shows the tile
  as **not installed**, never a dead key.
- Reads the FM receive audio (the kit's 16 kHz feed, converted to 12 kHz by
  the library's own converter, `apps/rxkit/rx_feed.c`) and runs the SAME
  receiver on the app's own task. The squelch must be open.
- **TUNE** steps the seven NOAA Weather Radio channels (162.400–162.550
  MHz, FM). `keep_tune` leaves ShackBox on the channel on EXIT.
- The list shows each warning newest first: `!` if it covers the operator,
  the event (`TOR (Tornado Warning)`; a code with no name shows its
  category — Warning/Watch/Emergency/Statement/Test/Notice — from the last
  letter, the 47 CFR 11.31 convention), the originator, the county count,
  and the expiry (UTC day + HH:MM). A top line counts alerts, EOMs, bad
  (un-voted) and filtered headers, the county-filter size, and seconds of
  audio; **ALERT TONE** shows while the 1050 Hz attention tone is present.
- **County filter:** `\SHACKBOX\CONFIG\COUNTIES.TXT`, FIPS `PSSCCC` (or
  `SSCCC` whole-county) codes separated by space/comma/newline, `#` a
  comment; **COUNTY** reads it again. With no file every warning is shown
  but none flagged.
- **CLEAR** forgets the list. Console: `same` (`same tune|county|clear`).
- Receive only: no `gen_tx`, no `kit_tx`, no keying path. `test_tx_paths`
  stays green with NWRSAME.BIN in the image.

## Files

- `firmware/src/apps/nwrsame/same_run.{c,h}` — the run module around the FFI
  (pure, host-testable): start, push audio and drain decoded alerts into a
  ring, county parsing, the view copy, and the event-code line.
- `firmware/src/apps/nwrsame/nwrsame_app.c` — the app shell: task, screen
  (rxkit `rx_ui`), TUNE/COUNTY/CLEAR/EXIT keys, the `same` console command,
  reading `COUNTIES.TXT`.
- `firmware/src/tests/test_nwrsame_app.c` — the host test (below).
- `firmware/src/include/shackbox_nwrsame.h` — the library header, copied in
  from `crates/shackbox-ffi/include/` as the other `shackbox_*.h` are.
- Card: `\IC-705\APPS\NWRSAME.BIN`; optional `\SHACKBOX\CONFIG\COUNTIES.TXT`.

## Screens

- DIGITAL page 5 "More decoders 5/6" shows the NWR SAME tile with its own
  icon and label, alongside JS8/JT9/CW SKIM/WEFAX, in the simulator
  (`tools/test_sim_all_pages.py`; the tile reads "not installed" there
  because the sim has no card file, as for the other card apps). The app's
  own screen is a card-app screen and, like CWSKIM/WEFAX/JT9, is not built
  into the simulator, so it was not rendered there; its layout and stack
  are checked by the ARM build and the host test instead.

## Kit calls and settings added

- **No new kit calls.** The app uses the existing `rx_feed`, `kit_radio`
  (`kit_rx_audio`, `kit_rx_get`, `kit_rx_tune`) and `rx_ui`.
- **No new settings bytes.** The county list is the card file
  `COUNTIES.TXT`; two `sd_paths.h` names were added (`SDP_APP_NWRSAME`,
  `COUNTIES_FILE`).

## Memory and stack (measured, ARM release build)

- `NWRSAME.BIN` 585,648 bytes; program (code + data + .bss) 1,866,752 bytes
  at `0x20010400`; `app_room` reports 0 needed against the margin.
- `same_task` stack: at most **9,556 of 16,384 bytes** (6,828 left, 4,096
  wanted). `gui_task`: at most 10,224 of 16,384 (checked by the image rule).
- `RAM_MARGIN`, stack margins and `tx_guard` were not touched.

## Tests (exact results)

Run with the host library at `target/release/libshackbox_modes.a` and the
ARM library at `target/armv7a-none-eabihf/release/libshackbox_modes.a`
(SBX_MODES_LIB / SBX_MODES_HOST_LIB).

- `cargo test -p nwrsame --release`: **17 passed, 0 failed** (the library).
- `test_nwrsame_app` (new; the app's run module through `rx_feed` with the
  library's SAME receiver): **45 checks, 0 failed** — a WXR/TOR header for
  two counties decoded from the three voted copies with its event, org,
  station, locations, purge, issue and expiry; the county filter marking
  for_me/not; `COUNTIES.TXT` parsing (comments, 5-/6-digit codes, junk
  dropped); the event line (known names + last-letter category); EOM; noise
  alone decodes nothing; `tx_guard` sees no request.
- `test_nwrsame` (library C test): PASS.
- Host C tests: `test_app_tiles` 542/0, `test_menu_nav` 6709/0 (its
  `MENU_DIGI_N` constant bumped 44→45 for the new mode), `test_apps` 273/0,
  `test_pack` 20229/0.
- Python checks: `test_build_apps` 67/0 (expected app set + fake-build set
  extended for NWRSAME.BIN), `test_menu_tiles` 461/0, `test_sd_paths` 193/0,
  `test_lang` 3403/0, `test_apps_page` 6/0, `test_app_port` 48/0,
  `test_tx_paths` 52379/0, `test_stack_depth` 105/0,
  `test_sim_all_pages` 1162/0 (NWR SAME opens), `test_manual_render` OK.
- `cargo clippy -p nwrsame --release --all-targets -- -D warnings`: clean.
  `cargo clippy -p shackbox-ffi --release --lib -- -D warnings`: clean after
  fixing a pre-existing `unwrap_or_default` lint in `nwrsame_if.rs`.
- `cargo fmt --check`: clean (the merged SAME library files were formatted
  to the repo's rustfmt 1.9.0; they were not before).
- ARM build: `NWRSAME.BIN` and `APP.BIN` built with the ARM toolchain and
  passed their `app_room`/`stack_depth` checks; the simulator built.

## Not done / not tested

- **Not tried on a radio** (cloud session, no radio). The whole chain is
  unverified on real off-air SAME audio; the library's own SAME decode is
  itself unverified against a real recording.
- `make -C firmware/src test` and `python3 firmware/build.py` were **not run
  whole** (each exceeds the 10-minute shell limit here): the relevant host
  tests were run individually (listed above), and `NWRSAME.BIN` + `APP.BIN`
  were built individually from the full ARM pipeline. `cargo test
  --workspace` was not run whole; `nwrsame` was. These should be run in full
  on a machine without the time limit before merge.
- Only the common NWR event codes are named; others show the raw code and a
  category. The EAS two-tone (853/960 Hz) attention signal is not detected
  (the SAME decode is the same for it); only the NWR 1050 Hz tone is.
- Expiry uses a 365-day year (a one-day slip only across a leap-year New
  Year; shown for information).

## To test on the radio

1. Put `NWRSAME.BIN` in `\IC-705\APPS` (and optionally a `COUNTIES.TXT` with
   your FIPS codes in `\SHACKBOX\CONFIG`). Open MENU 2 > DIGITAL page 5 >
   NWR SAME (or DIGITAL > APPS).
2. **TUNE** to the strongest NOAA Weather Radio channel; confirm the audio
   and the squelch are open. Wait for a Required Weekly/Monthly Test (RWT /
   RMT) or a real warning. Check the event, counties, originator and expiry
   against the voice message; confirm `!` and amber appear only for a county
   in `COUNTIES.TXT`.
3. **COUNTY** re-reads the file; **CLEAR** empties the list; the `same`
   console command prints the same. Confirm nothing ever keys (Transmit
   stays OFF; `same` shows "nothing is sent").
