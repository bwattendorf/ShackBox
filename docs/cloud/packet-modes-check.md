# cloud/packet-modes-check: IL2P, FX.25 and 9600 G3RUH check

Branch `cloud/packet-modes-check` off `b3-int`, a cloud session on
2026-12-24 with no radio. PC-tested only; nothing on air, nothing in
`firmware/`, `site/` or `CLAUDE.md`. Ideas item "More modes, in the
roadmap order" (5) IL2P and FX.25, and (10) 9600 baud packet.

The three crates already existed and passed. The task was to finish
anything missing, cross-test each against the published spec test
vectors, add an end-to-end audio test per mode, and report the per-mode
code and RAM size for the firmware wiring later. The finding: the three
crates are complete and all three already carry an end-to-end audio test;
IL2P and FX.25 already cross-check the spec's published vectors, but
G3RUH had no spec-vector check on its scrambler. That gap is now closed,
and the size report is below.

## What each crate already had (checked, not changed)

- `crates/il2p` — spec cross-check: the three example packets printed in
  the IL2P v0.6 draft (an S, a UI and an I frame) are typed into
  `tests/il2p.rs` (`examples`) and the encoder matches all three byte for
  byte (`spec_examples_encode_byte_for_byte`), the receiver decodes all
  three (`spec_examples_decode`). End-to-end audio:
  `through_the_afsk_modem_against_plain_ax25` runs the frames through the
  real `aprs` AFSK 1200 modem (ideal FM discriminator, white noise swept
  0–1800 Hz rms) and shows IL2P beats plain AX.25 in noise. FFI parity:
  `il2p_if.rs`, `c/test_il2p.c`, `include/shackbox_il2p.h`.
- `crates/fx25` — spec cross-check: the 16 correlation-tag values printed
  in the FX.25 draft 0.01.06 Table 1 are typed into `src/tag.rs`
  (`PRINTED`) and the Gold-code rule reproduces all 16
  (`gold_rule_reproduces_the_printed_tags`); the spec's byte-order example
  for Tag_01 is checked (`spec_byte_order_example`); the 11 code sizes
  match the draft. End-to-end audio: `through_the_afsk_modem` runs frames
  through the AFSK 1200 modem next to a plain AX.25 receiver and shows the
  FX.25 copies win frames back in noise. FFI parity: `fx25_if.rs`,
  `c/test_fx25.c`, `include/shackbox_fx25.h`.
- `crates/g3ruh` — end-to-end audio: `tests/tx.rs` and `tests/rx.rs`
  round-trip AX.25 frames through the transmit modulator and the receiver
  over synthetic direct-FM discriminator samples (`tests/common/mod.rs`:
  NRZI, scrambler, low-pass, deviation, DC offset, clock error, white
  noise) at 24/48/96 kHz, both polarities, with a clock error and a noise
  sweep. FFI parity: `g3ruh_if.rs`, `c/test_g3ruh.c`,
  `include/shackbox_g3ruh.h`.

## What was added (this branch)

G3RUH's scrambler (polynomial 1 + x^12 + x^17) had no spec-vector check:
the round-trip audio tests pass for any matched scrambler/descrambler
pair, so they do not pin the polynomial. Added a `#[cfg(test)]` module in
`crates/g3ruh/src/scramble.rs` with five checks, all passing:

- `impulse_response_pins_the_taps` — a known answer derived straight from
  the polynomial: from a clear register, an impulse (one 1 then zeros)
  gives 1s at bits 0, 12 and 17 in the first 18, and nowhere else. This is
  tap-specific: a tap one place off moves a 1. Confirmed failing-first by
  mutating the x^12 tap to x^11 (the test then FAILED); reverted.
- `free_run_has_the_primitive_polynomial_period` — the free-running
  scrambler (zero input, primed to a non-zero state) has period
  2^17 − 1 = 131071, the maximal length, confirming the polynomial is
  primitive as G3RUH specifies.
- `descrambler_inverts_scrambler` — the scrambler and descrambler, both
  clear, are exact inverses over 200k random bits.
- `descrambler_locks_within_seventeen_bits` — a descrambler that joins the
  stream late (wrong register) is correct again within 17 bits, at every
  join offset 0–63: the self-synchronising property, sync length = the
  polynomial degree.
- `inverted_channel_still_recovers_through_nrzi` — NRZI→scramble→(invert
  every level)→descramble→NRZI recovers the bits either polarity (the
  BPSK 180° / reversed-discriminator case the module documents).

