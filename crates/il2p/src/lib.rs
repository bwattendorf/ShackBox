//! IL2P (Improved Layer 2 Protocol) for ShackBox: AX.25 frames sent with
//! a compact translated header, scrambling and Reed-Solomon blocks instead
//! of HDLC flags and bit stuffing. Not readable by a plain AX.25 receiver
//! (FX.25 is the backward-compatible one); used by TNCs that speak IL2P.
//!
//! Written from "IL2P Specification Draft v0.6, 16 March 2024" by Nino
//! Carrillo KK4HEJ (tarpn.net/t/il2p), and checked byte for byte against
//! the three example packets printed in it. No other implementation's
//! code was read.
//!
//! - [`header`]: AX.25 address, control and PID to the 13-byte header and
//!   back (type 1), or the frame carried whole (type 0).
//! - [`scramble`]: the x^9 + x^4 + 1 packet-synchronous scrambler.
//! - [`hamming`]: the (7,4) code of the optional trailing CRC.
//! - [`tx`]: a frame into a packet (sync word to CRC).
//! - [`rx`]: line bits into frames.
//!
//! The Reed-Solomon codec is shared with the `fx25` crate. `no_std`, no
//! allocation, no floating point. Nothing here transmits.
#![cfg_attr(not(test), no_std)]

pub mod hamming;
pub mod header;
pub mod rx;
pub mod scramble;
pub mod tx;
