# cloud/sat-uplink: uplink/downlink planner for FM and linear birds

Branch `cloud/sat-uplink` (cloud session, 2026-12-20), from master
3a8156b1. Extends `crates/sat` (see docs/cloud/sat.md) toward step (3) of
"Satellite mode" in CLAUDE.md. **Library only: nothing here keys the
radio, asks for transmit or touches PTT.** It gives the frequencies and
the CTCSS tone a radio would use; transmit stays with the firmware's
tx_guard path, Transmit OFF by default and the 1 % cap. Nothing has run on
a radio. No changes to `firmware/`, `site/` or `CLAUDE.md`. Not merged.

## What was built

`crates/sat/src/uplink.rs` (`no_std`, no allocation):

- Doppler both ways with the crate's first-order formula: the ground
  hears `f_sat (1 - rr/c)`; to make the satellite hear `f_sat` the ground
  sends `f_sat / (1 - rr/c)`.
- `Planner::fm(up, dn, ctcss_dhz, step)`: uplink pre-corrected so the
  satellite hears its nominal frequency, downlink as heard on the ground,
  the CTCSS tone checked against tonesq's 50-tone table.
- `Planner::linear(up_lo, up_hi, dn_lo, dn_hi, inverting, point, step)`:
  inverting and non-inverting passbands (same width required); the
  operator's point in the downlink passband ("one true frequency",
  satellite frame) is kept fixed by moving uplink and downlink every
  call. `set_point` moves it (refused outside the passband, plan kept);
  `point_from_heard` turns a dial reading tuned by ear back into the
  satellite-frame point.
