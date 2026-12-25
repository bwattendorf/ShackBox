# cloud/selcal — airband SELCAL tone decoder (SELCAL-16 and SELCAL-32)

Branch `cloud/selcal`, from `b3-int`. Library, FFI, C test and docs
only; no firmware, site or CLAUDE.md change. Receive only: nothing here
transmits, keys a radio or connects anywhere.

## What SELCAL is

SELCAL (SELective CALling) lets an aeronautical ground station alert one
aircraft's crew without the crew monitoring the channel continuously.
The station sends a short burst: two tone **pulses**, each of **two tones
sounded together**, about **1.0 s** per pulse with about **0.2 s** of
silence between them. The four tones name the aircraft's four-character
code, two characters per pulse (e.g. `AB-CD`). Only the aircraft whose
code matches is alerted.

Two tone sets:

- **SELCAL-16**: the original 16 tones, designations A–S (skipping I, N,
  O), 312.6 Hz to 1479.1 Hz.
- **SELCAL-32**: the SELCAL 32 expansion (applicable from 3 November
  2022), 16 more tones interleaved between the originals, designated T–Z
  and the digits 1–9, 329.2 Hz to 1557.8 Hz.

Source for the tone frequencies, designations, the two-pulse format and
the timing/frequency tolerances: **ICAO Annex 10 Volume III** (the
Aeronautical Telecommunications SELCAL provisions), and **Amendment 91**
to Annex 10 Volume III for the 32-tone expansion. Cross-checked against
the ICAO working paper on Amendment 91 and the public SELCAL explainer
and Wikipedia for the 16-tone values. See `docs/PROVENANCE.md`. **No
decoder's source code was read or copied** (the GPL decoders on the
off-limits list — fldigi, multimon-ng and the standalone SELCAL decoders
— were not read).

## Built

- `crates/selcal` (`no_std`, allocation-free, `libm` for `cosf`):
  - `tables.rs`: the 32 tone frequencies (held in centihertz, exact to
    the standard's one decimal place) and their designation characters in
    collating order; `Alphabet::{Tones16, Tones32}`.
  - `detect.rs`: a streaming `Decoder`:
    - a **Goertzel tone bank** (one per tone) evaluated over ~100 ms
      blocks (10 Hz resolution — enough to tell apart the closest 32-set
      tones, A 312.6 Hz and T 329.2 Hz, 16.6 Hz apart);
    - a per-block **two-tone classifier**: the block's energy must sit
      almost entirely on exactly two tone frequencies (concentration
      test), the two must be comparable in level (the standard sends them
      equal), and no third tone may be close behind them;
    - a **pulse / gap / pulse state machine** that needs a long steady
      two-tone pulse, a short gap and a second long steady two-tone pulse
      before it reports a code;
    - `set_target` for one alert code; each `Decode` carries `is_target`;
    - tunable `Params`, `Stats`, `reset`, `flush`.
- `crates/shackbox-ffi/src/selcal_if.rs` + `include/shackbox_selcal.h`
  (`sbx_selcal_*`): init (16 or 32, rate), set/clear target, push audio,
  take decoded codes from an 8-deep queue, counts, flush. Integers and
  pointers only (passes the `abi_guard` no-float-by-value test).

## Tested (host, PC only)

- `crates/selcal/tests/rx.rs` (15 tests, all pass):
  - **Round trips**: SELCAL-16 codes (ABCD, JKPS, AHMS, EFLM), SELCAL-32
    codes including adjacent tones (AT19, BXMS, YZ12), at 12 kHz and
    8 kHz; a 16-set code decodes the same on the 16- and 32-tone banks.
  - **Noise alone decodes nothing**: white noise at σ 500–12000 (tone
    amplitude 6000) over 6 s each.
  - **Speech-like audio decodes nothing**: 40 independent 6 s stretches
    of drifting formant tones with syllable-like amplitude plus noise →
    0 false codes.
  - **Silence decodes nothing.**
  - **SNR sweep** (code JKPS, 30 trials each, tone amplitude 6000):

    | noise σ (i16) | decoded |
    |---|---|
    | 0 | 30/30 |
    | 1000 | 30/30 |
    | 3000 | 30/30 |
    | 6000 | 0/30 |
    | 10000 | 0/30 |
    | 16000 | 0/30 |

    Reliable to roughly 0 dB wideband SNR; it stops decoding rather than
    producing wrong codes (no wrong code appeared at any σ). The cut-off
    is set by the energy-concentration test, which is also what keeps
    noise and speech out.
  - **Timing**: pulses at 0.8/1.0/1.2 s all decode; a 0.3 s pair is
    rejected; a 2 s gap is rejected.
  - **Target alert** fires only for the chosen code; **stats** count
    pulses, codes and target matches.
  - **flush** completes a code whose recording ends on the last tone.
  - Bad rates and params are refused.
- `crates/shackbox-ffi/src/selcal_if.rs` unit tests (4) and
  `crates/shackbox-ffi/c/test_selcal.c` (the C side the firmware would
  use): codes through the C interface, the target flag, lower-case target
  accepted, an out-of-alphabet target refused, queue overflow counting,
  null-safety, and the struct layout matching the header.
- `abi_guard` passes (no float across the C interface).

## Size (ARM, armv7a-none-eabihf, release, LTO off, measured)

The `selcal` + `sbx_selcal_*` symbols in the ffi staticlib:

- `.text` ≈ **3.14 KB** (21 functions)
- `.data` **604 bytes** — the one static `ST` (the decoder state,
  including the 32-tone Goertzel buffers), fixed, no heap
- `.bss` 0

So about **3.8 KB** of code and fixed state, plus shared `libm` `cosf`.

## Not done

- **Nothing tested on a radio, and nothing on a real off-air SELCAL
  recording** — only synthetic signals and the synthetic speech model.
  The concentration/timing thresholds in `Params::default` are what the
  host tests measured; they want checking against a real recording and on
  the radio's AM audio feed (12 kHz).
- **No firmware page or wiring** (library + FFI only, per the task): a
  DIGITAL/receive page that opens the AM feed, shows decoded codes and
  the alert, and a settings byte for the alert code and the 16/32 choice,
  are for the laptop. Airband is receive only; SELCAL is on the finish
  list of "never transmit" modes (like ACARS, NAVTEX, AIS) — it must
  never be given a transmit hook.
- **Legal note** (carry into the firmware page and docs, from the ACARS
  note): airband listening is allowed in the US; it is an offence in the
  UK (Wireless Telegraphy Act 2006 s.48) and Germany, and Japan forbids
  divulging or using what is heard.
- SELCAL-32 codes are officially written as a number rather than four
  letters in some operational material; this decoder reports the four
  **tone designation characters** (A–S, T–Z, 1–9) in collating order,
  which is what identifies the tones. A number ↔ designation mapping, if
  wanted, is a display choice for the page.
- No check that a decoded code is a *valid assignable* SELCAL code
  (distinct letters, the pair-ordering rule); the decoder reports exactly
  the tones it heard so an operator can see malformed or test bursts.
