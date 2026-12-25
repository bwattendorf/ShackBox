# cloud/time-signal — a WWV/WWVH 100 Hz time-code decoder

Branch `cloud/time-signal`, from `b3-int`. Library only (`crates/wwv` and
its FFI glue in `crates/shackbox-ffi`, the C header and the C test).
`no_std`, no allocation, no floats across the C boundary, no network code,
nothing keys a radio — **receive only**. So the radio's clock can be set or
checked with no GPS and no internet.

## What it decodes

WWV (Fort Collins) and WWVH (Hawaii) carry a UTC time code on a 100 Hz
subcarrier of their AM signal: one bit a second, a 60-second BCD frame.
Locking to it gives the full UTC date and time, the two daylight-saving
flags, a leap-second warning and the UT1 − UTC correction.

Format source: **NIST Special Publication 432, _NIST Time and Frequency
Services_** (2002 edition), the WWV/WWVH time-code section and its
second-by-second table (Table 3.13), and NIST SP 250-67 — US Government
publications, public domain. Read 2026-12-24; recorded in
`docs/PROVENANCE.md`. No other decoder's code was read.

The frame (modified IRIG-H, 1-2-4-8 BCD least-significant first):

- each second opens with a 30 ms hole, then a 100 Hz burst of **170 ms**
  (binary 0), **470 ms** (binary 1) or **770 ms** (a position marker);
- the first second of the minute has **no burst** (the reference hole), so
  the unique **marker-then-hole** pair (P0 at second 59, hole at second 0)
  marks the top of the minute;
- position markers P1–P5, P0 at seconds 9, 19, 29, 39, 49, 59;
- year units 4–7, tens 51–54; minute units 10–13, tens 15–17; hour units
  20–23, tens 25–26; day-of-year units 30–33, tens 35–38, hundreds 40–41;
  DST flags at 2 and 55; leap-second warning at 3; UT1 sign at 50, magnitude
  56–58.

## Built

- `crates/wwv/src/code.rs`: the frame layout and the BCD decode (pure
  logic). `decode_frame` hard-gates on structure before it trusts anything —
  the reference hole, at least five of six markers, and every BCD field made
  of clean 0/1 symbols and in range (minute 0–59, hour 0–23, day-of-year
  1–366) — so a returned time is trustworthy; `confidence` (0–100) grades the
  rest (the hole, the six markers, the fifteen reserved zeros). Day of year is
  turned into month/day with the Gregorian leap rule.
- `crates/wwv/src/tone.rs`: the 100 Hz subcarrier power from AM audio, a
  one-cycle (10 ms) Goertzel. A short window has coarse frequency resolution,
  so a nearby reference bin would catch the tone's own energy; the receiver
  tracks the **absolute** 100 Hz power instead (its burst-to-gap contrast is
  a thousandfold on a clean signal).
- `crates/wwv/src/rx.rs`: the streaming `Receiver` — an adaptive on/off
  follower, a one-second flywheel nudged by the bursts' leading edges, symbol
  classification by burst length, marker-then-hole frame sync, and
  `Decode { tc, since_ref_ms, agree }`. `agree` counts consecutive frames
  that stepped by exactly one minute (a caller waits for ≥ 2 before trusting
  a clock set, as WSPR requires a repeat). `since_ref_ms` is the time from
  the top of the minute to the decode (~59 s), so a caller can recover the
  on-time instant.
- `crates/shackbox-ffi/src/wwv_if.rs` + `include/shackbox_wwv.h`
  (`sbx_wwv_*`): start/stop, push AM audio (8000/12000/16000/24000/48000 Hz),
  a status word (signal / locked / synced) and `sbx_wwv_take` for each frame
  as a `struct sbx_wwv_time`. Integers and pointers only (the `abi_guard`
  test covers `wwv_if.rs`). A small static, no lent work area.

## Tested (on a PC, synthetic audio only)

- `cargo test -p wwv`: 10 `code` unit tests (the SP 432 worked example
  2001/day 173/21:10, flags, calendar, and every rejection — missing hole,
  out-of-range field, noise in a data bit, four markers) and 6 full-chain
  tests on synthetic 100 Hz AM audio from an independent encoder:
  - decodes time, date and flags from a clean signal at 8/12/16/24 kHz;
  - consecutive frames agree and step by one minute;
  - **noise alone never decodes** (six seeds, several minutes each) and a
    steady carrier with no code decodes nothing;
  - an **SNR sweep**: with noise σ = 300, the chain decoded 6/6 trials down
    to a subcarrier amplitude of 400 (≈ +2.5 dB in the 100 Hz bin over one
    cycle) and 0/6 at 200 and below, and **never returned a wrong date** at
    any level (a wrong time is worse than no time).
- `cargo test -p shackbox-ffi`: the FFI tests (`wwv_if`) and `abi_guard`.
- `make -C crates/shackbox-ffi/c test_wwv && ./test_wwv`: the C interface
  driven as the firmware would, audio built in C from the NIST layout, struct
  layout checked (`sizeof(struct sbx_wwv_time) == 24`); decoded
  `2026-doy359 20:09 UTC conf 100`.
- `cargo clippy -p wwv -p shackbox-ffi --all-targets`: clean.

## Size (armv7a-none-eabihf, release, opt-level "s")

Measured from the ARM staticlib (`llvm-size` on the `wwv` object,
`llvm-nm --print-size` on the `sbx_wwv_*` entry points, and `size_of` for the
static):

- **`.text` ≈ 5.0 KB**: the `wwv` crate object 3,923 B, the six `sbx_wwv_*`
  entry points ~616 B, and the monomorphised `Receiver`/`Tone` push ~516 B.
- **`.bss` ≈ 224 B**: one `Receiver` (192 B) plus the decode slot, held as a
  static in the FFI (no lent work area).
- **`.data` 0**.

## Not done

- **No real WWV/WWVH recording** was available, so the whole chain is
  verified only on synthetic audio; sensitivity, the right centre handling in
  SSB vs AM, and real-signal fading/propagation are unmeasured. The firmware
  should require `agree ≥ 2` before setting a clock.
- No firmware page or clock-set wiring (library + FFI only): the audio feed
  tap, a SET/CLOCK page showing the decoded time and confidence, and applying
  it to the RTC are the radio side, for the laptop.
- The 30 ms on-time offset is not used for sub-second accuracy; `since_ref_ms`
  is at the 10 ms block grid.
- Only the 100 Hz time code; the voice announcements, the 440/500/600 Hz
  standard tones and the 1000/1200 Hz seconds ticks are ignored.
