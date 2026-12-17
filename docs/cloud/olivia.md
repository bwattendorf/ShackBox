# cloud/olivia: Olivia MFSK

Cloud session, 2026-12-17. No radio; everything below ran on a PC.
Not merged: Bruce's local session reviews and merges after the freeze.

## What was built

- `crates/olivia` (`no_std`, no allocation, `libm` only):
  - `Mode`: tones 2..64 and bandwidth 125..2000 Hz. Supported are the
    pairs the receiver can take with 16 to 256 points a symbol at its
    reduced rate: 8/500, 16/500, 32/1000, 8/250, 4/250, 16/1000, 32/2000,
    64/2000, 64/500, 2/125 and the like. Refused: 128 and 256 tones, and
    very slow or very fast pairs (64/250, 32/125, 4/1000, 4/2000, ...).
  - `code`: 7-bit characters as 64-bit Walsh code words (128 words, any
    two 32 or 64 bits apart), scrambling with `0xE257E6D0291574EC`
    rotated 13 bits more per character, interleaving across the block,
    Gray coding to tones, a 64-point fast Hadamard transform and soft
    decoding.
  - `modulator`: queued text to audio at 8, 12, 16, 24 or 48 kHz (any
    rate giving whole samples a symbol). Each symbol is a tone burst two
    symbols long with a Hann envelope, overlapping its neighbours, with a
    random +-90 degree phase step. Pads the last block with NUL and sends
    NUL blocks while idle. LF goes out as CR LF. Audio only: keys nothing.
  - `rx`: 12 kHz audio in. Mixer, 128-tap low-pass and reduction to 2 kHz
    (4 kHz for 2000 Hz modes); a Hann-windowed, zero-padded FFT every
    quarter symbol (bins a quarter tone spacing apart); soft bits for 17
    frequency offsets (+-2 tone spacings in quarter steps); every quarter
    symbol and every offset tried as a block end. Search locks on a block
    clearly above noise that stays best for half a block; tracking then
    takes the best block within +-2 quarter symbols and +-1 quarter spacing
    of where the next should be (follows clock error and drift), and two
    misses go back to search. NUL, CR and other controls are not printed.
    RAM: 73.8 kB (52 kB of it soft bits) for the receiver, 400 bytes for
    the transmitter.
- C interface `sbx_olivia_*` (`crates/shackbox-ffi/src/olivia_if.rs`,
  `include/shackbox_olivia.h`), added to the `abi_guard` lists; the
  receiver is a static that starts all zero (.bss). Host C test
  `crates/shackbox-ffi/c/test_olivia.c` in the Makefile.
- Sources in `docs/PROVENANCE.md`: the published Olivia description
  ("The Draft Specification For The Olivia HF Transmission System",
  P. Jalocha SP9VRC). No fldigi, MultiPSK or other Olivia code was read.

## What is from the description and what is not

From the description: tone counts and bandwidths, spacing = symbol rate,
64-symbol blocks of log2(tones) characters, Walsh-coded 7-bit characters,
the scrambling constant and its 13-bit rotation, the interleaving rule,
Gray coding, a shaping window two symbols long, random +-90 degree phase
steps.

