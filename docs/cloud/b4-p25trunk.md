# cloud/b4-p25trunk — P25 TRUNK card app (item 11, issue #43)

A receive-only **P25 Phase 1** trunk-follower card app, `P25TRUNK.BIN`,
started from MENU > DIGITAL > **P25 TRUNK**. Branch `cloud/b4-p25trunk`,
from `origin/beta4`. **Receive only; nothing keys or transmits.** Not tried
on a radio or against a real P25 system.

## What it does

It parks on a P25 Phase 1 control channel, reads its trunking messages
(TSBKs) through the follower engine `app/p25_trunk.c` (which drives the
library `crates/p25trunk` through `sbx_p25t_*`), and follows the talk groups
the operator chose: when a group voice grant names a wanted talk group it
tunes the receiver to the voice channel and returns to the control channel
when the call ends. It shows the system, who is talking, and recent events;
it skips encrypted calls and refuses the cellular bands and anything the
receiver cannot reach.

- Config: the operator's own `\SHACKBOX\CONFIG\TRUNK.CSV` (control channels,
  talk groups with priorities/lockouts and `NAME` lines, an optional NAC and
  timers). No frequencies, talk groups or names ship.
- Keys: **HOLD** (follow only the active talk group / release), **LOCK**
  (lock out the active talk group, in RAM), **CLEAR** (drop the run-time
  holds/lockouts and the event list), **RELOAD** (read `TRUNK.CSV` again).
- Console: `p25t` (state, the configured system, counters).
- Receiver/mode: the whole app runs on the kit's 12.5 kHz discriminator path
  (`KIT_DISC_12K5`); the follower reads the C4FM off that discriminator.
  While the listener is set every keying is refused (`TXG_RX_PAGE`).

