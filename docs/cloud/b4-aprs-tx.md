# Item 13 — APRS beacon, SmartBeaconing and digipeater on the APRS page

Branch: `cloud/b4-aprs-tx` (from `origin/beta4`).
Last commit: `de8df0ae` — "APRS digipeater + the TX+ popup (SmartBeacon and
digipeater)" (on top of `6fa3302b` Register, `1c7860fe` SmartBeacon).

**No radio here. Nothing was tried on a radio. Every transmit path stays
bench-locked.**

## What it does

The existing APRS page (`app/aprs_ui.c`, MENU > DIGITAL > APRS) already had
a one-press position **BEACON** and a fixed **TIMER** beacon (5–60 min),
both guarded and bench-locked. This item adds the two that were missing from
the item's name — **SmartBeaconing** and a **digipeater** — plus a **TX+**
key that opens a small transmit panel for them. Everything goes through the
existing guarded transmit path (`app/gen_tx.c` → `radio_tx_ask` → `tx_guard`)
and is **OFF at every power-on** and **bench-locked**.

- **SmartBeacon** (library: `crates/aprs/src/smartbeacon.rs`,
  `shackbox-ffi/src/sb_if.rs`, already present and unit-tested). Reuses the
  timed-beacon state machine (`app/aprs_timer.c`) and its one automatic-beacon
  arming slot (`GEN_TX_TBEACON`, so timed and smart cannot run at once), but
  keys under its own source `TXG_SRC_BEACON` (a 60 s gap, 30 an hour) so it
  may beacon faster when moving. Instead of a fixed interval, `aprs_timer`'s
  new smart path is driven by a "due" decision from the library, fed the GPS
  speed and heading.
