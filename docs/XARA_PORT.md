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
symbols of the XARA crates, `xara_if` and `xara_heap`), as first ported:
11.6 kB, of which 6.7 kB is `.bss` and 4.9 kB `.data`, in 20 symbols. The
biggest were the session slot with its resampler state (4.2 kB) and the
cells of the sine tables (6.1 kB); the sine tables are gone since
(2026-12-18), the rest was not re-measured.

**Heap.** `tests/xara_cost.rs` counts every allocation, plus what the
radio's arena would add per block, while two modems carry 4000 bytes,
and charges each block to the station whose call made it (tables made
once and shared go to the station that made them first, the caller A).
The radio runs one station. High-water marks per station, 64-bit PC
sizes (the radio's 32-bit pointers make them somewhat less), measured
on 2026-12-18 with the same test before (branch `xara-port`) and after
the cuts below (branch `xara-diet`):

| Mode | Before, A / B | After, A / B | Ceiling the test asserts |
|---|---|---|---|
| HF 500 | 22.2 / 15.3 MB | 7.8 / 7.6 MB | 9 MiB |
| HF 2300 | 15.6 / 11.0 MB | 5.7 / 6.2 MB | 7 MiB |
| HF 2750 | 15.6 / 10.8 MB | 5.7 / 6.2 MB | 7 MiB |
| FM narrow | 32.1 / 19.0 MB | 6.7 / 7.2 MB | 9 MiB |
| FM wide | 22.3 / 19.0 MB | 6.5 / 7.2 MB | 9 MiB |

(The two modems together, as the table here used to give: 25-36 MB on
HF and 41-51 MB on FM before.) The goal was under 2 MB at HF 2300/2750;
**it is not reached** (see "What is left" below).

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

### What was cut (branch `xara-diet`, 2026-12-18)

Every cut but two gives the same samples to the bit as XARA's code (each
has a test against XARA's code or a model of it, and the parity tests
and golden link transcripts pass unchanged), so no decode-equivalence
vectors were needed:

1. Phasors kept as one-byte indices into the distinct unit values
   (`phasor::Phasors`).
2. Record tables made per record when first used (`dat::LazyTables`);
   FM no longer builds both bandwidths.
3. Transmit sines computed per sample with XARA's expression
   (`dsp::sine_at`), no tables.
4. `dsp::Track` is a ring of exactly `2 * keep` (XARA's `Vec` could
   reach four times `keep`), holding the same items; reading outside it
   gives the default value instead of panicking.
5. Transmit audio made as it is sent (`stream`): HF FSK by symbol, PSK
   by block (each carrier's filtered symbols made in rising order, same
   sums in the same order), HF control frames and CW ID by symbol and
   unit, FM data by OFDM row (frames encoded when queued, rows made a
   frame at a time), FM control frames by symbol. The drive gain, 16-bit
   rounding and FM clip are done per sample as XARA did to the whole
   burst. HF OFDM (paid levels only, never sent) is still made whole.
6. Not bit-identical by construction, checked by the tests: the HF and FM
   baseband histories keep exactly their 24 s / 12 s instead of between
   that and twice it (`Track::exact`). A read less than that far back
   finds the same sample either way; across all the link tests the
   furthest read was 57 445 of the 72 000 samples kept.
7. Not bit-identical in one case: the FM receiver keeps differential
   spectra only for the bins its records use (29 of 128 for the free
   levels: the even bins 10..66). Kept bins are computed as before
   (test against an all-bin receiver). A record with other bins, asked
   for in the middle of a run, sees zeros in the rows made before it;
   only paid levels have other bins, and ShackBox never asks for them.

No sample buffer was moved to 12 kHz, `f32` or `i16`: the receivers work
at 3 kHz (HF) and 6 kHz (FM) complex already, and storing their history
in `f32` would change the samples (it would need the decode-equivalence
vectors the task describes). Transmit no longer stores samples at all.

### What is left

