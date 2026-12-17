# cloud/skimmer: CW skimmer

Cloud session, 2026-12-17. No radio; everything below ran on a PC on
synthetic audio. Not merged: Bruce's local session reviews and merges.

## What was built

- `crates/cw`: `Decoder::from_levels(block_s)` and `push_level(level)`
  let an outside filter feed the existing decoder tone levels instead of
  audio, and `levels()` reads its tone/floor/squelch. `Decoder::new` and
  `push` are unchanged; all old cw tests pass untouched
  (`tests/levels.rs` adds 2 tests for the new entry points).
- `crates/skimmer` (new, `no_std`, no allocation, `libm` + `cw` only):
  12 kHz receive audio in, CW spots out (offset Hz, call, WPM, SNR).
  1. Signal search: a 1024-point Hann FFT every 85 ms (11.7 Hz bins),
     averaged power per bin (about 1 s), noise floor from the 10th
     percentile bin of 300..2700 Hz scaled to the mean (the median was
     lifted ~10 dB by keying sidebands in a busy band). A bin 8x over the
     floor and highest within +-35 Hz is a signal; frequency refined
     between bins.
  2. Channels (16): a mixer per signal and a 20 ms moving sum (nulls 50 Hz
     either side), read every 4 ms as a tone level. Channels follow drift
     (30% of the error per FFT) and are let go 8 s after the signal is
     gone. A new channel first runs over the last 1.5 s of audio, so the
     start of a call is not lost and the decoder settles on the noise
     before the signal (without it, the first word gaps were missed and
     the first CQ of a station usually went unspotted).
  3. One `cw::decoder` per channel, fed the levels. The reported speed is
     corrected for the channel filter (it shortens marks by ~7 ms).
  4. Spots (`skimmer::call`): a word is a sighting when it has a callsign
     shape (prefix with a letter, one digit, 1-4 letter suffix; `/P` and
     `VE3/` parts stripped) AND stands where calls stand (after DE, CQ,
     TEST, QRZ; before K, KN, BK, AR, SK, TU; or next to a copy of
     itself). Each word counts once. A call is spotted after 2 sightings
     on the same channel; not again within 100 Hz for 10 minutes; a weaker
     channel within 100 Hz hearing the same call leaves it to the stronger.
     Spots wait in a queue of 16 (drops counted).
- Static size: `size_of::<Skimmer>()` = 64,680 bytes (36 kB of it the
  1.5 s audio history, 12 kB FFT buffers, the rest 16 channels with their
  decoders and text). Keep it in .bss; the C interface does.
- C interface `include/shackbox_skim.h` (`crates/shackbox-ffi/src/skim_if.rs`):
  `sbx_skim_start(12000)`, `sbx_skim_samples`, `sbx_skim_spot` (offset and
  SNR in tenths, WPM in tenths, NUL-terminated call), `sbx_skim_channel`,
  `sbx_skim_channel_text` (last 48 characters of a channel, for a screen),
  `sbx_skim_spots_lost`, `sbx_skim_max_channels`, `sbx_skim_stop`. Both
  files are in the `abi_guard` lists. Receive only: nothing transmits.

## Tests that ran (all pass)

Synthetic audio: stations keyed by our own keyer (5 ms raised-cosine
edges), white Gaussian noise; SNR is the keyed tone against the noise in
500 Hz.

`crates/skimmer/tests/skim.rs` (12 tests) and 5 unit tests (FFT against a
direct DFT, Hann window, callsign shapes, portable parts, sightings in
context):

- **Eight stations at once** (450..2300 Hz, 15/18/20/22/25/28/30/35 WPM,
  20 to 32 dB, staggered starts, 45 s): all 8 spotted exactly once,
  nothing else; offsets within 0.1 Hz; speeds within 15% (reported 14..34
  for 15..35); SNR estimates 3-4 dB low but in the right order (true
  20.0..32.4 dB, estimated 15.6..28.9).
- **One station SNR**: true 10 / 20 / 30 dB read 8.4 / 18.3 / 28.1 dB
  (test bound +-2 dB).
- **Close stations**: pairs 50, 75 and 100 Hz apart, equal levels and the
  second 6 or 9 dB weaker, different speeds: both spotted once each at
  the right offsets (within 4 Hz), no extra spot.
