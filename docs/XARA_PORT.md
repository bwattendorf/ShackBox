# XARA in the ShackBox library

XARA is a VARA-compatible modem written in Rust by x0rro (MIT,
"Copyright (c) 2026 x0rro"). Its README says it was tested against VARA HF
4.9.0 and VARA FM 4.4.0. Bruce decided on 2026-12-18 to port it so the
radio can make VARA HF and FM connections. This document covers what was
ported, what was left out, how the port was checked against the original,
and what it costs on the radio.

**Source:** https://github.com/VA7DBI/fork-xara at commit
`09a9201381b00499ada9d9c816bd05bb8f175705` (2026-10-31, x0rro), XARA 0.1.3.

**Licences checked before porting:** the repository has one `LICENSE` (MIT,
x0rro), and every crate takes `license.workspace = true` with the workspace
set to `MIT`. XARA's lockfile has no GPL crate. The crates.io crates this
port adds, from `cargo metadata`: num-complex 0.4.6 and num-traits 0.2.19
(MIT OR Apache-2.0), miniz_oxide 0.8.9 (MIT OR Zlib OR Apache-2.0), adler2
2.0.1 (0BSD OR MIT OR Apache-2.0), and autocfg 1.5.2 (Apache-2.0 OR MIT,
used at build time only). All are used under MIT.

## What is where

| Crate | From | What it is |
|---|---|---|
| `crates/xara-phy` | XARA `crates/xara-phy` | The modem: HF (500, 2300 and 2750 Hz) and FM (narrow and wide) modulators and receivers, the turbo code, the control codes, and frame layouts. |
| `crates/xara-arq` | XARA `crates/xara-arq`, plus the ARQ part of the `xara` program's `station/` | The HF and FM ARQ sessions (no I/O), adaptation, B2F snooping, text compression, AX.25/KISS frame packing, and `station`, which joins the receiver, session and transmit scheduler on one 48 kHz sample clock. |
| `crates/xara-testkit` | XARA `crates/xara-testkit` | Test helpers only (`publish = false`); `net.rs` is dropped. It also holds the phy and arq tests' shared `common` helpers (`phy_common`, `arq_common`), moved from their `tests/common`. |
| `crates/shackbox-ffi/src/xara_if.rs`, `include/shackbox_xara.h` | new | The C interface (`sbx_xara_*`). |
| `crates/shackbox-ffi/src/xara_heap.rs` | new | The heap XARA allocates from on the radio. |

Each ported crate has XARA's `LICENSE`, and its `lib.rs` header names the
source and commit.

## Left out, and why

- **Paid (registered) speeds.** These are not ported and must never be
  enabled. XARA's `registered` cargo feature and its `HostSettings.registered`
  setting are gone. The HF session never goes above level 4 and the FM
  session never above data level 2 (VARA's free limits, XARA's
  `UNREGISTERED_MAX_LEVEL` and `UNREGISTERED_TOP`, now `MAX_LEVEL` in each
  crate). The port never sets the registered bit in its own headers and
  never starts compression, which XARA only does on registered links. It
  still reads the peer's registered bit and the compression the peer
  chooses, because those are part of the protocol, and expands compressed
  frames it receives.
  **Interop risk:** XARA's answering session took the caller's registered
  flag and could then go above level 4. The port does not. A registered VARA
  station calling the radio is held to the free levels, and how VARA reacts
  to that has not been tested.
- **xara-host** (TCP command and data ports, KISS server, ALSA/rigctl), **xara-ui**
  (web UI), the `xara` program, and its `dist/` and `scripts/`: the firmware
  is the host. The station glue was kept only for ARQ sessions. Unproto,
  KISS, CQ, digipeating, tune, busy detection and trace are not wired into
  the station.
- **Threads.** XARA decoded the turbo code and searched blind states on
  several threads. The port runs the same work in sequence, in the same
  order and with the same results.

## How the port differs from XARA's code (not its results)

- `#![no_std]` with `alloc`. A small prelude stands in for std's.
  `std::sync` is replaced by spin-based `OnceLock`, `LazyLock` and `Mutex`
  (`xara_phy::sync`). Float functions come from `libm` through the `fx`
  traits (`fsin`, `fsqrt`, `fpowi`, ...). `fpowi` multiplies in compiler-rt's
  order so the bits match std's `powi`.
