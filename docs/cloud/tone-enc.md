# cloud/tone-enc: CTCSS and DCS transmit in the FM frequency-path form

Built by a cloud session on 2026-12-22 with no radio. PC-tested only, on
synthetic signals; nothing here has run on a radio or keyed a
transmitter. Branched from master (not merged). The firmware transmit
hook is bench-locked work for later: nothing in this branch keys, and any
transmit use must go through the firmware's transmit check (Transmit
switch OFF by default, Max TX Power cap, SWR trip, watchdog).

## Starting point (already on master)

The task assumed `crates/tonesq` held only the CTCSS/DCS **detectors**
(on a branch `cloud/tone-sq`) and that the transmit side was unbuilt. In
fact `cloud/tone-sq` is not a remote branch any more, and the whole
`crates/tonesq` crate — detectors **and** sample encoders — plus its C
interface (`crates/shackbox-ffi/src/tonesq_if.rs`,
`include/shackbox_tonesq.h`, `c/test_tonesq.c`) are already on master
(commit "tonesq: CTCSS and DCS detectors and encoders"). So this branch
round-trips against the **real** detectors, not a test-only one.

What master already had on the transmit side:

- `encode::CtcssTx`: a phase-continuous sine at any of the 50 tones, at a
  caller-chosen rate (8–96 kHz) and peak amplitude, with the 180° reverse
  burst.
- `encode::DcsTx`: the 23-bit Golay codeword stream at 134.4 bit/s, NRZ,
  low-passed at 300 Hz, with the turn-off code.
- C: `sbx_tonesq_ctcss_tx_init` / `_fill` / `_reverse`,
  `sbx_tonesq_dcs_tx_init` / `_fill` / `_turn_off`.

Those produce generic **audio-amplitude** samples — the right form to mix
into a mic-audio / SSB path — but **not** the form the IC-705 FM
transmit path takes.

## What this branch adds

The IC-705's SHARC FM-modulates a frequency given at 24 kHz as Q15 of
4000 Hz (8.192 units a hertz), three samples to each 8 kHz mic sample —
the same carrier the WSPR, FT4, Olivia, SSTV and WEFAX transmitters
already use. On FM the sub-audible CTCSS tone or DCS code is a small
frequency **deviation** added under the voice. This branch expresses that
form explicitly and verifies it end to end:

- `crates/tonesq/src/freq.rs` (no_std, no allocation, no new deps):
  - `LINK_RATE = 24000`, `SAMPLES_PER_MIC = 3` (`LINK_RATE/8000`),
    `Q15_PER_HZ = 32768/4000`.
  - `DEFAULT_DEV_DHZ = 7500` (750 Hz peak, about 15 % of a ±5 kHz
    wideband system; a narrow channel wants less, so the deviation is a
    parameter in tenths of a hertz), `MAX_DEV_DHZ = 15000` (1500 Hz, a
    sub-audible ceiling well below the ±4000 Hz the scale could hold).
  - `dev_amp(dev_dhz)`: the peak frequency sample for a deviation
    (`dev_hz * Q15_PER_HZ`); refuses 0 and anything above the ceiling.
  - `ctcss_fm(dhz, dev_dhz)` / `dcs_fm(code, dev_dhz)` (and
    `_default` variants): build the **same** `CtcssTx` / `DcsTx` at
    24 kHz with the amplitude set so the generator's output IS the
    frequency command. One construction path, no duplicated DSP: the
    existing phase continuity, reverse burst and turn-off come for free.
- C interface (`tonesq_if.rs`, `shackbox_tonesq.h`):
  `sbx_tonesq_fm_rate()` (24000), `sbx_tonesq_fm_default_dev_dhz()`
  (7500), `sbx_tonesq_ctcss_fm_init(dhz, dev_dhz)` and
  `sbx_tonesq_dcs_fm_init(code, inverted, dev_dhz)`. These configure the
  same encoder statics, so the existing `..._tx_fill`, `..._tx_reverse`
  and `..._tx_turn_off` then emit the frequency samples. Integers and
  pointers only (abi_guard: no float across the C ABI).

