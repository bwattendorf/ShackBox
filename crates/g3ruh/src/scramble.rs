//! G3RUH scrambling (polynomial 1 + x^12 + x^17) and NRZI.
//!
//! Transmit order (as a G3RUH-style modem behind a TNC): HDLC bits, NRZI
//! (a 0 bit changes the level, a 1 keeps it), then the self-synchronising
//! scrambler. Receive undoes it in the opposite order: descramble, then
//! NRZI decode. In that order a receiver that sees every level inverted
//! (BPSK's 180 degree ambiguity, or a reversed discriminator) still gets
//! the right bits: the descrambler XORs three inverted bits, so its output
//! is inverted, and NRZI decoding only looks at changes.

/// Taps of the scrambler: the bit 12 and the bit 17 before.
const MASK: u32 = 0x1_FFFF;

/// The transmit-side scrambler (used by tests to make signals).
#[derive(Clone, Copy, Debug, Default)]
pub struct Scrambler {
    reg: u32,
}

impl Scrambler {
    pub const fn new() -> Self {
        Scrambler { reg: 0 }
    }

    /// One bit (0 or 1) in, one scrambled bit out.
    pub fn push(&mut self, bit: u8) -> u8 {
        let out = (bit ^ (self.reg >> 11) as u8 ^ (self.reg >> 16) as u8) & 1;
        self.reg = ((self.reg << 1) | out as u32) & MASK;
        out
    }
}

/// The receive-side descrambler; it locks by itself after 17 bits.
#[derive(Clone, Copy, Debug, Default)]
pub struct Descrambler {
    reg: u32,
}

impl Descrambler {
    pub const fn new() -> Self {
        Descrambler { reg: 0 }
    }

    /// One received bit in, one descrambled bit out.
    pub fn push(&mut self, bit: u8) -> u8 {
        let bit = bit & 1;
        let out = (bit ^ (self.reg >> 11) as u8 ^ (self.reg >> 16) as u8) & 1;
        self.reg = ((self.reg << 1) | bit as u32) & MASK;
        out
    }
}

/// NRZI encoder: a 0 bit changes the level, a 1 keeps it.
#[derive(Clone, Copy, Debug, Default)]
pub struct NrziEncoder {
    level: u8,
}

impl NrziEncoder {
    pub const fn new() -> Self {
        NrziEncoder { level: 0 }
    }

    pub fn push(&mut self, bit: u8) -> u8 {
        if bit & 1 == 0 {
            self.level ^= 1;
        }
        self.level
    }
}

/// NRZI decoder: the same level twice is a 1, a change is a 0.
#[derive(Clone, Copy, Debug, Default)]
pub struct NrziDecoder {
    last: u8,
}

impl NrziDecoder {
    pub const fn new() -> Self {
        NrziDecoder { last: 0 }
    }