- rustfft is replaced by `xara_phy::fft`, a radix-2 FFT with a DFT for other
  sizes, behind the same calls. Its tests check it against a direct DFT.
  num-complex is kept, with its `libm` feature and no `std`.
  miniz_oxide is used in `no_std` mode (`with-alloc`).
- `HashMap` became `BTreeMap` (`textcomp`).
- The turbo engine's two-thread kernel was rewritten as safe single-threaded
  code with the same arithmetic.
- No panics in non-test code. XARA's `panic!`, `unwrap`, `expect` and
  `assert!` calls on internal invariants now return an empty result, a
  failed frame or `None`, or became `debug_assert!` (checked in test builds,
  compiled out of the firmware's release build). The only remaining
  `unwrap()` calls are in `const` items, which the compiler evaluates.
- Clippy findings are fixed in the code. No `allow` attributes. XARA's
  test helper modules carried `#![allow(dead_code)]`, and `turbo/simd.rs`
  had `allow(dead_code)` on the scalar kernel. The scalar kernel is now
  compiled only where it is used (tests, or a target without SIMD). The
  phy and arq vector helpers moved into `xara-testkit` (`phy_common`,
  `arq_common`), and the HF and FM link tests are now one test binary
  (`tests/link/{hf,fm,sim}.rs`), so their shared simulator is fully used.
- `build.rs` picks the fixed-point turbo kernel on ARM whatever the OS.
  XARA picked it on ARM Linux only, so the radio's `armv7a-none-eabihf`
  would have got the float kernel. Both kernels are tested on the PC.

## Checked against the original

All checks ran on the PC (x86-64), on 2026-12-18.

1. **XARA's own tests, before the paid speeds were removed.** XARA at the
   commit above, `cargo test -j 2 -p xara-phy -p xara-arq`: 187 passed,
   0 failed, 2 ignored (the two capture tests need recordings that are
   not public). The port with the same tests and vectors
   (`cargo test --release`): 195 passed, 0 failed, 2 ignored. Every one of
   XARA's 36 test binaries passed the same number of tests; the 8 extra
   are the port's own unit tests (FFT against a direct DFT, the
   spin-lock cells, the float traits). This version was not committed.
   The tests include XARA's bit-level vectors (level tables, codebooks,
   frames, scrambler and turbo vectors, ack decisions, timing) and its
   golden ARQ transcripts, which matched line for line.
2. **Modulator and receiver output, side by side.** A scratch program was
   built twice, once against XARA's `xara-phy` and once against the port.
   It ran 70 cases: every HF level at 500, 2300 and 2750 Hz and every FM
   data level, narrow and wide, with two random frames each. Each case
   was modulated, put through a noisy channel, and received again.
   - **Samples:** the same length in every case. 13.4 million of the
     28.0 million samples are bit-identical, and none differs by more
     than 7.8e-16 of full scale (one or two units in the last place).
     That is the difference between Rust's `libm` crate and the C
     library's `sin`/`cos`, which XARA got through `std`.
   - **Decoding:** every frame the receivers produced, in all 70 cases,
     was byte-identical between XARA and the port.

   Tolerance stated: modulator samples within 1e-15 of full scale;
   decoded data identical.
3. **After the paid speeds were removed** (the committed version):
   xara-phy 99 passed, 2 ignored; xara-arq 84 passed (XARA had 96 there).
   - **Left out** because they test the paid speeds or the compression
     that only registered links use:
     - `link.rs`: `clean_link_climbs_and_delivers`,
       `text_compression_delivers_and_saves_frames`,
       `text_and_files_survive_lossy_channels`,
       `files_compression_deflates_chunks`,
       `disconnect_waits_for_staged_files_data`
     - `fm_link.rs`: `compression_on_registered_links`
     - `session.rs`: `sender_follows_ack_codes`,
       `receiver_acks_and_takes_the_turn`,
       `compressed_frame_with_a_lost_frame_2_is_still_expanded`
     - all three of `fm_session.rs`
   - **Kept, with the `registered` setting removed:** the link tests now
     run unregistered callers. In `clean_links_both_ways` only the
     unregistered half remains (XARA also checked levels 11 and 13
     registered).
   - **Vectors:** `fm_vectors` skips the registered ack sequences, and its
     count guard went from 70 to the 49 steps that remain. `hf_timing`
     checks only the unregistered start caps.
   - **Golden transcripts:** these keep the cases where no station is
     registered, cut verbatim from XARA's own files (9 of 45 HF cases, 10
     of 43 FM cases), and still match exactly.
   - **Replaced:** XARA's `kiss.rs` `deframer_rules` test checked
     xara-host's command filtering, which is not ported. A KISS
     escape/unescape round-trip test takes its place.
