# cloud/cw-matched: a matched-filter CW decoder

A second CW decoder in `crates/cw` (`cw::matched::MatchedDecoder`), built
alongside the existing adaptive Goertzel decoder (`cw::decoder::Decoder`),
to try the thing the handoff listed as "not tried: a true matched filter
with its own timing recovery". Written from signal-processing first
principles; no GPL or unknown-licence CW source was read (not fldigi, not
CWK/CWKey, not any decoder).

## What it does differently

The plain decoder takes a Goertzel magnitude every ~4 ms and then averages
that **power** over a third of a dot before thresholding. Averaging power
after the magnitude does not narrow the noise bandwidth the way integrating
the tone itself does, and widening that power window blurs the element edges
(dots lose their timing) — which is exactly why the earlier "longer
averaging window" experiments were rejected, and why the plain decoder falls
off a cliff below ~9 dB.

The matched decoder instead integrates the **complex baseband coherently
over one dot length** and takes the magnitude of that sum — a real matched
filter to a dot-length on-pulse:

1. Quadrature local oscillator mixes the audio to complex baseband, in ~2 ms
   blocks (finer than the plain decoder, for timing resolution).
2. A sliding **coherent** sum over the current dot estimate `W` → magnitude.
   Over `W` blocks a steady tone's complex sum grows like `W` while
   independent noise grows like `sqrt(W)`, so the envelope SNR improves by
   `sqrt(W)` (≈ 7-8 dB at 20 WPM in a 250 Hz input). The box is symmetric, so
   its triangular/trapezoidal response keeps the half-level crossings at the
   true element boundaries: a dot reads `W` wide, a dash `3W`, an element gap
   `W`, a character gap `3W` — the element parser's timing is preserved.
3. A short **incoherent** post-average (≈ a quarter of a dot, never a whole
   dot) steadies the Rayleigh spikes of the coherent magnitude so the squelch
   and threshold do not fire on a noise peak. It does not undo the coherent
   gain.
4. **Symbol-timing recovery**: the matched window `W`, the on/off threshold
   levels, and the dot/dash split are all driven by a decision-directed loop
   that tracks the sender's speed, so the matched filter and the element
   parser lock to the keying together. Coherent integration is capped at
   ~45 ms for tuning-error robustness.

The element parser (dot/dash clustering, character-gap median, word-gap rule,
dropout repair) is the same proven logic as the plain decoder, so hand-sent
timing behaviour carries over.

The squelch is the one genuinely harder part. Because the matched window
slides, a run of noise keeps its (correlated) envelope up for about a dot, so
duration alone cannot tell a noise bump from a real element. It is rejected
instead by **amplitude** — the tone estimate is only snapped up to a level
that stands well clear (>6×) of the noise floor, a real tone reaches many
times the floor and a noise bump only a few — plus an **open-hold** a bit
longer than a dot, since a real signal keeps elements coming while a lone
noise burst falls back. The result is silence on a dead band.

## Measurements (synthetic audio, exact pitch)

`cargo test -p cw --release --test matched -- --ignored --nocapture compare`
(20 WPM, message "CQ POTA DE W1BAW W1BAW K", 24 chars, 20 runs per point,
character error rate by edit distance; SNR in a 250 Hz band).

Full SNR sweep:

| noise rms | SNR (250 Hz) | matched CER | plain CER |
|----------:|-------------:|------------:|----------:|
| 1500      | 11.5 dB      | 1.0%        | 0.2%      |
| 2000      | 9.0 dB       | 2.9%        | 4.0%      |
| 2500      | 7.1 dB       | 4.0%        | 24.8%     |
| 3000      | 5.5 dB       | 5.6%        | 77.1%     |
| 3500      | 4.2 dB       | 8.5%        | 94.6%     |
| 4500      | 2.0 dB       | 32.5%       | 99.6%     |
| 6000      | -0.5 dB      | 79.2%       | 99.8%     |

At the four SNR points the task named (separate seeds):

| SNR   | matched CER | plain CER |
|------:|------------:|----------:|
| 11 dB | 0.6%        | 1.5%      |
| 9 dB  | 2.1%        | 3.8%      |
| 7 dB  | 4.0%        | 34.8%     |
| 5 dB  | 7.9%        | 88.1%     |

The matched decoder beats the plain one at every one of 5 / 7 / 9 / 11 dB,
and the margin is large exactly where the plain decoder was known to break
down (7 dB: 4.0% vs 34.8%; 5 dB: 7.9% vs 88.1%). In the full sweep the one
point where it is marginally behind is the cleanest, ~11.5 dB (1.0% vs 0.2%,
a difference of about one character), where the gap is the opening character
(below), and both decoders are essentially perfect.

Hand-sent timing (18 WPM, every mark and gap jittered up to ±20%, light
noise, 10 runs): matched 0 errors, plain 0 errors. The known weak spot of
the plain decoder (7 dB) is not regressed — it is improved sixfold.

QSB (a 0.3 Hz amplitude fade, peak tone 2200, noise 1500, by fade depth):

| fade depth | matched CER | plain CER |
|-----------:|------------:|----------:|
| 0.60       | 1.0%        | 1.9%      |
| 0.40       | 6.5%        | 54.2%     |
| 0.25       | 58.5%       | 98.8%     |

