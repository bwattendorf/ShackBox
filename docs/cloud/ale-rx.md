# cloud/ale-rx: 2G ALE receive (MIL-STD-188-141 Appendix A)

Built by a cloud session on 2026-12-24 with no radio. Library, FFI, a C
host test and docs only; nothing in `firmware/`, `site/` or `CLAUDE.md`.
**Receive only: nothing here transmits or connects to anything.** PC-tested
only, on synthetic audio from a test transmitter; nothing has heard a real
ALE station. Not merged into master; Bruce's local session reviews and
merges.

## What ALE 2G is

Automatic Link Establishment, the HF calling and scanning system of
MIL-STD-188-141 Appendix A (the same waveform as the public Federal
Standard FED-STD-1045A). An 8-ary FSK signal: eight tones 750..2500 Hz,
250 Hz apart, each 8 ms (125 symbols a second, three bits a tone,
375 bit/s). An ALE word is 24 bits — a 3-bit preamble naming the word type
(TO, THIS-IS, THIS-WAS, FROM, DATA, THRU, COMMAND, REPEAT) and three 7-bit
characters. Each 12-bit half of the word is extended-Golay (24,12,8) coded,
the 48 coded bits are interleaved with one stuff bit into 49 bits, and the
49-bit word is sent three times for a bit-by-bit 2-of-3 majority vote. One
word is 49 tones = 392 ms. Stations call, answer and sound (identify
themselves for link-quality measurement) with runs of these words.

## What was built

`crates/ale` (no_std, no allocation, no dependencies but `libm`; `f32`
inside, never across the C interface):

- `golay`: the extended Golay (24,12,8) code. Systematic encode from the
  generator polynomial 0xC75; a syndrome decoder that corrects any three
  bit errors and detects four, built from the 24 single-bit syndromes (no
  large table). 48 bytes of state.
- `word`: the 24-bit word — the eight preamble word types and their codes,
  and the three 7-bit characters.
- `code`: a word to and from its 49 tribit tones — the two Golay halves,
  the interleave, the stuff bit, the three copies and the majority vote.
  The vote's "split count" (positions where the three copies disagree) is
  exposed as a cheap word-sync test.
- `demod`: 8-FSK audio to tribit tone values. A Goertzel at each of the
  eight frequencies over one symbol (every tone lands on an exact bin, as
  the rate is a multiple of 125); the symbol clock follows the most
  concentrated window. Rates 8000/12000/16000/24000 Hz.
- `frame`: the word stream to call addresses, soundings and a
  heard-stations list. Leading words (TO/TIS/TWAS/FROM/THRU/CMD) begin a
  section; DATA/REPEAT continue it (extended addresses); '@' fill is
  trimmed; a THIS-WAS/THIS-IS with no TO is flagged as a sounding.
- `rx::Receiver`: the whole chain. Word sync by the triple-redundancy vote
  — at the right word phase of a clean signal the three copies agree
  (0 splits), so Golay runs only near a real word boundary, and the
  lowest-split alignment in each neighbourhood is taken as the word. Heard
  list (16 stations), counts, last word, a 0..31 quality from the tone
  confidence and the Golay corrections.

`crates/shackbox-ffi`: `src/ale_if.rs` and `include/shackbox_ale.h`
(`sbx_ale_*`: a lent work area like NAVTEX so it costs no RAM while the
page is closed; `rx_init`/`push`/`flush`, the heard list, counts, the last
word and type names; integers and pointers only, both files in the
`abi_guard` test). `c/test_ale.c` in the C Makefile.

## Sizes (measured)

- Lent work area (the whole receiver state; no static `.bss`): **1695 bytes**
  (`sbx_ale_work_size()`), held only while the ALE page is open.
