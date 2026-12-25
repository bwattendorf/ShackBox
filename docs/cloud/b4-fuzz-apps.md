# cloud/b4-fuzz-apps — random and damaged-input fuzzing of the beta.4 app libraries

Branch `cloud/b4-fuzz-apps`, from `origin/beta4`. Test-only work: it extends
`crates/fuzzkit` (the no-dependency random-input harness that is never built
into the firmware) with fuzz tests for the new library interfaces behind the
beta.4 card apps. No firmware, crate source, `tx_guard`, power, band-plan,
watchdog or memory/stack code is touched; nothing here adds a way to
transmit. Not tried on a radio (host tests only).

## What it does

Fuzz coverage was added for every new beta.4 app library that reads a file,
a text stream or numbers from outside the radio and was not already fuzzed
on `beta4`. Each target gets a mutated-sample / random / truncated /
bit-flipped campaign through the existing `fuzzkit` harness (seeded, bounded
time, a replayable seed on any panic or hang).

New files:

- `crates/fuzzkit/tests/apps_b4.rs`
  - **route** (ROUTE app): `gpx::parse` (the GPX reader), `waypoints` and
    `parse_latlon` (the plain `lat,lon` reader), `length_m` /
    `nearest_approach` with wholly arbitrary (mostly off-globe) coordinate
    words, and the `Collector` placing fuzzed repeater-directory CSV against
    a fixed route (checks travel-order and the buffer bound).
  - **dxcluster** (DX CLUSTER app): `line::parse_line` (the telnet line
    parser: DX/WWV/WCY/announce/ignore), `prefix::lookup` /
    `location_prefix` and `mode::ModeClass::from_word`/`from_comment`
    (callsign and mode reading), and the `SpotStore` + `Filter` + `worked`
    chain driven by parsed spots with arbitrary, jumpy, backward clocks.
  - **propagation** (PROP app): `grid::to_point` (Maidenhead reader, checked
    to stay on the globe), the whole `estimate` / `estimate_long` /
    `band_state` / `band_hours` / `band_open_mask` chain with arbitrary
    points, space weather and times, and the lower `iono` / `path` / `geo` /
    `solar` building blocks with arbitrary numbers.
  - **battery** (battery time-left): the `Estimator` fed a stream of
    arbitrary, out-of-order, jumpy `(t_ms, mv, ma, tx)` readings through
    `push` / `push_external` / `minutes`, plus `soc_permille` across the
    full `i32` range (asserted to stay in 0..=1000).
- `crates/fuzzkit/tests/p25_phase2.rs`
  - **p25p2** (P25 TRUNK app, the new Phase-2 receive framing): the H-DQPSK
    `demod` from arbitrary FM-discriminator audio into the `follow`
    superframe tracker; `SyncSearch::find` over arbitrary bit streams; every
    per-burst extractor (`duid`, `isch_field`, `voice_frame`,
    `signalling_hexbits`, `decode_signalling`) on arbitrary 180-dibit
    bursts (whole bytes, to stress the two-bit masking); `descramble` /
    `scramble` and `Follow::on_superframe` with arbitrary system seeds; the
    Reed-Solomon `decode` / `decode_block` with 6-bit symbols but **wholly
    arbitrary erasure positions** (out of range and more than NROOTS, to hit
    its own bounds checks); and `mac::parse` / `crc` / `fec` over arbitrary
    bits.
- `crates/fuzzkit/tests/packet_axsw.rs`
  - **axsw** (PACKET app, the AX.25 multi-link connected-mode switch FFI
    `sbx_axsw_*`): the connection table, event queue, per-link peer/read
    buffers and config clamping driven through the C entry points with
    arbitrary hand-typed calls, peers, paths, payloads, lengths and NULs,
    including NULL pointers and zero/negative capacities. State is reset
    (`work_done` + `work_init`) at the top of every case so a failure
    replays on its own. Every capacity/length passed to C is 0, negative, or
    at most the real buffer size, so the harness itself never reads or
    writes out of bounds whatever the library does with the number.

`crates/fuzzkit/Cargo.toml` gained five dev-dependencies: `route`,
`dxcluster`, `propagation`, `battery`, `p25p2`.

## Crashes found and fixed

