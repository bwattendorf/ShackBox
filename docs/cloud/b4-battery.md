# cloud/b4-battery: battery time-left on the base radio (firmware)

Built by a cloud session with **no radio**, on branch `cloud/b4-battery` off
`beta4`, for the beta.4 item "Battery time left (`crates/battery`), on the
base radio" (issue #86). It wires the existing runtime estimator
(`crates/battery`, already on `beta4`, with its C interface
`crates/shackbox-ffi/src/battery_if.rs` and header
`crates/shackbox-ffi/include/shackbox_battery.h`) into the firmware, using
**only the readings the radio really has**, and shows the figure on the
**SET > Battery** page. **PC-tested only; not tried on a radio.**

Nothing keys the radio, nothing on the air, no Wi-Fi, no card work, no
setting added. The sleep code was not touched. `tx_guard`, the SWR trip, the
PA protection, the power cap, the band plan, the watchdog, `RAM_MARGIN` and
the stack margins are unchanged.

## What it does

The IC-705's charger chip (TI BQ25713, read once a second by
`drivers/charger.c`, `struct charger_state charger`) measures the pack
voltage (`vbat_mv`), the current out of the pack (`idchg_ma`), the source
voltage and current, and which source powers the radio
(`charger_power()`: battery, USB or DC). `app/battery_est.c` feeds those,
with the transmit flag (`radio_tx.on`), to the estimator once a second
(from `gui_task` in `app/main.c`, right after `charger_poll()`):

- **On the pack** (`charger_power() == CHARGER_ON_BATTERY`): the pack voltage
  and the discharge current go to `sbx_batt_push`. From that the estimator
  gives, when the data is good enough, about how many minutes are left.
- **On a source** (USB or the DC jack): the reading goes to
  `sbx_batt_push_external`, so no pack run time is reported; the pack
  smoothing is left untouched and resumes when the source is unplugged.
- **No charger answer, or a source with no pack seen**: nothing is fed.

`SET > Battery` reads the verdict (`battery_est_read`) once a second and, on
battery, shows it after the word **Battery** on the **Power Source** row:

- a figure, e.g. `Battery  ~2 h 10 m` (`~` because it is an estimate; a
  trailing `?` when the estimate is low-confidence — the flat middle of the
  Li-ion curve or thin data);
- `Battery  measuring...` while the estimator still gathers readings;
- just `Battery` while charging or when the draw is too small to divide by;
- the source voltage (`DC 11.6 V` / `USB 5.0 V`) and **no figure** on
  external power.

The row is coloured by charge on battery (red under 5 %, amber under 15 %,
otherwise the normal foreground). The pack is taken to be the **BP-272** at
its published minimum capacity (the conservative figure), so a BP-307 lasts
longer than shown; there is no pack-type setting yet (see "Not done").

"Good enough" and "no guessing" are the estimator's own rules
(`crates/battery`): it refuses a number while the data is thin, the voltage
is implausible or swinging, the pack is charging or barely loaded, and the
shown value is rate-limited so it cannot jump.

## Screens

- English, on battery (simulator, a stand-in pack reading fed in):
  `Power Source  Battery  ~2 h 23 m`, `Battery  66 %  7.80 V` (green),
  `Current  512 mA out`. The figure fits with room to spare; no overlap.