Encrypted calls (a grant's protected bit) are reported and **skipped, never
decoded**. The US cellular bands (824–849 / 869–894 MHz) and out-of-reach
frequencies are refused (the kit's `kit_rx_can` gate) and counted. **Phase 2
(TDMA)** grants are shown, not followed. Hearing the decoded P25 **voice** of
a followed call (the radio's own P25 receiver) is a bench step; this build
shows the system and activity.

## Screens

Simulator pictures (`P25TRUNK-sim`, the headless build; no SD card was
available in the cloud container so the page shows the "no file" state, see
"Not done"):

- `p25trunk_1_open.png` … `p25trunk_4_reload.png` from
  `sim/scripts/app_p25trunk.txt`: the page opens (title, state, control
  channel + NAC, site, counters, no call, the HOLD/LOCK/CLEAR/RELOAD keys
  and the return icon, and the note), HOLD, CLEAR and RELOAD. Nothing off
  the screen; EXIT hands back to ShackBox. `test_sim_apps.py` passes.

The screen shows: state (IDLE/HUNTING/CONTROL/CALL/HANG), control channel +
NAC, site (WACN, system ID, RFSS, site), counters (TSBK good/bad, calls,
encrypted skipped, grants refused), the active call (talk group + its name,
voice frequency, source unit), up to six recent events (grant, call, end,
encrypted, control found/lost, site, blocked, out of range, no-freq, TDMA,
unknown TSBK), and a note (no `TRUNK.CSV`, no control channels, off, tuning,
no signal, or "following N control, M groups; K locked. Receive only.").

## Files

New:
- `firmware/src/apps/p25trunk/p25t_run.h`, `p25t_run.c` — the config read,
  the discriminator listener feeding the follower engine, poll/tune, event
  drain and the shared snapshot.
- `firmware/src/apps/p25trunk/p25t_ui.h`, `p25t_ui.c` — the screen.
- `firmware/src/apps/p25trunk/p25t_app.c` — the `app_def`, the console.
- `firmware/sim/card/SHACKBOX/CONFIG/TRUNK.CSV` — a made-up system for the
  simulator.
- `firmware/sim/scripts/app_p25trunk.txt` — the simulator script.

Changed (engine, made portable, plus a small reader addition):
- `firmware/src/app/p25_trunk.c`, `.h` — `p25_trunk_setup` takes a
  `tune_mode` and the engine no longer names `RADIO_P25` or includes
  `radio.h`, so the portable card app (and a future scanner wiring) each
  pass their own receive mode; a `NAME,<tg>,<text>` line is accepted and
  skipped (the app reads names). `firmware/src/tests/test_p25_trunk.c`
  updated (two new tests, below).

Registered (one "Register P25 TRUNK" commit): `firmware/build.py` (APPS),
`firmware/src/apps/pages.mk` (PAGE_APPS, `P25TRUNK_PAGE`/`_CALLS`/`_DISC`,
PAGE_INC), `src/fs/sd_paths.h` (`SDP_APP_P25TRUNK`, `TRUNK_FILE`),
`src/app/menu_nav.h`/`.c` (page, tile, mode row, name), `src/app/app_tiles.c`
(tile), `src/app/menu_ui.c` (`I_P25TRUNK` icon), the language files
(`ui/lang/en.txt`, `ja.txt`, `apps.txt`, regenerated `str_id.h`/`str_en*.c`).

## Tests (exact results, this host; x86-64)

Passed:
- `test_p25_trunk` (host C): **96 checks, 0 failed** (was 94; +2: the engine
  tunes in the mode `setup` was given — checked to bite by reverting the
  poll line to a hardcoded mode, 2 failed, restored — and a `NAME` line is
  accepted, not counted bad, and adds no talk group).
- `cargo test -p p25trunk`: 16 (trunk) + the other suites, 0 failed.
- `test_sim_apps.py --only P25TRUNK`: **24 checks, 0 failed** (page builds,
  shots not blank, nothing off-screen, EXIT hands back).
- `test_menu_tiles.py`: 461, 0 failed (tile, distinct icon, section).
- `test_build_apps`: 67, 0 failed. `test_tx_paths.py`: 52,483, 0 failed
  (no transmit path added). `app_port.py`: 0 (the app and the engine name
  no driver, register, FPGA word or RAM address). `test_sd_paths.py`: 193,
  0 failed. `test_menu_nav` (host C): 6,709, 0 failed. `test_lang.py`:
  3,400, 0 failed; `lang.py gen --check` clean; `ja.txt` 2,735/2,735
  translated, 0 skipped. `test_lang_font.py`: 280, 0 failed.
- The whole simulator builds (`make -C firmware/src sim`), `P25TRUNK-sim`
  included; every app source and the registration edits compile.

Did **not** run (tool not in this container):
- The ARM build (`python3 firmware/build.py`): no `arm-none-eabi-gcc`, so
  the ARM link, `tools/app_room.py`, `tools/stage_mem.py` and
  `tools/stack_depth.py` (the gui task and the discriminator task's stack)
  did not run. **The stack depth of the discriminator task running the
  follower (`p25_trunk_feed` → `sbx_p25t_rx`) must be checked on the ARM
  build before the radio test.**
- A full `make -C firmware/src test` run: some host tests fail in this
  container for reasons unrelated to this work — they fail identically on
  the clean `beta4` base (verified by stashing): `test_fat`, `test_transfer`
  (need `mtools`/`dosfstools`, absent), `test_card_check`, `test_bug_report`
  ("did not build"), `test_meter_draw`, `test_layout_mem` (sanitizer),
  `test_replay`. None link any file changed here.

## Memory and stack

- No new settings bytes (`firmware/docs/SETTINGS_MAP.md` unchanged). The app
  reads its own card file `TRUNK.CSV`; it writes nothing (no lockout/hold is
  saved — run-time only).
- The library state (`Receiver` + `Trunk`) lives in the FFI's static
  (`crates/shackbox-ffi/src/p25t_if.rs`), so `sbx_p25t_rx` keeps the
  discriminator-task stack shallow; the decode runs in the kit's
  discriminator task (`KIT_DISC_STACK`, 32 KB), as dPMR does. Exact ARM
  code/.bss and the measured stack margins were **not measured** (no ARM
  toolchain here); `crates/p25trunk`'s `Trunk` is 1,424 bytes and holds no
  heap (docs/cloud/p25-trunk-check.md).

## Kit calls and settings added

- **No new kit calls.** The app uses `kit_disc`, `kit_rx_tune`,
  `kit_rx_can`, `kit_rx_get`, `voc_link_listen` and `sdp_find`/`fat_load`
  only. Out-of-range grants are handled by `kit_rx_can` (the follower's
  receive-range pre-filter, `sbx_p25t_rx_range_add`, is not used — not
  needed, since `kit_rx_can` is the authoritative gate).
- **No new settings bytes.** New card file: `TRUNK.CSV` (`SDP_CONFIG`, read
  only).

## Not done / caveats

- Nothing on a radio (no hardware), no real P25 capture.
- The simulator pictures show the **"no `TRUNK.CSV`"** state: the container
  has no `mkfs.fat`/`mtools`, so the simulator could not build an SD card
  image to load `TRUNK.CSV`; and the simulator's P25 stand-in
  (`sim/fake_p25t.c`) decodes nothing, so even with the card it would show
  HUNTING with no system in reach. The follower logic (grant → tune →
  return, encrypted/cellular/out-of-range refused, control hunting, the
  config reader) is covered by `test_p25_trunk` (96 checks) and the library
  tests.
- **Decoded P25 voice** of a followed call is a bench step: on the voice
  channel the follower tracks the call off the discriminator, but this build
  does not route the voice channel through the radio's P25 voice decoder for
  audio. **Phase 2 (TDMA)** following (`crates/p25p2`) is not wired — Phase 2
  grants are shown, not followed; the half-rate vocoder and live superframe
  sync need the radio (see `include/shackbox_p25p2.h`).
- Run-time HOLD/LOCK are RAM only (not written back to `TRUNK.CSV`).
- The site workbench item and GitHub issue #43 are left for Bruce (no site
  edits, no issue/PR/posts from this session).

## Radio test steps

See `docs/BETA4_RADIO_TESTS.md` (the P25 TRUNK row). In short: put a
`TRUNK.CSV` for a VHF/UHF P25 Phase 1 system in range; open DIGITAL > P25
TRUNK; confirm it parks on a control channel (CONTROL, NAC and site fill in,
TSBK good climbs), follows a call on a chosen talk group (CALL with the talk
group/name/voice frequency, the radio tunes there and returns at the end),
skips an encrypted call, never tunes the cellular bands, refuses PTT while
open and leaves Transmit OFF after EXIT; check HOLD, LOCK, CLEAR, RELOAD and
the `p25t` console (no lost samples, no in-range refused tunes). Run the ARM
build's stack checks first.