**None.** No panic, hang or out-of-bounds was found in any target across the
campaigns below, so no fix (and no failing-first bug test) was needed. The
crates already guard their inputs (e.g. `rs::decode` checks erasure `>= N`
and `f > NROOTS`; the axsw FFI null-checks and bounds every pointer and
length; `signalling_hexbits` masks dibits to six bits; the geometry clamps
asin/acos arguments and rejects off-globe points). Report is honest: the
value here is the standing regression coverage, not a fix.

## Tested (host only, this machine)

- `cargo test -p fuzzkit --test apps_b4` — 12 tests, all pass. Extended
  campaign `FUZZ_SECS=20 FUZZ_CASES=50000000` — all pass.
- `cargo test -p fuzzkit --test p25_phase2` — 7 tests, all pass. Extended
  `FUZZ_SECS=25 FUZZ_CASES=80000000` — all pass.
- `cargo test -p fuzzkit --test packet_axsw` — 1 test, all pass. Extended
  `FUZZ_SECS=30 FUZZ_CASES=50000000` — all pass.
- `cargo test -p fuzzkit --no-run` — every fuzzkit test binary (new and
  existing) builds.
- `cargo clippy -p fuzzkit --tests -- -D warnings` — clean.
- `cargo fmt --check` (whole workspace) — clean.

A longer hunt (hours) is one command, e.g.:

```
FUZZ_CASES=1000000000 FUZZ_SECS=3600 cargo test -p fuzzkit --release --test p25_phase2 p25p2_rs
```

A failure prints the seed and case; replay with `FUZZ_SEED=… FUZZ_ONLY=…`.

## NOT tested / not done (honest)

- **packet `pktmon_if`** (the combined 1200-baud monitor FFI,
  `sbx_pktmon_*`) lives on branch `cloud/b4-packet`, not on `beta4`, so it
  is **not** covered here: pulling it in would copy another branch's
  in-progress FFI (and its `lib.rs` registration) onto this branch and make
  the two harder to merge by hand. Its underlying decoders (`aprs`, `fx25`,
  `il2p`) are already fuzzed on `beta4` (`links.rs`, `marine_air.rs`,
  `aprs.rs`). The monitor's own classify/queue glue should be fuzzed on
  `cloud/b4-packet`, or here once that branch merges to `beta4`.
- **cubesat telemetry** is parsed in firmware C (`cubesat_data.c`), not in a
  Rust crate, so it is out of reach of this Rust harness. Its signal path,
  the `bpsk1200` receiver, is already fuzzed on `beta4`
  (`audio_rx.rs::g3ruh_bpsk`). The `b4-cubesat` branch adds only a
  throughput test to `bpsk1200`.
- **Already fuzzed on `beta4`, not duplicated:** `mapfile` (MAP app:
  `files.rs::map_file_reader` / `osm_xml_reader`), `p25trunk` (Phase-1
  blocks: `links.rs::p25_trunking_blocks`), `il2p` / `fx25` / `g3ruh` /
  `bpsk1200` (PACKET/cubesat signal paths), and the `axsw` *peer read* entry
  (`ffi.rs`). The `propagation` chain is **not** the `sat`-crate
  `propagate` already in `files.rs`; they are different crates.
- The **axsw inbound link state machine** (received AX.25 frames into the
  switch via `on_rx_frame`) is reachable only through the APRS audio demod,
  which rarely decodes a valid frame from random audio; so the connected
  side is fuzzed through the switch's own API (`connect`/`send`/`read`/
  `tick`/`poll_event`), not by injecting frames. The single-link engine
  under it (`ax25link`) is fuzzed in `links.rs`.
- **Firmware/whole-suite checks not run here** because the change is
  confined to the test-only `fuzzkit` crate (never built into the firmware)
  and touches no firmware or crate source, leaving them unaffected:
  `cargo test --workspace --release`, `make -C firmware/src test`, the ARM
  build (`python3 firmware/build.py`), the simulator all-pages test,
  `test_tx_paths`, `test_stack_depth`. A check that did not run is not a
  pass; these were not run in this environment.
- Not tried on a radio (a fuzz harness never runs on the radio).

## Steps to confirm

1. On a machine with the Rust toolchain: `cargo test -p fuzzkit` runs all
   three new files at the default one-second budget.
2. For real assurance, run the extended campaigns above (minutes to hours).
3. If `cloud/b4-packet` merges to `beta4`, add a `pktmon_if` audio-feed fuzz
   test (push arbitrary samples through `sbx_pktmon_push`, drain
   `sbx_pktmon_read` with odd buffers), mirroring the `g3ruh_if` /
   `bpsk1200_if` pattern already in `ffi.rs`.
