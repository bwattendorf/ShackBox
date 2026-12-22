//! Tone squelch for ShackBox: CTCSS and DCS, receive and (samples only)
//! transmit.
//!
//! - [`ctcss::Ctcss`]: which of the 50 standard tones (67.0 to 254.1 Hz)
//!   is on the receive audio, with a falsing guard against voice and
//!   noise, rejection of the neighbouring tones, detection in under
//!   250 ms, a drop-out hang and reverse-burst close.
//! - [`dcs::Dcs`]: the 23-bit Golay (23,12) DCS word at 134.4 bit/s,
//!   normal and inverted, all 104 standard codes (or any 9-bit code as a
//!   target), up to three wrong bits a word put right, turn-off code.
//! - [`encode`]: tone and code sample generators for a later transmit
//!   path. Nothing here keys a radio.
//! - [`freq`]: the same generators in Open705's FM frequency-path form
//!   (24 kHz, Q15 of 4000 Hz, a sub-audible deviation).
//! - [`golay`], [`tables`], [`filter`]: the parts.
//!
//! Input is signed 16-bit audio or FM discriminator samples at any rate
//! from 8 to 96 kHz (the firmware's receive feed gives 8, 12, 16, 24 or
//! 48 kHz). The signal must still hold its sub-audible part: audio that
//! has already been high-passed at 300 Hz (as a speaker path may be)
//! carries no CTCSS or DCS.
//!
//! `no_std`, no allocation; floating point (f32) inside.
#![cfg_attr(not(test), no_std)]

pub mod ctcss;
pub mod dcs;
pub mod encode;
pub mod filter;
pub mod freq;
pub mod golay;
pub mod tables;

pub use ctcss::Ctcss;
pub use dcs::{Code, Dcs};
pub use encode::{CtcssTx, DcsTx};
pub use tables::{CTCSS_DHZ, DCS_CODES};
