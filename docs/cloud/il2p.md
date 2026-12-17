# cloud/il2p: FX.25 and IL2P

Cloud session, 2026-12-17. No radio; everything below ran on a PC.
Not merged: Bruce's local session reviews and merges after the freeze.
Nothing here keys a radio: the encoders only make bytes.

## What was built

- New crate `crates/fx25` (no_std, no allocation, no floats):
  - `rs`: Reed-Solomon over GF(256) (x^8+x^4+x^3+x^2+1), any number of
    check bytes up to 64, any first root, shortened codes; Berlekamp-Massey,
    Chien search, Forney. A block it cannot correct is left untouched and
    reported; a "corrected" block is re-checked before it is handed back.
    Shared with `il2p`.
  - `tag`: the eleven FX.25 codes (tags 0x01-0x0B) with their tag values
    rebuilt from the specification's Gold-code rule; tag matching with a
    bit-error threshold (default 8; the tags are at least 32 bits apart).
  - `tx`: an AX.25 frame (no FCS) into the 8 tag bytes and a codeblock
    (HDLC frame, 0x7E pad, check bytes), smallest code with 16, 32 or 64
    check bytes; `max_frame` gives the longest frame that always fits.
  - `rx::Receiver`: bits (after NRZI) to frames; a frame is given only if
    the RS decode works AND the HDLC frame inside has a good FCS.
    `rx::Combined`: a plain AX.25 receiver and the FX.25 receiver on the
    same bits, each frame given once (an FX.25 frame the plain receiver
    already got from the same block is dropped; a genuine retry is not).
- New crate `crates/il2p` (no_std, no allocation, no floats):
  - `header`: AX.25 to the 13-byte type 1 header and back for I, S and U
    frames (SABM, DISC, DM, UA, FRMR, UI, XID, TEST) and the nine PIDs with
    their own code; anything that would not come back exactly (digipeater
    path, SABME / modulo 128, unknown or layer-3 PID, lower-case or other
    non-SIXBIT callsigns, AX.25 v1 command bits, reserved SSID bits clear)
    goes as type 0, the frame carried whole.
  - `scramble`: the x^9+x^4+1 transmit and receive registers as drawn in
    the specification, restarted every block.
  - `hamming`: the (7,4) code of the optional trailing CRC.
  - `tx`: frame to packet (sync word, header + 2 parity, payload blocks of
    at most 239 bytes + 16 parity, larger first, optional CRC).
  - `rx::Receiver`: line bits to frames, sync word with up to 1 wrong bit
    (settable 0..3), upside-down packets found and righted, trailing CRC
    on or off. `rx::Levels` turns the AX.25 demodulator's NRZI-decoded
    bits back into line bits, so the existing AFSK demodulator serves IL2P
    as well.
- C interface: `shackbox_fx25.h` (`sbx_fx25_*`: encode, max frame, a
  combined plain/FX.25 receiver fed one bit at a time, frame copy, counts)
  and `shackbox_il2p.h` (`sbx_il2p_*`: encode, receiver fed line bits or
  NRZI bits, frame copy, counts). Both in the `abi_guard` lists. Static
  RAM on the ARM build: FX.25 1280 bytes, IL2P 2204 bytes.
- Sources (docs/PROVENANCE.md): the FX.25 specification, Stensat Group
  draft 0.01.06 (2006), and the IL2P specification draft v0.6 (KK4HEJ,
  2024). No other FX.25 or IL2P implementation's code was read (Dire Wolf
  is GPL and was not read; nor was any other TNC's source).

## What is verified against outside data

- **FX.25 tags**: the Gold-code rule in the code reproduces all 16 tag
  values printed in the specification (0x00-0x0F), and the specification's
  byte-order example for tag 0x01. Checked in a Rust test and again by an
  independent C version in `test_fx25.c`.
- **IL2P**: our encoder produces the specification's three example
  packets (an S frame, a UI frame, an I frame with 9 info bytes; trailing
  CRC included) byte for byte, and the receiver decodes them back. This
  confirms the header map, SIXBIT, PID and control translation, the
  scrambler registers and start states, the RS(15,13) header code and the
  16-parity payload code with first root 0, the block layout and the
  Hamming CRC. The specification's S-frame text says N(R) 5, P/F 1, but its
  bytes say N(R) 4, P/F 0; ours follows the bytes.

## Tests that ran (all pass)

`cargo test --workspace --release`: 626 passed, 0 failed, 21 ignored (the
ignored ones are the existing real-audio surveys). `cargo clippy
--workspace --all-targets`: no warnings. `make -C crates/shackbox-ffi/c
test` (with `OPEN705` pointing at a clone of Open705 develop): all 14 C
host tests pass, including the new `test_fx25` and `test_il2p`. `cargo
build -p shackbox-ffi --release --target armv7a-none-eabihf`: builds.

New tests: `fx25` 17 unit + 12 integration, `il2p` 11 unit + 11
integration, one C-interface test each in `shackbox-ffi`, two C host tests.

