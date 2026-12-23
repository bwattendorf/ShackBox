//! One Phase 2 burst: 180 dibits (symbols), 30 ms. The layout, from public
//! descriptions of TIA-102.BBAB/BBAC:
//!
//! - symbols 0..9: the second half of this burst's opening ISCH (20 bits);
//! - symbols 170..179: the first half of the next burst's ISCH (20 bits);
//! - symbols 10, 47, 132, 169: the DUID (8 bits), not scrambled;
//! - symbols 79..99: the FACCH sync (S-OEMI), present and unscrambled only
//!   on FACCH bursts;
//! - everything else from 11..168: payload (voice frames and ESS, or the
//!   RS-coded signalling hexbits).
//!
//! The data scrambler ([`crate::scramble`]) runs 360 bits (180 symbols) per
//! burst but leaves the ISCH, DUID and FACCH sync untouched.
//!
//! Hexbits (6-bit Reed-Solomon symbols) are read as three consecutive
//! payload dibits, most-significant first, in symbol order, skipping the
//! DUID symbols and, on a FACCH, the sync symbols (an assumption about the
//! intra-burst order, documented in `docs/cloud/p25-phase2.md`).

use crate::fec;
use crate::rs;
use crate::scramble::Scrambler;

/// Dibits in a burst.
pub const DIBITS: usize = 180;
/// DUID dibit positions.
pub const DUID_SYMS: [usize; 4] = [10, 47, 132, 169];
/// The opening ISCH's second half (this burst) and the next ISCH's first
/// half (end of this burst).
pub const ISCH2_SYMS: core::ops::RangeInclusive<usize> = 0..=9;
pub const ISCH1_NEXT_SYMS: core::ops::RangeInclusive<usize> = 170..=179;
/// FACCH sync (S-OEMI) dibit span.
pub const FACCH_SYNC_SYMS: core::ops::RangeInclusive<usize> = 79..=99;
/// Payload span (inclusive) the hexbits/voice come from.
pub const PAYLOAD_FIRST: usize = 11;
pub const PAYLOAD_LAST: usize = 168;
/// A voice frame is 36 dibits (72 bits).
pub const VOICE_FRAME_DIBITS: usize = 36;
/// Voice-frame start symbols for a 4V burst (the first two for a 2V burst).
pub const VOICE_STARTS: [usize; 4] = [11, 48, 96, 133];
/// ESS-B span on a 4V burst (12 dibits = 4 hexbits).
pub const ESSB_SYMS: core::ops::RangeInclusive<usize> = 84..=95;

/// True if symbol `s` is one the scrambler leaves alone.
pub fn unscrambled(s: usize, is_facch: bool) -> bool {
    if (*ISCH2_SYMS.start()..=*ISCH2_SYMS.end()).contains(&s)
        || (*ISCH1_NEXT_SYMS.start()..=*ISCH1_NEXT_SYMS.end()).contains(&s)
        || DUID_SYMS.contains(&s)
    {
        return true;
    }
    if is_facch && (*FACCH_SYNC_SYMS.start()..=*FACCH_SYNC_SYMS.end()).contains(&s) {
        return true;
    }
    false
}

/// Apply the scrambler to a burst's dibits in place (its own inverse). The
/// scrambler must be positioned at the start of this burst's 360-bit window
/// (the caller restarts it per superframe and lets it run burst to burst).
/// ISCH, DUID and (if `is_facch`) sync symbols are stepped over, not XORed.
pub fn descramble(dibits: &mut [u8; DIBITS], scr: &mut Scrambler, is_facch: bool) {
    for (s, d) in dibits.iter_mut().enumerate() {
        let hi = scr.next_bit();
        let lo = scr.next_bit();
        if unscrambled(s, is_facch) {
            continue;
        }
        let mask = (hi << 1) | lo;
        *d ^= mask;
    }
}

/// Scrambling is XOR, so the same routine scrambles.
pub fn scramble(dibits: &mut [u8; DIBITS], scr: &mut Scrambler, is_facch: bool) {
    descramble(dibits, scr, is_facch);
}

/// The 8 DUID bits (MSB first) from an unscrambled burst.
pub fn duid_bits(dibits: &[u8; DIBITS]) -> [u8; 8] {
    let mut out = [0u8; 8];
    for (i, &sym) in DUID_SYMS.iter().enumerate() {
        let d = dibits[sym];
        out[2 * i] = (d >> 1) & 1;
        out[2 * i + 1] = d & 1;
    }
    out
}

/// Decode the DUID value (corrects one bit error), or `None`.
pub fn duid(dibits: &[u8; DIBITS]) -> Option<u8> {
    fec::duid_decode(&duid_bits(dibits))
}

