# cloud/fst4w — an FST4W-style beacon modem

Branch `cloud/fst4w`. Library only (`crates/fst4w` and its FFI glue in
`crates/shackbox-ffi`). `no_std`, no allocation, no floats across the C
boundary, no network code, nothing keys a radio.

## What FST4W is

FST4W is the WSPR-like weak-signal **beacon** variant of the WSJT-X FST4
family, meant for 2200 m, 630 m and HF (where its very low keying rates buy
a lot of coding gain). From its published description — the WSJT-X "FST4
Quick Start" note (<https://wsjt.sourceforge.io/FST4_Quick_Start.pdf>) and
the WSJT-X User Guide, read 2026-12-22 — a transmission is:

- the **same 50-bit payload as WSPR**: callsign, 4-character grid, power in
  dBm;
- a **24-bit CRC** over the payload (polynomial `0x100065b`, init 0), giving
  74 information bits;
- a **(240, 74) LDPC** code to 240 coded bits;
- **160 channel symbols of 4-GFSK**: 120 carry the 240 coded bits (two
  Gray-coded bits each) and 40 are sync, in five eight-symbol words;
- four sub-modes by sequence length, with these published symbol lengths and
  tone spacings:

  | sub-mode | T/R (s) | symbol (s) | tone spacing (Hz) | bandwidth (Hz) |
  |---|---|---|---|---|
  | FST4W-120 | 120 | 0.683 | 1.46 | 5.9 |
  | FST4W-300 | 300 | 1.792 | 0.56 | 2.2 |
  | FST4W-900 | 900 | 5.547 | 0.180 | 0.72 |
  | FST4W-1800 | 1800 | 11.20 | 0.089 | 0.36 |

**No WSJT-X source was read.** The facts above are the published figures,
typed as data, no wording or table copied.

## What is faithful, and what is ShackBox's own

Faithful to the published description: the 50-bit WSPR payload (reused from
`crates/wspr`), the CRC-24 polynomial, the sub-mode timing and tone
spacings, the 4-GFSK waveform, and the 160 / 120 / 40 symbol framing.

**ShackBox's own, because WSJT-X's are fixed data in its GPL source
(`generator_fst4w.dat`), not rules that can be rebuilt from the published
description:**

- the **(240, 74) LDPC matrix** (`crates/fst4w/src/ldpc.rs`): an
  irregular-repeat-accumulate construction — an information part drawn by a
  documented seeded xorshift generator, a dual-diagonal accumulator for the
  parity — so the encoder is systematic and the codeword satisfies `H c = 0`
  by construction, decoded with a normalised min-sum belief-propagation
  decoder;
- the **five 8-symbol sync words** (`SYNC_WORDS` in `lib.rs`).

**Consequence: this is NOT bit-compatible with WSJT-X FST4W.** The encoder
and decoder here agree with each other; they will not decode a real WSJT-X
FST4W signal, nor will WSJT-X decode these. Making it interoperable would
need WSJT-X's exact LDPC matrix and sync, which are GPL data. This is the
"your own encoder for round-trip tests" the branch task asked for.

## The crate

`crates/fst4w`:

- `lib.rs` — the frame: `info_bits` (payload + CRC), `coded_bits`, `tones`
  (the 160 tone numbers), `tones_for`, `llr_from_amps`, `decode_amps`, the
  `Submode` table, `message_from_info` (CRC-checked). Re-exports
  `wspr::{Message, Packed}`.
- `crc.rs` — the CRC-24.
- `ldpc.rs` — the (240, 74) code and its min-sum decoder.
- `modulator.rs` — a 4-GFSK `AudioModulator` (phase-continuous, Gaussian
  frequency pulse) for a bench or a test, and `tone_q15` for Open705's
  transmit scale.
- `rx.rs` — the FST4W-120 receiver: 12 kHz audio for a slot in, decoded
  spots out. It mixes down by 1500 Hz, low-pass filters and decimates by 32
  to 375 Hz (a symbol is 256 samples), takes a 512-point FFT every quarter
  symbol, scores every start and frequency against the 40 sync symbols, and
  hands the 120 data symbols' tone energies to the CRC-checked LDPC decoder.
  The front end is the one `crates/wspr` uses (FST4W-120 keys at almost the
  same rate), so it reuses proven DSP.

### Hooking spots into the WSPR spot types ("who heard me")

The receiver emits **`wspr::rx::Spot`** — the exact type the WSPR receiver
produces. So anything that already consumes WSPR spots (a "who heard me"
feature, PSKReporter spotting, the heard-map) takes FST4W spots unchanged: a
spot carries the decoded `wspr::Message` (call, grid, dBm), the lowest tone's
audio frequency, the time offset and an SNR estimate in 2500 Hz. The FFI
`struct sbx_fst4w_spot` has the same fields as `struct sbx_wsprrx_spot`.

