# cloud/p25-phase2 — receive-only P25 Phase 2 (TDMA) framing

Library only (`crates/p25p2`, `crates/shackbox-ffi`). No `firmware/`.
Receive only: nothing transmits, `tx_guard` is never touched. Encrypted
calls are flagged and their voice passed through marked encrypted, **never
decrypted**. The AMBE+2 half-rate vocoder is **out of scope** (patent /
licence): the crate stops at the 72-bit voice frames and hands them to a
sink. PC-tested only, on synthetic signals from our own encoder; never on a
radio or a real system (e.g. Rhode Island's RISCON).

## What was built

`crates/p25p2`, a `no_std`, allocation-free crate:

- `gf64` — GF(2^6) with primitive polynomial x^6+x+1, compile-time tables.
- `rs` — Reed-Solomon over GF(64): the base RS(63,35,29) (roots
  alpha^1..alpha^28, 28 parity, corrects 14 errors or `2e+f<=28`). Systematic
  LFSR encode; extended-Euclidean errors-and-erasures decode (key equation,
  Chien search, Forney). `encode_block`/`decode_block` wrap the shortened and
  punctured variants: ESS RS(44,16), SACCH RS(58,30) punctured 6, FACCH
  RS(54,26) punctured 9 — a punctured parity symbol is decoded as an erasure.
- `crc` — CRC-12 (x^12+x^11+x^7+x^4+x^2+x+1, zero preset, inverted result).
- `scramble` — the 44-bit PN44 LFSR data scrambler, its own inverse,
  per-superframe restart, seeded from WACN/system/colour.
- `fec` — the (8,4,4) DUID code and the ISCH (40,9) coset code with a
  nearest-codeword decoder (`Isch::Sync`/`Info`/`None`), and `IschInfo`
  (channel/location/FR/ultraframe).
- `burst` — the 180-dibit burst layout (ISCH halves split across the burst
  boundary; DUID symbols; FACCH sync span; voice/ESS/payload spans), the
  data scrambler applied per burst leaving ISCH/DUID/sync untouched, DUID and
  ISCH extraction, signalling hexbits -> RS -> CRC-12 PDU, and voice frame
  extraction.
- `mac` — MAC PDU opcodes (PTT, END_PTT, IDLE/ACTIVE/HANGTIME) and embedded
  messages (group/unit voice channel user, network status), extracting
  talkgroup, source unit, ALGID/KID (encryption) and the system identity.
- `voice` — `VoiceFrame` (72 bits, slot, encrypted) and a `VoiceSink` trait.
  No decoding.
- `follow` — the two-slot superframe tracker: restarts the scrambler each
  superframe, reads the unscrambled DUID, descrambles, decodes SACCH/FACCH to
  MAC, tracks per-slot call state, surfaces events (CallStart/Update/End,
  Encrypted, System) and forwards voice frames to the sink **only while a
  call is established by the CRC-protected signalling** (so noise produces no
  phantom audio).
- `demod` — H-DQPSK from the FM discriminator. Because H-DQPSK is pi/4-DQPSK,
  a frequency discriminator does the differential detection for free and the
  signal appears as four frequency levels (+/-750, +/-2250 Hz at 6000 baud),
  sliced like C4FM (4 samples/symbol on the 24 kHz feed, Gardner timing).
  `SyncSearch` correlates the S-ISCH patterns to find alignment.

`crates/shackbox-ffi`: `sbx_p25p2_*` (init, set_system, set_polarity, demod,
find_sync, superframe, event, voice, status) + `include/shackbox_p25p2.h`.
Integers and pointers only; the ABI guard passes.

## What was tested (counts, all passing)

Rust host tests, `cargo test -p p25p2` — 24 tests:

- `feccore` (7): GF field laws and alpha's full order 63; RS clean
  round-trip (200 cases), error correction to 14 errors (300 cases),
  errors+erasures to the `2e+f<=28` bound (400 cases), and failure reported
  (never a wrong codeword) past capacity; CRC self-check and single-bit
  detection; scrambler round-trip, restart and the all-zero-seed rule.
- `burst` (7): DUID round-trip + one-error correction; the ISCH model's true
  minimum distance is 13, info round-trip with up to 6 bit errors, sync vs
  info, cross-burst field assembly; SACCH and FACCH PDU round-trips clean and
  with injected symbol errors; scrambling reversible and leaving DUID alone;
  voice frame round-trip.
- `mac` (3): field extraction and the clear/encrypted decision.
- `follow` (3): end-to-end two-slot superframe (slots separated, MAC fields,
  encryption flag on the slot and on every forwarded frame, network status);
  noise yields no events and no voice; call-end stops voice in the next
  superframe.
- `demod` (4): clean recovery exact over 2024 dibits; under mild noise the
  dibit error rate stays under 2%; the sync search finds an S-ISCH with 3 bit
  errors; and the whole chain modulate -> demod -> follow recovers both
  calls, the encryption flag and 16 voice frames per slot with no RS/CRC
  failures.

C host test `crates/shackbox-ffi/c/test_p25p2.c`: a superframe from our own
encoder through the C API — two call starts, the encrypted call flagged with
algid 0x84 / kid 0x1007, the network-status/system event, 16 voice frames
per slot with slot 1's flagged encrypted, and clean FEC counters. Passes.

`cargo clippy -p p25p2 --all-targets -D warnings` is clean (no `allow`
attributes). The crate builds for `armv7a-none-eabihf`. The ABI guard
(no floats across the C boundary) passes.

## What was NOT done, and the honest edges

- **Modeled, not the real TIA values** (the sources explicitly do not
  reproduce TIA-102.BBAC-1 tables 5-1 and 5-4, so they are not public to us):
  - the exact S-ISCH / S-OEMI (FACCH) sync bit patterns;
  - the exact (40,9,16) ISCH coset generator and offset C0;
  - the exact (8,4,4) DUID generator matrix;
  - the exact MAC vPDU octet framing (field widths are the real P25 ones; the
    offsets are a self-consistent model).

  Each is a documented stand-in chosen so the whole chain is testable with
  our own encoder; the *logic* around them (nearest-codeword search within 6
  bits, slot tracking, RS/CRC, MAC dispatch and field extraction) is the real
  protocol. A build that has the standard substitutes the real values in
  `fec.rs`/`mac.rs` without changing any caller. The model ISCH (40,9) code
  has true minimum distance 13, so the real "accept the nearest codeword
  within 6 bit errors" rule decodes unambiguously.

- **No vocoder**: AMBE+2 half-rate is out of scope (patent/licence). Voice
  frames are handed over as raw 72-bit blocks only.

- **No decryption**, ever. Encrypted calls are flagged (ALGID != clear) and
  muted/passed-through marked encrypted.

- **H-CPM (inbound) is not decoded**. A follower listens to the outbound
  H-DQPSK; H-CPM is a partial-response CPM that needs a sequence detector.

- **Live streaming superframe acquisition** from a continuous sample stream
  (resolving the exact burst index from the ISCH location/ultraframe fields)
  needs the real ISCH tables and a radio, so it is left for the firmware/
  bench step; `sbx_p25p2_find_sync` is a helper toward it. The tested path
  feeds already-aligned superframes.

- **Nothing ran on a radio or against a real Phase 2 system or recording.**

## Sources

Listed in `docs/PROVENANCE.md` (the three `crates/p25p2` rows). Public
descriptions only: the Viavi/Aeroflex application note "Understanding and
Testing P25 Phase 2 TDMA" (physical layer) and documentation pages describing
TIA-102.BBAB/BBAC (gophertrunk.org/reference, radiofoundry.org/docs/spec).
**No P25 decoder source** (OP25, DSD, SDRTrunk, dsd-neo, GopherTrunk, mbelib,
trunk-recorder) was read or copied.
