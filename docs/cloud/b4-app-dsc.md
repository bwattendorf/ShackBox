# cloud/b4-app-dsc — marine DSC receive card app (DSC.BIN)

Branch `cloud/b4-app-dsc`, from `beta4`. A receive-only card app for marine
Digital Selective Calling (ITU-R M.493), wrapping the `crates/dsc` library
and its `sbx_dsc_*` C interface. Nothing keys the radio or transmits;
nothing connects to any service.

## What it does

MENU > DIGITAL > DSC opens `DSC.BIN` on the app kit (like ACARS/NAVTEX).
While it is open the radio's 16 kHz receive-audio feed is pushed straight
to shackbox-modes' DSC decoder and decoded calls are listed, newest first.

- **List:** UTC, the call's format (DIST, ALL, GRP, AREA, INDV), the
  sender's MMSI, and the nature of a distress (else the category). A
  distress is drawn in amber.
- **Reader** (touch a row, or MULTI + READ): format and category, from/to
  MMSI (with ship/coast/group), nature of distress, position
  (`DD MM'N DDD MM'W`), time (`HH:MM UTC`), first/second telecommand, the
  raw frequency/channel digits, and the end-of-sequence.
- **CHAN:** cycles the DSC calling/distress frequencies — 2187.5 (MF),
  4207.5, 6312, 8414.5, 12577, 16804.5 kHz (HF, tuned USB with the carrier
  1.7 kHz below the assigned frequency) and VHF channel 70 (156.525 MHz,
  FM). MF/HF entries run the decoder's 100 Bd channel, VHF the 1200 Bd one;
  CHAN re-inits the decoder for the new channel.
- **SAVE** (on at start): each call appended to `\SHACKBOX\DSC\DSC.TXT`
  (past 128 KiB it becomes `DSC1.TXT`), via the remote task's queue.
- **Status line:** hunting / in step, AFC Hz, calls decoded, decoder CPU.
- English and Japanese labels (en.txt / ja.txt; `DSC_ DSC` in apps.txt).
- Own icon (a life-buoy, `I_DSC`) and its tile in the DIGITAL "more
  decoders" section; EXIT puts the radio back where ShackBox had it.

## Files

New:
- `firmware/src/apps/dsc/dsc_msg.{h,c}` — the pure parts: the call list
  (fixed records, no arena), the ITU-R M.493 named tables (format,
  category, nature, telecommands, EOS), MMSI/position/time in words, the
  row, the reader detail, the card record, and the frequency presets.
- `firmware/src/apps/dsc/dsc_rx.{h,c}` — the `dsc` task: the 16 kHz feed to
  the decoder, the decoder's lent work area + audio ring + call list in one
  heap block (`page_mem_take`), poll → list → card queue; `dsc_rx_poll`
  writes `DSC.TXT` from the remote task.
- `firmware/src/apps/dsc/dsc_ui.{h,c}` — the LVGL page (list, reader, CHAN,
  SAVE, READ), modeled on `acars_ui.c`.
- `firmware/src/apps/dsc/dsc_app.c` — the `app_def` and the `dsc` console
  command.
- `firmware/src/tests/test_dsc_msg.c` — host test of the pure parts.
- `firmware/sim/scripts/app_dsc.txt` — the simulator script.
- `docs/cloud/b4-app-dsc.md` (this file); a DSC section added to
  `docs/MANUAL.md`.

Library/FFI brought onto `beta4` from `cloud/dsc` (first commit of this
branch): `crates/dsc`, `crates/shackbox-ffi/src/dsc_if.rs`,
`include/shackbox_dsc.h`, `c/test_dsc.c`, and the registrations in the
workspace `Cargo.toml`, `shackbox-ffi` (`Cargo.toml`, `lib.rs`,
`abi_guard`), `c/Makefile` and `docs/PROVENANCE.md`.
`firmware/src/include/shackbox_dsc.h` is the firmware's copy of the FFI
header.

