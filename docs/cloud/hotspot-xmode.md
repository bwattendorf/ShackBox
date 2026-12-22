# Cross-mode reframing for the built-in hotspot (`crates/crossmode`)

Branch `cloud/hotspot-xmode`, started 2026-12-22. **Library only, PC-tested
only, nothing on a radio, nothing transmits.** Part of the "built-in
hotspot, cross-mode" idea: the hotspot bridges the radio on one digital
voice mode to a network/reflector on another. Where both modes use the
**same vocoder**, the voice does not need decoding to audio and
re-encoding — the vocoder frames are already the same bits — so a bridge
only moves each voice frame out of one mode's frame structure and into the
other's, and maps the call / talkgroup / room across. That is *reframing*.
Pairs whose vocoders differ need *transcoding* (a decode + re-encode on the
ARM), which is **out of scope here**; this crate refuses them so a caller
cannot silently corrupt audio.

No GPL source was read (MMDVMHost, DMRGateway, YSFGateway, DMR2YSF,
Pi-Star, WPSD, OP25, DSD were never opened). The vocoder/frame facts come
from published protocol documents and from the firmware vocoder's own
headers (`firmware/src/vocoder/ambe.h`, `imbe.h`), which already state the
canonical channel-frame byte layouts. Sources are in `docs/PROVENANCE.md`.

## What a "voice frame" is here

This crate works on **canonical** vocoder frames: the de-interleaved
channel bits a mode's own receiver/encoder produces, exactly as the
firmware vocoder presents them —

| Vocoder | Canonical frame | Used by |
|---|---|---|
| AMBE+2 half-rate (3600x2450) | 9 bytes, 72 channel bits MSB-first (`ambe.h` `ambe_encode_frame`) | DMR, YSF DN, NXDN, dPMR |
| Full-rate AMBE (7200) | 18 bytes | YSF VW |
| IMBE (7200x4400) | 18 bytes, 144 bits MSB-first after the P25 interleave is undone (`imbe.h`) | P25 Phase 1 |
| D-STAR AMBE (3600x2400) | 9 bytes, D-STAR's own interleave + C1 parity (`ambe.h` `ambe_dstar_*`) | D-STAR |
| Codec 2 3200 | 8 bytes per 20 ms | M17 |

Undoing a mode's on-air interleave, sync, the FEC on its *non-voice*
fields, and any scrambling/whitening is the job of that mode's decoder
(e.g. `crates/dpmr` already hands out "the four raw 72-bit TCH blocks").
Reframing then never looks inside a voice frame, so a frame comes out of
the destination **byte-identical** to the source.

## Which pairs reframe, which need transcoding

Reframe-only **iff the vocoder is identical** (equality of `Codec`). The
crate's `relationship(a, b)` is exactly this test.

**Reframe-only (no transcoding):**

- **DMR ↔ YSF DN ↔ NXDN ↔ dPMR** — all DVSI AMBE+2 half-rate (3600x2450),
  the same 49→72-bit channel frame. Any pair among these four reframes.
  (The crate's round-trip tests cover DMR↔YSF DN and NXDN↔DMR, bit-identical
  one way and back.)

**Needs transcoding (OUT OF SCOPE — different vocoders):**

- **NXDN ↔ P25 Phase 1** — NXDN is AMBE+2 half-rate; P25 Phase 1 is IMBE.
  Different codecs → transcode. (The task asked specifically; the answer is
  *no*, it does not reframe.)
- **YSF VW ↔ P25** — YSF VW is full-rate AMBE, P25 is IMBE. Different
  codecs → transcode. (The handoff note's guess that "YSF VW and P25 share
  IMBE" is **not** adopted here: from the public descriptions YSF VW uses a
  full-rate AMBE, not IMBE. If a radio test later shows they are
  bit-compatible, change `Mode::YsfVw.codec()` to `Imbe` and the gate will
  allow the pair; until then it is refused, the safe default.)
- **D-STAR ↔ anything else** — D-STAR's AMBE (3600x2400, its own interleave
  and C1 parity) is not interchangeable with AMBE+2 (3600x2450): different
  voice-bit allocation. Transcode.
- **M17 ↔ anything else** — Codec 2 3200 is a different codec entirely.
  Transcode.
- **P25 Phase 1** — IMBE has no reframe-only partner among the eight modes
  here (YSF VW is full-rate AMBE, not IMBE).

So the only reframe-only family here is the AMBE+2 half-rate set
{DMR, YSF DN, NXDN, dPMR}. Everything else needs a decode + re-encode,
which this crate deliberately does not do.

## What the library does

`crates/crossmode` (`no_std`, allocation-free, fixed buffers, no float,
`#![forbid(unsafe_code)]`):

- `Codec`, `Mode`, `relationship(a,b) -> Relation` (ReframeOnly /
  NeedsTranscode), and per-mode facts (`codec`, `frames_per_group`,
  `addressing`, numeric-ID widths).
