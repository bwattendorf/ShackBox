//! dPMR channel coding (ETSI TS 102 658 clause 7, TS 102 490 clause 7):
//! CRC7 / CRC8, the shortened (12,8) Hamming code, the x^9 + x^5 + 1
//! scrambler, the 12 x 6 and 12 x 10 interleavers, and the CCH, MI/HI and
//! END field codings built from them.
//!
//! Bits are `u8` values 0 or 1, first transmitted first. Where the
//! standard does not say (CRC start value and bit order, which register
//! stage of the scrambler is the output), the choice made here is written
//! next to the code; none of it has been checked against a real dPMR
//! transmission.

/// CRC with polynomial `poly` (without the x^n term) of `n` bits over
/// `bits`, most significant (first) bit first, register starting at 0.
/// ASSUMPTION: start value 0 and no final inversion (the standard gives
/// only the polynomials).
fn crc(bits: &[u8], n: u32, poly: u16) -> u16 {
    let top = 1u16 << (n - 1);
    let mask = (1u16 << n) - 1;
    let mut r: u16 = 0;
    for &b in bits {
        let fb = ((r & top) != 0) ^ (b & 1 != 0);
        r = (r << 1) & mask;
        if fb {
            r ^= poly;
        }
    }
    r
}

/// CRC7, x^7 + x^3 + 1 (CCH and END).
pub fn crc7(bits: &[u8]) -> u8 {
    crc(bits, 7, 0x09) as u8
}

/// CRC8, x^8 + x^2 + x + 1 (MI, HI, appended data).
pub fn crc8(bits: &[u8]) -> u8 {
    crc(bits, 8, 0x07) as u8
}

/// The four Hamming parity bits of a data byte: the remainder of
/// d(x) * x^4 divided by x^4 + x + 1. This reproduces every row of the
/// generator matrix in TS 102 658 table 7.2 (row 1, X7 alone: 1110 = x^11
/// mod g; row 8: 0011 = x^4 mod g).
pub fn hamming_parity(d: u8) -> u8 {
    let mut r: u16 = u16::from(d) << 4;
    for i in (4..12).rev() {
        if r & (1 << i) != 0 {
            r ^= 0b1_0011 << (i - 4);
        }
    }
    (r & 0xF) as u8
}

/// Byte to its 12-bit block: X7..X0 then C3..C0.
pub fn hamming_encode(d: u8) -> u16 {
    (u16::from(d) << 4) | u16::from(hamming_parity(d))
}

/// Syndrome of each single-bit error, by position (bit 11 = X7 .. bit 0 =
/// C0): x^pos mod g. All twelve are distinct and non-zero.
fn syndrome_of_bit(pos: u32) -> u8 {
    let mut r: u16 = 1 << pos;
    for i in (4..12).rev() {
        if r & (1 << i) != 0 {
            r ^= 0b1_0011 << (i - 4);
        }
    }
    (r & 0xF) as u8
}

/// Decode a 12-bit block: the byte, and whether a bit was corrected.
/// `None` when the syndrome matches no single error (two or more).
pub fn hamming_decode(w: u16) -> Option<(u8, bool)> {
    let d = (w >> 4) as u8;
    let s = hamming_parity(d) ^ (w & 0xF) as u8;
    if s == 0 {
        return Some((d, false));
    }
    let pos = (0..12).find(|&p| syndrome_of_bit(p) == s)?;
    let fixed = w ^ (1 << pos);
    Some(((fixed >> 4) as u8, true))
}

/// The scrambling sequence, x^9 + x^5 + 1, all ones at the start of each
/// block. ASSUMPTION: Fibonacci form; each step outputs s9 XOR s5, which is
/// also shifted in at s1 (the standard's figure does not settle which
/// stage is the output; this is the usual PN9 reading of it).
#[derive(Clone, Copy, Debug)]
pub struct Scrambler(u16);

impl Default for Scrambler {
    fn default() -> Self {
        Self::new()
    }
}

