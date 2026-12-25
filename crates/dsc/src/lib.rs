//! Marine Digital Selective Calling (DSC) receive for ShackBox, on both
//! channels: MF/HF at 100 Bd with a 170 Hz FSK shift (distress 2187.5 kHz,
//! and the other MF/HF DSC frequencies), and VHF channel 70 at 1200 Bd
//! with a 1300/2100 Hz sub-carrier. Distress, urgency, safety and routine
//! calls are decoded, with the MMSI addresses, category, nature of
//! distress, position and time, telecommands and the error checks.
//!
//! Written from the standard, no other decoder's code read:
//! - ITU-R M.493-8 (1997), "Digital selective-calling system for use in
//!   the maritime mobile service", Annex 1: the 10-unit character and its
//!   check bits (§ 1.3, Table 1), the FSK modulation and B/Y elements
//!   (§§ 1.2, 1.4), the DX/RX error-detecting and time-diversity format and
//!   phasing (§ 8.1), the call sequences and message tables (Tables 3, 4,
//!   5, 9, 10, 11, 12), the MMSI, position and time coding (§ 8.3) and the
//!   error-check character (§ 8.5). See docs/PROVENANCE.md.
//!
//! Layers:
//! - [`code`]: the 10-unit character (encode/decode and the check).
//! - [`demod`]: audio to elements (two matched filters, a clock loop, AFC).
//! - [`frame`]: elements to a call (phasing, DX/RX combine, error check).
//! - [`message`]: the call's fields (format, category, MMSI, distress).
//! - [`rx`]: all of it together.
//!
//! Receive only. `no_std`, no allocation; tested on a PC with `cargo test`
//! on synthetic audio from a test-only transmitter written from the same
//! standard.
#![cfg_attr(not(test), no_std)]

pub mod code;
pub mod demod;
pub mod frame;
pub mod message;
pub mod rx;