- `at_range_rate`, `at_look`, `at` (propagate + look + plan), and `plan`
  (every N seconds through a window, into a caller's buffer). `Freqs`
  gives ground up/down (rounded), the tone, and what the satellite hears
  from the rounded uplink / which satellite-frame point the rounded
  downlink is on.
- Rounding to a tuning step (1 Hz to 100 kHz, nearest).
- Refusal, never clamping: every frequency given out, nominal or
  Doppler-shifted, must lie in an amateur-satellite allocation for its
  direction (`SAT_BANDS`, with 1260-1270 / 5650-5670 MHz up only and
  5830-5850 MHz down only). Note: this refuses AO-7 mode B (432 MHz
  uplink), which is outside 435-438.
- `ic705_can_transmit` / `ic705_can_receive` (the radio's own ranges; the
  region's band plan narrows transmit further in the firmware).
- `Planner::tone_encoder(rate, amplitude)`: the CTCSS generator from
  `crates/tonesq` (merged on master, used as a dependency).

`crates/sat/src/birds.rs`: 27 entries (19 FM incl. the nine TEVEL2s, 8
linear modes): name, NORAD number, kind, uplink/downlink or passbands,
CTCSS, SO-50's 74.4 Hz arming tone, status (Active / Part time /
Unreliable / Inactive), `TABLE_DATE` 2026-12-20. From AMSAT's FM page
(dated 2026-12-17) and linear page (dated 2026-02-21); NORAD numbers from
the SatNOGS DB (SO-131/SO-132 have SatNOGS temporary numbers 101101 and
101102; MO-122 is marked Inactive because SatNOGS lists it re-entered
while AMSAT's February page still lists it). QO-100 left out (2.4 / 10
GHz, out of the IC-705's reach). Sources in docs/PROVENANCE.md.

C interface `crates/shackbox-ffi/src/satup_if.rs`,
`include/shackbox_satup.h` (`sbx_satup_*`): table date, bird list and
find, choose a bird / FM / linear plan, move the point, point from a dial
reading, the tone, frequencies at a moment or through a window for a
satellite loaded with `sbx_sat_*`. Integers only (Hz `uint32_t`, mm/s,
ms, centidegrees, millihertz rounding errors); `abi_guard` covers the
header and source. Host C test `c/test_satup.c` (in `make test`).
`sat_if.rs`: `model`, `observer`, `model_err`, `cdeg_*` made
`pub(crate)` for it (no behaviour change).

## Tests that ran

- `cargo test --workspace --release`: 2014 passed, 0 failed, 31 ignored.
- `cargo clippy --workspace --all-targets --release -- -D warnings`: clean.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds.
- `make -C crates/shackbox-ffi/c test` (Open705 develop cloned beside the
  repo for `modes.h`): every host program passes, `test_satup` included.

`crates/sat/tests/uplink.rs` (11 tests):

- **Against Skyfield 1.55 / python-sgp4 2.27 (MIT, black box,
  `tests/data/gen_uplink_skyfield.py`)**: six whole passes (two each of
  the ISS FM, SO-50 FM and RS-44 linear at mid-passband) over a made-up
  Boston test position on 2026-12-21/22, from 2026-12-20 element sets,
  every 10 s from AOS to LOS: 531 points. Largest differences: range rate
  0.41 m/s, uplink 0.54 Hz, downlink 1.04 Hz (tolerance: what 2 m/s of
  range rate makes plus 1 Hz of rounding: about 1.97 Hz at 145.99 MHz and
  3.9 Hz at 437.8 MHz).
- Pass search vs Skyfield's events: AOS and LOS within 1.5 s, TCA within
  2 s, top elevation within 0.05°. The Doppler turns over at closest
  approach: one minute before, downlink high and uplink low; one minute
  after, the reverse; at TCA the downlink is within what 150 m/s of range
  rate makes (the station turns with the Earth, so the range rate is not
  exactly zero at the highest elevation); AOS and LOS give the largest corrections.
- **A plainly written range check**: observer on WGS-84 from the
  textbook formula, satellite rotated out of TEME by the sidereal angle,
  nothing from the look module; the derivative of range (±0.05 s) agrees
  with the planner's range rate within 20 cm/s (0.3 Hz at 435 MHz).
  Measured gap up to 14.1 cm/s (RS-44, eccentricity 0.022): SGP4's own
  velocity is not exactly the derivative of its position (docs/cloud/sat.md
  saw 2.7 cm/s on the ISS; more on less circular orbits).
- Relations: FM uplink and downlink corrections opposite in sign and
  equal in fraction; the satellite hears its nominal uplink within half a
  hertz at step 1; about 3.4 kHz on 2 m and 10.2 kHz on 70 cm at 7 km/s.
- One true frequency through a whole RS-44 pass every second at steps 1,
  10, 50, 100 and 500 Hz: the satellite-frame uplink and downlink stay
  within half a step of the chosen point at every second; both legs move
  (uplink up, downlink down) through the pass.
- Mapping: inverting keeps up + down constant, non-inverting keeps up −
  down constant; passband edges included, 1 Hz outside refused, plan
  unchanged after a refusal; FM has no movable point.
- `point_from_heard` round trip within 1 Hz at several range rates.
- Refusals: outside the bands either way, one-way bands, edges ±1 Hz,
  AO-7 B, an uplink on the 146.000 edge refused once Doppler pushes it
  out, bad tone, step, passbands, range rate (NaN, ±∞, over 20 km/s), bad
  window or step for `plan`.
- Rounding: halves away, 5 kHz and 2.5 kHz steps, refusals of NaN,
  negative and absurd; with a 5 kHz FM step the satellite is off by at
  most 2.5 kHz.
- Table: unique names, passbands equal width, every tone standard and its
  tonesq encoder made, every bird but AO-7 B planned at ±7.8 km/s, every
  listed bird workable by the IC-705's ranges, lookups by name and NORAD.
- The ISS tone encoder gives 67.0 Hz (670 rising zero crossings in 10 s).
- Mutation check (by hand): dividing instead of multiplying the uplink
  correction, swapping inverting/non-inverting, making band edges
  exclusive, and mis-computing what the satellite hears each made tests
  fail.

ffi (Rust, 2): header layouts (40 and 40 bytes); whole flow (table, SO-50
plan, pass, Doppler direction at AOS/LOS, rounding errors within 0.5 Hz,
the same numbers as the library, linear plan by hand, point by ear,
refusals with the plan kept).

## RAM and size (ARM build)

- Static RAM: 64 bytes (`satup_if::P`, the one plan, `.data`).
- Code: about 6.9 KB of functions named for the planner, table and C glue
  (`nm` on the armv7a library; inlining moves some elsewhere).
- The bird table is read-only data: about 1.5 KB (27 entries; estimated
  from the struct layout, not measured).
- No stack measurement on the ARM; `sbx_satup_plan` writes straight into
  the caller's buffer (40 bytes a point).

## Not done / not tested

- **No radio, no real pass, no real satellite heard or worked.** The
  Skyfield comparison checks the geometry and the formulas, not the
  satellites' actual frequencies (transponder oscillators drift; real
  operators tune by ear, hence `point_from_heard`).
- The table's status is as of 2026-12-20 and will go stale; the firmware
  should show `sbx_satup_table_date()` with it. AMSAT's linear page was
  last dated 2026-02-21. The NORAD numbers of SO-131/SO-132 are
  temporary.
- The amateur-satellite allocation list was typed from general knowledge
  of RR Article 5 (not re-read this session): check before relying on it
  above 1 GHz (out of the IC-705's reach anyway). National rules can be
  narrower (e.g. 144-146 / 435-438 sub-plans): the firmware's region
  table still applies on top.
- AO-7 mode B is refused because its uplink is outside 435-438 MHz; if
  Bruce wants it, that is a deliberate exception to add, not a clamp.
- FM uplink correction is always applied (no "fixed 2 m uplink" option);
  no Doppler-step hysteresis (the firmware may want to retune only when
  the rounded value changes, which `plan` makes easy to see).
- Relativistic Doppler and the atmosphere are ignored (about 1e-10 and
  well under 1 Hz).

## What the firmware still needs

1. The SAT page controls: bird picker (from the table, with status and
   date), step choice, the point for linear birds (dial moves the point
   via `sbx_satup_set_point`, or `point_from_heard` after tuning by ear),
   showing up/down/tone and the arming-tone hint for SO-50.
2. Retuning once a second (or when the rounded value changes) through a
   pass; receive side can be used right away (downlink only).
3. Split transmit through tx_guard: a satellite source (e.g.
   TXG_SRC_SAT) keying only on the operator's PTT, at the planned uplink,
   with the CTCSS tone from tonesq's encoder mixed into the FM modulator;
   Transmit switch, power cap, SWR trip, watchdog and the region band plan
   unchanged; refuse if the uplink leaves the region's table.
4. Half duplex: the IC-705 cannot hear its own downlink while sending;
   the page should say so.
5. Bench checks with Bruce before any key-up (dummy load, 1 %, SDR):
   split frequency correct to the hertz at several moments of a simulated
   pass, CTCSS tone frequency and deviation, retuning while keyed does not
   splatter, the switch and cap block it; then a real SO-50 / ISS pass,
   receive first.
6. Measure on the ARM: time of `sbx_satup_at` and a whole-pass plan,
   stack depth.
