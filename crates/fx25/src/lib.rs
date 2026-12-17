//! FX.25 for ShackBox: forward error correction wrapped around AX.25
//! packet frames, so a frame with a few bad bytes is repaired instead of
//! lost, while a plain AX.25 receiver still reads the same transmission.
//!
//! Written from the FX.25 specification, "FX.25 FEC Extension to AX.25
//! Link Protocol for Amateur Packet Radio", draft 0.01.06, Stensat Group
//! LLC, 1 September 2006 (J. McGuire KB3MPL, I. Galysh KD4HBO, K. Doherty,
//! H. Heidt N4AFL, D. Neimi). No other implementation's code was read.
//!
//! On air: preamble flags, an 8-byte correlation tag (which code follows),
//! the codeblock (an HDLC frame, pad, Reed-Solomon check bytes), postamble
//! flags; every byte LSB first, NRZI as AX.25.
//!
//! Layers:
//! - [`rs`]: Reed-Solomon over GF(256), any number of check bytes up to
//!   64, shortened codes. Field polynomial and first root are from memory
//!   (the specification does not give them): see that module.
//! - [`tag`]: the eleven defined codes and their tags, rebuilt from the
//!   specification's Gold-code rule and checked against its table.
//! - [`tx`]: an AX.25 frame into tag plus codeblock.
//! - [`rx`]: bits into frames, alone or next to a plain AX.25 receiver.
//!
//! `no_std`, no allocation, no floating point. Nothing here transmits:
//! [`tx`] only makes bytes for a modulator the caller owns.
#![cfg_attr(not(test), no_std)]

pub mod rs;
pub mod rx;
pub mod tag;
pub mod tx;