Shared lists (one "Register DSC" commit): `firmware/build.py` APPS,
`apps/pages.mk` (`PAGE_APPS`, `DSC_PAGE`, `DSC_STACK`, `PAGE_INC`),
`app/app_tiles.c`, `app/menu_nav.{h,c}` (the `P_DSC` page number,
`MENU_DIGI_N`, the modes list, the DIGITAL tile section, the name table),
`app/menu_ui.c` (`I_DSC` icon + drawing + `digi_icon`), `fs/sd_paths.{h,c}`
(`SDP_APP_DSC`, `SDP_DSC` kind, `DSC_DIR`/`DSC_FILE`), the language files,
`src/Makefile` (the `dsc_msg` test), and `src/sim/fake_modes.c` + the sim
script (the simulator's page list).

## Simulator screens (PC)

`DSC.BIN` built and run in its own simulator (fake `sbx_dsc_*` in
`fake_modes.c` hands over four made-up calls: a distress "sinking" with a
position off New England, an individual routine call, an all-ships safety
call and a group call; ship MMSIs 316.. / 338.., no real vessel).

- `dsc_1_open`, `dsc_2_list` — the list fills, the distress in amber.
- `dsc_3_distress` — the reader on the distress: From 316123456 ship,
  Nature Sinking, Position 41 18'N 070 42'W, Time 14:32 UTC.
- `dsc_4_routine` — the reader on an individual routine call.
- `dsc_5_chan_save` — CHAN and SAVE.

Every screen: text fits, nothing off the screen or covered, EXIT hands back
to ShackBox.

## Tests (PC only; exact results)

Run on this branch with the pinned toolchain (rustfmt/clippy 1.97.0):

- `cargo test -p dsc --release`: 18 unit + 9 integration, 0 failed.
- `make -C firmware/src test` → `test_dsc_msg`: **82 checks, 0 failed**.
- `shackbox-ffi` `abi_guard::no_float_arguments_or_returns`: pass (no float
  across the C interface, with `dsc_if` included).
- `c/test_dsc` (the DSC C interface against the built `libshackbox_modes.a`):
  "all checks passed".
- `python3 tools/test_menu_tiles.py`: 461 checks, 0 failed (DSC has its own
  icon and one DIGITAL section).
- `python3 tools/test_build_apps.py`: 67 checks, 0 failed.
- `python3 tools/test_sd_paths.py`: 196 checks, 0 failed.
- `test_menu_nav` (built with the lang sources): 6711 checks, 0 failed
  (`MENU_DIGI_N` updated 44 → 45, a `P_DSC` back-row check added).
- `python3 tools/test_tx_paths.py`: **52574 checks, 0 failed** — DSC adds no
  transmit path.
- `python3 tools/test_sim_apps.py --only DSC`: 27 checks, 0 failed.
- `python3 firmware/tools/lang.py gen --check`: 0 failed;
  `lang.py check ja.txt`: 2723 of 2723 strings translated.
- `cargo clippy -p dsc -p shackbox-ffi --release -- -D warnings`: clean.
- `cargo fmt --check`: clean (the ported `crates/dsc` library was
  reformatted to the pinned 1.97.0 rustfmt, which differs from the
  formatting committed on `cloud/dsc`).

The whole `make -C firmware/src test` run shows 77 failing checks that are
**unrelated to this work and pre-existing**: the FAT/card-image tests
(`test_fat`, `test_transfer`, `test_sd_layout`) need `mkfs.vfat`/`mtools`,
`test_meter_draw`/`test_layout_mem` stop with status 86, `test_card_check`/
`test_bug_report` "did not build", and `test_replay` has one flaky check.
The identical 77 failures appear on a clean `origin/beta4` worktree in this
same sandbox (no `dosfstools`/`mtools`, no host modes library), so they are
environment limits, not DSC.

## NOT tested / not done

- **Not tried on a radio** and **not on real DSC audio** — the simulator
  uses canned calls; the library's figures are from synthetic audio.
- **ARM build not run** (`python3 firmware/build.py`): no
  `arm-none-eabi-gcc` in this cloud sandbox. So the firmware did not link
  for ARM, and **`test_stack_depth`/`tools/stack_depth.py` for `dsc_task`
  did not run** (it needs the ARM `.elf`). `DSC_STACK` is 2048 words
  (8 KiB), the same as the ACARS/AIS/POCSAG tasks; the decoder's state
  lives in the lent work area and the heap block, not on the stack, so it
  is expected to fit, but this is unverified until the ARM build / radio.
- `cargo test --workspace --release` was not run whole (time); the
  DSC-relevant crates (`dsc`, `shackbox-ffi`) pass.
- Card saving is exercised in code and the host test, but the simulator has
  no FAT tooling, so writing `DSC.TXT` was not run end to end here.
- The raw frequency/channel field (telecommand-dependent) is shown as
  decimal digit pairs, not decoded into frequencies/channels (the library
  keeps it raw too).

## Memory and settings

- **Heap while open:** ~24.9 KiB (the simulator reported
  "dsc: 24912 bytes from the heap"): the 16 kHz ring (16 KiB), the decoder's
  lent work area (`DSC_WORK` 4096 B; `sbx_dsc_work_size()` ≈ 3.3 KiB), the
  call list (`DSC_LIST` 48) and the decode block. Freed on close; nothing of
  it in `.bss`.
- **Static `.bss`:** the card queue (`DSC_QUEUE` 2048) + the writer buffer
  (2048) + a record buffer + the status struct (~4.7 KiB), as ACARS has, so
  the last queued calls still reach the card after the page closes.
- **Settings bytes:** none. CHAN and SAVE are RAM-only for the session
  (SAVE defaults on, CHAN defaults to 2187.5 MF/HF); nothing was added to
  `SETTINGS_MAP.md`. The calls go to the app's own card folder.
- **Kit calls added:** none. The app uses the existing `kit_rx_*`
  (`kit_rx_get`, `kit_rx_can`, `kit_rx_tune`, `kit_rx_audio`, `KIT_RX_RATE`).

## To test on the radio

1. Build the card with `DSC.BIN` (`python3 firmware/build.py`); check the
   ARM stack-depth report for `dsc_task` passes and APP.BIN links.
2. MENU > DIGITAL > DSC opens; the tile has the life-buoy icon and sits in
   the DIGITAL "more decoders" section; EXIT returns to that section.
3. On 2187.5 kHz USB (or VHF ch 70 FM with CHAN), with a real or recorded
   DSC signal, confirm calls decode and the fields match a reference
   decoder; check the status line (in step, AFC, calls).
4. SAVE on: confirm `\SHACKBOX\DSC\DSC.TXT` is written and rolls to
   `DSC1.TXT` past 128 KiB.
5. Confirm nothing ever keys the radio (Transmit stays OFF; `dsc` console
   shows "nothing is sent").
