//! NOAA Weather Radio SAME / EAS receive for ShackBox.
//!
//! SAME (Specific Area Message Encoding) is the digital header NOAA Weather
//! Radio and the Emergency Alert System send before a warning: who sent it,
//! what it is, which counties it covers, and when it was issued and expires.
//!
//! Written from the standard only, no decoder's source read:
//! - 47 CFR 11.31, "EAS protocol" (the U.S. Code of Federal Regulations, a
//!   public-domain federal regulation): the 520.83 bit/s AFSK with mark
//!   2083.3 Hz and space 1562.5 Hz (§ 11.31(c)); the preamble of sixteen
//!   `0xAB` bytes, the header sent three times, and the `NNNN` End Of
//!   Message (§ 11.31(a)); the header format
//!   `ZCZC-ORG-EEE-PSSCCC...+TTTT-JJJHHMM-LLLLLLLL-` (§ 11.31(c)-(d)).
//! - The 1050 Hz NOAA Weather Radio attention tone (NWS public description;
//!   EAS uses an 853/960 Hz two-tone signal instead, not decoded here).
//!
//! Layers:
//! - [`demod`]: audio to bits (two matched filters and a clock loop).
//! - [`frame`]: bits to bursts (preamble sync, byte alignment).
//! - [`message`]: a burst's bytes to a `ZCZC` header or `NNNN`.
//! - [`tone`]: the 1050 Hz attention tone.
//! - [`rx`]: all of it, with the 2-of-3 burst vote.
//!
//! Receive only. `no_std`, no allocation; tested on a PC with `cargo test`
//! on synthetic audio made by a test-only encoder from the same standard.

#![cfg_attr(not(test), no_std)]

pub mod demod;
pub mod frame;
pub mod message;
pub mod rx;
pub mod tone;
