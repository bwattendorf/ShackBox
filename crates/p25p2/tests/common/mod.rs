//! A test-only P25 Phase 2 encoder. It builds bursts and superframes the
//! same way this crate's decoder reads them, so the tests check the decoder
//! against a controlled, independent construction. All values are made up
//! (no real system); nothing here is transmitted. Not a reference encoder:
//! it exists only to exercise the decoder.

#![allow(dead_code)]

use p25p2::burst::{self, DIBITS};
use p25p2::scramble::Scrambler;
use p25p2::{crc, fec, rs};

/// Put a dibit (0..3) at symbol `s`, MSB-first bit order inside the symbol.
fn put(buf: &mut [u8; DIBITS], s: usize, d: u8) {
    if s < DIBITS {
        buf[s] = d & 3;
    }
}

/// Place the 8 DUID bits at the DUID symbols.
fn place_duid(buf: &mut [u8; DIBITS], value: u8) {
    let bits = fec::duid_encode(value);
    for (i, &s) in burst::DUID_SYMS.iter().enumerate() {
        put(buf, s, (bits[2 * i] << 1) | bits[2 * i + 1]);
    }
}

/// Place a 40-bit ISCH field split into its two halves: the first half
/// (high 20 bits) goes to the previous burst's tail symbols 170..179, the
/// second half (low 20 bits) to this burst's head symbols 0..9. Here we
/// place the whole field within one buffer's head+tail for a single-burst
/// construction is not meaningful, so callers that care use `place_isch`.
pub fn place_isch_second_half(buf: &mut [u8; DIBITS], field: u64) {
    let mut bits = [0u8; fec::ISCH_BITS];
    fec::isch_unpack(field, &mut bits);
    // second half = bits[20..40] -> symbols 0..9
    let mut i = 20;
    for s in 0..=9 {
        put(buf, s, (bits[i] << 1) | bits[i + 1]);
        i += 2;
    }
}

/// Place the first half of `field` into this buffer's tail (symbols
/// 170..179), i.e. it is the opening ISCH of the *next* burst.
pub fn place_isch_first_half(buf: &mut [u8; DIBITS], field: u64) {
    let mut bits = [0u8; fec::ISCH_BITS];
    fec::isch_unpack(field, &mut bits);
    let mut i = 0;
    for s in 170..=179 {
        put(buf, s, (bits[i] << 1) | bits[i + 1]);
        i += 2;
    }
}

/// Place `n` hexbits into the payload symbols, in the same order the decoder
/// reads them (skipping DUID and, for FACCH, the sync span).
fn place_hexbits(buf: &mut [u8; DIBITS], hexbits: &[u8], is_facch: bool) {
    let mut idx = 0usize; // which hexbit
    let mut within = 0u32; // dibits placed into the current hexbit (0..3)
    for s in burst::PAYLOAD_FIRST..=burst::PAYLOAD_LAST {
        if burst::DUID_SYMS.contains(&s) {
            continue;
        }
        if is_facch
            && (*burst::FACCH_SYNC_SYMS.start()..=*burst::FACCH_SYNC_SYMS.end()).contains(&s)
        {
            continue;
        }
        if idx >= hexbits.len() {
            break;
        }
        let h = hexbits[idx];
        let shift = 4 - 2 * within; // 4,2,0 -> top, middle, bottom dibit
        put(buf, s, (h >> shift) & 3);
        within += 1;
        if within == 3 {
            within = 0;
            idx += 1;
        }
    }
}

/// Build an unscrambled signalling burst (DUID = SACCH or FACCH) carrying
/// `payload_bits` (168 for SACCH, 144 for FACCH), MSB first. Adds the CRC-12
/// and the Reed-Solomon parity.
pub fn signalling_burst(duid: u8, payload_bits: &[u8], is_facch: bool) -> [u8; DIBITS] {
    let mut buf = [0u8; DIBITS];
    place_duid(&mut buf, duid);
    // append CRC-12
    let c = crc::crc12(payload_bits);
    let total = payload_bits.len() + 12;
    let mut bits = [0u8; 180];
    bits[..payload_bits.len()].copy_from_slice(payload_bits);
    for i in 0..12 {
        bits[payload_bits.len() + i] = ((c >> (11 - i)) & 1) as u8;
    }
    // pack into k hexbits (6 bits each, MSB first)
    let k = total / 6;
    let mut data = [0u8; 30];
    for i in 0..k {
        let mut h = 0u8;
        for b in 0..6 {
            h = (h << 1) | (bits[i * 6 + b] & 1);
        }
        data[i] = h;
    }
    let punct = if is_facch { 9 } else { 6 };
    let mut tx = [0u8; 52];
    let n = rs::encode_block(&data[..k], punct, &mut tx);
    place_hexbits(&mut buf, &tx[..n], is_facch);
    buf
}

/// Build an unscrambled voice burst with `frames` (each 72 bits). DUID 4V
/// for four frames, 2V for two.
pub fn voice_burst(duid: u8, frames: &[[u8; 72]]) -> [u8; DIBITS] {
    let mut buf = [0u8; DIBITS];
    place_duid(&mut buf, duid);
    for (i, f) in frames.iter().enumerate() {
        if i >= burst::VOICE_STARTS.len() {
            break;
        }
        let start = burst::VOICE_STARTS[i];
        for k in 0..burst::VOICE_FRAME_DIBITS {
            put(&mut buf, start + k, (f[2 * k] << 1) | f[2 * k + 1]);
        }
    }
    buf
}

/// Scramble a burst in place for its position `burst_index` in a superframe,
/// with a freshly-restarted scrambler advanced to that burst.
pub fn scramble_for(
    buf: &mut [u8; DIBITS],
    burst_index: usize,
    wacn: u32,
    sysid: u16,
    color: u16,
    is_facch: bool,
) {
    let mut scr = Scrambler::new(wacn, sysid, color);
    scr.restart();
    scr.skip(burst_index * p25p2::scramble::BURST_SCRAMBLE_BITS);
    burst::scramble(buf, &mut scr, is_facch);
}

/// A tiny deterministic PRNG for repeatable tests.
pub struct Rng(pub u64);
impl Rng {
    pub fn next(&mut self) -> u64 {
        let mut x = self.0;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        self.0 = x;
        x
    }
    pub fn bit(&mut self) -> u8 {
        (self.next() & 1) as u8
    }
    pub fn below(&mut self, n: usize) -> usize {
        (self.next() % n as u64) as usize
    }
    pub fn bits(&mut self, out: &mut [u8]) {
        for b in out.iter_mut() {
            *b = self.bit();
        }
    }
}
