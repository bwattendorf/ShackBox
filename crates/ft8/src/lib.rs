//! FT8 for ShackBox.
//!
//! - [`message`]: the 77-bit payload (standard calls and grid or report,
//!   free text).
//! - this module: CRC-14, the (174,91) LDPC code, and the 79 channel
//!   symbols of a payload.
//! - [`ldpc`]: belief-propagation decoding.
//! - [`rx`]: the receiver; [`ft4`]: FT4 (the same code and messages,
//!   4-GFSK, 7.5 s cycles), receive only.
//!
//! FT8 is 8-FSK at 6.25 baud (0.16 s a symbol, tones 6.25 Hz apart, 50 Hz
//! wide), in 15-second slots that start on a multiple of 15 s of UTC time.
//! The symbols are 7 of Costas sync, 29 of data, 7 of sync, 29 of data and
//! 7 of sync. Each data symbol carries three code bits, Gray coded.
//!
//! The protocol's constants and tables are from the public description
//! (Franke, Somerville, Taylor, "The FT4 and FT8 Communication Protocols",
//! QEX 2020) and from kgoba/ft8_lib (MIT), listed in docs/PROVENANCE.md.
//!
//! `no_std`, no allocation.
#![cfg_attr(not(test), no_std)]

pub mod ft4;
pub mod ldpc;
pub mod message;
pub mod modulator;
pub mod pick;
pub mod qso;
pub mod rx;
pub mod tables;

/// Channel symbols in a transmission.
pub const SYMBOLS: usize = 79;
/// Symbol length, seconds.
pub const SYMBOL_S: f32 = 0.160;
/// Tone spacing, Hz (the symbol rate).
pub const TONE_HZ: f32 = 6.25;
/// Slot length, seconds.
pub const SLOT_S: u32 = 15;
/// Code bits and payload bits.
pub const N: usize = 174;
pub const K: usize = 91;

/// The 7-symbol Costas sync pattern.
pub const COSTAS: [u8; 7] = [3, 1, 4, 0, 6, 5, 2];
/// Code bits (three, as a number) to tone number.
pub const GRAY: [u8; 8] = [0, 1, 3, 2, 5, 6, 4, 7];

/// Start of each sync block in the 79 symbols.
pub const SYNC_AT: [usize; 3] = [0, 36, 72];

const CRC_POLY: u16 = 0x2757;

/// The 14-bit CRC of the first `bits` bits of `data` (MSB first).
pub fn crc14(data: &[u8], bits: usize) -> u16 {
    let mut rem: u16 = 0;
    for i in 0..bits {
        if i % 8 == 0 {
            rem ^= (data[i / 8] as u16) << 6;
        }
        rem = if rem & 0x2000 != 0 {
            (rem << 1) ^ CRC_POLY
        } else {
            rem << 1
        };
    }
    rem & 0x3FFF
}

/// 77 payload bits plus their 14-bit CRC, as 91 bits in 12 bytes. The CRC is
/// taken over the payload extended with zeros to 82 bits.
pub fn add_crc(payload: &[u8; 10]) -> [u8; 12] {
    let mut a = [0u8; 12];
    a[..10].copy_from_slice(payload);
    a[9] &= 0xF8;
    a[10] = 0;
    let c = crc14(&a, 82);
    a[9] |= (c >> 11) as u8;
    a[10] = (c >> 3) as u8;
    a[11] = (c << 5) as u8;
    a
}

/// Does this 91-bit block (12 bytes) carry a matching CRC? On success the
/// 77-bit payload (10 bytes, last 3 bits zero) is returned.
pub fn check_crc(a91: &[u8; 12]) -> Option<[u8; 10]> {
    let got = ((a91[9] as u16 & 0x07) << 11) | ((a91[10] as u16) << 3) | (a91[11] as u16 >> 5);
    let mut a = *a91;
    a[9] &= 0xF8;
    a[10] = 0;
    a[11] = 0;
    if crc14(&a, 82) != got {
        return None;
    }
    let mut p = [0u8; 10];
    p.copy_from_slice(&a[..10]);
    Some(p)
}

/// The 174 code bits (one per byte, 0 or 1): the 91 message bits, then 83
/// parity bits.
pub fn codeword(a91: &[u8; 12]) -> [u8; N] {
    let mut cw = [0u8; N];
    for (i, b) in cw[..K].iter_mut().enumerate() {
        *b = (a91[i / 8] >> (7 - i % 8)) & 1;
    }
    for (i, row) in tables::GENERATOR.iter().enumerate() {
        let mut ones = 0u32;
        for (m, g) in a91.iter().zip(row) {
            ones += (m & g).count_ones();
        }
        cw[K + i] = (ones & 1) as u8;
    }
    cw
}

/// The 79 tones (0..=7) of a payload.
pub fn symbols(payload: &[u8; 10]) -> [u8; SYMBOLS] {
    let cw = codeword(&add_crc(payload));
    let mut s = [0u8; SYMBOLS];
    let mut bit = 0;
    for (i, t) in s.iter_mut().enumerate() {
        if let Some(&start) = SYNC_AT.iter().find(|&&a| i >= a && i < a + 7) {
            *t = COSTAS[i - start];
        } else {
            let v = (cw[bit] << 2) | (cw[bit + 1] << 1) | cw[bit + 2];
            bit += 3;
            *t = GRAY[v as usize];
        }
    }
    s
}