- `VoiceFrame`: a canonical channel frame (length-checked against its
  codec), and `frames_from_bytes` to split a superframe's concatenated
  channel bytes into whole frames, keeping any short remainder (never a
  partial frame).
- `Reframer::new(src, dst)` — refuses a pair that needs transcoding
  (`Error::NeedsTranscode`). A fixed FIFO (`RING = 32` frames) that takes
  source frames (`push`, codec-checked) and emits them regrouped for the
  destination (`take_group` = one `dst.frames_per_group()` group;
  `flush` = the short final group), oldest-first, byte-for-byte. A full
  FIFO drops the oldest frame and counts it (`dropped`), so a run-away
  caller stays bounded.
- `Meta` / `map_meta`: carries source/destination ID, callsign/room and the
  group flag across, and reports in `MetaLoss` exactly what it could not map
  by itself — a numeric↔callsign lookup (IDS.BIN / RadioID) the caller must
  supply, or a numeric ID that did not fit the destination's field width
  (kept, low bits, flagged). It never invents an ID or a callsign.

FFI (`crates/shackbox-ffi/src/crossmode_if.rs`,
`include/shackbox_crossmode.h`, `sbx_xmode_*`): the relationship/codec
tables, a single-task reframer (open/close, push, take_group, flush,
pending, dropped) and the metadata mapper, integers and pointers only (no
float; `abi_guard` passes). `take_group`/`flush` refuse a null or too-small
output **before** draining, so frames are never lost to a bad buffer.

## Frame-grouping counts (`frames_per_group`)

Used only for regrouping into destination-sized groups; the bit-identity of
the vocoder frames does not depend on them. Best-known values, flagged
where uncertain:

- DMR 18 (6 bursts A–F × 3 AMBE frames) — ETSI TS 102 361-1. Solid.
- dPMR 4 (4 TCH blocks per payload frame) — matches `crates/dpmr`. Solid.
- YSF DN / VW 5 (5 VCH per 100 ms V/D frame) — **flagged**, from public
  Yaesu digital-standards descriptions, not checked on a live reflector.
- NXDN 4 (voice frames per superframe) — **flagged**, best-known.
- P25 Phase 1 9 (IMBE frames per Logical Data Unit) — TIA-102. (P25 is not
  reframe-only here, so this is only informational.)
- D-STAR 21 (counter 0..20, frame 0 sync) — matches `firmware/.../dvstream.h`.
- M17 2 (two Codec 2 3200 frames per 40 ms stream frame) — **flagged**.

## Tested

- `cargo test -p crossmode --release`: 25 tests pass. Covers the
  compatibility matrix for all eight modes (including NXDN↔P25 and
  YSF VW↔P25 refused, D-STAR and M17 reframing with nobody, P25 with no
  partner, symmetry), the reframer gate, DMR↔YSF DN and NXDN↔DMR
  round-trips **bit-identical** one way and back, the FIFO drop-oldest
  bound, `take_group`/`flush` sizing, metadata mapping (numeric→callsign
  and back flag a lookup; numeric→numeric maps IDs and flags truncation;
  `Call` trims/cuts), and two fuzz tests (random bytes into
  `frames_from_bytes`; random push/drain sequences into the reframer —
  no panic, bounded FIFO, lossless and order-preserving except the counted
  drops).
- `cargo clippy -p crossmode --all-targets --release -- -D warnings`: clean.
- `cargo clippy -p shackbox-ffi --release --lib -- -D warnings`: clean.
- ARM build: `cargo build -p crossmode --release --target armv7a-none-eabihf`
  and `-p shackbox-ffi` both build.
- `abi_guard` (no float across the C ABI): passes with `crossmode_if.rs`
  added.
- C test: `crates/shackbox-ffi/c/test_crossmode.c` — struct layout,
  relationship/codec tables, a DMR→YSF DN→DMR round trip byte-identical
  through the C API, and the metadata mapper. Passes.

## Not done / not tested

- **Nothing ran on a radio and nothing was decoded from a real signal.**
  The reframe is bit-identical *by construction* at the canonical-frame
  level; whether each mode's firmware decoder actually presents the
  canonical AMBE+2 frame (YSF in particular may apply an extra
  whitening/interleave the decoder must undo first) is unverified here and
  must be checked on real traffic before the bridge is trusted.
- No on-air burst / network-packet building (sync, non-voice-field FEC,
  interleave, scrambling): that stays in each mode's firmware packetizer.
  This crate stops at the canonical voice frame and the metadata.
- The `frames_per_group` counts flagged above are unconfirmed.
- The numeric↔callsign lookup (IDS.BIN / RadioID) is not here by design;
  the mapper reports what the caller must fill.
- Transcoding (D-STAR, M17, P25, YSF VW bridges) is deliberately absent.
- No firmware wiring (the hotspot's RF/net routing stays on the firmware
  `hotspot` branch); this is the PC-testable library part only.
