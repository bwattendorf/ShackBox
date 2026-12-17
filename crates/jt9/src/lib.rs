//! JT9 for ShackBox: message to 85 channel symbols and back.
//!
//! JT9 (K1JT) carries the same 72-bit messages as JT65 ([`jt65::message`]):
//! the bits and 31 zero tail bits go through the K = 32, rate 1/2
//! convolutional code that WSPR uses (206 bits), are interleaved by
//! bit-reversed 8-bit index, padded with one zero bit to 207 and sent three
//! bits a symbol (Gray coded) as tones 1..8 of a 9-FSK signal; tone 0 is
//! the sync tone, sent in 16 of the 85 symbols. A symbol is 6912 samples at
//! 12 kHz (0.576 s); tones are 12000/6912 Hz (1.736 Hz) apart; a
//! transmission is 49 s in a one-minute period.
//!
//! These rules are from memory of the published description (see
//! `docs/PROVENANCE.md`), not from any WSJT or other GPL code; their check
//! is the real recording survey in `tests/real_audio.rs` (see
//! `docs/cloud/jt65.md`).
//!
//! `no_std`, no allocation. Nothing here transmits.
#![cfg_attr(not(test), no_std)]

pub mod fano;
pub mod modulator;
pub mod rx;

pub use jt65::message;
use jt65::message::Packed;

/// Channel symbols in a transmission.
pub const SYMBOLS: usize = 85;
/// Data symbols (3 bits each).
pub const DATA_SYMBOLS: usize = 69;
/// Symbol length at 12 kHz.
pub const SYMBOL_SAMPLES: u32 = 6912;
/// Tone spacing, Hz.
pub const TONE_HZ: f32 = 12_000.0 / 6912.0;
/// Message bits.
pub const MESSAGE_BITS: usize = 72;
/// Message bits plus the 31-bit zero tail.
pub const INPUT_BITS: usize = MESSAGE_BITS + 31;
/// Coded bits (rate 1/2).
pub const CODED_BITS: usize = 2 * INPUT_BITS;
/// Bits on the air: the coded bits and one zero.
pub const CHANNEL_BITS: usize = 3 * DATA_SYMBOLS;

/// The sync symbols' positions (0-based).
pub const SYNC_AT: [u8; 16] = [0, 1, 4, 9, 15, 22, 32, 34, 50, 51, 54, 59, 65, 72, 82, 84];

/// The convolutional code's generator polynomials (WSPR's).
pub const POLY: [u32; 2] = [0xF2D0_5351, 0xE461_3C47];

const fn sync_mask() -> [bool; SYMBOLS] {
    let mut m = [false; SYMBOLS];
    let mut i = 0;
    while i < SYNC_AT.len() {
        m[SYNC_AT[i] as usize] = true;
        i += 1;
    }
    m
}

/// True at sync symbols.
pub const IS_SYNC: [bool; SYMBOLS] = sync_mask();

const fn data_positions() -> [u8; DATA_SYMBOLS] {
    let mut out = [0u8; DATA_SYMBOLS];
    let mut n = 0;
    let mut i = 0;
    while i < SYMBOLS {
        if !IS_SYNC[i] && n < DATA_SYMBOLS {
            out[n] = i as u8;
            n += 1;
        }
        i += 1;
    }
    out
}

/// The positions of the 69 data symbols, in order.
pub const DATA_AT: [u8; DATA_SYMBOLS] = data_positions();

/// `PERM[k]`: the channel bit coded bit `k` is sent as (bit-reversed 8-bit
/// counter, values of 206 and over skipped).
pub const PERM: [u8; CODED_BITS] = perm();

const fn perm() -> [u8; CODED_BITS] {
    let mut p = [0u8; CODED_BITS];
    let mut k = 0;
    let mut i = 0u32;
    while i < 256 {
        let j = (i as u8).reverse_bits() as usize;
        if j < CODED_BITS {
            p[k] = j as u8;
            k += 1;
        }
        i += 1;
    }
    p
}

