# cloud/b4-app-time — WWV.BIN, a receive-only time-signal card app

Branch `cloud/b4-app-time`, from `origin/beta4` (one of the beta.4 cloud
items, docs/cloud/BETA4_APPS.md). It adds **WWV.BIN**, a card app that reads
the UTC time off the air from WWV/WWVH and shows it, wrapping the
`crates/wwv` library (brought in from `origin/cloud/time-signal`). Receive
only; nothing in it transmits and there is no transmit code to key.
**Not tried on a radio.**

## What it does

WWV (Fort Collins) and WWVH (Kauai) send the same NIST 100 Hz time code on
AM, on 2.5 / 5 / 10 / 15 / 20 / 25 MHz. The app tunes one of them in AM,
pushes the receive audio to `crates/wwv`'s decoder, and shows the decoded
UTC date and time, the two daylight-saving flags, the leap-second warning,
the UT1 − UTC correction, the confidence and the lock state, so the operator
can **check or set the radio's clock with no GPS and no Wi-Fi**. It only
DISPLAYS the time — it never changes the clock itself (setting the RTC would
need the clock/settings wiring this branch must not touch; the operator sets
it by hand in SET > Time).

- A ShackBox page on the kit's page shell (`apps/kit/kit_page.h`): the
  status bar, title bar, theme and language as any ShackBox page.
- On open it tunes **10 MHz AM**. **MULTI** steps the six WWV frequencies
  (forgetting the decode and re-acquiring), **MAIN** fine-tunes 100 Hz a
  step. **EXIT** goes back; `keep_tune = 0`, so ShackBox returns to the
  frequency it had before the app started (not the WWV frequency).
