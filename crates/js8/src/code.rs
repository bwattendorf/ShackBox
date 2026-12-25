//! The JS8 frame code: CRC-12, LDPC(174,87) encoding, and the 79 tones.
//!
//! A frame is 72 message bits (twelve 6-bit characters of the 64-character
//! frame alphabet) and a 3-bit frame type. The 87-bit payload is those 75
//! bits and a 12-bit CRC; the codeword is the 87 parity bits, then the 87
//! payload bits. Tones: Costas at 0..7, the parity bits at 7..36, Costas at
//! 36..43, the payload at 43..72, Costas at 72..79; three bits a tone, most
//! significant first. As JS8Core's `legacy_encode`, `crc12` and `crc_ok`
//! (`src/decoder/legacy_decoder.cpp`, `src/decoder/ldpc.cpp`, MIT).

use crate::tables::{BIT_CHECKS, PARITY_ROWS};
use crate::{Submode, DATA_AT, PARITY_AT, SYMBOLS, SYNC_AT};

/// Coded bits, payload bits and parity checks.
pub const N: usize = 174;
pub const K: usize = 87;
pub const M: usize = 87;

/// The frame alphabet: 6-bit values to characters (JS8Core `kAlphabet`).
pub const ALPHABET: &[u8; 64] = b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz-+";

/// Frame type bits: the first frame of a message, the last, and fast data
/// (the whole frame is JSC text).
pub const FIRST: u8 = 1;
pub const LAST: u8 = 2;
pub const FAST: u8 = 4;

/// One frame: 72 message bits (most significant first) and its 3 type bits.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub struct Frame {
    pub bits: [u8; 9],
    pub kind: u8,
}

impl Frame {
    /// Bit `i` (0..72) of the message.
    pub fn bit(&self, i: usize) -> bool {
        (self.bits[i / 8] >> (7 - i % 8)) & 1 != 0
    }

    /// `n` bits from `at`, as a number.
    pub fn field(&self, at: usize, n: usize) -> u64 {
        let mut v = 0u64;
        for i in at..at + n {
            v = (v << 1) | self.bit(i) as u64;
        }
        v
    }

    /// The frame from 72 bits given as a number of 64 and one of 8 (as
    /// JS8Core's `pack72bits(value, rem)`).
    pub fn from_parts(value: u64, rem: u8, kind: u8) -> Frame {
        let mut bits = [0u8; 9];
        bits[..8].copy_from_slice(&value.to_be_bytes());
        bits[8] = rem;
        Frame {
            bits,
            kind: kind & 7,
        }
    }

    /// The twelve characters JS8 shows for this frame's 72 bits.
    pub fn text(&self) -> [u8; 12] {
        let mut t = [0u8; 12];
        for (i, c) in t.iter_mut().enumerate() {
            *c = ALPHABET[self.field(6 * i, 6) as usize];
        }
        t
    }

    /// The frame from its twelve characters (only the first twelve are read,
    /// as JS8Core's decoders do); `None` if one is outside the alphabet.
    pub fn from_text(s: &[u8], kind: u8) -> Option<Frame> {
        if s.len() < 12 {
            return None;
        }
        let mut f = Frame {
            bits: [0; 9],
            kind: kind & 7,
        };
        for (i, &c) in s[..12].iter().enumerate() {
            let v = ALPHABET.iter().position(|&a| a == c)? as u8;
            for b in 0..6 {
                let k = 6 * i + b;
                f.bits[k / 8] |= ((v >> (5 - b)) & 1) << (7 - k % 8);
            }
        }
        Some(f)
    }
}

/// JS8's CRC-12: polynomial 0xC06 over the bytes (MSB first), final XOR 42.
pub fn crc12(data: &[u8]) -> u16 {
    let mut rem: u16 = 0;
    for &byte in data {
        for bit in (0..8).rev() {
            let feedback = rem & 0x0800 != 0;
            rem = ((rem << 1) | ((byte >> bit) & 1) as u16) & 0x0FFF;
            if feedback {
                rem ^= 0x0C06;
            }
        }
    }
    rem ^ 42
}

/// The 87 payload bits of a frame, in 11 bytes (last bit unused): the 72
/// message bits, the 3 type bits, the CRC over the 11 bytes with the CRC
/// bits zero.
pub fn payload(f: &Frame) -> [u8; 11] {
    let mut b = [0u8; 11];
    b[..9].copy_from_slice(&f.bits);
    b[9] = (f.kind & 7) << 5;
    let crc = crc12(&b);
    b[9] |= ((crc >> 7) & 0x1F) as u8;
    b[10] = ((crc & 0x7F) << 1) as u8;
    b
}