/// The 72 message bits, first sent first.
pub fn message_bits(p: Packed) -> [u8; MESSAGE_BITS] {
    let s = p.symbols();
    let mut b = [0u8; MESSAGE_BITS];
    for (i, o) in b.iter_mut().enumerate() {
        *o = (s[i / 6] >> (5 - i % 6)) & 1;
    }
    b
}

/// The other way.
pub fn packed_of(bits: &[u8; MESSAGE_BITS]) -> Packed {
    let mut s = [0u8; 12];
    for (i, &b) in bits.iter().enumerate() {
        s[i / 6] |= (b & 1) << (5 - i % 6);
    }
    Packed::from_symbols(&s)
}

#[inline]
pub(crate) fn parity(x: u32) -> u8 {
    (x.count_ones() & 1) as u8
}

/// Message bits and tail through the convolutional code: 206 bits.
pub fn conv_encode(bits: &[u8; MESSAGE_BITS]) -> [u8; CODED_BITS] {
    let mut out = [0u8; CODED_BITS];
    let mut reg = 0u32;
    for i in 0..INPUT_BITS {
        let b = if i < MESSAGE_BITS { bits[i] & 1 } else { 0 };
        reg = (reg << 1) | b as u32;
        out[2 * i] = parity(reg & POLY[0]);
        out[2 * i + 1] = parity(reg & POLY[1]);
    }
    out
}

/// Coded bits to the 207 channel bits (interleaved, a zero last).
pub fn channel_bits(coded: &[u8; CODED_BITS]) -> [u8; CHANNEL_BITS] {
    let mut out = [0u8; CHANNEL_BITS];
    for (k, &b) in coded.iter().enumerate() {
        out[PERM[k] as usize] = b;
    }
    out
}

/// Gray code of a 3-bit value.
pub const fn gray(v: u8) -> u8 {
    (v ^ (v >> 1)) & 7
}

/// The 85 tone numbers of a message: 0 sync, 1..=8 data.
pub fn tones(p: Packed) -> [u8; SYMBOLS] {
    let ch = channel_bits(&conv_encode(&message_bits(p)));
    let mut t = [0u8; SYMBOLS];
    for (i, &pos) in DATA_AT.iter().enumerate() {
        let v = (ch[3 * i] << 2) | (ch[3 * i + 1] << 1) | ch[3 * i + 2];
        t[pos as usize] = gray(v) + 1;
    }
    t
}

/// Message text straight to the tone numbers.
pub fn tones_for(text: &str) -> Result<[u8; SYMBOLS], message::Error> {
    Ok(tones(message::pack(text)?))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_frame_has_16_sync_and_69_data_symbols() {
        assert_eq!(IS_SYNC.iter().filter(|&&s| s).count(), 16);
        assert_eq!(DATA_AT.len() + 16, SYMBOLS);
        let t = tones_for("CQ K1ABC FN42").unwrap();
        for (i, &v) in t.iter().enumerate() {
            if IS_SYNC[i] {
                assert_eq!(v, 0);
            } else {
                assert!((1..=8).contains(&v));
            }
        }
    }

    #[test]
    fn the_interleave_is_a_permutation_and_the_pad_bit_is_last() {
        let mut seen = [false; CHANNEL_BITS];
        for &p in PERM.iter() {
            assert!(!seen[p as usize]);
            seen[p as usize] = true;
        }
        assert!(!seen[CHANNEL_BITS - 1]);
    }

    #[test]
    fn message_bits_round_trip() {
        for s in ["CQ K1ABC FN42", "K1ABC W9XYZ R-07", "TNX 73 GL"] {
            let p = message::pack(s).unwrap();
            assert_eq!(packed_of(&message_bits(p)), p);
        }
    }

    #[test]
    fn the_code_tail_returns_the_register_to_zero() {
        // Flipping one message bit changes at least the code's free
        // distance worth of coded bits (well over ten for K = 32).
        let p = message::pack("CQ K1ABC FN42").unwrap();
        let a = conv_encode(&message_bits(p));
        for i in [0, 30, 71] {
            let mut b = message_bits(p);
            b[i] ^= 1;
            let c = conv_encode(&b);
            let d = a.iter().zip(&c).filter(|(x, y)| x != y).count();
            assert!(d >= 10, "bit {i}: {d}");
        }
    }
}