- English, on USB (the simulator's default): `Power Source  USB  5.0 V`
  (cyan), no figure — correct on external power.
- Both were rendered with `make -C firmware/src sim SDL=0` and the all-pages
  harness; the page is not blank, opens and closes cleanly.
- The Japanese strings were validated with `tools/lang.py check ja.txt`
  (format, length and byte room) but **not rendered in the simulator**: the
  simulator's card-language loader could not be driven from a directory card
  in this environment, so the Japanese `Power Source` row was not shot. The
  strings are short (`バッテリー  ~2時間23分`, `測定中...`) and comparable in
  width to the English, which fits.

## Files

New:

- `firmware/src/app/battery_est.h`, `firmware/src/app/battery_est.c` — the
  estimator state and the glue (`battery_est_init`, `battery_est_feed`,
  `battery_est_read`, `battery_est_reset`). Pure: no LVGL, no globals, so the
  host test links it without the firmware.
- `firmware/src/include/shackbox_battery.h` — a copy of the ffi header for
  the firmware build (identical to `crates/shackbox-ffi/include/`), as the
  other `shackbox_*.h` headers are copied there.
- `firmware/src/tests/test_battery_est.c` — the host test (below).
- `firmware/src/sim/fake_battery.c` — the simulator's stand-in for
  `sbx_batt_*` (canned answers), so the sim links; the real maths are in
  `crates/battery` and tested there.

Changed:

- `firmware/src/app/main.c` — `battery_est_init()` at start, and
  `battery_est_feed(...)` once a second after `charger_poll()`.
- `firmware/src/app/battery_ui.c` — the time-left piece on the Power Source
  row (`battery_left_piece`).
- `firmware/src/ui/lang/en.txt`, `ja.txt` and the generated
  `str_en_base.c`, `str_en.c`, `str_id.h` — three strings:
  `BATT_LEFT_HM` (`~%d h %d m`), `BATT_LEFT_M` (`~%d m`),
  `BATT_LEFT_MEASURING` (`measuring...`), with Japanese. In one commit of
  their own ("Register BATTERY-TIME"), as the shared-list rule asks.
- `firmware/src/Makefile` — `app/battery_est.c` in `APP_SRC`; the
  `battery_est` host test registered (its `TEST_SRC` with the host library,
  placed after `SBX_MODES_HOST_LIB` is defined).

## Test results (exact)

- `test_battery_est` (new host test): **17 checks, 0 failed.** It fails to
  build without `app/battery_est.c` (it `#include`s it), demonstrated by
  moving the file aside (`fatal error: ../app/battery_est.c: No such file`),
  so the test is failing-first.
- `crates/battery`: `cargo test -p battery --release` — **1 + 19 tests, 0
  failed** (the estimator's own maths).
- `cargo clippy -p battery -p shackbox-ffi --release`: **no warnings, no
  errors.**
- `cargo fmt --check`: **clean** (no Rust was changed).
- `make -C firmware/src sim SDL=0`: builds with **0 warnings**, including
  `battery_est.o` and `battery_ui.o`.
- `python3 firmware/tools/test_sim_all_pages.py`: **1150 checks, 0 failed**
  (every page opens and renders, BATTERY included).
- `tools/lang.py gen --check`: **0 failed**;
  `tools/lang.py check ja.txt`: **2705 of 2705 strings translated, 0
  skipped**.
- `make -C firmware/src test` (full host suite): **3,212,920 checks, 80
  failed** — all 80 are **environment limits in this cloud machine, not this
  change**: `mkfs.vfat` / `fsck.fat` missing (the FAT-image tests:
  `test_fat`, `test_transfer`, `test_acars_rx`, `test_ais_rx`,
  `test_bbs_msg`, `test_replay`, …), `arm-none-eabi-gcc` missing
  (`test_relink`, the FREEDV copy, `test_update`), and the ASan runtime not
  preloaded (`test_meter_draw`, `test_layout_mem`). None reference the
  battery work; `test_battery_est`, `test_tx_paths` (52,321/0),
  `test_tx_enable`, `test_guard`, `test_batt_low` all pass.

## Checks that did NOT run here (no toolchain)

- **The ARM build** `python3 firmware/build.py`: no `arm-none-eabi-gcc` in
  this machine, so APP.BIN was not built and the RAM-margin print and
  `tools/stack_depth.py` (`test_stack_depth`) did not run. A check that did
  not run is not a pass: the ARM build, RAM margin and stack depth still
  need running on a machine with the toolchain before the release.
- Full-workspace `cargo test --workspace --release` and `cargo clippy
  --workspace`: only the touched crates were run (no Rust was changed; the
  whole workspace already built as the host library).
- The Japanese BATTERY screen was not rendered (see Screens).

## Memory and stack

- The estimator state (`struct sbx_battery`) is 76 bytes, held as one static
  in `battery_est.c` (`.bss`). The code is a few hundred bytes. No heap, no
  new task, no new stack. Exact figures need the ARM build (not run here);
  `RAM_MARGIN` and the stack margins were not changed.

## Kit calls and settings added

- **None.** This is a base-radio feature, not a card app, so it adds no
  app-kit call. It adds **no settings byte** (`firmware/docs/SETTINGS_MAP.md`
  is unchanged): the figure is computed live and shown on the existing page.

## Not done / future

- No **pack-type** setting (BP-272 vs BP-307): the firmware always assumes
  the BP-272, so a BP-307 reads low. A `SET` choice (or the battery health
  item that learns the capacity) would fix it; it would need a settings byte.
- Not shown on the **status bar** or the main screen — only on SET >
  Battery. A compact "~2 h" by the battery icon is possible later (it would
  want a show/hide setting, so it was left out to avoid a settings change).
- The estimate is **not tried on a radio**: the discharge current the chip
  reports is coarse (256 mA steps), and the internal resistance is only
  learned from a key-up, so the real accuracy must be measured against a
  bench discharge.

## How to test it on the radio

Receive/measure only; nothing here transmits.

1. Build APP.BIN with the toolchain (`python3 firmware/build.py`), load it,
   and confirm the full host suite and `test_stack_depth` pass there.
2. **On external power** (USB or the 13.8 V DC jack): open SET > Battery.
   The Power Source row must read `USB x.x V` or `DC xx.x V` and show **no**
   time figure.
3. **On the battery** (unplug external power): the row shows `Battery` and,
   within ~20–30 s of steady running, `Battery  ~<h> h <m> m`. Note the
   figure and compare it, over a real discharge, with how long the pack
   actually lasts; a good figure tracks down as the pack drains.
4. **Transmit** a few times at the bench (dummy load, with Bruce): the
   figure should settle, not jump, through the key-ups (receive and transmit
   are smoothed separately). Transmit itself is unchanged by this item.
5. **Low battery**: as the pack falls under ~15 % / ~5 %, the row should
   turn amber then red, and the figure fall toward a few minutes near the
   brown-out (SET > Battery's low-battery warning is separate, `batt_low`).
6. **Charging / plugging in** mid-use: the figure should disappear (external)
   or stop (charging), then resume from where it was when back on battery.
7. Check the Japanese screen renders (card LANG.TXT): the row fits and reads
   `バッテリー  ~<h>時間<m>分`.