`cargo test -p g3ruh --release`: 8 unit (was 3) + 11 rx + 6 tx, 0 failed.
`cargo clippy -p g3ruh --release`: clean. PROVENANCE row for the G3RUH
scrambler updated to note the tap-pinning and period checks.

No change to IL2P or FX.25 code or tests: their spec vectors and audio
tests were already present and pass
(`cargo test -p il2p -p fx25 --release`: il2p 11+11+2, fx25 17+12+2,
0 failed).

## Size report (for the firmware wiring later)

Two parts: the code+constants each mode adds to the image, and the RAM a
running instance needs. All measured on this branch.

### Code and constant tables (flash)

Each mode crate built alone for `armv7a-none-eabihf`, release
(`opt-level = "z"`), reachable through a forcing shim, then its single
object sized with `llvm-size -A`. These are the crate's **own** code; a
mode shares the `aprs` AFSK/HDLC/AX.25 modem, which the firmware already
links (shown as the baseline, not an added cost).

| Crate | .text | .rodata | .data | .bss |
|---|---:|---:|---:|---:|
| `il2p` (shares fx25's RS) | 6 248 | 827 | 0 | 0 |
| `fx25` (incl. the RS codec and tags) | 7 388 | 1 785 | 0 | 0 |
| `g3ruh` (incl. the FM modulator) | 5 400 | 449 | 0 | 0 |
| `aprs` (shared modem — baseline, already linked) | 55 224 | 3 845 | 0 | 0 |

So, over the already-linked `aprs` modem, the three modes together add
about **19 KB** of `.text` + `.rodata` (il2p ≈ 7.1 KB, fx25 ≈ 9.2 KB,
g3ruh ≈ 5.8 KB; il2p's RS lives in fx25, so build fx25 first and il2p is
only +7.1 KB). This matches the ~20 KB figure already noted for
IL2P/FX.25/9600 in `CLAUDE.md`. None of the three carries any static
`.bss`/`.data` of its own — all state is in a caller-owned struct (below),
so no static-RAM floor cost.

### Instance RAM (what the firmware allocates per open mode)

`core::mem::size_of`, host (x86-64); on 32-bit ARM these are within a few
bytes, as buffers (byte/i16 arrays) dominate, not pointers.

| Type | bytes | note |
|---|---:|---|
| `il2p::rx::Receiver` | 2 216 | one, while IL2P RX is open |
| `fx25::rx::Receiver` | 568 | FX.25 only |
| `fx25::rx::Combined` | 1 320 | FX.25 + plain AX.25 side by side |
| `g3ruh::rx::Receiver` | 2 192 | 9600 RX (slicer + frame queue) |
| `g3ruh::tx::Modulator` | 2 480 | 9600 TX |

Transmit encoders are stateless calls into a caller buffer, no instance:
IL2P needs a `tx::OUT_MAX` = 1 125 B output buffer, FX.25
`tx::OUT_MAX` = 263 B. So a receive-only packet page opening one mode at a
time needs ≈ 2.2 KB of heap/stack for the largest (IL2P or G3RUH RX); a
9600 TX adds ≈ 2.5 KB while keying.

Reproduce: `tools`-free, the shim crates and `szof` helper were scratch
only (not committed); build each crate for `armv7a-none-eabihf`, extract
the crate object from the archive and `llvm-size -A` it, and
`core::mem::size_of` the structs.

## Reed-Solomon note (unchanged, still true)

FX.25's RS parameters (field 0x11D, alpha = 2, first root 1) are our own,
not in the draft and **not checked against any other FX.25 sender's
frames** (Dire Wolf and the rest are GPL and were not read or run). The
codec is self-consistent (every code round-trips, corrects up to half the
check bytes, never hands on a wrong frame beyond the limit) and the tags
are the spec's. Interop with another FX.25 station is the one thing a
bench/on-air test still has to confirm; it needs a second FX.25-capable
station, not this session.

## Built / tested / not done

Built: the G3RUH scrambler spec-vector test module (5 tests) and the
PROVENANCE note.

Tested (ran): `cargo test -p il2p -p fx25 -p g3ruh --release` (all pass);
`cargo clippy -p g3ruh --release` (clean); the failing-first check on the
new impulse test (fails under a wrong tap); the ARM size build and
`llvm-size`/`size_of` measurements above.

Not run: the C FFI tests (`c/test_*.c`) — unchanged by this branch and
need gcc + the staticlib; `cargo xtask`/`abi_guard` across the whole
workspace. Not done (needs a radio or a second station): any on-air or
bench test, and FX.25 RS interop against another vendor's frames.