/// The frame in a payload, if its CRC matches.
pub fn check(p: &[u8; 11]) -> Option<Frame> {
    let got = (((p[9] & 0x1F) as u16) << 7) | (p[10] >> 1) as u16;
    let mut b = *p;
    b[9] &= 0xE0;
    b[10] = 0;
    if crc12(&b) != got {
        return None;
    }
    let mut bits = [0u8; 9];
    bits.copy_from_slice(&p[..9]);
    Some(Frame {
        bits,
        kind: p[9] >> 5,
    })
}

const fn hex(c: u8) -> u8 {
    match c {
        b'0'..=b'9' => c - b'0',
        b'a'..=b'f' => c - b'a' + 10,
        b'A'..=b'F' => c - b'A' + 10,
        _ => 0,
    }
}

/// The generator's parity rows as 87 bits each in 11 bytes (MSB first).
const fn parity_matrix() -> [[u8; 11]; M] {
    let mut m = [[0u8; 11]; M];
    let mut r = 0;
    while r < M {
        let s = PARITY_ROWS[r].as_bytes();
        let mut col = 0;
        while col < K {
            let v = hex(s[col / 4]);
            if (v >> (3 - col % 4)) & 1 != 0 {
                m[r][col / 8] |= 1 << (7 - col % 8);
            }
            col += 1;
        }
        r += 1;
    }
    m
}

pub const PARITY: [[u8; 11]; M] = parity_matrix();

/// For each check, its bits (`CHECK_BITS[m][..CHECK_LEN[m]]`, in bit
/// order), derived from [`BIT_CHECKS`] as JS8Core derives `kCheckNodes`.
const fn check_nodes() -> ([[u8; 7]; M], [u8; M]) {
    let mut bits = [[0u8; 7]; M];
    let mut len = [0u8; M];
    let mut n = 0;
    while n < N {
        let mut k = 0;
        while k < 3 {
            let m = BIT_CHECKS[n][k] as usize;
            bits[m][len[m] as usize] = n as u8;
            len[m] += 1;
            k += 1;
        }
        n += 1;
    }
    (bits, len)
}

const NODES: ([[u8; 7]; M], [u8; M]) = check_nodes();
pub const CHECK_BITS: [[u8; 7]; M] = NODES.0;
pub const CHECK_LEN: [u8; M] = NODES.1;

/// The 174 code bits (one per byte, 0 or 1) of a payload: parity, then the
/// payload.
pub fn codeword(p: &[u8; 11]) -> [u8; N] {
    let mut cw = [0u8; N];
    for (i, row) in PARITY.iter().enumerate() {
        let mut ones = 0u32;
        for (a, b) in row.iter().zip(p) {
            ones += (a & b).count_ones();
        }
        cw[i] = (ones & 1) as u8;
    }
    for j in 0..K {
        cw[K + j] = (p[j / 8] >> (7 - j % 8)) & 1;
    }
    cw
}

/// Parity checks that fail for these hard bits.
pub fn failed_checks(bits: &[u8; N]) -> usize {
    let mut n = 0;
    for (row, &len) in CHECK_BITS.iter().zip(&CHECK_LEN) {
        let mut x = 0;
        for &i in &row[..len as usize] {
            x ^= bits[i as usize];
        }
        n += x as usize;
    }
    n
}

/// The payload bits of a codeword, packed into 11 bytes.
pub fn payload_of(cw: &[u8; N]) -> [u8; 11] {
    let mut p = [0u8; 11];
    for j in 0..K {
        p[j / 8] |= (cw[K + j] & 1) << (7 - j % 8);
    }
    p
}

/// The channel symbol carrying code bits `3k .. 3k+3`.
pub const fn data_symbol(k: usize) -> usize {
    if k < 29 {
        PARITY_AT + k
    } else {
        DATA_AT + k - 29
    }
}

/// The 79 tones (0..=7) of a frame in a submode.
pub fn tones(sub: Submode, f: &Frame) -> [u8; SYMBOLS] {
    let cw = codeword(&payload(f));
    let mut t = [0u8; SYMBOLS];
    for (b, &at) in SYNC_AT.iter().enumerate() {
        t[at..at + 7].copy_from_slice(&sub.costas()[b]);
    }
    for k in 0..N / 3 {
        t[data_symbol(k)] = (cw[3 * k] << 2) | (cw[3 * k + 1] << 1) | cw[3 * k + 2];
    }
    t
}
