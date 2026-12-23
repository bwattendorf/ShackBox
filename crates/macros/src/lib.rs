//! Text macros for ShackBox's keyboard modes: RTTY, PSK31/63/125, CW
//! (keyer memories), Feld Hell and Olivia.
//!
//! A macro is a line of text with tokens in angle brackets, such as
//! `CQ CQ DE <MYCALL> <MYCALL> K`, filled in from the station and the
//! contact on screen. The tokens (any case):
//!
//! | Token      | Filled with                                        |
//! |------------|----------------------------------------------------|
//! | `<MYCALL>` | your call sign (upper case)                        |
//! | `<MYNAME>` | your name                                          |
//! | `<QTH>`    | your location, as you type it                      |
//! | `<GRID>`   | your grid square                                   |
//! | `<CALL>`   | the other station's call sign (upper case)         |
//! | `<NAME>`   | the other operator's name                          |
//! | `<RST>`    | the report you give                                |
//! | `<SERIAL>` | the contest serial number, at least three digits   |
//! | `<UTC>`    | the time, HHMM UTC                                 |
//! | `<DATE>`   | the date, YYYY-MM-DD UTC                           |
//! | `<NL>`     | a line break                                       |
//!
//! `<<` and `>>` are a literal `<` and `>`. In CW the prosigns `<AR>`,
//! `<SK>`, `<BT>`, `<KN>`, `<BK>`, `<AS>` and `<SOS>` pass through to the
//! keyer as written; in the other modes they are unknown tokens.
//!
//! Each mode has its own character set ([`Mode::sendable`]: what Baudot,
//! the Hell font or the Morse table can send) and length limit
//! ([`Mode::max_len`], what its transmit queue takes in one go). A token
//! with no value, an unknown token, a character the mode cannot send or a
//! text over the limit is an error with the place in the template, never
//! half a message.
//!
//! [`store`] keeps eight macros a mode, with default CQ / reply / 73 texts,
//! and reads and writes them as a plain text file for the SD card.
//!
//! **This crate only makes text.** It has no dependency on any modulator
//! and no call that could key a radio (`tests/no_transmit.rs` keeps it so):
//! the caller hands the text to the mode's own transmitter, whose transmit
//! switch, power cap and watchdog decide whether anything is sent.
//!
//! `no_std`, no allocation.
#![cfg_attr(not(test), no_std)]

pub mod expand;
pub mod store;

pub use expand::{check, expand, Context, Error, Utc};
pub use store::{LineError, Store};

/// A keyboard mode. PSK31, PSK63 and PSK125 share one set of macros.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Mode {
    Rtty,
    Psk,
    Cw,
    Hell,
    Olivia,
}

/// Number of modes.
pub const MODES: usize = 5;

/// Every mode, in file order.
pub const ALL: [Mode; MODES] = [Mode::Rtty, Mode::Psk, Mode::Cw, Mode::Hell, Mode::Olivia];

/// Punctuation Baudot (ITA2, US figures) can send.
const BAUDOT_PUNCT: &[u8] = b" \n-'$,!:(\")#?&./;";
/// Punctuation in the Morse table (and the space between words).
const MORSE_PUNCT: &[u8] = b" .,?/=+-'\":@()!&";
/// Punctuation the Hell font draws.
const HELL_PUNCT: &[u8] = b" .,-/?!:=+";

/// CW prosigns that pass through to the keyer as written.
pub const PROSIGNS: [&str; 7] = ["AR", "SK", "BT", "KN", "BK", "AS", "SOS"];