### FFI (`shackbox_fst4w.h`, `fst4w_if.rs`)

- `sbx_fst4w_tones(call, grid, dbm, out[160])` — the 160 tone numbers a
  transmit hook would key (nothing here keys a radio);
- `sbx_fst4w_start` / `sbx_fst4w_push` / `sbx_fst4w_seconds` /
  `sbx_fst4w_finish` / `sbx_fst4w_spot` — the 12 kHz receive path, mirroring
  `shackbox_wsprrx.h`.

## Built and tested (PC only)

`cargo test -p fst4w --release`: 17 unit tests + 3 AWGN + 5 full-audio-chain
(2 further sweeps are `#[ignore]`d), all passing. Specifically:

- CRC-24: empty, single bit, every-bit-flip, short bursts, a reference
  implementation.
- LDPC: the encoder makes valid codewords; every information bit is used;
  clean soft input decodes; it corrects ~6 hard bit errors ≥ 95 % of the
  time.
- Frame: 40 sync + 120 data; Gray round-trips; info-bits/CRC round-trip; a
  wrong CRC is rejected; clean tone amplitudes decode.
- **AWGN waterfall** (`tests/awgn.rs`, noncoherent 4-FSK, own LDPC): ~100 %
  decode down to **5 dB Es/N0**, 50 % near 4.3 dB, essentially 0 by 2 dB.
  Noise alone gave **0 false decodes** in 300 slots (the 24-bit CRC guards
  this).
- **Full 12 kHz chain** (`tests/rx.rs`): a clean slot decodes with the right
  call/grid/power, frequency within 1 Hz and time within 0.3 s; an
  off-frequency, late-start signal decodes; two signals in one slot both
  decode; a signal of peak 300 in Gaussian noise decodes up to noise σ ≈
  8000–9000, an estimated **≈ −27 dB SNR in 2500 Hz** (real FST4W-120's
  published threshold is −32.8 dB; this own LDPC is a few dB weaker, as
  expected); noise alone gives no spots.
- C test `crates/shackbox-ffi/c/test_fst4w.c`: builds 4-FSK audio from the
  tone numbers, decodes the slot back to the right message, and checks bad
  fields are refused and silence decodes nothing.

### RAM (armv7a-none-eabihf)

`crates/fst4w` and `shackbox-ffi` build for `armv7a-none-eabihf`. The
receiver is a static in the FFI: **919,288 bytes (≈ 898 KB)** of `.bss`
(the spectrogram dominates), comparable to WSPR's 911 KB receiver. The
transmit-only link drops it (the `test_tx_only_size` check still passes:
nothing the TX path references pulls the receiver in). In the firmware this
could later be folded into the receivers' shared work area (`rxmode_if`), as
WSPR's is.

## Checks run

- `cargo test -p fst4w --release` — pass (see above).
- `cargo clippy -p fst4w -p shackbox-ffi --all-targets -- -D warnings` —
  clean.
- `cargo build --release -p fst4w --target armv7a-none-eabihf` and the same
  for `shackbox-ffi` — build.
- `make -C crates/shackbox-ffi/c test_fst4w` — pass.
- `cargo test -p shackbox-ffi -p wspr --release` — pass (169 FFI tests,
  including the WSPR-spot path this reuses, and WSPR).
- `cargo test --workspace --release` — the workspace **compiles** cleanly
  (shackbox-ffi built with no error); the full test run did not finish
  inside this container's time budget, so it was not run to completion here.
  Only `crates/fst4w` (new) and `crates/shackbox-ffi` (one module, one
  dependency) changed, and both plus their dependency path pass.
- The full C suite (`make -C crates/shackbox-ffi/c test`) needs an Open705
  clone for `modes.h`; Open705 is not present in this container, so only
  `test_fst4w` (which needs no Open705) was built and run.

## Left / not done

- **Not bit-compatible with WSJT-X FST4W** (own LDPC and sync; see above).
  Never tried against a real FST4W signal or a WSJT-X decode — no recording
  was available.
- The **12 kHz receiver covers FST4W-120 only**. The encoder, CRC, LDPC and
  4-GFSK modulator cover all four sub-modes; the longer sub-modes' real-audio
  front end (different decimation) is not built.
- **Nothing is in the firmware and nothing ran on a radio.** No transmit
  hook is wired (the TX side only produces tone numbers through
  `tx_guard`-gated hooks later), the receiver is not folded into the shared
  work area, and no audio tap feeds it yet.
- Frequency drift across the slot and signals closer than a few hertz are not
  handled (as for the WSPR receiver).
- The SNR threshold is a few dB short of real FST4W because the own LDPC is
  simpler than WSJT-X's optimised matrix; this is honest coding gain, not the
  published figure.
