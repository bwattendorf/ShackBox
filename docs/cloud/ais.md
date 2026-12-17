# cloud/ais: AIS receive

**Use branch `cloud/ais-clean`.** It holds this work as one commit on
cloud/g3ruh9600-clean (9ad373e, itself one commit on master), without the C test binaries that were committed by
mistake on `cloud/ais` (about 13 MB each, in that branch's
history: merge the clean branch, not the old one). On it: 140 binaries, 841 passed, 0 failed, 26 ignored;
clippy clean; ARM build; all C host tests pass.

Built by a cloud session on 2026-12-17 with no radio. PC-tested only:
synthetic air signals and published NMEA example sentences. Nothing here
has run on a radio, on a ShackBox build, or on a real AIS recording.
Receive only (ships' channels; amateurs never transmit here). Not merged
into master; Bruce's local session reviews and merges.

This branch is built on top of cloud/g3ruh9600 (cloud/g3ruh9600-clean for the clean one; same session), so
merging it brings that branch too; the `ais` crate itself does not use
the `g3ruh` crate (see "the shared slicer" below).

**It cannot run on the radio yet**: like 9600 baud packet it needs a wide
discriminator (a 25 kHz channel) from DSP work. One receiver hears one of
the two channels (161.975 MHz A, 162.025 MHz B) at a time. Listening
rules differ by country; the user docs must say so.

## What was built

- `crates/ais` (no_std, no allocation, `libm` and `aprs` only):
  - `msg`: bit-field reader (most significant first, signed fields,
    six-bit text with '@' padding cut), `Message::decode` for types 1, 2,
    3 (class A position), 5 (static and voyage), 18 (class B position),
    24 parts A and B; any other type gives its number and MMSI. Positions
    kept in 1/10000 minute (no floats), "not available" values give
    `has_pos = false`. `to_nmea` writes `!AIVDM` sentences (split into
    several, with a sequence id, when over 60 payload characters; fill
    bits; checksum); `from_armoured` reads a payload back.
  - `rx::Receiver`: discriminator samples (24 to 192 kHz, either
    polarity) through a windowed-sinc low-pass (0.9 x bit rate) and a
    64-bit DC average, cubic interpolation to exactly 4 points a bit,
    then four decoders side by side, one per fixed bit timing, each with
    its own decision threshold (half-way between the averages of high and
    low points), NRZI decoding and `aprs::hdlc`; HDLC bytes are bit
    reversed to the message's order; a burst found by two timings is kept
    once; an 8-message queue with dropped and short counts. 3808 bytes.
- `crates/shackbox-ffi`: `src/ais_if.rs`, `include/shackbox_ais.h`
  (`sbx_ais_init/reset/push/waiting/read/counts`; `sbx_ais_read` fills a
  flat struct of integers and text and optionally the NMEA lines;
  integers and pointers only; both files in the `abi_guard` test),
  `c/test_ais.c` in the C Makefile.

## Tests that ran (all pass)

- `cargo test --workspace --release`: 110 test binaries, 598 tests, 0 failed
  (on master a92f399); after merging master f85936d (through
  cloud/g3ruh9600): 132 binaries, 785 passed, 0 failed, 21 ignored.
- `cargo clippy --workspace --all-targets`: no warnings.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds (`sbx_ais_*` and `sbx_g3ruh_*` in the library).
- `make -C crates/shackbox-ffi/c test` (with a clone of Open705): all 14
  C host tests pass; `test_ais` turns the published type 1 sentence into
  an air burst in C (bit reversal, CRC, stuffing, training sequence,
  NRZI, Gaussian-filtered FM, 400 Hz frequency error, 48 kHz), and reads
  back MMSI 477553000 at 47.58283 N 122.34583 W and the same sentence,
  character for character.

`crates/ais/tests/msg.rs`:

- Two published example sentences (a type 1, and a type 5 in two
  sentences): checksums verified, every field listed in PROVENANCE
  decoded as published (values written down before the decoder ran).
  This is the only check of the field layouts that does not come from
  this session's own reading of the tables, and it covers types 1 and 5
  only; types 18 and 24 are checked only against the test encoder.
- Writing NMEA: the type 1 comes back as the published sentence; type 5
  splits into two sentences (each at most 82 characters) that read back
  to the same bytes; a too-small buffer is refused, not cut.
- Bit fields (signed, past the end, over 32 bits); every truncation of a
  type 1 shorter than its 18 needed bytes is refused.

`crates/ais/tests/rx.rs` (air signals from a test-only maker, separately
written from the decoder):

- Every field of types 1, 18, 24A, 24B and 5 through the air path.
- Position "not available" gives no position; an unknown type (21) gives
  type and MMSI only.
- 20 mixed bursts at 24, 38.4, 48 and 96 kHz: all; inverted polarity: all.
- Frequency error -800..+800 Hz and bit clock -200..+200 ppm (AIS
  transmitters are held to far less) at 24 and 48 kHz: all.
- Bursts back to back with no gap at all (real slots leave a 24-bit
  buffer): all 8 at 24 and 48 kHz.
- 20 s of noise alone at 24 and 48 kHz: nothing.
- Queue full: 8 kept, 2 counted as dropped; size bounded.
- Noise sweep: 40 mixed bursts x 2 seeds, 300 Hz frequency error, 30
  ppm, white noise at the discriminator, SNR in half the bit rate:

  | SNR | 8 dB | 10 dB | 12 dB | 14 dB | 16 dB |
  |---|---|---|---|---|---|
  | 48 kHz | 1% | 36% | 82% | 99% | 100% |
  | 24 kHz | 0% | 8% | 51% | 88% | 96% |

  Real FM noise is not white (see docs/cloud/g3ruh9600.md); these numbers
  compare versions, they do not predict range.

## Test vectors naming real ships

`tests/msg.rs` and `c/test_ais.c` use two published example sentences
that name two real commercial ships (MMSI, name, callsign, IMO number):
public broadcast data, printed as examples in public documentation, and
the only check of the field layouts that does not come from this
session's own reading. If Bruce would rather keep real third-party
identifiers out (as with cloud/jt65), drop those two tests and the C
test's sentence; the round-trip tests with made-up ships remain.

## The shared slicer (tried, not used)

The task asked for AIS "on the same slicer as item 2". It was tried first
(`g3ruh::slicer` with an envelope threshold, a quicker timing gain and a
gain shift while the eye was closed): on clean synthetic bursts it still
lost bursts while the Gardner loop settled inside the 24-bit training
sequence, between 1 in 40 and 1 in 4 depending on the rate and the
loop gain (0.02 to 0.3 tried). Because AIS bit clocks are held to tens of
ppm and a burst is at most a few hundred bits, the receiver instead
decodes four fixed timings side by side; that lost nothing in the clean
tests. `crates/g3ruh` is unchanged by this branch.

## What was NOT tested or done

- No real AIS recording or radio; the on-air bit order (HDLC
  least-significant-bit first, reversed to the message order) and the CRC
  position are from M.1371 as remembered, confirmed only in that the
  NMEA side matches published sentences.
- `aprs::hdlc` takes frames of at least 17 bytes (with CRC) that end on
  a byte boundary: AIS messages under 120 bits (types 16, 20 and some
  15) are dropped by it; not changed here (that file is shared with APRS).
- Only the fields listed; types 4, 9, 21, 27 and the rest are not decoded
  beyond type and MMSI. No range or bearing, no ship table, no map
  plotting, no screen, no firmware wiring, no DSP wide discriminator.
- ARM run time not measured (per sample: a FIR of up to 41 taps and up to
  about two cubic interpolations).