/// The 40-bit ISCH field that opens a burst, assembled from the previous
/// burst's trailing half (its symbols 170..179) and this burst's leading
/// half (symbols 0..9), most-significant first (previous half first).
pub fn isch_field(prev_tail: &[u8; DIBITS], this: &[u8; DIBITS]) -> u64 {
    let mut bits = [0u8; fec::ISCH_BITS];
    let mut i = 0;
    for &d in &prev_tail[*ISCH1_NEXT_SYMS.start()..=*ISCH1_NEXT_SYMS.end()] {
        bits[i] = (d >> 1) & 1;
        bits[i + 1] = d & 1;
        i += 2;
    }
    for &d in &this[*ISCH2_SYMS.start()..=*ISCH2_SYMS.end()] {
        bits[i] = (d >> 1) & 1;
        bits[i + 1] = d & 1;
        i += 2;
    }
    fec::isch_pack(&bits)
}

/// Gather the signalling hexbits of a (descrambled) burst in symbol order.
/// Returns the count (52 for SACCH, 45 for FACCH). Three payload dibits make
/// one hexbit, most-significant first.
pub fn signalling_hexbits(dibits: &[u8; DIBITS], is_facch: bool, out: &mut [u8; 52]) -> usize {
    let mut acc = 0u16;
    let mut nbits = 0u32;
    let mut n = 0usize;
    for (off, &d) in dibits[PAYLOAD_FIRST..=PAYLOAD_LAST].iter().enumerate() {
        let s = PAYLOAD_FIRST + off;
        if DUID_SYMS.contains(&s) {
            continue;
        }
        if is_facch && (*FACCH_SYNC_SYMS.start()..=*FACCH_SYNC_SYMS.end()).contains(&s) {
            continue;
        }
        acc = (acc << 2) | u16::from(d & 3);
        nbits += 2;
        if nbits == 6 {
            if n < out.len() {
                out[n] = (acc & 0x3F) as u8;
            }
            n += 1;
            acc = 0;
            nbits = 0;
        }
    }
    n
}

/// A decoded signalling PDU: up to 168 bits, with the RS and CRC results.
#[derive(Clone, Copy)]
pub struct Pdu {
    /// The PDU bits (without the trailing CRC), most-significant first.
    pub bits: [u8; 168],
    /// Number of PDU bits (156 for FACCH's 144+12 is 144; 168 for SACCH).
    pub len: usize,
    /// RS decode succeeded.
    pub rs_ok: bool,
    /// Errata the RS decoder fixed.
    pub rs_fixed: usize,
    /// The 12-bit CRC checked out.
    pub crc_ok: bool,
}

/// Decode a signalling burst's PDU: RS over the hexbits (punctured parity as
/// erasures), unpack the information hexbits to bits, split off and check
/// the CRC-12.
pub fn decode_signalling(dibits: &[u8; DIBITS], is_facch: bool) -> Pdu {
    let mut hb = [0u8; 52];
    let n = signalling_hexbits(dibits, is_facch, &mut hb);
    // FACCH: RS(54,26), 9 parity punctured, 45 symbols, 26 info.
    // SACCH: RS(58,30), 6 parity punctured, 52 symbols, 30 info.
    let (k, punct) = if is_facch {
        (26usize, 9usize)
    } else {
        (30usize, 6usize)
    };
    let mut info = [0u8; 30];
    let mut pdu = Pdu {
        bits: [0u8; 168],
        len: 0,
        rs_ok: false,
        rs_fixed: 0,
        crc_ok: false,
    };
    if n < k + (rs::NROOTS - punct) {
        return pdu;
    }
    match rs::decode_block(&hb[..n], k, punct, &mut info) {
        Some(fixed) => {
            pdu.rs_ok = true;
            pdu.rs_fixed = fixed;
        }
        None => return pdu,
    }
    // info hexbits -> bits (MSB first): k*6 bits. The last 12 are the CRC.
    let total = k * 6;
    let mut bits = [0u8; 180];
    for i in 0..k {
        for b in 0..6 {
            bits[i * 6 + b] = (info[i] >> (5 - b)) & 1;
        }
    }
    let payload = total - 12;
    pdu.crc_ok = crate::crc::check(&bits[..total]);
    pdu.len = payload;
    pdu.bits[..payload].copy_from_slice(&bits[..payload]);
    pdu
}

/// Extract voice frame `idx` (0..4 for 4V, 0..2 for 2V): its 72 bits, MSB
/// first, from a descrambled burst.
pub fn voice_frame(dibits: &[u8; DIBITS], idx: usize) -> [u8; 72] {
    let mut out = [0u8; 72];
    if idx >= VOICE_STARTS.len() {
        return out;
    }
    let start = VOICE_STARTS[idx];
    for k in 0..VOICE_FRAME_DIBITS {
        let s = start + k;
        if s < DIBITS {
            out[2 * k] = (dibits[s] >> 1) & 1;
            out[2 * k + 1] = dibits[s] & 1;
        }
    }
    out
}