- **Digipeater** (library: `crates/aprs/src/digi.rs`,
  `shackbox-ffi/src/digi_if.rs`, already present and unit-tested, and already
  wired into the FFI's APRS receive and transmit queue). New firmware glue
  `app/aprs_digi.c` on a new `gen_tx` kind `GEN_TX_DIGI` / `TXG_SRC_DIGI`. It
  repeats a heard UI frame by the new-N rule (Fill-in: `WIDE1-1`; Wide:
  `WIDEn-N` up to 2), only in band (6 m and up, the library's default allow
  list) and in FM, only when the channel is free and the frame is new.
- **TX+ popup** (`app/aprs_ui.c`): Smart beacon on/off and Digipeater
  Off/Fill-in/Wide, with one-line help and a status line on the page.

### Screens (simulator, English; headless, no card)

- `scratchpad/shots/aprs.png` — the APRS page with the new **TX+** key (seven
  keys plus the return key all fit the right column after shrinking the key
  step from 30 to 28 px).
- `scratchpad/shots/ty_228.png` — the **TX+** popup ("APRS transmit") with
  Smart beacon = Off and Digipeater = Off, each with its help line.

Japanese was not rendered (the simulator loads the Japanese pack from a card,
and this machine has no FAT tooling to make one). The Japanese strings are
present and validated by `test_lang.py` / `test_lang_font.py`.

## MANDATORY: every path that can key the transmitter, and its guards

All four keep `tx_guard` unchanged. Every key-up is one `gen_tx_start()`
(claim) → `radio_tx_ask(ask_s, src)` → `tx_guard`, which enforces Transmit
ON, Max TX Power, the band plan, the region hold, the SWR trip, the time-out
timer, the per-source limits and the automatic-transmit watchdog.

| Path | File / function | gen_tx kind (bench lock) | tx_guard source | Armed by | Off / stops on | Band/mode | Test |
|---|---|---|---|---|---|---|---|
| One-press beacon (pre-existing) | `aprs_tx.c` `aprs_tx_beacon` → `gen_tx_start(&aprs_mode)` | `GEN_TX_APRS` (`GEN_TX_BENCH_APRS` 0) | `TXG_SRC_BEACON` | BEACON key (touch) | one press = one beacon; disarmed after | FM only, `tx_guard_freq` | `test_aprs_tx` `one_press`/`ending` |
| Timed beacon (pre-existing) | `aprs_tx.c` `timer_send` (`m=&timer_mode`) | `GEN_TX_TBEACON` (`GEN_TX_BENCH_TBEACON` 0) | `TXG_SRC_TBEACON` | TIMER key (touch) | TIMER again, page closed, Transmit OFF, dial/mode moved, disarmed, refused/cut, late | FM only | `test_aprs_tx` `timed` |
| **SmartBeacon (new)** | `aprs_tx.c` `timer_send` (`m=&smart_mode`); due from `aprs_smart_vfp` | `GEN_TX_TBEACON` (same bench lock; one slot with timed) | `TXG_SRC_BEACON` | TX+ popup SMART (touch → `gen_tx_arm(GEN_TX_TBEACON)` in `beacon_arm`) | SMART off, page closed, Transmit OFF, dial/mode moved, disarmed, refused/cut | FM only | `test_aprs_tx` `smart`; `test_aprs_timer` `smart` |
| **Digipeater (new)** | `aprs_digi.c` `aprs_digi_vfp` → `gen_tx_start(&digi_mode)` | `GEN_TX_DIGI` (`GEN_TX_BENCH_DIGI` 0, new) | `TXG_SRC_DIGI` | DIGI key in TX+ popup (touch → `gen_tx_arm(GEN_TX_DIGI)` in `aprs_digi_set`) | DIGI Off, page closed, Transmit OFF, another mode armed (watchdog disarm), out of band/not FM (no key) | FM only + library allow list (6 m up) | `test_aprs_tx` `digi` |

Safety rules and the tests that hold them:

- **Both new features OFF by default and at every power-on.** The on/off
  state is runtime only; it is never saved, so a power-on always starts off.
  Tests: `test_aprs_tx` `smart` (`aprs_tx_smart_on()==0` at start) and `digi`
  (`aprs_digi_mode()==APRS_DIGI_OFF`, `aprs_digi_on()==0` at start).
- **Bench-locked.** `GEN_TX_BENCH_TBEACON` 0 (smart shares it) and the new
  `GEN_TX_BENCH_DIGI` 0. Tests: `test_aprs_tx` `smart`/`digi` (`TXG_LOCKED`
  until `gen_tx_unlock`); `test_tx_paths` asserts both macros are 0.
- **Transmit OFF refused first.** `beacon_arm()` and `aprs_digi_set()` check
  `tx_guard_enabled()` before arming; `aprs_digi_vfp()` turns the digipeater
  off when Transmit is switched off. Tests: `test_aprs_tx` `smart`/`digi`
  (`TXG_TX_OFF`); `test_tx_paths` asserts the order.
- **A touch to arm (no self-start).** `gen_tx_arm` requires an operator touch
  within `GEN_TX_PRESS_MS`. Tests: `test_aprs_tx` `smart`/`digi`
  (`TXG_NO_OPERATOR`); `test_tx_paths` asserts the UI calls the set/start only
  from touch handlers, never from the page's update/build.
- **A call required.** No MY Station call → refused. Tests: `test_aprs_tx`
  `digi` (`TXG_LOCKED` with no call); SmartBeacon uses `station_from` (the
  beacon's existing no-call refusal).
- **FM and the band plan.** `.modes = 1u << RADIO_FM`; `gen_tx_start` applies
  the band plan via `tx_guard_freq`. Tests: `test_aprs_tx` `smart` (`TXG_NO_MODE`
  when not FM), `digi` (no key-up when not FM); `test_tx_paths` asserts the
  mode structs.
- **The right source's limits.** SmartBeacon keys on `TXG_SRC_BEACON`, the
  digipeater on `TXG_SRC_DIGI` (both automatic → the watchdog holds them).
  Tests: `test_aprs_tx` (`asked_src == TXG_SRC_BEACON` / `TXG_SRC_DIGI`);
  `test_aprs_timer` `smart_source` (the rules).
- **No busy-channel / stale-GPS / repeated frames.** The digipeater's
  channel-busy check, duplicate suppression and new-N flood guard are the
  library's (`crates/aprs/src/digi.rs`, `digi_if.rs`, unit-tested there).
  SmartBeacon never beacons on a 0,0 or out-of-range fix, nor without a fix
  (`aprs_smart_vfp` validates the fix; the beacon's `where()` validates again
  before keying).
- **Hard-float only in the VFP task.** The library (sbx_sb_* and sbx_digi_*)
  is called only from `aprs_rx.c`'s `aprs_task` (which has the VFP), through
  `aprs_smart_vfp()` and `aprs_digi_vfp()`; the gui task reads only plain-int
  flags. Enforced by `test_tx_fp.py` (ALLOWED entries for both).
- **tx_guard, SWR, PA, power cap, band plan, watchdog, RAM/stack margins:
  unchanged.** No edits to `tx_guard.*`. `test_tx_paths` (53433 checks) and
  `test_tx_fp` keep the whole transmit audit strict.

## Exact test results (this machine)

Host C tests (`make -C firmware/src test`, the fake-library path; no Rust
host build, no `mkfs.vfat`, no `arm-none-eabi-gcc` here):

- `test_aprs_timer` — 6113 checks, 0 failed (adds `smart`, `smart_source`).
- `test_aprs_tx` — 376 checks, 0 failed (adds `smart`, `digi`).
- `test_aprs_rx` — 53 checks, 0 failed.
- `test_gen_tx` — 5278 checks, 0 failed.
- `test_tx_guard` — 91585 checks, 0 failed.
- `test_tx_enable` — 1477 checks, 0 failed.

Static audits:

- `test_tx_paths.py` — 53433 checks, 0 failed (extended for SmartBeacon and
  the digipeater; the gen_tx bench loop now includes DIGI).
- `test_tx_fp.py` — 162 checks, 0 failed (aprs_tx.c and aprs_digi.c among 17
  modes; `aprs_smart_vfp`/`aprs_digi_vfp` registered as VFP-task functions).
- `test_stack_depth.py` — 105 checks, 0 failed.
- `test_lang.py` — 3406 checks, 0 failed; `test_lang_font.py` — 280, 0 failed.

Rust (`cargo test -p aprs`): all suites pass (0 failed), including
`smartbeacon` and `digi`.

Simulator: `make -C firmware/src sim SDL=0` builds; the APRS page and the TX+
popup render correctly (shots above).

## Checks that did NOT run here (not a pass)

- **ARM firmware build** (`python3 firmware/build.py`): `arm-none-eabi-gcc`
  is not installed in this environment. RAM/stack headroom and code size for
  the ARM target were **not** measured here.
- **`cargo test --workspace --release`**: the full release workspace build
  did not finish in the time budget; `cargo test -p aprs` passed. No Rust
  source was changed by this item (only the two FFI headers were copied into
  `firmware/src/include/`).
- **FAT / card tests** (`test_fat`, `test_log_card`, `test_transfer`,
  `test_replay`) and `test_sim_all_pages.py`: need `mkfs.vfat` (dosfstools)
  which cannot be installed here (apt blocked). The all-pages UI self-test
  was **not** run; the APRS page and popup were rendered directly instead.
- **`test_card_check` / `test_bug_report`**: need the Rust host library,
  not built here. Unrelated to this item.
- No radio: nothing was keyed, decoded or measured on hardware.

## Memory / stack

- No new persistent settings bytes (both features are runtime-only, OFF at
  power-on; the beacon call/path/symbol come from the existing `dig_cfg2`).
- `aprs_digi.c` adds a small gen_tx mode and a few static flags; no ring, no
  card read, nothing on the audio path. `aprs_rx.c`'s `aprs_task` gains two
  cheap per-poll calls (`aprs_smart_vfp`, `aprs_digi_vfp`), each a no-op when
  its feature is off. `test_stack_depth.py` passes. **The ARM-target RAM and
  stack were not measured here** (no ARM toolchain).

## Kit calls / settings added

- No app-kit calls added (this is a page in APP.BIN, not a card app).
- New `gen_tx` kind `GEN_TX_DIGI` + `GEN_TX_BENCH_DIGI` (0) in the shared
  `app/gen_tx.h`/`.c` (one enum member and two table entries, additive).
- `aprs_timer`: `smart` flag, `aprs_timer_start_smart`, `aprs_timer_poll_smart`.
- `aprs_tx`: `aprs_tx_smart_start`/`_stop`/`_on`, `aprs_smart_vfp`.
- New `app/aprs_digi.{c,h}`; `app/aprs_rx.c` calls the two VFP functions.
- New strings `APRS_TXPLUS`, `APRS_TX_SETUP`, `APRS_SMART_BEACON`,
  `APRS_DIGIPEATER`, `APRS_OFF`, `APRS_ON`, `APRS_FILLIN`, `APRS_WIDE`,
  `APRS_SMART_HELP`, `APRS_DIGI_HELP` (English + Japanese).

## What is not done

- Not tried on a radio; all transmit stays bench-locked.
- Japanese not rendered in the simulator (no card tooling here); strings
  validated by the lang tests only.
- The digipeater runs only while the APRS page is open (like the timed
  beacon). A full unattended digipeater with a Part 97.221 automatic-control
  exception (so it keeps keying with the page closed / past the watchdog) is
  left as a decision for Bruce, as for the BBS's AUTO.
- No new persistence: the beacon-mode preference and the digi fill-in/wide
  choice reset to off/fill-in each power-on (by design, for the OFF-at-power-on
  rule). Saving the *preference* (never the on state) could be added later.
- SmartBeacon parameters are the library's car defaults; no on-radio tuning
  page yet.

## Radio test steps (for Bruce, when ready; dummy load, bench)

Setup: SET > My Station call set; SET > Function > Transmit **ON**; on the
bench with a dummy load; `gen_tx unlock tbeacon` and `gen_tx unlock digi` on
the USB console (not saved) to clear the bench locks for the check.

1. **SmartBeacon, stationary:** 144.390 FM, APRS page, TX+ > Smart beacon On.
   One beacon goes at once (the reset); then, parked, no more for the slow
   rate. Decode it on a second radio / SDR: your call, position, path. Check
   `TXG_SRC_BEACON` in the log, 1 % power, the deviation and spectrum.
2. **SmartBeacon, moving:** drive (or feed GPS speed/heading): beacons get
   closer together with speed and one goes on a sharp turn; tx_guard caps it
   (60 s gap, 30/hour). Confirm it never keys without a GPS fix.
3. **Switch:** TIMER while Smart is on stops Smart (and the other way); the
   TX+ panel shows which is on.
4. **Digipeater, Fill-in:** TX+ > Digipeater > Fill-in on 144.390 FM. From a
   second radio send a `WIDE1-1` frame; the 705 repeats it with your call
   inserted and used. Decode the repeat; check it is not repeated twice
   (dupe guard), `TXG_SRC_DIGI` in the log, FM, in band.
5. **Digipeater, Wide:** Wide mode repeats `WIDE2-2` → `WIDE2-1` etc.;
   confirm it drops `WIDE3-3` and higher (flood guard) and anything out of
   band (tune to HF and confirm no repeat).
6. **Stops:** Transmit OFF stops the digipeater and the beacon at once; the
   page closing stops them; no touch for Auto TX minutes stops them (the
   watchdog). Nothing keys again by itself.
7. Measure the ARM RAM/stack headroom and code size on the real build.
