//! Mode classes, for the mode filter.
//!
//! A DX cluster spot carries no machine mode field; the mode, when it is
//! given at all, is a word in the free-text comment ("FT8", "CW", "RTTY").
//! This groups the words a spotter writes into a handful of classes a
//! filter can switch on. A comment with no mode word is [`ModeClass::Unknown`]:
//! the crate never guesses a mode from the frequency.

/// A mode class a filter can select. The discriminants are the bit
/// positions of the filter mask.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(u8)]
pub enum ModeClass {
    /// No mode word was found in the comment.
    Unknown = 0,
    Cw = 1,
    /// SSB, USB, LSB, AM or FM: a voice mode.
    Phone = 2,
    Ft8 = 3,
    Ft4 = 4,
    Rtty = 5,
    Psk = 6,
    /// Another data mode (JT65, JT9, MFSK, Olivia, SSTV, ...).
    Digi = 7,
}

/// Number of classes (0..COUNT).
pub const COUNT: usize = 8;

impl ModeClass {
    /// The bit of this class in a filter mask.
    pub fn bit(self) -> u32 {
        1u32 << (self as u8)
    }

    /// The class of a mode word (any case), or `None` if the word is not a
    /// mode we know.
    pub fn from_word(word: &[u8]) -> Option<ModeClass> {
        const WORDS: &[(&[u8], ModeClass)] = &[
            (b"CW", ModeClass::Cw),
            (b"SSB", ModeClass::Phone),
            (b"USB", ModeClass::Phone),
            (b"LSB", ModeClass::Phone),
            (b"AM", ModeClass::Phone),
            (b"FM", ModeClass::Phone),
            (b"PHONE", ModeClass::Phone),
            (b"FT8", ModeClass::Ft8),
            (b"FT4", ModeClass::Ft4),
            (b"RTTY", ModeClass::Rtty),
            (b"PSK", ModeClass::Psk),
            (b"PSK31", ModeClass::Psk),
            (b"PSK63", ModeClass::Psk),
            (b"BPSK", ModeClass::Psk),
            (b"QPSK", ModeClass::Psk),
            (b"JT65", ModeClass::Digi),
            (b"JT9", ModeClass::Digi),
            (b"FST4", ModeClass::Digi),
            (b"MFSK", ModeClass::Digi),
            (b"JS8", ModeClass::Digi),
            (b"OLIVIA", ModeClass::Digi),
            (b"SSTV", ModeClass::Digi),
            (b"HELL", ModeClass::Digi),
            (b"MSK144", ModeClass::Digi),
            (b"Q65", ModeClass::Digi),
        ];
        WORDS
            .iter()
            .find(|(w, _)| word.eq_ignore_ascii_case(w))
            .map(|(_, c)| *c)
    }

    /// Scan a comment for the first word that names a mode.
    pub fn from_comment(comment: &[u8]) -> ModeClass {
        comment
            .split(|&b| !(b.is_ascii_alphanumeric()))
            .find_map(ModeClass::from_word)
            .unwrap_or(ModeClass::Unknown)
    }
}
