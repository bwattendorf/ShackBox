//! The two small codes a Phase 2 burst needs before the Reed-Solomon
//! layer: the DUID code that labels each burst, and the ISCH coset code
//! that opens it.
//!
//! The DUID is protected by an (8,4,4) code; this crate uses the standard
//! extended Hamming (8,4,4) as a documented stand-in for the exact TIA
//! table, which is not public. It corrects one bit error.
//!
//! The ISCH is a 40-bit field: either an S-ISCH sync pattern (marking a
//! sync burst) or an I-ISCH carrying 9 signalling bits in a (40,9,16) coset
//! code. The exact generator (TIA-102.BBAC-1 table 5-4) and the S-ISCH sync
//! patterns (table 5-1) are **not** public, so this crate uses a self-
//! consistent model: a fixed (40,9) generator whose true minimum distance
//! is 13 (so the real "accept the nearest codeword within 6 bit errors"
//! rule decodes unambiguously), and two sync words each at least 12 bits
//! from every I-ISCH codeword. A build with the standard substitutes the
//! real generator and sync words here without changing any caller.

/// DUID values (the 4 information bits), as described for TIA-102.BBAB.
pub mod duid {
    /// Four voice frames.
    pub const VOICE_4V: u8 = 0;
    /// Two voice frames (plus signalling/ESS).
    pub const VOICE_2V: u8 = 6;
    /// Fast associated control channel.
    pub const FACCH: u8 = 15;
    /// Slow associated control channel.
    pub const SACCH: u8 = 12;
}

/// Encode a 4-bit DUID value into its 8-bit (8,4,4) codeword, most-
/// significant bit first.
pub fn duid_encode(value: u8) -> [u8; 8] {
    let v = value & 0x0F;
    let d = [(v >> 3) & 1, (v >> 2) & 1, (v >> 1) & 1, v & 1]; // d3..d0
                                                               // q_j = XOR of all data bits except d_j (extended Hamming (8,4,4)).
    let q = [
        d[1] ^ d[2] ^ d[3],
        d[0] ^ d[2] ^ d[3],
        d[0] ^ d[1] ^ d[3],
        d[0] ^ d[1] ^ d[2],
    ];
    [d[0], d[1], d[2], d[3], q[0], q[1], q[2], q[3]]
}

/// Decode an 8-bit DUID codeword (MSB first), correcting up to one bit
/// error. Returns the 4-bit value, or `None` if no codeword is within one
/// bit.
pub fn duid_decode(bits: &[u8; 8]) -> Option<u8> {
    let mut best = 0u8;
    let mut best_d = 9u32;
    let mut ties = 0u32;
    for v in 0..16u8 {
        let cw = duid_encode(v);
        let mut dist = 0u32;
        for i in 0..8 {
            if (cw[i] & 1) != (bits[i] & 1) {
                dist += 1;
            }
        }
        if dist < best_d {
            best_d = dist;
            best = v;
            ties = 1;
        } else if dist == best_d {
            ties += 1;
        }
    }
    if best_d <= 1 && ties == 1 {
        Some(best)
    } else {
        None
    }
}

/// Bits in the ISCH field.
pub const ISCH_BITS: usize = 40;
/// Information bits an I-ISCH carries.
pub const ISCH_INFO_BITS: usize = 9;
/// Largest bit-error distance at which a nearest codeword is accepted.
pub const ISCH_RADIUS: u32 = 6;

/// Model (40,9) generator rows (true minimum distance 13); see the module
/// note. Each is a 40-bit pattern, bit 39 the most significant.
const ISCH_G: [u64; 9] = [
    0x7B_C87C_C18E,
    0xFC_58B3_3AED,
    0x8D_F734_21AE,
    0x4F_CBF3_9474,
    0xDB_B0D5_6336,
    0x5A_8816_7112,
    0x2E_B13F_B0D8,
    0x13_56B6_8D24,
    0x75_1A2B_A47E,
];
/// Coset offset C0 (modeled as zero; the real table-5-4 offset substitutes
/// here).
const ISCH_C0: u64 = 0;

