//! P25 Phase 1 control channel receive and a receive-only trunk follower.
//!
//! - [`demod`]: C4FM from the FM discriminator (24 kHz, 5 units a Hz),
//!   symbol timing, frame sync, NID ([`bch`]), TSBKs ([`trellis`], [`crc`]).
//! - [`tsbk`]: the common outbound TSBKs (grants, grant updates, identifier
//!   updates, network, RFSS and adjacent site status); anything else raw.
//! - [`trunk`]: follow chosen talkgroups from grant to voice channel and
//!   back, hunt for the control channel when it is lost.
//!
//! Receive only: nothing in this crate transmits, and encrypted calls are
//! reported and skipped, never decrypted. Frequencies in the US cellular
//! bands are never tuned (47 CFR 15.121).
//!
//! Sources (see docs/PROVENANCE.md): public descriptions of TIA-102.BAAA
//! (common air interface: C4FM levels, frame sync, NID and its BCH code,
//! status symbols, the TSBK trellis code, interleave and CRC) and
//! TIA-102.AABC (trunking control channel messages). No P25 decoder source
//! code (OP25, SDRTrunk, DSD, DSD+, trunk-recorder) was read.
#![cfg_attr(not(test), no_std)]
pub mod bch;
pub mod crc;
pub mod demod;
pub mod trellis;
pub mod trunk;
pub mod tsbk;
