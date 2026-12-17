//! 1200 bit/s BPSK satellite telemetry receive for ShackBox.
//!
//! The usual amateur cubesat downlink: binary phase shift keying at 1200
//! bit/s on a carrier in the SSB receiver's audio, AX.25 frames in HDLC,
//! NRZI coded and (on most satellites) scrambled with the G3RUH
//! polynomial 1 + x^12 + x^17. Receive only: nothing here transmits.
//!
//! - [`scramble`]: the G3RUH scrambler and descrambler, NRZI.
//! - [`rx`]: audio in, AX.25 frames out (carrier recovery with Doppler
//!   tracking, symbol timing, bits, HDLC through `aprs::hdlc`).
//!
//! `no_std`, no allocation; `libm` for the maths.
#![cfg_attr(not(test), no_std)]

pub mod rx;
pub mod scramble;

/// Symbol (and bit) rate, per second.
pub const BAUD: u32 = 1200;