impl Mode {
    /// The mode's name in the macro file.
    pub const fn name(self) -> &'static str {
        match self {
            Mode::Rtty => "RTTY",
            Mode::Psk => "PSK",
            Mode::Cw => "CW",
            Mode::Hell => "HELL",
            Mode::Olivia => "OLIVIA",
        }
    }

    /// A mode from its name (any case); PSK31, PSK63 and PSK125 are PSK.
    pub fn from_name(s: &[u8]) -> Option<Mode> {
        let eq = |n: &[u8]| s.eq_ignore_ascii_case(n);
        if eq(b"RTTY") {
            Some(Mode::Rtty)
        } else if eq(b"PSK") || eq(b"PSK31") || eq(b"PSK63") || eq(b"PSK125") {
            Some(Mode::Psk)
        } else if eq(b"CW") {
            Some(Mode::Cw)
        } else if eq(b"HELL") {
            Some(Mode::Hell)
        } else if eq(b"OLIVIA") {
            Some(Mode::Olivia)
        } else {
            None
        }
    }

    /// Index in [`ALL`].
    pub const fn index(self) -> usize {
        match self {
            Mode::Rtty => 0,
            Mode::Psk => 1,
            Mode::Cw => 2,
            Mode::Hell => 3,
            Mode::Olivia => 4,
        }
    }

    /// The mode at `i` of [`ALL`].
    pub fn from_index(i: usize) -> Option<Mode> {
        ALL.get(i).copied()
    }

    /// True when the mode can send byte `c` as it is (lower case counts as
    /// upper case where the mode has only capitals). CW prosigns are not
    /// single bytes and are handled by the expander.
    pub fn sendable(self, c: u8) -> bool {
        match self {
            Mode::Rtty => c.is_ascii_alphanumeric() || BAUDOT_PUNCT.contains(&c),
            Mode::Psk | Mode::Olivia => c == b'\n' || (32..127).contains(&c),
            Mode::Cw => c.is_ascii_alphanumeric() || MORSE_PUNCT.contains(&c),
            Mode::Hell => c.is_ascii_alphanumeric() || HELL_PUNCT.contains(&c),
        }
    }

    /// The longest expanded text, in places of the mode's transmit queue
    /// (see [`Mode::cost`]): what an idle transmitter takes in one go.
    /// RTTY, PSK and Olivia queue 256 bytes, the CW keyer 255 and Hell 128;
    /// each limit leaves a little room.
    pub const fn max_len(self) -> usize {
        match self {
            Mode::Rtty | Mode::Psk | Mode::Cw | Mode::Olivia => 250,
            Mode::Hell => 120,
        }
    }

    /// Queue places `text` takes: RTTY and Olivia send a line feed as CR LF
    /// (two places); everything else is one a byte.
    pub fn cost(self, text: &[u8]) -> usize {
        let lf = match self {
            Mode::Rtty | Mode::Olivia => text.iter().filter(|&&c| c == b'\n').count(),
            _ => 0,
        };
        text.len() + lf
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn names_and_indexes_round_trip() {
        for (i, m) in ALL.iter().enumerate() {
            assert_eq!(m.index(), i);
            assert_eq!(Mode::from_index(i), Some(*m));
            assert_eq!(Mode::from_name(m.name().as_bytes()), Some(*m));
            assert_eq!(
                Mode::from_name(m.name().to_ascii_lowercase().as_bytes()),
                Some(*m)
            );
        }
        assert_eq!(Mode::from_name(b"psk125"), Some(Mode::Psk));
        assert_eq!(Mode::from_name(b"FT8"), None);
        assert_eq!(Mode::from_index(MODES), None);
    }

    #[test]
    fn line_feeds_cost_two_where_they_go_out_as_cr_lf() {
        assert_eq!(Mode::Rtty.cost(b"A\nB"), 4);
        assert_eq!(Mode::Olivia.cost(b"A\nB"), 4);
        assert_eq!(Mode::Psk.cost(b"A\nB"), 3);
    }

    #[test]
    fn no_mode_sends_controls_other_than_line_feed() {
        for m in ALL {
            for c in (0u8..32).chain(127..=255) {
                assert!(!m.sendable(c) || c == b'\n', "{m:?} {c}");
            }
        }
        assert!(!Mode::Cw.sendable(b'\n'));
        assert!(!Mode::Hell.sendable(b'\n'));
    }
}