- The big line is a **live UTC clock** (run on from the last trusted frame
  by the radio's own millisecond clock) once two frames agree; before that
  it shows the last decoded minute, or *Waiting...*. The decode library
  requires `agree >= 2` before a clock is trustworthy, as WSPR does.
- Its own distinct icon (`I_WWV`: a clock sending its time out on radio
  waves) and a tile in **DIGITAL > Tools** (the operator's tools, with DMM
  and PRESETS); also on the DIGITAL > APPS list. A missing `WWV.BIN` shows
  the tile as not installed.

## Screens (simulator)

`firmware/sim/scripts/app_wwv.txt`, run by `tools/test_sim_apps.py`
(headless, SDL=0). The simulator's canned decode is in
`firmware/src/sim/fake_modes.c` (sbx_wwv_*; 2026 day 359 20:08 UTC, DST on,
UT1 +0.2 s, as the host test's):

- `wwv_1_open.png` — opened, searching.
- `wwv_2_time.png` — **Synced (conf 100%)**, the big green live clock
  `20:12:00`, `2026-12-25  day 359  UTC`, `DST in effect  UT1 +0.2 s`,
  `agree 3  frames 4  0 s`, the hint `MAIN: tune   MULTI: WWV band`, and the
  note that it never sets the clock.
- `wwv_3_band.png` — after MULTI: `WWV/WWVH 15 MHz AM`, the decode reset
  (Locked / Waiting...), confirming a band step forgets and re-acquires.

`fit` reported **0 faults** (nothing off the screen or covered) at 480×272.

## Files

New, all MIT, our own code:

- `firmware/src/apps/wwv/wwv_rx.h`, `wwv_rx.c` — the work with no screen or
  radio in it (the audio ring, the pump that drains it to the decoder and
  takes the frames, the status). Host-testable.
- `firmware/src/apps/wwv/wwv_ui.h`, `wwv_ui.c` — the page (kit_page shell).
- `firmware/src/apps/wwv/wwv_app.c` — the `app_def`, the `wwv` console word.
- `firmware/src/include/shackbox_wwv.h` — the library header, copied from
  `crates/shackbox-ffi/include/` (the firmware mirrors the headers it uses).
- `firmware/src/tests/test_wwv_app.c` — the host test (below).
- `firmware/sim/scripts/app_wwv.txt` — the simulator script.

The `crates/wwv` library and its FFI (`crates/shackbox-ffi/src/wwv_if.rs`,
`include/shackbox_wwv.h`, the C test, PROVENANCE) came from
`origin/cloud/time-signal` by cherry-pick; their four Rust files were
reformatted for this toolchain's `rustfmt` (no behaviour change).

Shared lists (one "Register WWV" commit, only added lines): `build.py`
(APPS), `apps/pages.mk` (PAGE_APPS, WWV_PAGE, PAGE_INC), `app/app_tiles.c`,
`app/menu_nav.c` / `app/menu_nav.h` (P_WWV, the mode row, the Tools tile,
the name, MENU_DIGI_N 44→45), `app/menu_ui.c` (I_WWV and its drawing),
`fs/sd_paths.h` (SDP_APP_WWV), `sim/fake_modes.c` (the canned decode),
`tests/test_menu_nav.c` (the MENU_DIGI_N count and a P_WWV assertion), and
the language files `ui/lang/en.txt`, `ui/lang/ja.txt`, `ui/lang/apps.txt`
(a `WWV_` prefix) with the regenerated `ui/str_id.h`, `ui/str_en.c`,
`ui/lang/str_en_base.c`. Every text is in English and Japanese (the
Japanese is machine-drafted, as the rest of `ja.txt`, and wants a
native-speaker review before release).

## Kit calls and settings

- **Kit calls used, all already in the kit (none added):** `kit_rx_audio`,
  `kit_rx_get`, `kit_rx_can`, `kit_rx_tune`, `kit_mode_name`, `KIT_RX_RATE`,
  `KIT_RX_MAIN`, `KIT_AM`, `KIT_MODE_KEEP`, `KIT_S_NONE`, the `kit_page`
  shell, `kit_note_in`, and `ticks()/TICKS_PER_MS` (`kit_time.h`).
- **Settings bytes added: none.** No `SETTINGS_MAP.md` byte is used; the
  chosen WWV frequency is in RAM only (the app opens on 10 MHz each time).
- **No task of its own:** the decode runs in the gui pump
  (`wwv_ui_update` → `wwv_rx_pump`), so there is no new FreeRTOS task and no
  `NAME_STACK`/`NAME_DISC`; `test_tx_paths` stays as strict.

## Memory and stack

Measured here only as C source (no ARM cross-toolchain in this machine, so
the ARM `.text`/`.bss` were not measured — see "Not done"):

- `wwv_rx.c` static `.bss`: the audio ring `int16_t[8192]` = 16,384 B
  (0.5 s of the 16 kHz feed), plus the status struct and a 512 B push
  buffer ≈ **~17 KB**.
- The `crates/wwv` decoder is a small library static (≈ 224 B `.bss`, ≈ 5 KB
  `.text`, per `docs/cloud/time-signal.md`), not a lent work area.
- No task stack of its own; the gui task's stack is the kit's and is checked
  by the page-app stack rule (not run here — no cross toolchain).

## Tests run (exact)

- `cargo test -p wwv --release`: 10 + 6 + 1 = **17 passed, 0 failed**.
- `cargo test -p shackbox-ffi --release` (wwv_if, abi_guard): **3 + 1
  passed, 0 failed**.
- `make -C firmware/src test` host test **test_wwv_app**, with the library's
  PC build: **21 checks, 0 failed** (decodes 2026 day 359, month/day,
  hour/minute, DST/UT1, confidence, agree, signal state; a retune forgets;
  noise alone never decodes; the transmit gate is never asked, keyed or
  refused). Without the library (WWV_NO_LIB): **10 checks, 0 failed** (the
  ring, pump and receive-only check).
- `python3 tools/test_menu_tiles.py`: **461, 0 failed** (WWV has its own
  icon, in one DIGITAL section, shared with no other tile; the APPS list
  draws it).
- `python3 tools/test_build_apps.py`: **67, 0 failed**.
- `python3 tools/test_tx_paths.py`: **52,483, 0 failed** (no transmit path).
- Host tests touching the change, built and run on their own:
  **test_wwv_app 21/0, test_app_tiles 542/0, test_menu_nav 6711/0,
  test_sd_paths 192/0, test_lang 11108/0**.
- `python3 tools/lang.py gen --check`: **0 failed**; `lang.py check ja.txt`:
  2724 of 2724 translated, 0 skipped.
- `cargo fmt --check`: **clean** (the whole workspace).
- `cargo clippy -p wwv -p shackbox-ffi --all-targets -- -D warnings`:
  **clean**.
- The simulator built headless (`make -f sim/sim.mk SDL=0 build/sim/WWV-sim`)
  and `python3 tools/test_sim_apps.py --only WWV`: **21 checks, 0 failed**
  (opens, `ui page` names it WWV, fit 0 faults, EXIT hands back once, every
  shot non-blank). The screens were looked at (above).

## Not run here (no tool on this machine)

- **The ARM build** (`python3 firmware/build.py`) and **`test_stack_depth`**:
  `arm-none-eabi-gcc` is not installed here, so the firmware was not built
  for the radio and the ARM `.text`/`.bss` and the page's gui-task stack
  were not measured. The app compiles clean for the host (the simulator
  build, gcc `-Wall -Wextra`).
- **The full `make -C firmware/src test`** runs, but 77 of its checks fail
  for the environment, not for this change: every failure is either
  `mkfs.vfat made an image` (dosfstools is not installed, so the FAT
  card-image tests — test_fat, test_transfer, test_replay, test_update and
  the card tests — cannot build an image) or a sanitizer build stopping with
  status 86 (test_meter_draw, test_layout_mem). None of these tests mention
  wwv, and all of this change's own tests pass.

## Still to do / radio test steps

Not tried on a radio. On the radio, with a WWV/WWVH signal available:

1. DIGITAL > Tools > WWV (or DIGITAL > APPS > WWV): it opens on 10 MHz AM,
   the status bar and title show, EXIT comes back and leaves the radio where
   it was.
2. On a day and band where WWV/WWVH is audible, confirm it reaches *Signal*,
   *Locked*, then *Synced* within ~2 minutes, the decoded UTC matches a
   known-good clock, the date/day/flags are right, and the live clock runs
   on and does not drift between frames.
3. MULTI steps 2.5/5/10/15/20/25 MHz (each forgets and re-acquires); MAIN
   fine-tunes; `wwv` on the console prints the state and last frame.
4. Measure sensitivity and real-signal behaviour (the library is verified
   only on synthetic audio; a real recording or on-air signal is needed),
   the decoder's CPU time in the gui pump, and the ARM RAM/stack.
5. Confirm it never keys (receive only): the transmit gate stays untouched,
   as `test_tx_paths` and `test_wwv_app` check in software.
