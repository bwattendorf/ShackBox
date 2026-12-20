# cloud/tone-sq: CTCSS and DCS tone squelch

Built by a cloud session on 2026-12-20 with no radio. PC-tested only, on
synthetic audio; nothing here has run on a radio or heard a real
transmitter. The encoders only make samples: nothing keys. Not merged
into master; Bruce's local session reviews and merges.

Tone squelch is one of the missing voice settings in the "Settings pass
for every mode" item (CLAUDE.md: "CTCSS/DCS tones, repeater
offset/duplex, squelch"). This branch is the library part.

## What was built

- `crates/tonesq` (no_std, no allocation, f32 inside, `libm` only):
  - `tables`: the 50 CTCSS tones (67.0-254.1 Hz) and the 104 DCS codes
    (023-754), sources in docs/PROVENANCE.md.
  - `filter`: biquads; the front end (4th-order 300 Hz low-pass, then
    decimation to about 2 kHz) for any input rate from 8 to 96 kHz.
  - `ctcss::Ctcss`: one reference oscillator per tone, 40 ms coherent
    blocks, 160 ms window. Opens when the strongest tone holds at least
    half the band's energy (45-280 Hz), its frequency measured from the
    phase turn between every pair of neighbouring blocks is within
    1.4 Hz and its window mean within 1.0 Hz (closest tones are 2.3 Hz
    apart, so a neighbour is always refused), and this holds at two
    block ends in a row with the measured frequency moving less than
    0.5 Hz (a gliding voice pitch moves). Holds while the tone keeps 10 %
    of the energy and stays within 1.5 Hz; hang (default 250 ms,
    settable); closes at once on a reverse burst (180-degree phase turn)
    and keeps that tone shut for 300 ms. `Params` exposes the
    thresholds, including an optional level floor (`min_amplitude`).
  - `golay`: Golay (23,12), generator 0xC75, data in bits 0-11, check
    bits 12-22, syndrome table of all 2048 error patterns up to 3 bits
    (8 KB, built at compile time).
  - `dcs::Dcs`: slicer half-way between the averages above and below it
    (follows discriminator DC), bit clock pulled to level changes,
    integrate-and-dump bits at 134.4 bit/s, every 23-bit window put right
    to the nearest codeword. Opens after 23 consistent windows (each the
    last one turned by a bit) needing at most two corrections each
    (random bits make runs needing three); holds on any consistent
    window (three wrong bits in any 23 are put right). Target mode (any
    9-bit code, either polarity) or search mode (standard codes, normal
    polarity first; `aliases()` lists the codes that share a stream, e.g.
    023 = 047 inverted). Hang (default 250 ms) or the 134.4 Hz turn-off
    code (Goertzel, two 45 ms blocks) closes it.
  - `encode::CtcssTx` (phase-continuous tone, `reverse()` for the reverse
    burst) and `encode::DcsTx` (NRZ, 300 Hz low-pass, exact 134.4 bit/s
    timing, `turn_off()` square wave).
- `crates/shackbox-ffi`: `src/tonesq_if.rs`, `include/shackbox_tonesq.h`
  (`sbx_tonesq_*`: lists, CTCSS and DCS detectors, encoders; integers and
  pointers only; both files in the `abi_guard` lists), `c/test_tonesq.c`
  in the C Makefile.

## Tests that ran (all pass)

Run in WSL on the laptop with `-j1` (the laptop was short of memory, so
the release profile was run with LTO and debug info turned off by
environment overrides; same code, same opt-level):
`cargo test -p tonesq --release -j1`: 27 passed, 0 failed (3 unit, 12
CTCSS, 12 DCS). `cargo clippy -p tonesq --all-targets -j1 -- -D warnings`:
clean. `cargo fmt` applied.

CTCSS (8 kHz unless said; SNR = tone power / white noise over 0-4 kHz):

- Every one of the 50 tones at 8, 12, 16, 24 and 48 kHz, after 200 ms of
  noise: found, never another tone; slowest 190 ms.
- Neighbours: every tone sent exactly and 0.5 Hz off: only that tone
  ever shown. Tones half-way between neighbours (1.15 Hz or more from
  both) and 50/60/150/260/280 Hz: nothing.
- Noise only, 300 s at three levels, and silence: never opened.
- Tone in noise (40 tones each): 0 dB 40/40 within 250 ms; -6 dB 39/40
  (40/40 within 1 s); -10 dB 20/40 (40/40 within 1 s); -12 dB 12/40
  (35/40); -14 dB 5/40 (20/40); -16 dB none. Never a wrong tone.
- Speech-like audio without a tone (gliding, wavering pitch 85-230 Hz,
  all harmonics, two formants, pauses and noise bursts), 120 s each:
  - high-passed at 300 Hz (6th order) as a transmitter does: open 0 % of
    the time at 8 kHz, 1.8 % at 24 kHz (212 of 12000 x 10 ms);
  - unfiltered (worse than any transmitter): 3.5 % at 8 kHz, 2.3 % at
    24 kHz;
  - with the level floor (`min_amplitude` 0.03 against tones of about
    0.05): 0 at both rates.
  A steady pitch sitting on a tone frequency is, in the audio, a tone;
  with a known feed scale the level floor is the fix (see below).
