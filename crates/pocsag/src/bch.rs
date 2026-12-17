//! POCSAG codewords: BCH(31,21) with generator x^10 + x^9 + x^8 + x^6 +
//! x^5 + x^3 + 1, then an even parity bit over all 32.
//!
//! Bit 31 (sent first) is the codeword's first bit; bits 31..11 carry the
//! 21 information bits, 10..1 the check bits, 0 the parity.

/// The generator polynomial (11 bits).
const GEN: u32 = 0x769;

/// The 10 check bits of 21 information bits.
fn check(info: u32) -> u32 {
    let mut r = (info & 0x1F_FFFF) << 10;
    for k in (10..31).rev() {
        if r & (1 << k) != 0 {
            r ^= GEN << (k - 10);
        }
    }
    r & 0x3FF
}

/// A full codeword (with check and parity bits) from 21 information bits.
pub fn encode(info: u32) -> u32 {
    let cw = ((info & 0x1F_FFFF) << 11) | (check(info) << 1);
    cw | (cw.count_ones() & 1)
}

/// Syndrome of the 31-bit BCH part (0 when it is a codeword).
fn syndrome(cw: u32) -> u32 {
    let mut r = (cw >> 1) & 0x7FFF_FFFF;
    for k in (10..31).rev() {
        if r & (1 << k) != 0 {
            r ^= GEN << (k - 10);
        }
    }
    r & 0x3FF
}

/// Correct a received codeword: `Some((codeword, bits_fixed))` with up to
/// two wrong bits put right (the parity bit counted as one), `None` if it
/// has more errors than that can find.
pub fn correct(cw: u32) -> Option<(u32, u32)> {
    let parity_ok = cw.count_ones() & 1 == 0;
    let s = syndrome(cw);
    if s == 0 {
        return Some(if parity_ok { (cw, 0) } else { (cw ^ 1, 1) });
    }
    // One error in the BCH part (bits 1..31).
    for i in 1..32 {
        let t = cw ^ (1 << i);
        if syndrome(t) == 0 {
            return Some(if parity_ok { (t ^ 1, 2) } else { (t, 1) });
        }
    }
    // Two errors in the BCH part: the parity must then look right.
    if !parity_ok {
        return None;
    }
    for i in 1..32 {
        for j in (i + 1)..32 {
            let t = cw ^ (1 << i) ^ (1 << j);
            if syndrome(t) == 0 {
                return Some((t, 2));
            }
        }
    }
    None
}