impl Scrambler {
    pub const fn new() -> Self {
        Scrambler(0x1FF)
    }
    pub fn next_bit(&mut self) -> u8 {
        let s9 = (self.0 >> 8) & 1;
        let s5 = (self.0 >> 4) & 1;
        let z = (s9 ^ s5) as u8;
        self.0 = ((self.0 << 1) | u16::from(z)) & 0x1FF;
        z
    }
    /// XOR a block with the sequence from the start.
    pub fn apply(bits: &mut [u8]) {
        let mut s = Scrambler::new();
        for b in bits.iter_mut() {
            *b ^= s.next_bit();
        }
    }
}

/// Transmit interleave for a 12-row matrix with `cols` columns: written in
/// columns, read in rows (output k = row * cols + col takes input
/// col * 12 + row).
pub fn interleave(input: &[u8], out: &mut [u8], cols: usize) {
    for (k, o) in out.iter_mut().enumerate().take(12 * cols) {
        let (r, c) = (k / cols, k % cols);
        *o = input.get(c * 12 + r).copied().unwrap_or(0);
    }
}

/// Receive de-interleave (inverse of [`interleave`]).
pub fn deinterleave(input: &[u8], out: &mut [u8], cols: usize) {
    for (k, &b) in input.iter().enumerate().take(12 * cols) {
        let (r, c) = (k / cols, k % cols);
        if let Some(o) = out.get_mut(c * 12 + r) {
            *o = b;
        }
    }
}

fn put_bits(out: &mut [u8], at: usize, v: u32, n: usize) {
    for i in 0..n {
        if let Some(o) = out.get_mut(at + i) {
            *o = ((v >> (n - 1 - i)) & 1) as u8;
        }
    }
}

/// Read `n` bits (first = most significant) from `b` at `at`.
pub fn get_bits(b: &[u8], at: usize, n: usize) -> u32 {
    let mut v = 0u32;
    for i in 0..n {
        v = (v << 1) | u32::from(b.get(at + i).copied().unwrap_or(0) & 1);
    }
    v
}

/// Hamming-encode `bytes` (as bits) into consecutive 12-bit blocks.
fn blocks_encode(bits: &[u8], out: &mut [u8]) {
    for (i, chunk) in bits.chunks(8).enumerate() {
        let d = get_bits(chunk, 0, 8) as u8;
        put_bits(out, i * 12, u32::from(hamming_encode(d)), 12);
    }
}

/// Decode consecutive 12-bit blocks into bits. Returns (corrected, failed)
/// block counts.
fn blocks_decode(coded: &[u8], out: &mut [u8]) -> (u32, u32) {
    let (mut fixed, mut bad) = (0, 0);
    for (i, chunk) in coded.chunks(12).enumerate() {
        let w = get_bits(chunk, 0, 12) as u16;
        let d = match hamming_decode(w) {
            Some((d, f)) => {
                fixed += u32::from(f);
                d
            }
            None => {
                bad += 1;
                (w >> 4) as u8
            }
        };
        put_bits(out, i * 8, u32::from(d), 8);
    }
    (fixed, bad)
}

/// Result of decoding a coded field.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Decoded<const N: usize> {
    /// The information bits (without the CRC).
    pub bits: [u8; N],
    pub crc_ok: bool,
    /// Hamming blocks with one bit corrected.
    pub corrected: u32,
    /// Hamming blocks with more errors than the code can correct.
    pub uncorrectable: u32,
}

/// CCH: 41 bits -> CRC7 -> 48 -> 6 x (12,8) -> 72 -> 12 x 6 interleave ->
/// scramble.
pub fn cch_encode(info: &[u8; 41]) -> [u8; 72] {
    let mut b = [0u8; 48];
    b[..41].copy_from_slice(info);
    put_bits(&mut b, 41, u32::from(crc7(info)), 7);
    let mut c = [0u8; 72];
    blocks_encode(&b, &mut c);
    let mut o = [0u8; 72];
    interleave(&c, &mut o, 6);
    Scrambler::apply(&mut o);
    o
}