4. **The C interface:** see `xara_if.rs` (Rust tests), `tests/xara_cost.rs`
   and `c/test_xara.c`. Two modems are joined by their 12 kHz audio (or
   the 24 kHz FM paths) with a little noise. They connect, carry 4000
   bytes on every mode, and carry bytes both ways on HF. The tests also
   check that calls and modes are refused when they are bad, that a call
   to nobody fails, that the resamplers pass 300-2900 Hz and stop
   10.5 kHz, and that FM keeps its deviation within range.

Never tested against VARA itself, over the air, or on the radio.

## Cost on the radio

**Static RAM** (the `armv7a-none-eabihf` release build of shackbox-ffi,
symbols of the XARA crates, `xara_if` and `xara_heap`): 11.6 kB, of which
6.7 kB is `.bss` and 4.9 kB `.data`, in 20 symbols. The biggest are the
session slot with its resampler state (4.2 kB) and the cells of the sine
tables (6.1 kB). The tables themselves are allocated when first used.

**Heap:** this is the problem. `tests/xara_cost.rs` counts every
allocation, plus what the radio's arena would add per block, while two
modems carry 4000 bytes. High-water marks:

| Mode | Heap high-water |
|---|---|
| HF 500 | 35.7 MB |
| HF 2300 | 25.6 MB |
| HF 2750 | 25.4 MB |
| FM narrow | 51.1 MB |
| FM wide | 41.4 MB |

These are 64-bit PC sizes, for the two modems of the test together. The
radio's 32-bit pointers make it somewhat less.

### Where the heap goes (profiled 2026-12-18)

`tests/xara_heap_profile.rs` (ignored by default; run it with
`--ignored --nocapture` and `XARA_PROFILE_MODE`) runs the same two-modem
link and tags every block with the station that made it, so each
station's own high-water mark is known; blocks are charged as the radio's
arena would charge them (8-byte header, 8-byte grain). Blocks of 16 kB
and up are listed by size and call stack exactly; smaller ones are
sampled (one in 61), so their figures are rough. Tables built once and
shared (phasors, record tables, sine tables, whitening) are charged to
the station that made them first, the caller A.

Per station, at its high-water mark (kB):

| | HF 500 A / B | HF 2300 A / B | HF 2750 A / B | FM narrow A / B | FM wide A / B |
|---|---|---|---|---|---|
| Peak | 22 169 / 15 251 | 16 970 / 11 084 | 17 404 / 11 100 | 31 840 / 18 833 | 31 840 / 18 833 |

What the peaks are made of, biggest first:

1. **Whole transmit bursts as 48 kHz `f64`.** The station renders a whole
   transmission (lead-in and both frames) into one `Vec<f64>` before the
   first sample goes out, and the vector grows by doubling while it is
   made, so the old and new buffers are both live for a moment. HF 2300/2750
   caller: 4 096 + 2 048 kB (`hf::fsk::modulate` via
   `Modulator::transmission`); HF 500: 6 368 + 3 186 + 3 184 kB (PSK, its
   `carrier_audio` per carrier plus the sum); FM: 3 591 kB
   (`ofdm::synth`). Control frames are 128 kB each.
2. **Receive histories kept twice over.** `dsp::Track` keeps `keep`
   items and only trims when it holds `2 * keep`, and its `Vec` grows by
   doubling, so a track can hold up to four times what it needs:
   - HF baseband (`hf::rx::receiver`, 24 s at 3 kHz complex `f64`,
     1 125 kB needed): 3 520 kB (B at HF 500: 3 520 + 5 840 kB in six
     engine tracks).
   - HF control-frame spectra (`hf::rx::ctrl::Stft`, 320 rows of 2 864
     bytes needed): 2 864 kB.
   - HF FSK search spectra (`hf::rx::fsk::FskEngine`, one row of `sps`
     `f64` every 4 samples over a whole frame, per expected level):
     about 3 400 kB in the receiving station.
   - HF front end (`hf::rx::frontend`, two 8 192-sample tracks where the
     filters need 33 and 273): 480 + 472 kB.
   - FM differential spectra (`fm::rx::ofdm::Stft::diff`, one 128-bin
     `Complex32` row every 4 samples, kept for the longest frame of any
     level, `MAX_SPF`, paid levels included): **14 736 rows of 1 kB,
     14 851 kB per station**, the biggest single item. FM baseband (12 s at
     6 kHz): 2 880 kB.
