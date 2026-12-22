# cloud/propagation: HF propagation estimate (MUF/LUF and band-open table)

Built by a cloud session on 2026-12-22 with no radio, from the Ideas list's
weather/propagation work (the HF propagation page, "solar flux, K/A index,
band conditions by day/night ... plus ShackBox's own Scout results").
Library only, PC-tested. Not merged into master; Bruce's local session
reviews and merges. Nothing in `firmware/src`, `site/` or CLAUDE.md was
touched.

This is the **geographic, path-based** sibling of `crates/hamclock`'s
`bands` module. That one gives a non-geographic good/fair/poor guess per
band group from the space weather; this one computes a maximum and lowest
usable frequency for an actual path between two Maidenhead grids, with the
Sun's position worked in, and a per-hour band-open table. The two do not
overlap: `crates/hamclock::bands` was checked first and is left as it is;
this crate takes the same NOAA SWPC inputs (`crates/weather`) and adds the
path geometry it does not have. No other `cloud/*` branch or crate does
this (checked `git ls-remote --heads origin 'cloud/*'` and searched
`crates/` for MUF/LUF/path-propagation; only the hamclock band-conditions
guess and the weather SWPC parser exist).

**It is an estimate, never measured data**, from published textbook/ITU
relations with ShackBox's own round-number coefficients, exactly as
`hamclock::bands` is labelled. The firmware/web page must show it as an
estimate.

## What was built

### `crates/propagation` (no_std, no allocation, no panics, no network, no transmit)

Inputs are integer/fixed-point: the 10.7 cm flux in tenths of a solar flux
unit (`sfi_x10`), the planetary K index in tenths (`kp_x10`, i.e. the
WEATHER page's `kp_x100` over ten), two Maidenhead locators, and a time.
Outputs are integers (kHz, km, hop count). The trig runs in `libm` `f64`
internally, as the sibling great-circle code in `crates/aprs` (`radar.rs`)
and `crates/sat` does; nothing is a float across the C interface.

- `grid.rs` — Maidenhead 4/6-character locator to a position (cell centre,
  micro-degrees). Its own small parser, so no heavy crate is pulled in.
- `geo.rs` — great-circle distance (haversine) and mid-point; the long-path
  distance (the other way round the circle).
- `solar.rs` — solar declination (Cooper's equation), sub-solar longitude,
  `cos(zenith)` at a point as signed Q15, day/night; day-of-year and UTC
  hour from a Unix time (Hinnant's `civil_from_days`).
- `iono.rs` — the sunspot number from the flux (Covington inverted); the
  mid-point foF2 (a night floor plus a daytime rise scaled by the flux,
  shaped by the Chapman `(cos z)^0.25` term, pulled down a little in a
  storm); the daytime D-region absorption LUF (`sec(phi)`, `(cos z)^0.75`,
  flux, `1/f^2`; zero at night).
- `path.rs` — the secant law: hop geometry over a spherical Earth, the
  longest one-hop range (~3820 km at a 300 km layer), how many equal hops a
  path takes, and the path MUF = foF2 × sec(phi).
- `lib.rs` — `Solar`, `Point`, `PathEst { dist_km, hops, muf_khz, luf_khz,
  fof2_khz, ssn, day }`; `estimate` / `estimate_long`; the ten HF bands
  (`BANDS`), `band_state` (absorbed / open / closed), `band_hours` (state
  per band per UTC hour of a day) and `band_open_mask` (a 24-bit open-hours
  mask per band).

Formulas and their sources are cited in **docs/PROVENANCE.md** and in each
module's doc comment: secant law (ITU-R P.1240 / Davies 1990), Chapman
layer (Chapman 1931 / Davies), Covington's flux-sunspot relation, D-region
absorption (ITU-R P.533), Cooper's declination and standard spherical
astronomy. Only the functional forms are used; coefficients are ShackBox's
own, chosen so the output lands in the ranges the texts give.

### `crates/shackbox-ffi/src/prop_if.rs` + `include/shackbox_prop.h`

`sbx_prop_*`, stateless, integers and pointers only:
`sbx_prop_grid_valid`, `sbx_prop_estimate` (into `struct sbx_prop_est`),
`sbx_prop_band_count` / `_band_name` / `_band_khz`, `sbx_prop_band_state`,
`sbx_prop_band_open_mask`. Bad locators and short/null buffers are refused
(`SBX_PROP_BAD_GRID`, `SBX_PROP_BAD_ARG`), nothing written on error.

## What was tested (PC only; nothing on a radio)

- `cargo test -p propagation --release`: 31 tests. Worked examples against
  the cited sources: Covington SSN 100 ↔ SFI 145.45; the secant-law MUF
  factor M(3000) ≈ 3.0–3.4; great-circle distances Boston–New York ≈306 km,
  London–Paris ≈344 km, Boston–Perth ≈18000 km (independently computed);
  declination ≈0 at an equinox and ±23.4° at the solstices; Unix time to
  day/hour on known dates. Behaviour: MUF higher by day than night and far
  higher on a long (many-hop) DX path than a short near-vertical one; LUF
  zero at night and rising with the Sun, flux, obliquity and storms; foF2
  never rising in a storm; the band table and the open-hour mask agree and
  show a real day pattern; deterministic.
- `cargo test -p shackbox-ffi --release --lib prop_if`: 4 tests.
- The C test `crates/shackbox-ffi/c/test_prop.c` (wired into the `c/`
  Makefile): `make -C crates/shackbox-ffi/c test_prop` builds and prints
  `PASS prop`. It checks the estimate, day vs night (on a European path),
  short vs long path, the band list, the per-hour mask against
  `sbx_prop_band_state`, and bad input refused.
- `cargo clippy --workspace --all-targets --release -- -D warnings`: clean.
- `cargo build -p shackbox-ffi --release --target armv7a-none-eabihf`
  (the firmware target): builds.
- `cargo test --workspace --release`: all test binaries compile with no
  warnings and every test that ran passed (0 failures), across the whole
  member list including this crate, `prop_if`, and the heavy decoders
  (ft8, detect, wspr, jt65/jt9, sstv, olivia, skimmer, sat, fuzzkit). The
  full suite is longer than a single run window, so the heavy crates were
  also confirmed green in separate `-p` runs.

## What was NOT done / limits (for the laptop and a radio)

- Nothing in the firmware or on the web page: no SET input of the two
  grids, no page drawing the band-hours table, no wiring of
  `crates/weather`'s SWPC flux/Kp into `sbx_prop_*`. Those are the next
  firmware steps.
- The Sun is sampled only at the path **mid-point** (one control point); a
  full model (ITU-R P.533) samples several points along the path, so a
  path that crosses the terminator is treated by its mid-point's
  day/night. Documented; good enough for a band-conditions hint.
- The coefficients are not calibrated against real foF2/MUF measurements
  (no ionosonde data here); the output is an estimate in the textbook
  ranges, to be sanity-checked on the radio against ShackBox's own Scout
  decodes (which bands actually open), not trusted as a number.
- Equation of time is ignored (sub-solar longitude good to ~4 minutes of
  time); the F2 height is a fixed 300 km; sporadic-E, ground wave and
  auroral paths are not modelled.
- Never run on a radio.
