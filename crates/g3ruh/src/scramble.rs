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
