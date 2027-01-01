//! The 24-bit ALE word: a 3-bit preamble (word type) and three 7-bit
//! characters (MIL-STD-188-141 Appendix A / FED-STD-1045A).
//!
//! Bit layout, most significant bit first:
//! `[ preamble(3) | char0(7) | char1(7) | char2(7) ]`.
//!
//! The preamble codes (FED-STD-1045A / ITS HF ALE handbook, NTIA 96-327):
//! DATA 000, THRU 001, TO 010, THIS-WAS 011, FROM 100, THIS-IS 101,
//! COMMAND 110, REPEAT 111.

/// The eight ALE word types, by their 3-bit preamble code.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum WordType {
    Data = 0,
    Thru = 1,
    To = 2,
    Twas = 3,
    From = 4,
    Tis = 5,
    Cmd = 6,
    Rep = 7,
}

impl WordType {
    pub fn from_code(c: u8) -> WordType {
        match c & 7 {
            0 => WordType::Data,
            1 => WordType::Thru,
            2 => WordType::To,
            3 => WordType::Twas,
            4 => WordType::From,
            5 => WordType::Tis,
            6 => WordType::Cmd,
            _ => WordType::Rep,
        }
    }

    pub fn code(self) -> u8 {
        self as u8
    }

    /// True for the preambles that begin a new address section (anything but
    /// DATA and REPEAT, which continue or repeat the current section).
    pub fn is_leading(self) -> bool {
        !matches!(self, WordType::Data | WordType::Rep)
    }
}

/// One decoded ALE word.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Word {
    pub kind: WordType,
    /// Three 7-bit characters, as ASCII bytes.
    pub chars: [u8; 3],
}

impl Word {
    /// Build a 24-bit word value from a type and three ASCII characters
    /// (only the low 7 bits of each are used). For the test transmitter and
    /// round-trip checks.
    pub fn to_bits(kind: WordType, chars: [u8; 3]) -> u32 {
        ((kind.code() as u32 & 7) << 21)
            | ((chars[0] as u32 & 0x7F) << 14)
            | ((chars[1] as u32 & 0x7F) << 7)
            | (chars[2] as u32 & 0x7F)
    }

    /// Read a 24-bit word value into a type and three characters.
    pub fn from_bits(w: u32) -> Word {
        Word {
            kind: WordType::from_code((w >> 21) as u8 & 7),
            chars: [
                ((w >> 14) & 0x7F) as u8,
                ((w >> 7) & 0x7F) as u8,
                (w & 0x7F) as u8,
            ],
        }
    }
}

impl Word {
    /// Whether this can be a word of an address: TO, THIS IS, THIS WAS, FROM
    /// and THRU carry only the basic 38 characters (A-Z, 0-9, '@' and
    /// '?', MIL-STD-188-141B A.5.2.4). Anything else there is noise that
    /// happened to pass the error correction.
    pub fn plausible(&self) -> bool {
        matches!(self.kind, WordType::Data | WordType::Cmd | WordType::Rep)
            || self
                .chars
                .iter()
                .all(|c| matches!(c, b'A'..=b'Z' | b'0'..=b'9' | b'@' | b'?'))
    }
}

/// An ALE address character that may be shown: the Basic-38 subset is the 36
/// letters and digits plus the fill characters; here any printable 7-bit
/// ASCII (0x20..0x7E) is kept and anything else becomes a space, so a DATA
/// word's free text is not mangled.
pub fn printable(c: u8) -> u8 {
    let c = c & 0x7F;
    if (0x20..=0x7E).contains(&c) {
        c
    } else {
        b' '
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn type_codes_round_trip() {
        for c in 0u8..8 {
            assert_eq!(WordType::from_code(c).code(), c);
        }
        assert!(WordType::To.is_leading());
        assert!(WordType::Tis.is_leading());
        assert!(!WordType::Data.is_leading());
        assert!(!WordType::Rep.is_leading());
    }

    #[test]
    fn word_bits_round_trip() {
        let w = Word::to_bits(WordType::To, *b"ABC");
        assert_eq!(w >> 21, 2);
        let d = Word::from_bits(w);
        assert_eq!(d.kind, WordType::To);
        assert_eq!(d.chars, [b'A', b'B', b'C']);
        // the whole value fits in 24 bits
        assert_eq!(w & !0xFF_FFFF, 0);
    }
}