pub fn cch_decode(rx: &[u8; 72]) -> Decoded<41> {
    let mut s = *rx;
    Scrambler::apply(&mut s);
    let mut c = [0u8; 72];
    deinterleave(&s, &mut c, 6);
    let mut b = [0u8; 48];
    let (corrected, uncorrectable) = blocks_decode(&c, &mut b);
    let mut bits = [0u8; 41];
    bits.copy_from_slice(&b[..41]);
    let crc_ok = crc7(&bits) == get_bits(&b, 41, 7) as u8;
    Decoded {
        bits,
        crc_ok,
        corrected,
        uncorrectable,
    }
}

/// MI / HI: 72 bits -> CRC8 -> 80 -> 10 x (12,8) -> 120 -> 12 x 10
/// interleave -> scramble.
pub fn mi_encode(info: &[u8; 72]) -> [u8; 120] {
    let mut b = [0u8; 80];
    b[..72].copy_from_slice(info);
    put_bits(&mut b, 72, u32::from(crc8(info)), 8);
    let mut c = [0u8; 120];
    blocks_encode(&b, &mut c);
    let mut o = [0u8; 120];
    interleave(&c, &mut o, 10);
    Scrambler::apply(&mut o);
    o
}

pub fn mi_decode(rx: &[u8; 120]) -> Decoded<72> {
    let mut s = *rx;
    Scrambler::apply(&mut s);
    let mut c = [0u8; 120];
    deinterleave(&s, &mut c, 10);
    let mut b = [0u8; 80];
    let (corrected, uncorrectable) = blocks_decode(&c, &mut b);
    let mut bits = [0u8; 72];
    bits.copy_from_slice(&b[..72]);
    let crc_ok = crc8(&bits) == get_bits(&b, 72, 8) as u8;
    Decoded {
        bits,
        crc_ok,
        corrected,
        uncorrectable,
    }
}

/// END: 17 bits -> CRC7 -> 24 -> 3 x (12,8) -> 36, sent twice -> 72 ->
/// scramble. ASSUMPTION: the scrambler runs once over all 72 bits (TS 102
/// 658 clause 7.7); TS 102 490 says "each block of 36 bits is scrambled",
/// which would restart it at bit 36. Both readings are decoded: the copy
/// that passes its CRC wins.
pub fn end_encode(info: &[u8; 17]) -> [u8; 72] {
    let mut b = [0u8; 24];
    b[..17].copy_from_slice(info);
    put_bits(&mut b, 17, u32::from(crc7(info)), 7);
    let mut c = [0u8; 72];
    blocks_encode(&b, &mut c[..36]);
    let (first, second) = c.split_at_mut(36);
    second.copy_from_slice(first);
    Scrambler::apply(&mut c);
    c
}

pub fn end_decode(rx: &[u8; 72]) -> Decoded<17> {
    let mut best: Option<Decoded<17>> = None;
    for restart in [false, true] {
        let mut s = *rx;
        if restart {
            let (a, b) = s.split_at_mut(36);
            Scrambler::apply(a);
            Scrambler::apply(b);
        } else {
            Scrambler::apply(&mut s);
        }
        for copy in s.chunks(36) {
            let mut b = [0u8; 24];
            let (corrected, uncorrectable) = blocks_decode(copy, &mut b);
            let mut bits = [0u8; 17];
            bits.copy_from_slice(&b[..17]);
            let crc_ok = crc7(&bits) == get_bits(&b, 17, 7) as u8;
            let d = Decoded {
                bits,
                crc_ok,
                corrected,
                uncorrectable,
            };
            // Prefer a copy that passes its CRC, then one with fewer
            // uncorrectable and then fewer corrected blocks.
            let rank = |x: &Decoded<17>| (!x.crc_ok, x.uncorrectable, x.corrected);
            if best.as_ref().is_none_or(|b| rank(&d) < rank(b)) {
                best = Some(d);
            }
        }
    }
    best.unwrap_or(Decoded {
        bits: [0; 17],
        crc_ok: false,
        corrected: 0,
        uncorrectable: 0,
    })
}

/// Bits of a value, most significant first, into `out` at `at`.
pub fn set_bits(out: &mut [u8], at: usize, v: u32, n: usize) {
    put_bits(out, at, v, n);
}
