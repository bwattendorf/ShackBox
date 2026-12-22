//! The Phase 2 data scrambler: a 44-bit Fibonacci LFSR, generator
//! G(x) = x^44 + x^40 + x^35 + x^29 + x^24 + x^10 + 1. The register is
//! seeded from the system identity and its output XORs the scrambled parts
//! of each burst (not the ISCH, DUID or FACCH sync). The sequence restarts
//! at the top of every superframe; burst p inside a superframe uses the
//! bits at offset 360*p.
//!
//! Realisation: the output is the top bit (43); the register shifts left and
//! the new bit 0 is the XOR of bits 43, 33, 19, 14, 8 and 3, which are
//! `43 - e` for each generator exponent e in {0,10,24,29,35,40}. Scrambling
//! is its own inverse (XOR), so the same stream descrambles. Our own code.

/// 44-bit mask.
const MASK: u64 = (1 << 44) - 1;
/// Feedback tap bits (see the module note).
const TAPS: u64 = (1 << 43) | (1 << 33) | (1 << 19) | (1 << 14) | (1 << 8) | (1 << 3);

/// Bits the scrambler covers in one burst (the 180 payload symbols that are
/// not ISCH or DUID; see [`crate::burst`]).
pub const BURST_SCRAMBLE_BITS: usize = 360;

/// The 44-bit LFSR.
#[derive(Clone, Copy)]
pub struct Scrambler {
    seed: u64,
    state: u64,
}

impl Scrambler {
    /// Seed from WACN (20 bits), system ID (12 bits) and colour code
    /// (12 bits). An all-zero seed becomes all ones, as the standard says.
    pub fn new(wacn: u32, sysid: u16, color: u16) -> Self {
        let mut seed = ((u64::from(wacn) & 0xF_FFFF) << 24)
            | ((u64::from(sysid) & 0xFFF) << 12)
            | (u64::from(color) & 0xFFF);
        seed &= MASK;
        if seed == 0 {
            seed = MASK;
        }
        Scrambler { seed, state: seed }
    }

    /// Restart the sequence (top of a superframe).
    pub fn restart(&mut self) {
        self.state = self.seed;
    }

    /// The next scrambler bit (0 or 1).
    pub fn next_bit(&mut self) -> u8 {
        let out = ((self.state >> 43) & 1) as u8;
        let fb = (self.state & TAPS).count_ones() & 1;
        self.state = ((self.state << 1) | u64::from(fb)) & MASK;
        out
    }

    /// Skip `n` bits.
    pub fn skip(&mut self, n: usize) {
        for _ in 0..n {
            let _ = self.next_bit();
        }
    }

    /// XOR the next `bits.len()` scrambler bits into `bits` (0/1 values).
    pub fn apply(&mut self, bits: &mut [u8]) {
        for b in bits.iter_mut() {
            *b ^= self.next_bit();
        }
    }
}
