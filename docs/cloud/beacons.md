# cloud/beacons — NCDXF/IARU HF beacon schedule

Branch `cloud/beacons` (from `b3-int`). Library, FFI, C test and docs only;
nothing in `firmware/`, `site/` or `CLAUDE.md`. Receive only: the crate
reads the clock and does geometry; it never transmits and never connects.

## Built

- `crates/ncdxf` — a `no_std`, allocation-free crate for the NCDXF/IARU
  International Beacon Project.
  - `schedule.rs`: the 18 beacons in schedule order (callsign, QTH,
    position in micro-degrees), the five bands (20/17/15/12/10 m) with
    their transmit frequencies, and the timing:
    - `slot_at(utc)` — the cycle slot 0..17 (`(utc % 180) / 10`), aligned
      to the UTC hour.
    - `secs_into_slot(utc)` — 0..9 into the current turn.
    - `beacon_on(utc, band)` — the beacon index on a band (`slot -
      band.index()` mod 18, because each lower band carries the beacon one
      slot earlier).
    - `on_now(utc)` — the beacon on each of the five bands.
  - `geo.rs`: Maidenhead locator → `Point` (micro-degrees), `distance_km`
    (haversine), `bearing_deg` (initial great-circle bearing, 0..359).
  - `heard.rs`: `table(utc, from, levels, out)` builds a "which did I
    hear" row per band — the beacon that was on it, the operator's level
    (carried through, not interpreted), and the distance and bearing to
    it; `rank_by_level` sorts strongest first.
  - `lib.rs`: `range_bearing(from, index)` convenience.
- `crates/shackbox-ffi/src/ncdxf_if.rs` + `include/shackbox_ncdxf.h`: the
  C interface (`sbx_ncdxf_*`), integers and pointers only (no float across
  it; `abi_guard` extended and passing). `struct sbx_ncdxf_heard` for the
  heard table. Tables, slot/on-band/on-now, range/bearing from a grid or
  micro-degrees, and the heard table, with every null/short/out-of-range
  input refused.
- `crates/shackbox-ffi/c/test_ncdxf.c` wired into the C Makefile
  (`make -C crates/shackbox-ffi/c test`).
- `docs/PROVENANCE.md`: a row for the schedule (sources cited) and the geo
  formulae.

## Tested (PC only)

- `cargo test -p ncdxf` — 18 tests pass. Edges covered: slot at 0/9/10/179
  /180; the top of a minute (slot 6 at 60 s), hour (slot 0 at 3600 s) and
  day (slot 0 at 86 400 s, slot 17 at 86 399 s), and a real Unix time
  (946 684 800 = 2000-01-01, slot 0); a beacon stepping down the five
  bands slot by slot and going idle; the five simultaneous transmitters
  always distinct across a whole cycle; distances/bearings against
  independently computed values.
- `cargo test -p shackbox-ffi --lib` — 214 pass, including the 6 new
  `ncdxf_if` tests, the C-string-table check and `abi_guard`.
- `cargo clippy` clean on both crates (no-panic lints included); ARM
  (`armv7a-none-eabihf`) build clean.
- `make -C crates/shackbox-ffi/c test_ncdxf` → `PASS ncdxf: 18 beacons, 5
  bands, schedule, range/bearing, heard table`.

## Size (ARM, `armv7a-none-eabihf`, in `libshackbox_modes.a`)

- `.text` ≈ 2.9 KB (crate code + the 15 `sbx_ncdxf_*` entry points).
- `.bss` = 0, `.data` = 0 — the crate is stateless; the station and label
  tables are `const` (in `.rodata`, ~0.5 KB for the 18 beacons, their QTH
  strings and the band labels).

## Not done

- No radio page, no firmware wiring, no site entry (out of scope for this
  branch; a DIGITAL "BEACONS" page and a CLOCK-map layer would be the
  firmware follow-up). Nothing has run on a radio.
- The schedule does not model the project's published "off the air"
  status of individual beacons (e.g. 4U1UN); it reports who is *scheduled*
  on each band. A status flag per beacon could be added if the firmware
  wants it.
- No clock source is provided: the caller passes UTC seconds (as the
  propagation and SNTP interfaces do).
