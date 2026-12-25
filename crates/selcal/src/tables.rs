//! SELCAL tone frequencies and their letter/character designations.
//!
//! The 16 original tones (designations A to S, skipping I, N, O) and the
//! 16 tones of the SELCAL 32 expansion (T to Z then the digits 1 to 9),
//! in the standard's collating order: A..S then T..9. A code letter's
//! rank in that order is its index here, so sorting a pulse's two tones
//! by index gives the canonical pair ordering.
//!
//! Frequencies are held in centihertz (hundredths of a hertz) as the
//! standard lists them to one decimal place, then turned into hertz as
//! f32. Source: ICAO Annex 10 Volume III, Chapter 3 (Selective Calling
//! System, SELCAL), tone-code table; the expansion (T..9, applicable
//! 3 November 2022) from Amendment 91 to Annex 10 Volume III. See
//! docs/PROVENANCE.md. No decoder's source was read.

/// Designation characters, A..S then T..9, in collating order.
pub const DESIGNATIONS: [u8; 32] = *b"ABCDEFGHJKLMPQRSTUVWXYZ123456789";

/// Tone frequencies in centihertz, in the same order as [`DESIGNATIONS`].
pub const FREQ_CHZ: [u32; 32] = [
    // Original 16 (A..S)
    31260, 34670, 38460, 42660, 47320, 52480, 58210, 64570, 71610, 79430, 88100, 97720, 108390,
    120230, 133350, 147910, //
    // Expansion 16 (T..9)
    32920, 36520, 40500, 44930, 49830, 55270, 61310, 68000, 75420, 83660, 92790, 102920, 114160,
    126620, 140440, 155780,
];

/// Which tone set a decoder uses.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Alphabet {
    /// The original 16 tones (A..S).
    Tones16,
    /// The 32 tones of the SELCAL 32 expansion.
    Tones32,
}

impl Alphabet {
    /// How many tones this alphabet has.
    pub const fn len(self) -> usize {
        match self {
            Alphabet::Tones16 => 16,
            Alphabet::Tones32 => 32,
        }
    }

    /// Always false: a SELCAL alphabet is never empty. (Present so the
    /// public `len` reads well.)
    pub const fn is_empty(self) -> bool {
        false
    }

    /// Frequency of tone `i` in hertz, or `None` if out of range.
    pub fn freq_hz(self, i: usize) -> Option<f32> {
        if i >= self.len() {
            return None;
        }
        FREQ_CHZ.get(i).map(|&c| c as f32 / 100.0)
    }

    /// The designation character of tone `i`, or `None`.
    pub fn designation(self, i: usize) -> Option<u8> {
        if i >= self.len() {
            return None;
        }
        DESIGNATIONS.get(i).copied()
    }

    /// The tone index of a designation character, or `None` if the
    /// character is not a tone of this alphabet.
    pub fn index_of(self, ch: u8) -> Option<usize> {
        DESIGNATIONS.iter().take(self.len()).position(|&c| c == ch)
    }
}