    pub fn push(&mut self, level: u8) -> u8 {
        let level = level & 1;
        let bit = (level == self.last) as u8;
        self.last = level;
        bit
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    struct Rng(u64);
    impl Rng {
        fn bit(&mut self) -> u8 {
            self.0 ^= self.0 << 13;
            self.0 ^= self.0 >> 7;
            self.0 ^= self.0 << 17;
            (self.0 >> 40) as u8 & 1
        }
    }

    /// The scrambler and descrambler, both started clear, are inverses:
    /// a descrambler fed the scrambler's output gives the input back
    /// from the first bit (their registers track each other exactly).
    #[test]
    fn descrambler_inverts_scrambler() {
        let mut r = Rng(0x1234_5678_9abc_def0);
        let mut s = Scrambler::new();
        let mut d = Descrambler::new();
        for _ in 0..200_000 {
            let b = r.bit();
            assert_eq!(d.push(s.push(b)), b);
        }
    }

    /// Self-synchronising: a descrambler that joins the stream late (its
    /// register wrong) is right again within 17 bits and stays right.
    /// This is the G3RUH scrambler's defining property; the sync length
    /// is the polynomial's degree.
    #[test]
    fn descrambler_locks_within_seventeen_bits() {
        let mut r = Rng(0xdead_beef_cafe_babe);
        let input: [u8; 4000] = core::array::from_fn(|_| r.bit());
        let mut s = Scrambler::new();
        let scrambled: [u8; 4000] = core::array::from_fn(|i| s.push(input[i]));
        // Join at every offset: drop the first `skip` scrambled bits, so
        // the fresh descrambler starts with the wrong (clear) register.
        for skip in 0..64usize {
            let mut d = Descrambler::new();
            for i in skip..scrambled.len() {
                let got = d.push(scrambled[i]);
                // From 17 bits after joining, output must match the input.
                if i >= skip + 17 {
                    assert_eq!(got, input[i], "skip {skip}, bit {i}");
                }
            }
        }
    }

    /// Known answer that pins the exact taps: from a clear register, an
    /// impulse (one 1 then zeros) gives the scrambler's impulse response,
    /// which is 1 at bit 0 and then at each tap position. For
    /// 1 + x^12 + x^17 that is bits 0, 12 and 17 in the first 18 (before
    /// the feedback terms start interacting). A tap one place off (x^11
    /// or x^16) would move a 1, so this fixes the polynomial, not just
    /// that it is primitive.
    #[test]
    fn impulse_response_pins_the_taps() {
        let mut s = Scrambler::new();
        let out: [u8; 18] = core::array::from_fn(|i| s.push((i == 0) as u8));
        let mut want = [0u8; 18];
        want[0] = 1;
        want[12] = 1;
        want[17] = 1;
        assert_eq!(out, want);
    }

    /// The free-running scrambler (all-zero input, once primed to a
    /// non-zero state) is a maximal-length sequence of period
    /// 2^17 - 1 = 131071, which holds only if the taps are those of the
    /// primitive polynomial 1 + x^12 + x^17 that G3RUH specifies. A wrong
    /// tap gives a shorter period (or a reducible polynomial), so this
    /// pins the polynomial, not just the round trip.
    #[test]
    fn free_run_has_the_primitive_polynomial_period() {
        const PERIOD: usize = (1 << 17) - 1;
        let mut s = Scrambler::new();
        // Prime to a non-zero state (all-zero state is a fixed point),
        // then free-run on zero input.
        let _ = s.push(1);
        // The state is the last 17 output bits; record it, then find how
        // many zero-input steps bring the same 17-bit window back.
        let mut window: u32 = 0;
        for _ in 0..17 {
            window = (window << 1) | s.push(0) as u32;
        }
        let start = window & 0x1_ffff;
        let mut period = 0usize;
        for n in 1..=(PERIOD + 10) {
            window = ((window << 1) | s.push(0) as u32) & 0x1_ffff;
            if window == start {
                period = n;
                break;
            }
        }
        assert_eq!(period, PERIOD, "free-running period");
    }

    /// Transmit chain NRZI -> scramble, a reversed channel (every level
    /// inverted, the BPSK 180-degree / reversed-discriminator case),
    /// receive descramble -> NRZI: the bits come back after lock. The
    /// descrambler's output is inverted but NRZI decoding only reads
    /// changes, so the recovered bits are right either polarity.
    #[test]
    fn inverted_channel_still_recovers_through_nrzi() {
        for invert in [false, true] {
            let mut r = Rng(0x0f0f_0f0f_1234_5678);
            let input: [u8; 2000] = core::array::from_fn(|_| r.bit());
            let (mut ne, mut s) = (NrziEncoder::new(), Scrambler::new());
            let (mut d, mut nd) = (Descrambler::new(), NrziDecoder::new());
            for (i, &bit) in input.iter().enumerate() {
                let mut level = s.push(ne.push(bit));
                if invert {
                    level ^= 1;
                }
                let got = nd.push(d.push(level));
                // NRZI needs one prior level to settle; from bit 18 on,
                // after the descrambler has locked, the bit is right.
                if i >= 18 {
                    assert_eq!(got, bit, "invert {invert}, bit {i}");
                }
            }
        }
    }
}
