# cloud/b4-cubesat: CUBESAT app (1200 bit/s BPSK satellite telemetry)

Branch `cloud/b4-cubesat`, from `beta4`. Built by a cloud session on
2026-12-25 with **no radio**: PC-tested and simulator-tested only, on
made-up signals. Nothing here has run on a radio or against a real
satellite. **Receive only**: the app has no transmit code at all, and
`test_tx_paths.py` stays clean.

Item 7 of `docs/cloud/BETA4_APPS.md`.

## What it does

`CUBESAT.BIN` is a ShackBox card app on the kit's page shell
(`apps/kit/kit_page.h`). It decodes the usual amateur cubesat downlink,
1200 bit/s BPSK carrying NRZI (and usually G3RUH-scrambled) AX.25 frames,
from the main receiver's SSB audio (the kit's 16 kHz feed), using the
already-built library `crates/bpsk1200` through its C interface
(`include/shackbox_bpsk1200.h`). Frames with a good FCS are shown as TNC2
text and, while SAVE is on, appended to the card.

- **Main view**: LOCK / hunting with the carrier offset; the audio centre,
  G3RUH or NRZI, and the loop bandwidth; the counts (frames, dropped,
  locks, decode time per second of audio); the frames newest first.
- **SATELLITES view** (the SATS key): the satellites from
  `\IC-705\SAT\SATS.TXT` (the SAT page's file, same format); MAIN picks one,
  TUNE (or MULTI push) tunes the dial in USB so the downlink sits at the
  audio centre. "No SATS.TXT" / "No card" when there is none.
- Keys: **SATS**, **G3RUH** (descrambler on/off), **SAVE** (card log on/off),
  **CLEAR**, EXIT. MULTI moves the centre (10 Hz); MULTI push cycles the
  loop bandwidth (20/40/80 Hz); MAIN scrolls the frames.
- Console: `cubesat` (state and the last frames).

## Screens (simulator, `sim/scripts/app_cubesat.txt`)

Run with no radio, on made-up frames (`sim/fake_modes.c BPSK_HEARD`,
callsign N0CALL-11, no real satellite):

- `cubesat_1_open.png` — the page as it opens, 145.825 MHz USB.
- `cubesat_2_frames.png` — LOCK +213.1 Hz, four TNC2 frames, G3RUH and SAVE
  on, "No card: not saved" (the simulator has no card here).
- `cubesat_3_sats.png` — the SATELLITES view; "No card" (no SATS.TXT in the
  simulator).
- `cubesat_4_toggles.png` — G3RUH off (NRZI) and SAVE off; the decoder
  re-inits on the change (so it is briefly "hunting").

`fit` reports 0 faults (nothing off-screen or overlapping).

## Files

New, all under `firmware/src/apps/cubesat/`:

- `cubesat_data.c/.h` — pure, no screen or radio (host-tested): the
  `SATS.TXT` line/list parser and the USB-dial calculation, the frame ring,
  the card record and rotation, and the `CUBESAT.TXT` settings parse/format.
- `cubesat_rx.c/.h` — the decode task "cubesat": the 16 kHz ring, the
  library calls, the status, and the card owner (frame log and settings).
- `cubesat_ui.c/.h` — the page (status, frame list, SATELLITES view, keys).
- `cubesat_app.c` — the `app_def` and the `cubesat` console word.
- `firmware/src/tests/test_cubesat.c` — the pure logic's host test.
- `firmware/src/include/shackbox_bpsk1200.h` — copied from
  `crates/shackbox-ffi/include/` (the firmware keeps a copy of each FFI
  header it uses, as it does for the others).
- `firmware/sim/scripts/app_cubesat.txt`, `firmware/src/sim/fake_modes.c`
  (a `sbx_bpsk1200_*` stub that makes up frames for the simulator).

Register changes (one "Register CUBESAT" commit): `firmware/build.py`
(APPS), `apps/pages.mk` (PAGE_APPS, CUBESAT_PAGE, CUBESAT_STACK, PAGE_INC),
`app/app_tiles.c`, `app/menu_nav.c`/`.h` (P_CUBESAT, the mode list, the
"more decoders" tile page, the name table, MENU_DIGI_N 44->45),
`app/menu_ui.c` (I_CUBESAT, its drawing and the digi_icon case),
`fs/sd_paths.h` (SDP_APP_CUBESAT), the language files
(`ui/lang/en.txt`, `ja.txt`, `apps.txt` + regenerated `str_id.h`,
`str_en.c`, `str_en_base.c`), `src/Makefile` (TESTS += cubesat) and
`tests/test_menu_nav.c` (the new count).

## The library (crates/bpsk1200)

Unchanged except an added **processor-load** test in `tests/rx.rs`
(`throughput`): it decodes 17.1 s of 16 kHz audio and prints the speed.
On this host (not the radio): about **351x real time**, ~2.9 ms per
second of audio. The radio's Cortex-A9 is slower; the page shows the real
figure as `us/s`.

## Kit calls and settings

- **No new kit call** was needed: the app uses `kit_rx_audio`, `kit_rx_get`,
  `kit_rx_tune`, `KIT_RX_MAIN`, `KIT_USB`, `app_kit_radio_up` and the kit
  page shell, all already there.
- **No new settings byte** in `SETTINGS_MAP.md`: the app keeps its own
  settings in `\SHACKBOX\CONFIG\CUBESAT.TXT` and its frame log in
  `\SHACKBOX\LOGS\CUBESAT.TXT` (rotated to `CUBESAT.OLD` past 256 KB).
- New language keys: `NAV_DIGI_CUBESAT`(+`_WHAT`) and the `CUBESAT_*`
  app-prefixed strings; `SDP_APP_CUBESAT` ("CUBESAT.BIN").

## Memory (estimated, not measured on ARM)

- App `.bss`: a 32 KB audio ring (16384 samples), an 8 KB `SATS.TXT` read
  buffer, a 2 KB card queue + 2 KB write buffer, the frame store
  (32 x 160 bytes ~ 5 KB) and small buffers: about **50 KB** in all. The
  decoder's own state is the library's (static, ~3 KB). No heap.
- Task stack: `STACK` 2048 words (8 KB); the task's deepest frame is a
  512-sample block plus small buffers.

## Tests that ran (all pass)

PC and simulator only, in this cloud machine (no ARM toolchain here):

- `firmware/src/tests/test_cubesat.c`: **81 checks, 0 failed** (settings
  parse/clamp/format, `SATS.TXT` line/list, the USB-dial, the frame ring,
  the card record and rotation). Also clean under
  `-fsanitize=address,undefined`.
- `crates/bpsk1200` (`cargo test -p bpsk1200 --release`): **15 passed, 0
  failed** (noise sweep, static offsets, Doppler ramps and pass shape,
  clock errors, re-acquisition, queue, size, and the new `throughput`);
  `cargo clippy -D warnings` and `cargo fmt --check` clean.
- `cargo build -p shackbox-ffi --target armv7a-none-eabihf`: builds.
- The CUBESAT simulator builds and runs clean, normal and under
  AddressSanitizer/UBSan: `build/sim/CUBESAT-sim` and
  `build/sim-san/CUBESAT-sim`, the script above, **0 faults, no sanitizer
  error**. The whole `make -C src sim` (all 20 app sims) builds with no
  warnings after the shared-list changes.
- `python3 tools/test_menu_tiles.py` 461/0, `test_build_apps.py` 67/0,
  `test_tx_paths.py` 52574/0 (**no transmit path added**),
  `test_apps_page.py` 6/0, `test_lang.py` 3403/0, `lang.py gen --check` 1/0,
  `ja.txt` check 2726/2726 translated.
- `test_menu_nav` host test 6711/0, `test_lang_base` 9/0 (the app's words
  stay out of ShackBox's base table).

## Checks that did NOT run (so not a pass)

- **The ARM firmware build and the full `python3 build.py`**: there is no
  `arm-none-eabi-gcc` in this machine and the toolchain fetch is blocked, so
  the on-ARM build, `app_room.py`, `stage_mem.py` and **`stack_depth.py`**
  (the task-stack check) did not run. The `CUBESAT_STACK` line is in place
  for them; run `python3 firmware/build.py --test` on a full toolchain.
- The whole `make -C src test` (some tests need the Rust modes host library,
  which was not built here); the individual tests above were run by hand.
- `cargo test --workspace` as a whole (bpsk1200 and the FFI build were run;
  the rest was not).
- The SATELLITES **list populated from a real SATS.TXT**, and the **card
  frame log**, were not shown in the simulator: this machine has no
  `mkfs.fat`/`mtools`, so the simulator ran with no card. The parsing,
  the dial calculation and the record format are covered by the host test.

## Not done / limits

- Never on a radio or a real satellite recording (AGC, the SSB filter's
  edges, fading, spin modulation are untested); the library note
  `docs/cloud/bpsk1200.md` lists the signal limits (keep the carrier near
  1500 Hz; only NRZI/G3RUH AX.25 framing, not FUNcube/RS/CCSDS).
- Full Doppler tuning through a pass is the SAT page's job; CUBESAT tunes
  once and lets the Costas loop follow the residual Doppler.

## Radio test steps (Transmit OFF throughout; receive only)

1. Put `CUBESAT.BIN` on the card (`\IC-705\APPS`), start it from
   DIGITAL > APPS or its tile in DIGITAL's "more decoders" page. Check the
   tile and icon show, and that EXIT returns to that page.
2. On a real cubesat pass (e.g. a 1200 bps BPSK bird), tune USB so the
   carrier is near 1500 Hz with the squelch open; confirm LOCK, a sensible
   offset, and TNC2 frames. Try G3RUH on and off, and the loop bandwidths.
3. Put a `\IC-705\SAT\SATS.TXT` with a few satellites on the card; open
   SATS, pick one, TUNE, and confirm the dial moves to the downlink in USB.
   Try a card with no `SATS.TXT` (it should say so, not crash).
4. SAVE on: confirm `\SHACKBOX\LOGS\CUBESAT.TXT` gets records; a missing or
   full card should be reported, not crash. Confirm the settings survive a
   restart (`\SHACKBOX\CONFIG\CUBESAT.TXT`).
5. `info` and the `cubesat` console word: read the counts and the stack
   never used; confirm nothing is ever sent.
