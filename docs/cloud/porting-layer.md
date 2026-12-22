# cloud/porting-layer

Task (Bruce, 2026-12-21 16:26 ET): write docs/PORTING.md from the code, then
move ONE small piece (band tables or screen size) behind a per-radio interface
with no behaviour change. firmware/ edits allowed for this task only.

**Nothing here ran on a radio.** No Icom file was read or downloaded.

## Built

- `docs/PORTING.md`: what is already radio-independent (`crates/`, most of
  `app/`'s logic, the existing `board/` layer with `make BOARD=NAME`), every
  IC-705-specific place in `firmware/src` with file:line (CPU and memory map,
  boot/hook/update, display and layouts, keys and dials, sub-CPU, RF chain,
  FPGA link, SHARC, EEPROM, region E/J, audio tap, keying path, band tables,
  Wi-Fi, BT, GPS, charger, USB, card layout, simulator), and a proposed
  per-radio interface in nine parts. Points to `docs/RADIO_RESEARCH.md` on
  `cloud/radio-research` for the radios themselves.
- The transmit band tables moved behind the board layer:
  - `firmware/src/board/ic705/board_tx_bands_us.h` and `_jp.h`: the IC-705's
    entries (and their source comments, and the 70 cm `#if`), moved out of
    `drivers/tx_guard.c` unchanged.
  - `firmware/src/include/board_tx_bands_us.h` and `_jp.h`: forwarders, the
    same pattern as `include/board.h`.
  - `drivers/tx_guard.c`: the two arrays keep their names, counts and
    everything that decides; each initializer now `#include`s its board file.
    No other line of tx_guard changed.
- Picked band tables over screen size: `LCD_W`/`LCD_H` are already in
  `board/ic705/board.h`, and the rest of the screen size is about 26 files of
  hard-coded layout, too big for a no-change move.

## Tested (in this cloud container)

- New `tests/test_tx_bands.c`, built twice (`tx_bands`, and `tx_bands_420`
  with `-DTX_GUARD_70CM_FROM_420=1`): every entry's edges, name, count and
  order equal a frozen copy of the old tables typed from master 2e501b60, and
  `tx_guard_band_of` returns each old index (edges in, 1 Hz past each edge
  out), US and JP. 184 checks each, 0 failed. Mutants caught: a 40 m edge
  +1 Hz, a renamed JP band, a 70 cm low edge changed (caught by the 420
  build), a deleted JP entry.
- Full firmware host tests (`make test`, dosfstools installed, no host Rust
  library so the tests' stand-ins): master 2,375,487 checks, 0 failed; this
  branch 2,375,859 checks, 0 failed. Per test the only differences are the
  two new tests (184 + 184) and `test_fpga_link` +4 (it checks every .c/.h
  file; four new headers). Every transmit-path test passes unchanged.
- ARM (arm-none-eabi-gcc 13.2.1 from Ubuntu, not the pinned toolchain):
  `tx_guard.o` before and after, both 70 cm variants: every section,
  relocation and disassembly line identical. `BOOT.BIN` identical (sha256
  f2955315...). The APP image (`APP.elf` as a flat binary, with the ARM Rust
  library built here) is byte-identical before and after.
- `cargo test -p civ` (its `bandplan` test now reads the board files instead
  of tx_guard.c, and asserts tx_guard.c still includes them): passes, and its
  printed comparison is the same as on master. `cargo clippy -p civ
  --all-targets -D warnings` clean.

## Not done / found

- Not on a radio; not in the simulator (no SDL in this container).
- `make app` stops at `tools/stack_depth.py` with this container's gcc 13
  ("recursion, no bound" in LVGL's `refr_obj`), on master too: so no
  APP.BIN was made, only APP.elf. Not this branch's doing; likely the
  toolchain (the laptop uses the pinned one).
- `cargo fmt -p civ --check` fails on master already (`crates/civ/src/bandplan.rs`
  and parts of `tests/bandplan.rs`); not touched here.
- Display, input, radio control, audio, identity, boot/update and the
  optional parts are mapped in PORTING.md only. `fs/sd_paths.h:12`
  (`SDP_OLD_HOME "IC-705"`) should come from `BOARD_CARD_FOLDER`; not done.
- The legal plan per region vs the radio's coverage (needed for the EU/UK
  Fix item) is a tx_guard change and was left alone.