/// The two S-ISCH sync patterns (modeled; see the note). Far from every
/// I-ISCH codeword and from each other.
const ISCH_SYNC: [u64; 2] = [0xD6_FE8F_76DC, 0x0D_9229_0D1A];

fn popcount40(x: u64) -> u32 {
    (x & ((1 << 40) - 1)).count_ones()
}

/// Encode 9 information bits into a 40-bit I-ISCH field (as a packed value,
/// bit 39 most significant).
pub fn isch_encode(info: u16) -> u64 {
    let mut cw = ISCH_C0;
    for (i, &row) in ISCH_G.iter().enumerate() {
        if (info >> i) & 1 != 0 {
            cw ^= row;
        }
    }
    cw & ((1 << 40) - 1)
}

/// Pack a 40-bit field from 40 bits, most-significant first.
pub fn isch_pack(bits: &[u8]) -> u64 {
    let mut v = 0u64;
    for &b in bits.iter().take(ISCH_BITS) {
        v = (v << 1) | u64::from(b & 1);
    }
    v
}

/// Unpack a 40-bit field into 40 bits, most-significant first.
pub fn isch_unpack(v: u64, out: &mut [u8]) {
    for (i, o) in out.iter_mut().enumerate().take(ISCH_BITS) {
        *o = ((v >> (ISCH_BITS - 1 - i)) & 1) as u8;
    }
}

/// What an ISCH field decoded to.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Isch {
    /// An S-ISCH sync pattern (its index 0 or 1) with the bit-error count.
    Sync { which: u8, errors: u32 },
    /// An I-ISCH with its 9 information bits and the bit-error count.
    Info { info: u16, errors: u32 },
    /// Neither a sync nor a codeword was within range.
    None,
}

/// Decode a 40-bit ISCH field: nearest S-ISCH sync or I-ISCH codeword,
/// accepted only within [`ISCH_RADIUS`] bit errors.
pub fn isch_decode(v: u64) -> Isch {
    let v = v & ((1 << 40) - 1);
    let mut best_sync = (u32::MAX, 0u8);
    for (i, &s) in ISCH_SYNC.iter().enumerate() {
        let d = popcount40(v ^ s);
        if d < best_sync.0 {
            best_sync = (d, i as u8);
        }
    }
    let mut best_info = (u32::MAX, 0u16);
    for info in 0u16..512 {
        let cw = isch_encode(info);
        let d = popcount40(v ^ cw);
        if d < best_info.0 {
            best_info = (d, info);
        }
    }
    // Prefer whichever is nearer; break ties toward sync.
    if best_sync.0 <= ISCH_RADIUS && best_sync.0 <= best_info.0 {
        Isch::Sync {
            which: best_sync.1,
            errors: best_sync.0,
        }
    } else if best_info.0 <= ISCH_RADIUS {
        Isch::Info {
            info: best_info.1,
            errors: best_info.0,
        }
    } else {
        Isch::None
    }
}

/// An S-ISCH sync pattern by index (0 or 1).
pub fn isch_sync(which: u8) -> u64 {
    ISCH_SYNC[(which as usize) & 1]
}

/// The 9-bit I-ISCH fields, decoded from the information word.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct IschInfo {
    /// Logical channel (slot) number, bits 6..5.
    pub channel: u8,
    /// ISCH location within the superframe (0..2), bits 4..3.
    pub location: u8,
    /// FR: next inbound SACCH is free, bit 2.
    pub fr: u8,
    /// Ultraframe count, bits 1..0.
    pub ultra: u8,
}

impl IschInfo {
    /// Split a 9-bit I-ISCH information word into its fields.
    pub fn from_word(info: u16) -> Self {
        IschInfo {
            channel: ((info >> 5) & 0x3) as u8,
            location: ((info >> 3) & 0x3) as u8,
            fr: ((info >> 2) & 0x1) as u8,
            ultra: (info & 0x3) as u8,
        }
    }

    /// Pack the fields back into a 9-bit information word.
    pub fn to_word(self) -> u16 {
        ((self.channel as u16 & 0x3) << 5)
            | ((self.location as u16 & 0x3) << 3)
            | ((self.fr as u16 & 0x1) << 2)
            | (self.ultra as u16 & 0x3)
    }
}
