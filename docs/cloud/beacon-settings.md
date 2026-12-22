# cloud/beacon-settings

Library-only settings blocks for three gaps on the CLAUDE.md Ideas list
("Missing settings, most-used first"): **a fixed APRS position for when
there is no GPS fix**, **SmartBeaconing settings with ranges**, and the
**WSPR TX interval and offset**. Everything here is in `crates/aprs`
(`src/beacon.rs`) and `crates/shackbox-ffi` (`src/beacon_if.rs`,
`include/shackbox_beacon.h`, `c/test_beacon.c`). No firmware, no site, no
CLAUDE.md. `no_std`, allocation-free, integers and pointers only across the
C ABI (abi_guard passes). Nothing transmits.

## What was built

### 1. Fixed APRS position (`beacon::FixedPos`, `sbx_beacon_fixed_*`)
A fixed station position the firmware can fall back to for APRS beacons
when the GPS has no fix. Built two ways, both validated, never clamped:
- `from_latlon_e6(lat_e6, lon_e6)` — latitude/longitude in millionths of a
  degree (north and east positive, the weather/pskreport convention).
  Refused: latitude outside −90..90°, longitude outside −180..180°.
- `from_grid(s)` — a 4- or 6-character Maidenhead locator (any case),
  placed at the **centre** of the grid square. Refused: any string that is
  not a valid locator. `grid_center_e6` is the public grid→lat/lon helper;
  it lands in the same square as pskreport's lat/lon→grid.

An `enabled` flag distinguishes "no fixed position" from a position at
(0, 0). `FixedPos::disabled()` is the safe default.

### 2. SmartBeaconing settings (`beacon::SmartBeaconSettings`, `sbx_beacon_sb_*`)
Whole-unit tuning that converts to the existing `smartbeacon::Params` via
`.params()` (so the firmware can feed the integers straight into the
existing `sbx_sb_set_params`). `validate()` / `new()` refuse any field out
of range (a distinct `Error` variant per field); nothing is clamped.

| field        | unit  | range        | default (car) |
|--------------|-------|--------------|---------------|
| `low_speed`  | km/h  | 1..=50       | 5             |
| `high_speed` | km/h  | >low, ..=400 | 90            |
| `slow_rate`  | s     | 60..=7200    | 1800          |
| `fast_rate`  | s     | 5..=600, ≤slow | 60          |
| `turn_angle` | deg   | 5..=90       | 28            |
| `turn_slope` | —     | 10..=1000    | 255           |
| `turn_time`  | s     | 5..=255      | 15            |

The defaults are HamHUD's published car starting values, matching
`smartbeacon::Params::CAR` (checked by a test).

### 3. WSPR TX interval and offset (`beacon::WsprTxSettings`, `sbx_beacon_wspr_*`)
| field          | unit | range                         | default |
|----------------|------|-------------------------------|---------|
| `interval_min` | min  | 0 (manual), else even, ..=120 | 10      |
| `offset_hz`    | Hz   | 0..=200 (within the sub-band) | 100     |

`interval_min` is even because WSPR slots begin on even minutes; 0 means no
timed transmission (manual only). `offset_hz` is the audio tone offset
within the 200 Hz WSPR sub-band (0 = low edge, 100 = centre).

## Serialization (on-card byte layout)
Each block has `to_bytes(&mut [u8]) -> usize` and `from_bytes(&[u8])`,
little-endian, with a matching `BYTES` constant (`FixedPos` 9,
`SmartBeaconSettings` 11, +2 when the trailing `turn_slope` fits = 13,
`WsprTxSettings` 4). The two rules:
- **Building** (constructors, C setters) refuses bad input with `Error` /
  `-1`.
- **Loading** (`from_bytes`, `sbx_*_from_bytes`) is forgiving: a shorter or
  older buffer takes safe defaults for the missing trailing fields, and any
  stored value out of range (a corrupt or future layout) falls back to the
  default. It never panics on a short, empty or null buffer. A buffer the
  block itself wrote always round-trips.

These are plain blocks: **no settings-file byte numbers are assigned here.**
The firmware/laptop side allocates the bytes and renumbers at the int16
merge, as every other settings-pass branch does.

## What was tested
- `cargo test -p aprs --release` — 13 `beacon::` unit tests: lat/lon and
  grid validation (edges allowed, one past refused), grid centres
  (FN42 → 42.5 N / 71.0 W, AA00/RR99 corners), each block's round trip, and
  each block's "old/short/corrupt bytes default safely" case.
- `cargo test -p shackbox-ffi --release --lib` — the `beacon_if::` tests
  (set/get/round-trip/refuse through the C functions, null and too-small
  buffers) and `abi_guard` (no float crosses the C ABI; the new header is in
  its list).
- `cargo clippy -p aprs -p shackbox-ffi --all-targets -- -D warnings` —
  clean. Non-test code has no panic/unwrap/index.
- `c/test_beacon.c` via `make -C crates/shackbox-ffi/c test_beacon` — the C
  interface exercised end to end against the real static library.
- The `armv7a-none-eabihf` build of `shackbox-ffi`.

See the "What ran" note below for exactly which of these completed in this
session.

## What was NOT done (for the laptop / firmware)
- **No firmware page or settings bytes.** No SET screen, no place in the
  settings file, no `sd_paths` entry. These are library blocks only; the
  firmware must (a) pick settings-file byte offsets (renumber at int16),
  (b) call `sbx_beacon_fixed_from_bytes` / `_sb_` / `_wspr_` at load and
  `*_to_bytes` at save, (c) add the SET pages (a fixed-position editor
  taking lat/lon or a grid, a SmartBeaconing page, WSPR TX interval/offset),
  and (d) wire the fixed position into the APRS beacon path as the GPS-less
  fallback and the WSPR interval/offset into the WSPR TX hook (still behind
  the transmit switch / power cap / SWR trip / watchdog — nothing here keys).
- Not run on a radio (cloud session, no hardware).
- The grid→lat/lon helper returns the square **centre**; a firmware that
  wants a different convention (e.g. the SW corner) would pass its own
  lat/lon instead.