3. **Tables for every level, paid ones included.** `hf::tables` and
   `fm::code::tables` build all 17 records' interleavers and marker tables
   at start; a free session uses records 1-4 (HF) or the connect, short,
   start and data 1-2 records (FM). FM warms both narrow and wide: about
   7 600 kB of `u32` permutations and 930 kB of marker tables per FM
   station. HF 2300: about 1 400 kB.
4. **Phasors as `Complex64`.** Every scrambling phasor is one of 128 (HF)
   or 32 (FM) unit values, kept as 16 bytes: HF PSK 939 kB and OFDM 95 kB
   (`hf::phasors`), FM 411 kB for each key it has seen (up to 8 cached).
5. **Sine tables.** `dsp::sine` keeps a 2 049-entry `f64` table per tone
   number the transmitter has used: 600 kB to 1 100 kB.
6. **Control-frame codebooks.** `hf::ctrl::Codebook::new` (`gen_code`):
   about 750 kB, rebuilt whenever the session's keys change.
7. Smaller: the whitening sequence (150 000 bits as bytes, 146 kB per
   band family), the FM control-frame spectra (320 kB), FFT twiddles.

So most of the memory is not the modem's working set but buffers that
are bigger than needed or built ahead of time.

The C interface asks for `SBX_XARA_HEAP_MIN` = 64 MiB
and refuses to start without it. The RZ/A1H's own on-chip RAM is 10 MB
(from memory of Renesas's data, not checked here), and the library's
other modes count their RAM in kB. **As ported, XARA does not fit on the
radio unless the board has tens of MB of external RAM free.** Cutting it
down (sample buffers at 12 kHz or in f32 or i16, streamed transmit audio,
shorter receive history) is the next piece of work, and must keep the
parity tests passing.

**CPU:** PC time per station (`tests/xara_cost.rs`, both directions and
the resamplers, i5-1035G4, release build, measured while other builds
shared the machine):

| Mode | PC time per second of audio |
|---|---|
| HF 2300 | 25 ms |
| HF 2750 | 25 ms |
| HF 500 | 41 ms |
| FM narrow | 114 ms |
| FM wide | 168 ms |

**Scaling (rough).** The radio is a 400 MHz Cortex-A9 with double-precision
VFP. Against this PC's single core (up to 3.7 GHz, wide vector units), I
took a factor of about 30 for f64-heavy DSP, with a likely range of 20 to
50. On that factor:
- HF 2300 and 2750 would need about 0.75 s (0.5 to 1.2 s) per second of
  audio, close to the limit.
- HF 500 would need about 1.2 s.
- FM would need 3.4 to 5 s.

So HF 500 and FM would not keep up in real time, and HF 2300/2750 might
not. The figure is not measured on the radio. Time it there first, with
the fixed-point turbo kernel now built for ARM.

## What the firmware needs next

1. **Memory first.** Bring the heap down to what the radio can lend (see
   above) before any wiring. Lend it with `sbx_xara_heap()` from RAM
   nothing else uses.
2. **Timing on the radio:** run `sbx_xara_hf_process` on recorded audio
   and measure; check the 10 ms blocks keep up.
3. **Audio out bench checks** before any transmission (docs/TX_SAFETY.md):
   - HF transmit audio leaves at 12 kHz through the SSB audio path. Check
     its level and spectrum into a dummy load: peak about -6 dBFS in the
     C test, ALC, no splatter.
   - Check the PTT timing (`sbx_xara_ptt()`, the `SBX_XARA_EV_PTT_*`
     events) against the radio's keying delay.
   - The firmware keeps the keying decision (transmit switch, power cap,
     SWR trip, watchdog). XARA's transmit stays locked until these checks
     pass.
4. **FM path:** check the scaling assumed here on the radio. The
   discriminator gives 5 units per Hz, frequency out is Q15 of 4000 Hz,
   and full-scale modem audio is sent at 3000 Hz peak deviation
   (`sbx_xara_fm_deviation`). The deviation VARA FM stations expect is
   not known; check it against a VARA FM station receive-only first.
5. **Interop:** receive real VARA HF and FM transmissions (receive only)
   and decode them before calling anyone. Then connect to a VARA station
   or gateway, watching for the registered-caller case above.
6. **Winlink:** `crates/winlink` can use `sbx_xara_connect/send/read/event`
   as its byte link, the same as it would ARDOP. B2F runs unchanged over
   it.