Profiled after the cuts (`xara_heap_profile`; station peaks in that run
HF 2300 5.8 / 6.1 MB, FM narrow 6.5 / 7.0 MB). Blocks under 16 kB are
sampled, so the items marked "sampled" are rough:

- HF, the biggest: the FSK search spectra (`hf::rx::fsk::FskEngine`, a
  row of `sps` `f64` every 4 samples over a whole frame, for each level
  expected, each row its own block; sampled, a few MB). The search sums
  pilot energies row by row in pilot order, so it could keep running
  sums per candidate instead of the rows, with the same additions in
  the same order.
- HF control-frame spectra (`hf::rx::ctrl::Stft`): 1.8 MB, rows of 2 864
  bytes of which two comb sums (1 840 bytes) could be worked out when
  read, with the same `f32` operations.
- The baseband history (`Track::exact`): 1.1 MB (HF 24 s at 3 kHz, FM
  12 s at 6 kHz, complex `f64`). In `f32` it would be half, but the
  samples would change: that needs the decode-equivalence vectors.
- HF control-frame codebooks (`hf::ctrl::Codebook`): 0.86 MB, a `Vec`
  per codeword; a flat table would be a fraction.
- HF FSK decoding work (`FskEngine::demap`): 0.7 MB while a frame is
  decoded.
- HF front end: 0.5 MB, two 8 192-sample tracks where the filters read
  33 and 273 samples back.
- FM, the biggest: the differential spectra, now 29 bins a row but still
  a ring of twice `SYM * MAX_SPF` rows, each its own block (sampled;
  about 3.6 MB by its sizes). Trimming the ring to exactly `keep` needs
  the same proof as the baseband history (the engines' start depends on
  how far back the ring reaches).
- FM decoding work (`OfdmEngine::cells`, while a frame is decoded;
  sampled) and the spectra (0.34 MB).

The C interface asks for `SBX_XARA_HEAP_MIN` = 10 MiB (was 64 MiB) and
refuses to start without it. The RZ/A1H's own on-chip RAM is 10 MB
(from memory of Renesas's data, not checked here), and the library's
other modes count their RAM in kB. **XARA still does not fit in the
radio's free on-chip RAM**: a station needs 6-8 MB. How the arena's
first-fit allocation fragments over a long session was not measured.

**CPU:** PC time per station (`tests/xara_cost.rs`, both directions and
the resamplers, i5-1035G4, release build), before and after the cuts,
measured back to back on 2026-12-18 with nothing else running (an
earlier run while other builds shared the machine gave HF 2300 25 ms and
FM narrow 114 ms):

| Mode | Before, per second of audio | After |
|---|---|---|
| HF 2300 | 23.2 ms | 21.2 ms |
| HF 2750 | 22.4 ms | 25.3 ms |
| HF 500 | 30.6 ms | 30.7 ms |
| FM narrow | 65.1 ms | 66.3 ms |
| FM wide | 64.1 ms | 73.7 ms |

The differences are within run-to-run noise (the same build has varied by
10-15 %): the cuts did not change the arithmetic, only where results are
kept.

**Scaling (rough).** The radio is a 400 MHz Cortex-A9 with double-precision
VFP. Against this PC's single core (up to 3.7 GHz, wide vector units), I
took a factor of about 30 for f64-heavy DSP, with a likely range of 20 to
50. On that factor:
- HF 2300 and 2750 would need about 0.7 s (0.45 to 1.2 s) per second of
  audio, close to the limit.
- HF 500 would need about 0.9 s.
- FM would need about 2 s.

So FM would not keep up in real time, and HF (all three widths) might
not. The figure is not measured on the radio. Time it there first, with
the fixed-point turbo kernel now built for ARM.

## What the firmware needs next

1. **Memory first.** A station still needs 6-8 MB (see above): bring it
   down further, or find that much RAM the firmware can lend, before any
   wiring. Lend it with `sbx_xara_heap()` from RAM nothing else uses.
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
