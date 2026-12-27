//! DMR Tier III control-channel receive and a receive-only trunk follower.
//!
//! A DMR Tier III trunked system has a control channel (the TSCC) carrying
//! CSBKs — aloha, site broadcasts, and channel grants. This crate decodes the
//! CSBKs a follower needs ([`csbk`]), checks their CRC ([`crc`]), resolves a
//! granted logical channel number to a frequency through the operator's band
//! plan ([`trunkfollow::Plan`]), and drives the shared receive-only follower
//! ([`trunkfollow::Follow`]) through [`trunk::DmrTrunk`].
//!
//! The physical and data-link layers (C4FM symbols, SYNC, Slot Type, the
//! BPTC(196,96) that turns a data burst into the 96-bit CSBK) are the radio's
//! existing DMR receive (`firmware/src/modes/dmr_l2.*`): this crate takes the
//! decoded 96-bit CSBK (12 bytes, the first on the air the MSB of byte 0) and
//! does only the trunking layer, so nothing is duplicated.
//!
//! **Receive only. Clear calls only.** Nothing here keys or transmits.
//! Encrypted calls are reported and left, never decrypted. A frequency in a
//! blocked range (US cellular, 47 CFR 15.121) or outside the radio's receive
//! ranges is never tuned.
//!
//! Sources (see `docs/PROVENANCE.md`): the CSBK opcode values and grant layout
//! from the public documentation pages gophertrunk.org (reference and
//! deep-dive, read 2026-12-26, citing ETSI TS 102 361-4 §7); the CSBK header
//! and CRC from ETSI TS 102 361-1. No trunking decoder source was read; the
//! follower and plan are ShackBox's own. Fields the public pages do not pin
//! down are read where documented and flagged MODELLED.
#![cfg_attr(not(test), no_std)]
#![forbid(unsafe_code)]

pub mod crc;
pub mod csbk;
pub mod trunk;

pub use trunk::{DmrCounts, DmrTrunk};
pub use trunkfollow::{Event, Follow, Plan, Times, Tune};
