//! NXDN Type-C control-channel receive and a receive-only trunk follower.
//!
//! An NXDN Type-C trunked system has a control channel carrying RCCH messages
//! — voice/data call requests and acknowledges, site and service broadcasts,
//! and channel assignments (grants). This crate decodes the messages a
//! follower needs ([`rcch`]), checks their CRC ([`crc`]), resolves a granted
//! channel number to a frequency through the operator's band plan
//! ([`trunkfollow::Plan`]), and drives the shared receive-only follower
//! ([`trunkfollow::Follow`]) through [`trunk::NxdnTrunk`].
//!
//! The physical and FEC layers (4FSK, frame sync, LICH, the convolutional and
//! interleave coding that turn a control-channel frame into the RCCH message)
//! are the radio's existing NXDN receive (`firmware/src/modes/nxdn*`): this
//! crate takes the decoded 88-bit RCCH message (11 bytes, the first on the air
//! the MSB of byte 0) and does only the trunking layer.
//!
//! **Receive only. Clear calls only.** Nothing here keys or transmits.
//! Encrypted calls are reported and left, never decrypted. A frequency in a
//! blocked range (US cellular, 47 CFR 15.121) or outside the radio's receive
//! ranges is never tuned. NXDN is single-slot FDMA, so no timeslot is carried.
//!
//! Sources (see `docs/PROVENANCE.md`): the opcode values and the 8/64/16
//! message structure from the public documentation page
//! gophertrunk.org/reference/nxdn-cac/ (read 2026-12-26, citing the NXDN
//! Technical Specification Part 1). No trunking decoder source was read. The
//! grant and site field positions are MODELLED (the page gives no widths),
//! flagged in [`rcch`]; a build with the specification substitutes the real
//! positions without touching the follower logic.
#![cfg_attr(not(test), no_std)]
#![forbid(unsafe_code)]

pub mod crc;
pub mod rcch;
pub mod trunk;

pub use trunk::{NxdnCounts, NxdnTrunk};
pub use trunkfollow::{Event, Follow, Plan, Times, Tune};