- **Noise sweep** (4 stations at 18/22/26/30 WPM, 3 noise seeds, 40 s):

  | SNR in 500 Hz | -3 | 0 | 1 | 2 | 3 | 6 | 8 | 10 | 12 | 15 | 20 |
  |---|---|---|---|---|---|---|---|---|---|---|---|
  | spotted of 12 | 0 | 2 | 5 | 9 | 12 | 12 | 12 | 12 | 12 | 12 | 12 |
  | wrong spots | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |

  (3 dB in 500 Hz is about 13 dB in the channel's 50 Hz.)
- **Noise alone** (3 x 60 s) and **three steady carriers** in noise (60 s):
  no spots.
- **A call heard once** (one "CQ DE W1ABX K") is not spotted, while a
  call heard in two separate CQs is (once). **Two different copies**
  ("W1ABC" then "W1ABD" on the same frequency) give no spot.
- **One station calling for 90 s**: spotted once.
- **Drift**: +0.25 Hz/s and -1 Hz/s over 60 s: both spotted once at the
  frequency reached at that moment (within 4 Hz), and a channel is still
  on each at the end (within 4 Hz).
- **20 stations, 16 channels**: never more than 16 channels, 16 spots,
  every one a real station at its offset.
- Size: under 96 kB (64,680 bytes).

`crates/cw/tests/levels.rs` (2): keyed levels decode at 15/20/28 WPM;
steady, NaN, negative and infinite levels decode nothing.

`crates/shackbox-ffi` (`skim_if` 3 tests): bad rates and arguments
refused, struct layout, rounding of tenths. `abi_guard` passes with the
new files.

`make -C crates/shackbox-ffi/c test`: all host tests pass, including the
new `test_skim` (two stations 150 Hz apart at 20 and 28 WPM made in C
from its own Morse timing, in noise: W1ABC 800.0 Hz 20.8 WPM 29.5 dB,
K2XYZ 950.0 Hz 29.1 WPM 25.7 dB (true about 31 and 28 dB); channel text
and layouts checked).

Whole-repository checks: `cargo test --workspace --release`: 595
passed, 0 failed, 21 ignored (the ignored ones are the existing
real-audio surveys); `cargo clippy --workspace --all-targets`: no
warnings; `make -C crates/shackbox-ffi/c test`: all 13 C host tests pass;
`cargo build -p shackbox-ffi --release --target armv7a-none-eabihf`:
builds.

## Not done, not tested

- **No real audio**: no recording of a real CW band was run (none was
  available here); real AGC, QSB, fading, QRM, clicks, chirp, hand-sent
  timing across many signals and bad fists are untested. Nothing ran on a
  radio and nothing is wired into the firmware (no screen, no audio-feed
  hookup; the feed's 12 kHz consumer slot is the obvious place).
- **CPU time on the ARM not measured.** Rough count: about 100 flops a
  sample for 16 channels plus one 1024-point FFT every 85 ms, about
  2 Mflop/s; opening a channel replays 18,000 samples through it at once
  (a burst).
- SNR reads 3-4 dB low in a crowded band of strong keyed signals (their
  sidebands lift the floor estimate); within 2 dB for one station.
- Speed reads within about 10% (slightly low with the Rust test keyer,
  slightly high before correction with the C one); it depends on the
  sender's keying shape.
- A weak signal very close to a much stronger one (under about 35 Hz, or
  under 50 Hz at more than ~10 dB difference) was not tested; the peak
  search may not find it.
- Spotting needs two copies of the call in context: a station sending
  its call once per over (e.g. in a contest exchange "TU W1ABC") is
  spotted only on its next over. No a-priori call list, no "busted call"
  correction against known calls, no contest-exchange parsing, no
  CQ/QRZ/DX flag in the spot.
- Signals outside 300..2700 Hz are not searched. Only 12 kHz input.
- Callsign check is a shape rule: odd but valid calls (e.g. special event
  calls with 2 digits like 3D2AG fit; calls with 5+ letter suffix or a
  4-character prefix do not) may be missed, and a non-call word of call
  shape standing after DE would be spotted.
