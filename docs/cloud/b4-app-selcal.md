# cloud/b4-app-selcal — SELCAL alert card app (SELCAL.BIN)

Branch `cloud/b4-app-selcal`, from `origin/beta4`. A receive-only card app
that decodes aircraft **SELCAL** (selective-calling) tone bursts on the
aeronautical channels and alerts on a code you choose. It wraps the library
from `origin/cloud/selcal` (`crates/selcal`, `sbx_selcal_*`), which was
brought onto this branch, and copies the shape of `firmware/src/apps/navtex`
and `firmware/src/apps/acars`.

Receive only: nothing in this work transmits, keys the radio, asks `gen_tx`
or `tx_guard`, or connects anywhere. SELCAL is on the "never transmit" list
with ACARS, NAVTEX and AIS. No change was made to `tx_guard`, the SWR trip,
the PA protection, the power cap, the band plan, the watchdog, Transmit OFF
at power-on, `RAM_MARGIN` or any stack margin.

## The library (brought in, not re-written)

The two commits of `origin/cloud/selcal` (`68b3f208`, `d3a276b0`:
`crates/selcal`, the no_std SELCAL-16/32 Goertzel tone decoder; its FFI
`sbx_selcal_*` in `crates/shackbox-ffi/src/selcal_if.rs` +
`include/shackbox_selcal.h`; the C test; `docs/PROVENANCE.md`) were
cherry-picked onto this branch (the only conflicts were the workspace
`Cargo.toml` members list and the C `Makefile` test list; both resolved to
keep beta4's set and add SELCAL). The library's own provenance (ICAO Annex
10 Vol III, Amendment 91; no decoder source read) is unchanged in
`docs/PROVENANCE.md`.

## What the app does

- `apps/selcal/selcal_rx.c` / `.h`: the decoder's own FreeRTOS task. The
  main receiver's audio (16 kHz, `kit_radio.h` `kit_rx_audio`) goes into a
  2-second ring; the task drains it in 256-sample blocks into the decoder
  (`sbx_selcal_init(tones, 16000)`), takes each decoded four-character code,
  keeps the newest 16, counts pulses/codes/targets/lost, and raises an alert
  (an increment the UI watches) when a code matches the chosen target. All
  static buffers (no heap), under critical sections. **16 kHz**: the kit
  feeds 16 kHz, which the library accepts (4000–96000); no resampler is
  needed. `rx_16k.rs` proves the decode and the target alert at 16 kHz.
- `apps/selcal/selcal_ui.c` / `.h`: the kit page (`kit_page_shell`). Top
  line frequency/mode/S-meter; `Alert: <code>/none`; `Tones: 16/32`; the
  counts; the "Heard" list of codes (newest first, a target marked `!` in
  amber); the legal/tune note; and the keys. On a target code a note flashes
  (`SELCAL for ABCD`).
- `apps/selcal/selcal_app.c`: the `app_def` (kit page shell), the console
  command `selcal [clear | watch]`, and the card reader. The **alert code
  and tone set** come from `\SHACKBOX\CONFIG\SELCAL.TXT` (lines
  `target=ABCD` and `tones=16|32`), read like CWSKIM reads `SKIMCALL.TXT`; a
  bad target is dropped by the library's own check, a missing/empty/damaged
  file leaves the defaults (SELCAL-16, no target) and a plain "no SELCAL.TXT"
  note — never a crash. MAIN tunes (the aeronautical channel, in AM or USB);
  `keep_tune` leaves the radio where the page left it.

Keys: **TONES** (SELCAL-16 / SELCAL-32, which clears the list), **CLEAR**
(forget the list), **EXIT** (back to DIGITAL, radio unchanged).

### Icon and menu place (Bruce, 2026-12-25)

Its own icon `I_SELCAL` (two tone pulses of two tones with an alert ring;
`draw_digi_icon` in `app/menu_ui.c`), distinct from every other tile
(`test_menu_tiles.py` checks this). Its tile sits in MENU > DIGITAL's "more
decoders" section (page 4), with JS8/JT9/CWSKIM/WEFAX, the receive-only
decoders — not DV (SELCAL is not voice). The APPS list draws the same icon.
A missing `SELCAL.BIN` shows the tile as not installed, never a dead key
(the shared card-app mechanism). EXIT returns to the section it was opened
from.

### English and Japanese

Every label is translatable (`tr(STR_SELCAL_*)` for the page, `STR_MENU_
SELCAL` / `STR_NAV_DIGI_SELCAL` / `STR_NAV_DIGI_SELCAL_WHAT` for the menu).
English in `src/ui/lang/en.txt`, Japanese in `src/ui/lang/ja.txt`
(machine-drafted, as the rest of ja.txt; wants a native-speaker review
before a release, like all of ja.txt), the app prefix registered in
`src/ui/lang/apps.txt` (`SELCAL_ SELCAL`), and `str_id.h` / `str_en.c` /
`str_en_base.c` regenerated with `tools/lang.py gen`.
`python3 tools/lang.py check src/ui/lang/ja.txt`: 2717 of 2717 translated,
0 skipped.

## Files

Added:
- `firmware/src/apps/selcal/selcal_app.c`, `selcal_ui.c`, `selcal_ui.h`,
  `selcal_rx.c`, `selcal_rx.h`
- `firmware/src/include/shackbox_selcal.h` (copy of the FFI header, as the
  other apps keep theirs)
- `firmware/sim/scripts/app_selcal.txt` (the simulator script)
- `crates/selcal/tests/rx_16k.rs` (decode + target alert at the firmware's
  16 kHz feed rate)
- plus the whole `crates/selcal` + FFI, cherry-picked from `cloud/selcal`

Changed (one "Register SELCAL" set of shared lists, only added lines except
the test count):
- `firmware/src/apps/pages.mk` (PAGE_APPS, SELCAL_PAGE, SELCAL_STACK,
  PAGE_INC)
- `firmware/build.py` (APPS: `SELCAL.BIN`, `sbx_selcal_init`)
- `firmware/src/fs/sd_paths.h` (`SDP_APP_SELCAL`, `SELCAL_FILE`)
- `firmware/src/app/menu_nav.h` (`P_SELCAL`, `MENU_DIGI_N` 44→45)
- `firmware/src/app/menu_nav.c` (the digi mode row, the DIGITAL tile, the
  page name)
- `firmware/src/app/app_tiles.c` (the card-app tile)
- `firmware/src/app/menu_ui.c` (`I_SELCAL` enum, `digi_icon` case, the icon
  art)
- `firmware/src/ui/lang/en.txt`, `ja.txt`, `apps.txt` and the regenerated
  `str_id.h`, `str_en.c`, `lang/str_en_base.c`
- `firmware/src/sim/fake_modes.c` (canned SELCAL codes for the simulator)
- `firmware/src/tests/test_menu_nav.c` (`MENU_DIGI_N` 44→45 — the real new
  count — and two added checks for `P_SELCAL`'s back-nav and tile page)
- `docs/MANUAL.md` (a SELCAL section after ACARS) and the regenerated
  `build/site/manual/index.html`

## Kit calls and settings

- Kit calls used, all already in `kit_radio.h` / `app_kit.h` / `kit_page.h`:
  `kit_rx_audio`, `kit_rx_get`, `kit_rx_tune`, `kit_mode_name`,
  `app_kit_radio_up`, `kit_note_in`, the kit page shell. **No new kit call
  was added.**
- **No settings bytes added.** The alert code and tone set live in the
  app's own card file (`\SHACKBOX\CONFIG\SELCAL.TXT`), as the rules prefer.

## Screens (simulator)

`tools/test_sim_apps.py --only SELCAL` writes, all non-blank, `fit` with 0
faults: `selcal_open.png` / `selcal_1_open.png` (frequency, Alert: none,
Tones: 16, counts, the Heard list ABCD/JKPS/KMGQ, the legal note, the keys);
`selcal_2_codes.png` (the codes in); `selcal_3_tones32.png` (TONES →
Tones: 32, the list cleared); `selcal_4_cleared.png` (CLEAR). English only
in the simulator; the Japanese strings are checked by `tools/lang.py check`.

## Tests — exact results

Run here (all pass):
- `cargo test -p selcal --release`: library 15/0; `rx_16k` (my file) 3/0
  (16-set and 32-set round trips and the target alert at **16 kHz**).
- `cargo fmt -p selcal -- --check`: clean. `cargo clippy -p selcal
  --all-targets --release -- -D warnings`: clean (0 warnings).
- `make -C crates/shackbox-ffi/c test_selcal && ./test_selcal`:
  `PASS test_selcal` (the C interface, built against the host
  `libshackbox_modes.a`).
- Simulator: `make -C src sim SDL=0` builds `SELCAL-sim` (and every other
  app) with no error. `tools/test_sim_apps.py --only SELCAL`: **24 checks,
  0 failed**. `tools/test_sim_all_pages.py`: **1162 checks, 0 failed**.
  Under AddressSanitizer + UBSan (`make -C src sim SAN=1` then
  `tools/test_sim_apps.py --only SELCAL --san`): **24 checks, 0 failed**,
  no memory error or undefined behaviour in the task, ring or heard list.
- `tools/test_menu_tiles.py`: **461 / 0** (SELCAL has one app_tiles line, a
  DIGITAL tile, its own un-shared icon, the right section).
- `tools/test_build_apps.py`: **67 / 0**. `tools/test_tx_paths.py`:
  **52483 / 0** (no transmit path). `tools/test_sd_paths.py`: **193 / 0**.
- `tools/test_manual_render.py`: **OK** (10 tests) after regenerating the
  manual page.
- Firmware host C tests touched by the change, built and run with the host
  modes lib: `test_menu_nav` **6711 / 0**, `test_app_tiles` **542 / 0**,
  `test_apps` **273 / 0**.

## NOT done / NOT run (honest)

- **Nothing was tried on a radio.** Not tried on a radio.
- **The ARM firmware build did not run**: this cloud machine has no
  `arm-none-eabi-gcc` toolchain. So `python3 firmware/build.py` (the real
  `SELCAL.BIN`), and the link-time checks it runs — **`tools/stack_depth.py`
  (`test_stack_depth`)**, `app_room.py` and `stage_mem.py` — **did NOT run**.
  The decoder task's stack is set to 2048 words (8 KB) in
  `selcal_rx.c` / `SELCAL_STACK`, the same as ACARS's and NAVTEX's; it
  still needs the ARM `stack_depth` check on a real build.
- The full `cargo test --workspace --release` and full `make -C src test`
  did not complete inside the time available here; the SELCAL crate, the C
  FFI test, and the firmware host C tests the change touches were run
  instead (above). `src/tests/test_sd_layout.c` could not run in this
  machine (it needs `mkfs.vfat`, which is absent); it does not reference
  SELCAL and is unaffected by this change.
- The library's decode thresholds (`Params::default`) were only measured on
  synthetic signals and a synthetic speech model (see `docs/cloud/selcal.md`
  "Not done"); they want checking against a **real off-air SELCAL
  recording** and on the radio's AM audio feed.

## To test on the radio

1. Build on an ARM machine: `python3 firmware/build.py` (needs the pinned
   `arm-none-eabi` toolchain), which runs `stack_depth`, `app_room` and
   `stage_mem` on `SELCAL.BIN` — confirm those pass, above all the
   `selcal_task` stack depth.
2. Put `SELCAL.BIN` in `\IC-705\APPS` (the SD maker / `ic705_update.py` /
   `release.py` pick it up automatically — it is a normal page app).
3. Open MENU > DIGITAL > (more decoders) > SELCAL. Check the tile's icon,
   that the page opens, the top line shows the frequency/mode/S-meter, and
   EXIT returns to DIGITAL with the radio unchanged.
4. Make `\SHACKBOX\CONFIG\SELCAL.TXT` with `target=ABCD` and `tones=16`.
   Reopen (or `selcal watch` on the USB console); check "Alert: ABCD".
5. Tune an aeronautical SELCAL channel (HF or VHF airband) in AM or USB,
   or feed a known SELCAL burst from a second source into a dummy load /
   the audio path, and confirm the codes appear in the Heard list and that
   the chosen code raises the `!` mark and the flashed note. Compare the
   decoded characters against the known code; check that speech and noise on
   the channel do **not** produce false codes.
6. TONES switches 16/32 (the list clears and "Tones" changes); CLEAR
   empties the list; `selcal` on the USB console shows the same state.
7. Confirm the Japanese labels with `\IC-705\LANG.TXT` from
   `src/ui/lang/ja.txt` (and the font); a native-speaker review of the
   SELCAL strings is still wanted.
8. Airband transmit must stay impossible (the band plan refuses it);
   `test_tx_paths` already proves the app has no transmit path.