## Tests (round-trip against the real detectors)

`crates/tonesq/tests/freq.rs`. A 24 kHz Q15-of-4000-Hz sample of value v
is a deviation of `v / Q15_PER_HZ` Hz; the far receiver's FM
discriminator sees it as `5 * v / Q15_PER_HZ` units (Open705's 5-units-a-
hertz scale). The tests make the frequency samples, convert them to that
discriminator, and feed the real `Ctcss` / `Dcs` detectors — the whole
path.

- `ctcss_fm_detects_every_tone_and_no_other`: all 50 tones at the default
  deviation, each detected as itself (so a wrong tone is rejected) within
  0.5 s.
- `ctcss_fm_reverse_burst_closes_at_once`: opens, then the reverse burst
  closes it at once (`Close::ReverseBurst`).
- `dcs_fm_round_trips_several_codes_both_polarities`: 023/047/754/311,
  normal and inverted, each pinned with `set_target` (some codes share a
  bit stream with an alias, so a searching detector reports the normal-
  polarity representative — expected, see the detector docs); the right
  code opens, a different pinned code does not.
- `dcs_fm_turn_off_closes_at_once`: opens on 051, the turn-off code
  closes it (`Close::TurnOff`).
- `ctcss_starts_at_zero_and_is_phase_continuous_across_fills` and
  `dcs_is_continuous_across_fills`: the tone starts at a zero crossing
  (clean key-up), and one long fill equals the same length split into odd
  chunks (no discontinuity across buffer boundaries).
- `ctcss_deviation_matches_the_request_and_is_sub_audible`: the peak
  frequency sample reads back within 2 Hz of the requested deviation and
  stays under the ceiling (5000 / 7500 / 10000 dHz).
- `dcs_deviation_stays_near_the_request`: the DCS peak (a low-passed
  square rings a little) stays between 0.5× and 1.25× the set deviation.
- `freq.rs` unit tests: the 3-per-8-kHz rate, the dev→amplitude map and
  the edge refusals.

The C test (`c/test_tonesq.c`) gained an FM section: `fm_rate` 24000,
`fm_default_dev_dhz` 7500, bad-deviation and non-tone refusals, a 100.0 Hz
tone at 750 Hz deviation whose peak sample is 6144 and which the detector
finds, and DCS 023 detected from the frequency-path stream.

## Checks run (release)

- `cargo test -p tonesq` — pass (12 existing + 9 new freq + 3 freq unit).
- `cargo clippy -p tonesq -p shackbox-ffi --all-targets -- -D warnings` —
  clean.
- `cargo build -p shackbox-ffi --target armv7a-none-eabihf` — builds.
- `make -C crates/shackbox-ffi/c test_tonesq` — `ok (... FM peak 6144)`.
- `shackbox-ffi` `abi_guard::no_float_arguments_or_returns` — pass.

The full `cargo test --workspace --release` was running at hand-off; note
master already carries two **pre-existing** failures unrelated to this
branch (the `ais` test-helper shift overflow and `update --test memory`
stack overflow, both listed in CLAUDE.md's Ideas list).

## Not done / for the laptop and bench

- No firmware hook: the FM path is not wired into the DV/FM transmit code,
  tx_guard or any SET page. That is bench-locked firmware work (Transmit
  switch, 1 % cap, SWR trip, watchdog), done only with Bruce at the bench
  (dummy load, 1 %, a second radio decoding the tone/code).
- The 750 Hz default deviation and the per-channel-width choice (narrower
  on narrowband FM) are an engineering default, not measured against a
  real radio's deviation.
- Nothing decoded from a real CTCSS/DCS transmitter or recording (same
  caveat as `cloud/tone-sq`); the round trip is encoder → our own
  detector only.
- The turn-off and reverse-burst timings (180 ms) are the generic
  practice carried over from the audio encoder; unverified on air.