Our own reading, **not checked against any other implementation**: the bit
numbering of the scrambling constant (bit n = `(seq >> n) & 1`), which
symbol bit is "bit 1" (the least significant), the Walsh row order and
sign, the tone positions (half a spacing in from each band edge), the
burst shape (Hann; the original's own window shape is not given there),
NUL as the idle character, and the receiver's whole design. If any of the
bit conventions differ from the original, real Olivia signals will not
decode and our signals will not decode elsewhere. **Compatibility with
real Olivia stations or programs is not shown**: every test is this
transmitter against this receiver.

## Tests that ran (all pass)

- `cargo test --workspace --release`: 601 passed, 0 failed, 21 ignored
  (the ignored ones are the existing real-audio surveys and slow tests of
  other crates). The olivia crate: 17 unit tests, 9 audio tests.
- `cargo clippy --workspace --all-targets`: no warnings.
- `make -C crates/shackbox-ffi/c test` with `OPEN705` set to an Open705
  clone: all host C tests pass, including the new `test_olivia` (8/500,
  16/500, 32/1000, 40 Hz off centre, through the C prototypes; offset
  within a quarter spacing).
- `cargo build -p shackbox-ffi --release --target armv7a-none-eabihf`:
  builds.

Unit tests: Gray code, Walsh distances (all 128 x 127 pairs), the FHT
against the direct sum, the 13-bit scrambling step, every character in
every block position for 1..6 bits a symbol, interleaving of a single
character, 15 of 64 wrong hard bits corrected, the FFT against a direct
DFT, transmitter lengths, queue, idle and refusals, receiver refusals, and
the noise statistics the thresholds use (confidence on noise: mean 0.327,
standard deviation 0.044, for 2 to 64 tones).

Audio tests (`crates/olivia/tests/olivia.rs`; SNR is the signal's mean
power against white noise in 3000 Hz):

- Each symbol's strongest tone in clean transmit audio, found by a direct
  DFT independent of the receiver, is the tone the block code asks for
  (8/500, 32/1000, 4/250).
- Clean round trip (30 dB) for 10 modes: 8/500, 16/500, 32/1000, 8/250,
  4/250, 16/1000, 32/2000, 64/2000, 2/125, 64/500. Exact text, the right
  number of blocks, quality over 0.8.
- Frequency offset at 0 dB: 8/500 +90 and -80 Hz, 32/1000 +50 and -45 Hz,
  8/250 -55 Hz, 16/500 +37 Hz: exact text, offset reported to within one
  quarter spacing (the search step; a 40 Hz offset in 8/500 read as
  31.25 Hz in the C test). (A signal three spacings off still decoded with a
  few errors in a trial run, because a one-tone shift changes only some
  bits through the Gray code; that is outside the stated search range
  and its reported offset would be wrong.)
- Sample clock error -0.5, -0.2, +0.2, +0.5 % at 0 dB, 180 characters
  (8 to 30 blocks), 8/500, 32/1000, 4/250: exact text every time.
- Transmitter at 8, 12, 16, 24 and 48 kHz, resampled to 12 kHz: exact.
- Starting mid-transmission (cut at 37 %, 52 %, 21 %, at -4 dB): the rest
  of the text from the first whole block on, and nothing that was not
  sent.
- Two transmissions 3.3 s apart, the second 20 Hz higher, at -3 dB: both
  exact.
- Noise alone, 5 minutes each of 8/500, 32/1000, 8/250, 4/250, 2/125 and
  32/2000: 0 blocks, nothing printed. (With a lower acquire threshold,
  4/250 printed one junk block in 5 minutes; the threshold was raised.)
- Noise sweep, character error rate (mean of 2 runs of the 90-character
  text each; the test asserts under 2 % at -8 dB and above):

| Mode | -10 dB | -12 dB | -13 dB | -14 dB | -15 dB | -16 dB |
|---|---|---|---|---|---|---|
| 8/500 | 0 | 0 | 0.17 | 0.85 | 1.0 | 1.0 |
| 16/500 | 0 | 0 | 0 | 0 | 0.21 | 1.0 |
| 32/1000 | 0 | 0 | 0.006 | 0.24 | 1.0 | 1.0 |
| 8/250 | 0 | 0 | 0 | 0 | 0.03 | 0.39 |
| 4/250 | 0 | 0 | 0.07 | 0.49 | 0.96 | 1.0 |

  -6 and -8 dB were 0 for every mode. The fall from no errors to nothing
  is steep because a block is printed only when it scores clearly above
  noise; below that it prints nothing rather than junk.

## Not done, not tested

- No radio, no real recordings (none with a clear licence was found), no
  other Olivia program, nothing on air. Not checked: deviation, spectrum
  on a real transmitter, timing on the ARM (the search tries 17 offsets x
  log2(tones) Hadamard transforms every quarter symbol; on the PC the
  receiver runs far faster than real time, the Cortex-A9 is unmeasured).
- Not built: 128 and 256 tones and the slowest pairs; the start/stop
  tones some programs send around a transmission; Contestia and other
  Olivia variants; frequency drift during a block (only between blocks,
  and only tested indirectly through clock error); two signals at once
  (the search locks on the strongest block); input rates other than
  12 kHz on receive (the firmware converts to 12 kHz like the other
  decoders); a screen, settings or any firmware wiring (not this branch's
  job: firmware/ was not touched).
- The transmit side needs the SSB audio transmit path, which does not
  exist yet, and must go through the transmit switch, power cap and
  watchdog when wired in.