- `.text`, ARM `armv7a-none-eabihf` release, the `ale` crate plus the FFI
  glue in the linked static library: **≈ 7.3 KB** (the 14 `sbx_ale_*`
  entry points are 1364 bytes of it; Goertzel/Golay math inlines into
  callers, and `libm`'s `cosf`/`sinf`/`ln` are shared with other modes).

## Tests that ran (all pass)

- `cargo test -p ale`: 15 library tests + 6 integration tests, 0 failed.
  - `golay`: clean round-trip of all 4096 data words; every 1-, 2- and
    3-bit error corrected; every 4-bit error detected (never decodes to the
    sent word).
  - `code`: clean word→tones→word round-trip for every word type; a whole
    redundant copy wiped is out-voted and still decodes; heavy tone damage
    is rejected, never miscorrected to the sent word.
  - `demod`: clean tones read back at 8000/12000/16000/24000 Hz; bad rates
    refused.
  - `frame`: a simple call lists both stations; an extended address spans
    DATA words; a bare THIS-WAS is a sounding; '@' fill trimmed; repeat
    count and time update.
  - `rx` (`tests/rx.rs`, audio from the test transmitter in
    `tests/common`): a clean call decoded at every rate; an extended
    address reassembled; a sounding flagged; **pure noise (6 seeds) decodes
    nothing — 0 words, 0 stations**; the call survives moderate noise; a
    noise sweep (amplitude/noise 18:1 down to 1.1:1, 4 seeds each) — all 3
    words through down to about 1.8:1, no false station at any level.
- `cargo test -p shackbox-ffi --lib` (`ale_if`, `abi_guard`): a whole call
  decoded through the C ABI (heard W1A as TO and K0B); the work area
  refuses a second/small/null lend; every call is a no-op with no area
  lent; null arguments safe; `abi_guard` confirms no float crosses the C
  interface.
- `cargo clippy -p ale -p shackbox-ffi --all-targets`: no warnings.
- `cargo build --release -p shackbox-ffi --target armv7a-none-eabihf`:
  the whole library builds for the radio with `ale` linked.
- `make -C crates/shackbox-ffi/c test_ale` (host): a call made in C
  (independent Golay/interleave/triple-redundancy/Gray-tone encode, phase-
  continuous 12 kHz FSK) decoded through `sbx_ale_*`; heard W1A (TO) and
  K0B, 2 stations.

Not run to completion in this session (left for the laptop before merge):
the full `cargo test --workspace --release` (compiling ~100 crates with LTO
exceeded the time limit here). This branch adds only `crates/ale`, the FFI
module/header/dep, the `abi_guard` registration and the Makefile rule, and
touches no existing crate's code; the ARM release build of the whole
library (which depends on every crate) did complete.

## Not done / honest limits

- **Never heard a real ALE station.** All audio is from the crate's own
  test transmitter, so the receiver is unverified on real off-air signals
  (as with NAVTEX and SSTV here).
- The public sources read give the tones, symbol timing, word layout,
  Golay (24,12), the 48+1 = 49-bit word, the triple redundancy with 2-of-3
  voting, the 392 ms word and the tribit→frequency Gray order, but **not**
  the exact interleave permutation, the stuff-bit position or how the three
  copies share the tone stream. A defined ordering is used (encode and
  decode agree); these would need checking against the MIL-STD text or a
  real signal before interop is claimed.
- No link-quality (LQA) exchange parsing beyond a per-word quality figure;
  no AMD/DTM/DBM message or command parsing beyond raw characters; no AL-1+
  link-protection (encryption) — AL-0 only. No 3G/4G ALE.
- Not wired into the firmware (no page, no audio tap); no settings.

## Firmware wiring, when someone does it (not in this branch)

Share the 12 kHz receive-audio feed (the fan-out in `crates/audio`), lend
the ~1.7 KB work area while an ALE page is open, call `sbx_ale_rx_init` at
the dial rate, push the audio, and show `sbx_ale_heard_*` as a scrolling
"heard" list with the sounding flag and quality. Receive only; nothing
keys the radio.