- Tone with speech 15 dB louder (filtered at 300 Hz): opens within
  110 ms, never drops, with and without the level floor. Unfiltered
  speech 10 dB louder: open 96 % of the time, never a wrong tone.
- Hang: a 150 ms gap is bridged; a 600 ms gap closes (390 ms after the
  tone stopped: hang 250 ms plus the window) and reopens; hang 0 does
  not bridge 150 ms. Reverse burst: closed 30 ms after the turn (67.0,
  151.4, 254.1 Hz), no reopening during the burst.
- Encoder: each tone's zero crossings within 1 Hz over a second at 8 and
  24 kHz, detected, and its reverse burst closes the detector.

DCS (8 kHz unless said):

- Published equivalences reproduced: 023 = 047 inverted, also 375 and
  707; 413 = 054 inverted. All 104 codes carry the 100 marker and are
  codewords. Golay: every 1-, 2- and 3-bit error pattern (2047) on all
  208 code streams corrected exactly; minimum distance 7; the syndrome
  table covers all 2048 syndromes once.
- All 104 codes x 2 polarities at 8 and 24 kHz from the encoder: open in
  target mode and in search mode (to a code of the same stream, always a
  standard one); slowest open 330 ms after the stream starts; never
  dropped.
- Polarity: asked for normal, an inverted transmission does not open
  (every code tested whose inverted stream is not a turn of its normal
  one). A non-standard code (017) works as a target. 047 inverted is
  read as 023 normal when searching and opens as 047 inverted when
  targeted.
- Bit errors: one wrong bit in every word opens and holds; three wrong
  bits in every 23 (the most Golay can put right) hold once open.
- Noise at three levels (300 s) plus 600 s of random NRZ bits at the
  right rate: never opened. (900 s is short: the false-open rate is not
  measured below about one per 15 minutes.)
- SNR sweep with a DC offset of 2-3 times the code level (12 codes
  each): 10, 0, -6 dB: 12/12 open, held 100 %; -10: 98 %; -12: 95 %;
  -14: 11/12, 88 %. Never a wrong code.
- Turn-off code: closed 70-120 ms into it, stays closed. Without it:
  closed 280 ms after the stream stopped (hang).

C interface: `cargo clippy -p shackbox-ffi --lib -j1 -- -D warnings`:
clean (so `tonesq_if.rs` compiles). **Not run**: the C host
test (`make -C crates/shackbox-ffi/c test`, needs the full LTO
staticlib, too heavy for the laptop today), the `abi_guard` test, the
ARM build (`--target armv7a-none-eabihf`), and the full workspace test.
The merge step should run them.

## What the firmware must do (laptop work)

- Feed: the detectors need the sub-audible band. The speaker audio
  (`scope_audio_sample`) may be high-passed or de-emphasised: check on
  the radio whether CTCSS survives in it; if not, feed the FM
  discriminator (24 kHz, 5 units a Hz) through the audio fan-out. The
  rate is a parameter (8-96 kHz).
- DCS polarity depends on the discriminator's sign: find it on the
  radio (a known DCS 023 transmission should read 023 normal) and
  negate the samples if needed.
- With the discriminator's known scale, set `min_amplitude` for CTCSS
  (for example half of a 300 Hz deviation tone) to stop weak voice
  residue from opening.
- Settings (settings pass, voice): per channel/memory TONE OFF / TONE
  (encode only) / TSQL (encode + decode) / DTCS, tone frequency, DCS code
  and polarity (separate TX/RX polarity like stock's DTCS "N/R"), and
  the CHIRP CSV columns (rToneFreq, cToneFreq, DtcsCode, DtcsPolarity)
  mapped in import/export.
- Squelch gate: audio muted unless the noise squelch is open AND the
  wanted tone/code is detected; `sbx_tonesq_*_reset()` on every retune.
- Transmit: the encoders give samples at the requested rate; the
  transmit path (FM modulator input, Open705's 24 kHz frequency path)
  must add them at the right deviation (about 500-750 Hz for CTCSS,
  similar for DCS), inside tx_guard (switch, power cap, SWR trip,
  watchdog). Send a reverse burst / turn-off code of 180 ms before
  unkeying if wanted. Bench check deviation and spectrum first.
- Scanner and the satellite uplink plan (SAT_UPLINK.md: CTCSS encoder)
  can use the same calls.

## What is not done

- Nothing tested on a radio, on recordings or against a real CTCSS/DCS
  encoder; the speech model is synthetic.
- Reverse burst and the DCS turn-off code are from second-hand public
  descriptions (TIA-603 and the original DCS documents were not read):
  check against a real radio.
- CTCSS 150.0 Hz and other non-standard tones are not offered; no
  "tone scan" (finding an unknown tone) beyond reading `tone()` while
  no tone is set (the detector reports the strongest standard tone).
- Split tone (different RX/TX tones) is the firmware's job; the
  library has one encoder and one detector of each kind.
- CPU and RAM not measured on the ARM: CTCSS runs 50 complex
  multiply-adds per decimated sample (about 2 kHz) plus 2 biquads at the
  input rate; DCS 2 biquads plus a table look-up a bit. State about
  3 KB (CTCSS) and 0.2 KB (DCS) plus the 8 KB Golay table.