FX.25 (`crates/fx25/tests/fx25.rs`), real-shaped APRS UI frames:

- Every one of the 11 codes round-trips; a plain AX.25 (HDLC) receiver
  reads every one of them unchanged.
- Up to check/2 random bad bytes anywhere in the codeblock: corrected in
  every trial (20 per code), the count of corrected bytes exact.
- check/2 + 1 .. check bad bytes: 440 of 440 trials reported failed, no
  wrong frame.
- Random byte errors (2% to 19.5% per byte, 400 packets per code size):

  | Code | decoded within the limit | refused beyond it |
  |---|---|---|
  | RS(144,128) | 106 / 106 | 294 / 294 |
  | RS(160,128) | 191 / 191 | 209 / 209 |
  | RS(192,128) | 328 / 328 | 72 / 72 |

- Tag with 0..8 wrong bits found (tag error count reported); 9..12 not.
- 3,000,000 random bits: no tag found, no frame.
- Through aprs's AFSK 1200 demodulator (test-only raw-byte AFSK
  transmitter, white noise on the discriminator, 30 frames, 64 check
  bytes): frames from the plain receiver + extra frames only FX.25 got:

  | noise, Hz rms | plain | FX.25 only |
  |---|---|---|
  | 0, 1200 | 30 | 0 |
  | 1500 | 24 | 4 |
  | 1600 | 15 | 8 |
  | 1700 | 10 | 4 |
  | 1800 | 5 | 6 |
  | 1900 | 0 | 0 |

  Over 1500-1800 Hz FX.25 adds 22 frames to the plain receiver's 54
  (+41%). No wrong frame and no duplicate at any level.

IL2P (`crates/il2p/tests/il2p.rs`):

- Every size (0 to 1023 info bytes, across the 1/2/3/4/5-block edges),
  type 1 and type 0, CRC on and off, round-trips exactly; back-to-back
  packets without a preamble between them.
- One bad header byte plus 1-8 bad bytes in each of three payload blocks:
  corrected in all 60 trials, the corrected count exact. Two bad header
  bytes: dropped quietly (counted).
- 9-20 bad bytes in one block: 200 of 200 reported failed (CRC off and
  on), no wrong frame.
- Sync word with 0 or 1 wrong bits found, upright and upside down; 2 or 3
  not found at the default; found with the tolerance set to 3.
- Trailing CRC: one bit error in each CRC byte still passes (Hamming); a
  CRC that does not match fails the packet.
- 3,000,000 random bits: no frame. CRC off: 12 false syncs, 11 headers
  refused, 1 payload failed; CRC on: 4 false syncs, all headers refused.
- Through the same AFSK demodulator (IL2P line bits recovered with
  `Levels`) against plain AX.25 through aprs's own modulator, the same 30
  frames (76-221 bytes), same noise:

  | noise, Hz rms | IL2P (CRC on) | plain AX.25 |
  |---|---|---|
  | 0 | 30 | 30 |
  | 1200 | 29 | 25 |
  | 1500 | 26 | 12 |
  | 1600 | 20 | 6 |
  | 1700 | 18 | 4 |
  | 1800 | 11 | 1 |

## Not done, not verified

- **No radio**: nothing was sent or received on air; no deviation or
  spectrum check (FX.25 and IL2P transmit need a raw-byte mode in the
  modulator: the APRS modulator's `send()` stuffs and adds the FCS itself,
  so neither can go out through it yet; the firmware glue is not written).
- **FX.25 Reed-Solomon parameters are unverified**: the specification
  gives only the code sizes. Field 0x11D with first root 1 is from memory
  of common practice; no frame from another FX.25 implementation (Dire
  Wolf, a hardware TNC) was available to check against. If they differ,
  our FX.25 frames would still be read by plain AX.25 receivers but not
  corrected by other FX.25 receivers, and vice versa. Check with a capture
  from a real FX.25 TNC before relying on it.
- IL2P was checked only against the specification's three examples, never
  against a NinoTNC or another IL2P station. S-frame P/F placement (bit 6)
  is not covered by any example.
- IL2P receive does not handle PID code 2 (AX.25 layer 3) or the "future"
  PID codes: such packets are refused (counted as bad headers), never
  turned into a guessed PID. Our encoder never sends them (type 0 instead).
- Not built: FX.25 tags 0x0C-0x0F (undefined in the specification; the
  2020 multi-block proposal is not standard), IL2P on 9600 baud GFSK,
  BPSK/QPSK and the SSB 300 baud map (only the bit layer is here; it works
  with any of them given line bits), KISS, the screens, settings.
- Observation: IL2P's scrambler with its start state passes all-ones input
  unchanged (a property of any multiplicative scrambler), so a payload of
  0xFF bytes goes out as a long run of 1s despite the scrambler.
- Without the trailing CRC a false sync in noise whose 2-byte-protected
  header happens to decode as a frame with no payload would be handed on
  as a (short) bogus frame; none appeared in 3 M random bits. Using the
  CRC (both ends) removes this.
