# cloud/wspr-ft8-rx: WSPR drift tracking and an FT8 early-decode pass

Receive-side improvements to `crates/wspr` and `crates/ft8`, each measured
before and after and kept only where it helped or at least did not hurt.
Nothing from WSJT-X or any GPL source was read; kgoba/ft8_lib (MIT) is the
only receiver the FT8 method was ever checked against, and it was not read
for this work.

**Test audio: synthetic only.** The `#[ignore]`d real-audio tests
(`crates/ft8/tests/real_audio.rs`, `crates/detect/tests/real_audio.rs`) run
third-party recordings in place; those files are not in this clone (no
ft8_lib `test/wav`, no WSPR band recording), so the real-audio figures could
not be re-measured here. All numbers below are from the crates' own
synthetic-audio tests (white noise, SNR quoted in a 2500 Hz reference
bandwidth as WSJT does).

## WSPR: frequency-drift tracking (kept)

A WSPR signal on HF often drifts a few Hz over its two minutes (a warming
oscillator). The front end reads each of the four tones at one fixed FFT bin
(`crates/wspr/src/rx.rs`), so a signal that walks off that bin loses energy
and the decode fails. The decoder now reads the tones along a linear-drift
track: for a candidate (start, centre bin) it scores a set of drift tracks
(total walk -6.5..+6.5 half-tone bins, i.e. about +-4.8 Hz, in 0.37 Hz
steps) against the sync vector and decodes the best `MAX_DRIFT_TRY` (2) of
them, best sync-match first. A non-drifting signal scores best at zero drift,
so it is still tried first and nothing is lost. The track is centred on the
detected bin (a fixed-bin reading of a linearly drifting signal peaks at its
mean = mid-transmission frequency), so the reported `freq_hz` is unchanged.

No new struct fields: the drift sweep uses small stack arrays only. The
`Receiver` is still 889 KB (`size_of`), unchanged, so the static-RAM figure
is unchanged.

Decode rate against a linear drift, 10 synthetic trials each, one signal,
varying f0/start/seed (`cargo test --release -p wspr --test rx -- --ignored
--nocapture drift`):

| total drift | -24 dB before | -24 dB after | -26 dB before | -26 dB after |
|------------:|:-------------:|:------------:|:-------------:|:------------:|
|   0 Hz      | 10/10         | 10/10        | 10/10         | 10/10        |
|  +1 Hz      | 10/10         | 10/10        | 10/10         | 10/10        |
|  +2 Hz      | 10/10         | 10/10        |  8/10         | 10/10        |
|  +3 Hz      |  2/10         | 10/10        |  0/10         |  8/10        |
|  +4 Hz      |  0/10         |  7/10        |  0/10         |  3/10        |
|  -2 Hz      | 10/10         | 10/10        |  3/10         | 10/10        |
|  -4 Hz      |  0/10         | 10/10        |  0/10         |  5/10        |

Drift of up to about +-3 Hz is now recovered essentially fully; +-4 Hz, which
decoded nothing before, is substantially recovered (best at the higher SNR).
The +4 Hz extreme is weaker than -4 Hz; the limit there is the zero-drift
sync-candidate search finding the peak bin of a signal smeared across ~5.5
bins, not the drift tracking itself (raising `MAX_DRIFT_TRY` to 3 did not
help it and cost ~25% more time, so it was left at 2).

**No regression off-drift.** The no-drift sensitivity test is unchanged,
before and after (`sensitivity`, 10 trials each):

| SNR | -24 | -26 | -27 | -28 | -29 | -30 |
|-----|----:|----:|----:|----:|----:|----:|
| before / after | 10/10 | 10/10 | 10/10 | 6/10 | 2/10 | 1/10 |

The existing synthetic tests (`a_strong_signal...`, `a_weak_signal...`,
`several_signals...`, `noise_alone_decodes_nothing`,
`a_signal_below_the_edge_gives_nothing_not_a_wrong_message`, band edges, SNR
estimate, raw-bits) all still pass.

## FT8: an early (partial-slot) decode pass (added)

`Rx::finish_early` (and the FFI `sbx_ft8_finish_early`) does a single search
pass on the audio heard so far, part way through the slot (feed about 11.8 s,
~8 symbols short of a full on-time transmission; the LDPC treats the missing
symbols as erasures), so a reply can be readied before the slot ends. It is
one pass and, like `finish_fast`, returns before any subtract/rebuild, so it
**never mutates the stored audio or spectrogram**: the caller keeps feeding
audio and calls `finish` at the slot's end as usual, and that full decode is
bit-for-bit what it would have been with no early call. A test asserts the
full decode is identical with and without a prior early call, so the full
decode is provably not weakened (the full-decode path itself is unchanged
code).

Early look at 11.8 s vs the full 15 s decode, one on-time signal, 10
synthetic trials each (`cargo test --release -p ft8 --test rx -- --ignored
--nocapture early_decode_rate`):

| SNR | early (11.8 s) | full (15 s) |
|-----|:--------------:|:-----------:|
| -3 dB  | 10/10 | 10/10 |
| -6 dB  | 10/10 | 10/10 |
| -9 dB  | 10/10 | 10/10 |
| -12 dB | 10/10 | 10/10 |
| -15 dB | 10/10 | 10/10 |
| -18 dB |  5/10 |  6/10 |

The early pass gets essentially everything the full decode does down to about
-15 dB, ~3.2 s sooner, and most of it even at -18 dB. It finds fewer than the
full decode only at the edge of copy and does not dig out signals a strong
neighbour masks (that needs the subtract rounds, which stay in `finish`).

`Receiver` is 730 KB (`size_of`), unchanged.

## Checks run

- `cargo test --release -p wspr -p ft8 -p shackbox-ffi`: all pass (ffi
  163 unit + e2e). Full-workspace `cargo clippy --workspace --all-targets --
  -D warnings` clean; `cargo test --workspace --release` was not run to
  completion here (slow clean release build; the workspace compiles).
- `cargo clippy -p wspr -p ft8 -p shackbox-ffi --all-targets -- -D warnings`:
  clean.
- ARM build `cargo build --release -p shackbox-ffi --target
  armv7a-none-eabihf`: builds. Static sizes unchanged (WSPR 889 KB, FT8
  730 KB).
- C tests (`crates/shackbox-ffi/c`, against an Open705 clone for `modes.h`):
  `test_ft8` and `test_wspr` PASS.

## Not done / known limits

- WSPR +4 Hz drift at the weaker SNR is only partly recovered; a drift-aware
  sync-candidate search (instead of only a drift-aware decode) would likely
  help but multiplies the full 2D search cost and was not done.
- ARM CPU time for the extra drift decode attempts was not measured on the
  Cortex-A9 (no radio); worst-case decode attempts per candidate rise from 5
  to 10 only when nothing decodes (noise). Static RAM is unchanged.
- Real-audio decode rates were not re-measured (recordings absent from this
  clone).
- The FT8 `pick`/`qso` reply logic is not wired to the early pass; this only
  provides the earlier decode a reply could be built from.
