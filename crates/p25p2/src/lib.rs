//! P25 Phase 2 (TDMA) receive-only framing.
//!
//! Phase 2 puts two voice paths on one 12.5 kHz channel with a 2-slot TDMA
//! scheme: 6000 symbols/s, 2 bits a symbol, a 30 ms burst per slot, twelve
//! bursts to a 360 ms superframe. This crate takes a dibit stream (or the
//! FM discriminator through [`demod`]) and recovers the framing, the slot
//! structure, the signalling (ISCH, SACCH, FACCH, MAC PDUs: talkgroup,
//! source unit, encryption flags) and the voice frames, which it hands to a
//! [`voice`] sink untouched.
//!
//! Receive only. Nothing here transmits. The half-rate AMBE+2 vocoder is
//! **out of scope** (patent and licence): the crate stops at the 72-bit
//! voice frames and never turns them into audio. Encrypted calls are
//! reported and muted, never decrypted.
//!
//! - [`gf64`]: GF(2^6) arithmetic (x^6 + x + 1), the field P25 uses.
//! - [`rs`]: the shortened/punctured Reed-Solomon codes (from RS(63,35,29),
//!   roots alpha^1..alpha^28) that protect the ESS, SACCH and FACCH.
//! - [`crc`]: the 12-bit CRC on the signalling PDUs.
//! - [`scramble`]: the 44-bit (PN44) data scrambler.
//! - [`fec`]: the small ISCH coset code and the DUID code, with their
//!   nearest-codeword decoders.
//! - [`burst`]: one 180-dibit burst: ISCH halves, DUID, the payload and
//!   voice/ESS symbol map, descrambling.
//! - [`mac`]: MAC PDU opcodes and the fields a follower needs.
//! - [`follow`]: the superframe/slot tracker that drives the two slots and
//!   surfaces call events.
//! - [`demod`]: H-DQPSK from the FM discriminator as a 4-level signal.
//!
//! ## Sources and the honest edges
//!
//! Written from public descriptions of TIA-102.BBAB (two-slot TDMA media
//! access) and TIA-102.BBAC (the physical layer); see `docs/PROVENANCE.md`
//! and `docs/cloud/p25-phase2.md`. No P25 decoder source (OP25, DSD,
//! SDRTrunk, dsd-neo, GopherTrunk, mbelib, trunk-recorder) was read.
//!
//! Two sets of exact bit patterns are **not** in any public source we could
//! find (the standard's tables 5-1 and 5-4): the S-ISCH / S-OEMI sync words
//! and the exact (40,9) ISCH coset generator. Where this crate needs those
//! it uses a documented, self-consistent stand-in (see [`fec`]) so the
//! whole chain is testable end to end with our own encoder; the logic
//! around them (nearest-codeword search, slot tracking, field extraction)
//! is the real protocol. A build that has the standard can substitute the
//! real table values without touching the logic.
#![cfg_attr(not(test), no_std)]
#![forbid(unsafe_code)]

pub mod burst;
pub mod crc;
pub mod demod;
pub mod fec;
pub mod follow;
pub mod gf64;
pub mod mac;
pub mod rs;
pub mod scramble;
pub mod voice;

/// Symbols per second on the air.
pub const SYMBOL_RATE: u32 = 6000;
/// Dibits (symbols) in one 30 ms burst.
pub const BURST_DIBITS: usize = 180;
/// Bursts in one 360 ms superframe.
pub const SUPERFRAME_BURSTS: usize = 12;
/// Dibits in one superframe.
pub const SUPERFRAME_DIBITS: usize = BURST_DIBITS * SUPERFRAME_BURSTS;
