# cloud/rx800-build — 800 MHz receive-only build option

Branch `cloud/rx800-build`. Turns the 2026-12-19 `rx800` test console command
into a proper receive-only **build option** (`RX800=1`) with a runtime
`SET > Function > 800 MHz RX` item (OFF by default). Full design:
`docs/RX800.md`. Nothing was tested on a radio — that is for the laptop.

## What was built

- `drivers/rx800.h` / `drivers/rx800.c`: the option's logic (no hardware).
  - `rx800_cellular()` (inline): the US cellular hard block, 824–849 and
    869–894 MHz (47 CFR 15.121), edges inclusive.
  - `rx800_extended()` (inline): the 470–900 MHz extended range.
  - `rx800_lo_hz()` / `rx800_sub_hz()` (inline): the harmonic LO
    (= (f+39.35 MHz)/2) and the value fed to the sub-CPU's V/UHF path
    (= (f−39.35 MHz)/2).
  - `rx800_tune_ok(hz, in_band)`: the gate `radio_can_tune` uses — cellular
    refused always, normal bands as before, extended range only when the
    SET item is on (harmonic only; the direct path never locks).
  - `rx800_enabled/set_enabled/load/saved/on_of`: the SET item's state,
    off at power-on.
- `drivers/radio.c`: `radio_can_tune` uses the gate (so the cellular block
  holds at the one choke point every tuning entry point goes through); for
  an extended frequency `radio_set` uses the UHF front end (band 28) and
  sends the harmonic frequency to the sub-CPU. All under `#ifdef SBX_RX800`.
- `drivers/tx_guard.c`: `tx_guard_freq` explicitly refuses the extended
  range and the cellular segments (under `#ifdef SBX_RX800`); the band plan
  already refuses everything above 450 MHz in every build.
- `app/menu_ui.c`: the `SET > Function > 800 MHz RX` row (OFF/ON, OFF by
  default), English-only label, under `#ifdef SBX_RX800`.
- `app/main.c`: loads the saved byte at start (`#ifdef SBX_RX800`).
- `rtos/settings.h`: `rx800_on` (byte 864), present in every build so the
  card file format is unchanged; 0 (off) for an older file or a reset.
- `src/Makefile`: `RX800 ?= 0`; `RX800=1` compiles `rx800.c` into BOOT and
  APP and defines `-DSBX_RX800`. Off by default so master is unchanged.

### The cellular block covers every frequency entry point

`radio_can_tune` (→ `rx800_tune_ok`) is the one gate `radio_set` calls, and
every live-tune path goes through it: dial and typed frequency, memory
channel, scanner, console, CI-V. Verified by reading the code and by the
CI-V host test. The block refuses 824–849 and 869–894 MHz, each edge
±1 Hz, whether the option is on or off.

## Checks that ran (host, this container)

- Host test suite (`make test`, host gcc): all new/changed tests pass —
  `test_rx800` (12673 checks, 0 failed), `test_tx_guard` built with
  `-DSBX_RX800` (86105, 0), `test_civ` (2059, 0), `test_fpga_choice`
  (372, 0, settings size now 868), `test_settings` size guards updated to
  868, `test_lang` (10107, 0). No new failures were introduced; the suite's
  remaining failures are all environmental in this container (`mkfs.vfat` /
  `fsck.fat` not installed → `test_fat`, `test_transfer`, `test_settings`,
  `test_replay`; the shackbox-modes library absent → `test_update` and a
  few library-dependent tests). These fail the same way on clean master
  here.
- ARM build (`arm-none-eabi-gcc` 9-2020-q2, the pinned toolchain, with the
  shackbox-modes library built for `armv7a-none-eabihf` from this repo's
  crates):
  - default `make app` (RX800=0): builds; RAM 32824 bytes free ≥ 32768
    (master unaffected; the new settings byte costs nothing net).
  - `RX800=1 make app`: all objects compile and BOOT.BIN and APP.elf link
    cleanly; the build then fails **only** the `ram_margin` gate
    (32248 bytes free, 520 under the 32768 floor). That is the intended
    "make room first" gate (same as `UPDATE=1`): the laptop makes RAM room
    at the int merge before building the receive-only card.
- `tools/stack_depth.py` and the other post-link checks run after
  `ram_margin`; they passed on the default build (which links fully) and
  RX800 adds no task or stack.

## Not done (for the laptop / radio bench)

- No radio test at all: reception, the exact LO/front-end behaviour, the
  real reachable range and sensitivity, and whether any real 470–900 MHz
  signal is heard. Reception is expected to be weak (the front end cannot
  track up there).
- The `RX800=1` card needs ~520 bytes of RAM room made first (lent memory /
  BOOT heap, per the CLAUDE.md RAM plan) before `make app` passes
  `ram_margin`. `RAM_MARGIN` was not lowered (it is a safety gate).
- The harmonic DSP-word tuning is not proven (the 0x13 word is left as the
  shown frequency); the IF-offset sign fits the one 2026-12-19 reading but
  must be confirmed on a radio.
- No language translation for the SET row (English-only, as a build
  option); not added to the lang files, so master's string pool and the
  RAM floor are unchanged.
