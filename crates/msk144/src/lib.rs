//! MSK144 (meteor scatter) receive for ShackBox, for strong pings.
//!
//! `no_std`, no allocation. Receive only: nothing here can make a valid
//! MSK144 transmission (see the parity bits below).
//!
//! The signal: continuous-phase MSK (OQPSK, half-sine 1 ms pulses) at 2000
//! baud on a 1500 Hz carrier (S. Franke K9AN and J. Taylor K1JT, "The MSK144
//! Protocol for Meteor-Scatter Communication", QEX September/October 2017).
//! A frame is 144 bits, `{S8, D48, S8, D80}`, repeated for the whole
//! transmission. The 128 D bits are a 77-bit message (the form FT8 uses),
//! its 13-bit CRC and 38 parity bits.
//!
//! The sync word, the 77 + 13 + 38 split and the CRC are facts from JJ1BBY's
//! MSK144 receiver (https://github.com/JJ1BBY/ic_cfw_apps, MIT), which says
//! they were worked out from received signals. The code here is our own. No
//! WSJT-X or other GPL source was read. See `docs/PROVENANCE.md`.
//!
//! **What it can not do.** How the 38 parity bits are made is not published
//! outside GPL source, so they are ignored: no errors are corrected, a frame
//! counts only when all 90 message and CRC bits arrive right, and weak pings
//! that WSJT-X would decode are missed. The short "Sh" messages are not read.
#![cfg_attr(not(test), no_std)]

pub mod crc;
pub mod rx;
mod waveform;

/// Audio sample rate the receiver works at, Hz.
pub const FS_HZ: u32 = 12_000;
/// Keying rate, baud (bits per second).
pub const BAUD: u32 = 2_000;
/// Carrier frequency, Hz (upper-sideband audio). Tones at 1000 and 2000 Hz.
pub const CARRIER_HZ: f32 = 1_500.0;
/// Samples per bit at [`FS_HZ`] (12000 / 2000).
pub const SPB: usize = (FS_HZ / BAUD) as usize;

/// Message bits: the payload FT8 uses.
pub const MSG_BITS: usize = 77;
/// CRC bits after the message.
pub const CRC_BITS: usize = 13;
/// Message and CRC.
pub const INFO_BITS: usize = MSG_BITS + CRC_BITS; // 90
/// Data bits in a frame: message, CRC and 38 parity bits (not used).
pub const CODE_BITS: usize = 128;
/// Bits in one frame: two 8-bit sync words plus the data bits.
pub const FRAME_BITS: usize = 2 * SYNC.len() + CODE_BITS; // 144
/// Audio samples in one frame at [`FS_HZ`].
pub const FRAME_SAMPLES: usize = FRAME_BITS * SPB; // 864

/// The sync word S8, at both sync positions of the frame.
pub const SYNC: [u8; 8] = [0, 1, 1, 1, 0, 0, 1, 0];
/// Data bits between the two sync words.
const D1: usize = 48;

/// Lay out a frame's 144 bits from the 128 data bits as `{S8, D48, S8, D80}`.
pub fn frame_bits(code: &[u8; CODE_BITS]) -> [u8; FRAME_BITS] {
    let (d48, d80) = code.split_at(D1);
    let mut f = [0u8; FRAME_BITS];
    let bits = SYNC.iter().chain(d48).chain(SYNC.iter()).chain(d80);
    for (o, &b) in f.iter_mut().zip(bits) {
        *o = b;
    }
    f
}

/// The 128 data bits of a frame (inverse of [`frame_bits`]).
pub fn code_from_frame(frame: &[u8; FRAME_BITS]) -> [u8; CODE_BITS] {
    let s = SYNC.len();
    let mut c = [0u8; CODE_BITS];
    let data = frame[s..s + D1].iter().chain(&frame[2 * s + D1..]);
    for (o, &b) in c.iter_mut().zip(data) {
        *o = b;
    }
    c
}

/// How many of a frame's 16 sync bits are wrong.
pub fn sync_errors(frame: &[u8; FRAME_BITS]) -> usize {
    let s = SYNC.len();
    SYNC.iter()
        .zip(&frame[..s])
        .chain(SYNC.iter().zip(&frame[s + D1..2 * s + D1]))
        .filter(|(a, b)| a != b)
        .count()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn frame_layout_round_trips() {
        let code: [u8; CODE_BITS] = core::array::from_fn(|i| (i * i / 5 % 2) as u8);
        let f = frame_bits(&code);
        assert_eq!(&f[..8], &SYNC);
        assert_eq!(&f[56..64], &SYNC);
        assert_eq!(code_from_frame(&f), code);
        assert_eq!(sync_errors(&f), 0);
        let mut g = f;
        g[3] ^= 1;
        g[60] ^= 1;
        g[20] ^= 1; // a data bit: not counted
        assert_eq!(sync_errors(&g), 2);
    }
}
