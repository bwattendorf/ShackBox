# cloud/audio-scope: audio scope (spectrum and waterfall lines)

**Superseded by `cloud/audio-scope-clean`; do not merge this branch.** Its
history carries C test binaries (about 13 MB each) committed by
mistake; the clean branch has the same work as one commit on the
current master, tested there.

Built by a cloud session on 2026-12-17 with no radio, from the Ideas
list's stock-parity item "audio peak filter and audio scope" (the scope
part only: an audio peak filter has to act on the speaker audio, which
runs in the SHARC DSP program, not in this ARM library). PC-tested only,
on synthetic audio. Not merged into master; Bruce's local session reviews
and merges.

## What was built

- `crates/ascope` (no_std, no allocation, `libm`):
  `Scope` takes the receive audio feed (8 to 48 kHz, signed 16-bit) and
  makes lines of `width` (16..512) values 0..255 for 0..`span` Hz:
  Blackman-windowed-sinc low-pass and decimation chosen so the filter is
  flat over the span and stops what would fold into it; a 1024-point FFT
  (own radix-2 code) with a Hann window scaled so a full-scale sine reads
  0 dB, every 512 points; each column the strongest bin it covers (a
  narrow CW signal is never lost between columns); exponential averaging
  over 1..32 lines; dB to 0..255 between `top_db` and `top_db -
  range_db`. One new line can be read once (waterfall rows). 19520 bytes.
- `crates/shackbox-ffi`: `src/ascope_if.rs`, `include/shackbox_ascope.h`
  (`sbx_ascope_init/push/read_line/column_hz`; integers and pointers
  only; both files in the `abi_guard` test), `c/test_ascope.c`.

## Tests that ran (all pass)

- `cargo test --workspace --release` (master f85936d plus this branch):
  128 test binaries, 768 passed, 0 failed, 21 ignored.
- `cargo clippy --workspace --all-targets`: no warnings.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  builds.
- `make -C crates/shackbox-ffi/c test` (with a clone of Open705): all C
  host tests pass; `test_ascope`: a 700 Hz tone at 16 kHz, 3 kHz span
  over 240 columns, peak column 706 Hz (column width 12.5 Hz), level 233
  (expected about 236 for -6 dB over 80 dB).

`crates/ascope/tests/scope.rs`:

- A tone lands in its column (within one) at 8, 12, 16, 24 and 48 kHz for
  spans of 1000, 3000 and 4000 Hz, at three frequencies each, and reads
  -6 dB (236 +-6).
- Levels follow the amplitude: -6, -20, -40, -60 dB within 4 counts of
  the expected value (80 dB over 255).
- Flat across the span within 4 counts (about 1.3 dB) at 19 frequencies,
  for 48 kHz / 3000 and 1000 Hz, 24 kHz / 3000, 16 kHz / 1000, 8 kHz /
  3500.
- Two tones 100 Hz apart show as two peaks with a dip of over 60 counts.
- A strong 9 kHz tone at 48 kHz with a 3 kHz span does not fold in: a
  -60 dB tone at 1.5 kHz is the strongest thing shown.
- Averaging 8 lines cuts the spread of a noise floor by more than half.
- Silence reads 0; a line every 512 decimated samples; a line is read
  once. Bad settings refused; size bounded.

## What was NOT tested or done

- No radio audio (AGC, the receiver's filter), no screen (the band
  scope's waterfall code could draw these lines), no firmware wiring (it
  would be one more user of the audio feed fan-out).
- ARM run time not measured: per line a 1024-point complex FFT (about 50
  000 multiply-adds) plus up to 63 taps per input sample when decimating.
- The audio peak filter itself (it belongs in the SHARC program).