The coherent gain buys a lot of margin through a fade.

Dead band: on pure noise (no signal) at rms 20 / 300 / 1500 / 3000 / 8000,
over 300 s each, the matched decoder prints **0** characters at every level
(`noise_alone_prints_nothing`). On a present-but-too-weak signal (below
~4 dB) it keeps attempting copy — corrupted, but bounded to roughly the
message length, never a runaway stream
(`a_signal_too_weak_to_read_stays_bounded_not_a_flood`). This differs from
the plain decoder, which falls silent on a signal that weak.

Opening-character cost: because the squelch must wait out a dot-long noise
burst before it opens, well above the 20 WPM it starts from the first
character can be lost while it locks (at 30 and 40 WPM the opening "C" of the
test message is dropped; everything after it is exact). At 12 and 20 WPM the
message decodes exactly from the first character. This is the price of the
long matched window and is why the plain decoder, with its short window,
keeps the first character better.

Footprint: `MatchedDecoder` is 1256 bytes (two 128-block complex ring
buffers plus scalars), a plain struct with no heap allocation; it lives in
static RAM in the firmware ffi. Per-sample cost is a complex multiply (the
quadrature oscillator) versus the plain decoder's single Goertzel multiply,
plus an O(W) matched sum per block (W ≤ ~22); not measured on the ARM.

## Decision

The matched decoder **beats the plain decoder across 5 / 7 / 9 / 11 dB and
passes the hand-sent test**, so by the task's rule it qualifies to be the
default. It is shipped **behind a runtime flag**, with the plain Goertzel
decoder remaining the default, for three reasons, none of which the
synthetic benchmark can settle:

1. It is tested only on synthetic audio at the exact pitch. Real receiver
   audio (AGC, QSB, drift, and especially **mistuning** — the coherent
   integration loses gain once the tuning error approaches ~½ cycle over the
   window) is not tested. The coherent step is the source of both the win and
   this sensitivity.
2. It costs the opening character at higher speeds, which the plain decoder
   keeps.
3. Making it the firmware's actual default means wiring it into the firmware
   CW path, which this (cloud) branch must not touch, and should follow a
   real-radio A/B rather than a synthetic benchmark.

So: `cw::decoder::Decoder` stays the default everywhere it is used today; the
matched decoder is a fully public, tested, opt-in alternative. The ffi
exposes it through `sbx_cw_rx_use_matched(1)` (call before `sbx_cw_rx_start`;
0, the default, keeps Goertzel) in `include/shackbox_cw.h`. **Recommendation
for Bruce: A/B the two decoders on real radio CW audio (a quiet band, a weak
DX signal, a QSB signal, a mistuned signal); if the matched decoder holds up,
promote it to the default on the CW page — the synthetic evidence is strongly
in its favour below 9 dB.** A CW page toggle ("weak-signal decoder") and a
PSKReporter/skimmer hook are small follow-ups once that is decided.

## Tests

- `crates/cw/tests/matched.rs`: clean copy at several speeds, Farnsworth,
  hand-sent, 9 dB and 7 dB copy budgets, pitch-between-bins sensitivity, a
  dead-band silence test, a bounded-not-a-flood test, and the ignored
  `compare` / `cleanout` / `noisejunk` / `noisestats` diagnostics used for
  the numbers above.
- `crates/shackbox-ffi/src/cw_if.rs`: `matched_decoder_round_trip` through
  the C interface with the flag on; the existing Goertzel round-trip is kept
  and unchanged.
- The existing `crates/cw/tests/decode.rs` and `tests/levels.rs` (the plain
  decoder's tests) are untouched and still pass.

## Not done

- Real-radio audio of any kind (AGC, QSB, drift, mistuning). This is the main
  gap and the reason the default is unchanged.
- ARM timing/CPU-load measurement.
- A noncoherent-sub-window hybrid that would keep most of the gain while
  tolerating a larger tuning error (would help the real-radio mistuned case).
- The CW-page toggle and any decoder/PSKReporter wiring (firmware; out of
  scope here).

## Checks run

- `cargo test -p cw --release` and `--test matched`: pass.
- `cargo test -p shackbox-ffi --release cw_if::tests`: pass (incl. the new
  matched round-trip and the ABI guard).
- `cargo clippy -p cw -p shackbox-ffi --all-targets --release -- -D warnings`:
  clean (these are the only two crates changed).
- `cargo build -p cw --release --target armv7a-none-eabihf` and
  `-p shackbox-ffi`: both build for the firmware target.
- Full `cargo test --workspace --release`: completed green — 360 test-result
  summaries ok, 0 failed, 0 errors (incl. cw's lib/decode/levels/matched
  binaries and the shackbox-ffi cw_if tests with the new matched round-trip).
  The two tests the repo handoff lists as pre-existing failures (crates/ais
  `other_types_give_type_and_mmsi`, `update --test memory`) both passed in
  this environment; this branch does not touch them either way. (The build is
  ~90 crates with LTO and takes ~40 min, so it was run in the background.)
- The C-ABI test harness (`crates/shackbox-ffi/c/Makefile`) needs the release
  static library plus an Open705 clone and builds ~60 C programs; not run here
  (the same `sbx_cw_*` C entry points, including the new flag, are exercised
  by the Rust `cw_if` tests).
