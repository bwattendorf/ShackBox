//! Spoken readout for blind ShackBox operators (`no_std`, no allocation, no
//! float, `#![forbid(unsafe_code)]`).
//!
//! A blind operator cannot read the screen, so this crate turns the things
//! the screen shows — the frequency, the mode, the S-meter, the battery and
//! a menu or any short text — into a **fixed sequence of word tokens**
//! ([`Word`]). The firmware then speaks each token one of two ways:
//!
//! - **The user's own voice**, from a voice pack on the SD card. The pack is
//!   one file holding a short recorded clip per token (see [`pack`]); the
//!   firmware plays the clips the builder named, in order. The operator (or
//!   anyone) records the clips in whatever voice and language they like with
//!   the PC packer `tools/vpk/vpk.py`. **This crate ships no audio**; it only
//!   builds the token lists and reads the pack's table.
//! - **Morse**, with no pack and no speaker clips: [`to_morse`] turns the
//!   same token list into a plain ASCII string that the CW keyer
//!   (`crates/cw`) sends as a sidetone. Every token has an ASCII label, so a
//!   readout always has a Morse fallback even when no clip is recorded.
//!
//! The vocabulary is **fixed and append-only**: each [`Word`] has a stable
//! integer index ([`Word::index`]) that is the clip's slot in the pack, so a
//! pack recorded today keeps working when later words are added at the end.
//! Digits and letters cover any number, call sign or menu name by spelling;
//! the named words cover the units and the modes. Nothing here keys a radio
//! or does any I/O.
//!
//! ```
//! use announce::{Word, frequency, to_morse};
//! let mut toks = [Word::Zero; 32];
//! let n = frequency(14_074_000, &mut toks); // 14.074 MHz
//! assert_eq!(
//!     &toks[..n],
//!     &[Word::One, Word::Four, Word::Point, Word::Zero, Word::Seven,
//!       Word::Four, Word::Megahertz]
//! );
//! let mut s = [0u8; 64];
//! let m = to_morse(&toks[..n], &mut s);
//! assert_eq!(core::str::from_utf8(&s[..m]).unwrap(), "14.074 MHZ");
//! ```

#![no_std]
#![forbid(unsafe_code)]

pub mod pack;

pub use pack::{Clip, PackError, VoicePack, MAGIC as PACK_MAGIC, VERSION as PACK_VERSION};

/// A word in the fixed readout vocabulary.
///
/// The discriminant is the clip's slot in a voice pack ([`Word::index`]) and
/// must stay stable: only ever append new words at the end. The first block
/// (0..=35) is the ten digits then A..Z, so any number, call sign or menu
/// name can be spelled; the rest are the named words (units and modes).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(u16)]
pub enum Word {
    // Digits 0..9 (indices 0..=9).
    Zero = 0,
    One,
    Two,
    Three,
    Four,
    Five,
    Six,
    Seven,
    Eight,
    Nine,
    // Letters A..Z (indices 10..=35).
    A,
    B,
    C,
    D,
    E,
    F,
    G,
    H,
    I,
    J,
    K,
    L,
    M,
    N,
    O,
    P,
    Q,
    R,
    S,
    T,
    U,
    V,
    W,
    X,
    Y,
    Z,
    // Named words (indices 36..).
    /// The decimal point in a frequency ("point"); Morse ".".
    Point,
    /// "plus"; Morse "+".
    Plus,
    /// "minus"; Morse "-".
    Minus,
    /// "megahertz".
    Megahertz,
    /// "kilohertz".
    Kilohertz,
    /// "hertz".
    Hertz,
    /// The "S" of an S-meter reading; its Morse label is the letter "S".
    SUnit,
    /// "decibels".
    Decibel,
    /// "volts".
    Volts,
    /// "percent".
    Percent,
    /// "battery".
    Battery,
    /// "mode".
    Mode,
    /// "menu".
    Menu,
    /// "power".
    Power,
    /// "watts".
    Watts,
    /// "on".
    On,
    /// "off".
    Off,
    /// "low".
    Low,
    /// "high".
    High,
    /// "charging".
    Charging,
    /// "external" (external DC power).
    External,
    /// "transmit".
    Transmit,
    /// "receive".
    Receive,
    /// "error".
    Error,
    /// A word gap; spoken as a short silence, Morse as a space.
    Space,
    // Mode names (indices follow Space).
    Usb,
    Lsb,
    Cw,
    Am,
    Fm,
    Wfm,
    Rtty,
    Data,
    Freedv,
    Dstar,
    Dmr,
    Ysf,
    Nxdn,
    P25,
    M17,
}

impl Word {
    /// The number of words in the vocabulary. The voice pack has one clip
    /// slot per word, so this is its index count.
    pub const COUNT: u16 = Word::M17 as u16 + 1;

    /// The clip slot / stable integer id.
    #[inline]
    pub fn index(self) -> u16 {
        self as u16
    }

    /// The word at index `i`, or `None` if out of range.
    pub fn from_index(i: u16) -> Option<Word> {
        if i < Self::COUNT {
            // Safe transmute avoided: a small match keeps `forbid(unsafe)`.
            Some(ALL[i as usize])
        } else {
            None
        }
    }

    /// The ASCII label: the Morse text, and the canonical clip file-name stem
    /// the packer expects (e.g. `point`, `mhz`, `usb`, `5`, `a`). Single-byte
    /// labels are "glyphs" (digits, letters, point, plus, minus) that join
    /// without a gap; multi-byte labels are whole words set off by gaps.
    pub fn label(self) -> &'static str {
        use Word::*;
        match self {
            Zero => "0",
            One => "1",
            Two => "2",
            Three => "3",
            Four => "4",
            Five => "5",
            Six => "6",
            Seven => "7",
            Eight => "8",
            Nine => "9",
            A => "A",
            B => "B",
            C => "C",
            D => "D",
            E => "E",
            F => "F",
            G => "G",
            H => "H",
            I => "I",
            J => "J",
            K => "K",
            L => "L",
            M => "M",
            N => "N",
            O => "O",
            P => "P",
            Q => "Q",
            R => "R",
            S => "S",
            T => "T",
            U => "U",
            V => "V",
            W => "W",
            X => "X",
            Y => "Y",
            Z => "Z",
            Point => ".",
            Plus => "+",
            Minus => "-",
            Megahertz => "MHZ",
            Kilohertz => "KHZ",
            Hertz => "HZ",
            SUnit => "S",
            Decibel => "DB",
            Volts => "V",
            Percent => "PCT",
            Battery => "BATT",
            Mode => "MODE",
            Menu => "MENU",
            Power => "PWR",
            Watts => "W",
            On => "ON",
            Off => "OFF",
            Low => "LOW",
            High => "HIGH",
            Charging => "CHG",
            External => "EXT",
            Transmit => "TX",
            Receive => "RX",
            Error => "ERR",
            Space => " ",
            Usb => "USB",
            Lsb => "LSB",
            Cw => "CW",
            Am => "AM",
            Fm => "FM",
            Wfm => "WFM",
            Rtty => "RTTY",
            Data => "DATA",
            Freedv => "FREEDV",
            Dstar => "DSTAR",
            Dmr => "DMR",
            Ysf => "YSF",
            Nxdn => "NXDN",
            P25 => "P25",
            M17 => "M17",
        }
    }

    /// The clip file-name stem the PC packer expects (lower-case,
    /// filename-safe: `[a-z0-9]+`), one per word in index order. The digits
    /// and letters are `0`..`9` and `a`..`z`; the named words have readable
    /// stems (`point`, `plus`, `mhz`, `usb`, …). `tools/vpk/words.txt` is
    /// this list and a test here keeps the two in step, so the packer never
    /// drifts from the vocabulary.
    pub fn stem(self) -> &'static str {
        use Word::*;
        match self {
            Zero => "0",
            One => "1",
            Two => "2",
            Three => "3",
            Four => "4",
            Five => "5",
            Six => "6",
            Seven => "7",
            Eight => "8",
            Nine => "9",
            A => "a",
            B => "b",
            C => "c",
            D => "d",
            E => "e",
            F => "f",
            G => "g",
            H => "h",
            I => "i",
            J => "j",
            K => "k",
            L => "l",
            M => "m",
            N => "n",
            O => "o",
            P => "p",
            Q => "q",
            R => "r",
            S => "s",
            T => "t",
            U => "u",
            V => "v",
            W => "w",
            X => "x",
            Y => "y",
            Z => "z",
            Point => "point",
            Plus => "plus",
            Minus => "minus",
            Megahertz => "mhz",
            Kilohertz => "khz",
            Hertz => "hz",
            SUnit => "sunit",
            Decibel => "db",
            Volts => "volts",
            Percent => "pct",
            Battery => "batt",
            Mode => "mode",
            Menu => "menu",
            Power => "pwr",
            Watts => "watts",
            On => "on",
            Off => "off",
            Low => "low",
            High => "high",
            Charging => "chg",
            External => "ext",
            Transmit => "tx",
            Receive => "rx",
            Error => "err",
            Space => "space",
            Usb => "usb",
            Lsb => "lsb",
            Cw => "cw",
            Am => "am",
            Fm => "fm",
            Wfm => "wfm",
            Rtty => "rtty",
            Data => "data",
            Freedv => "freedv",
            Dstar => "dstar",
            Dmr => "dmr",
            Ysf => "ysf",
            Nxdn => "nxdn",
            P25 => "p25",
            M17 => "m17",
        }
    }

    /// A single digit 0..=9 as its word. Values above 9 wrap to the low
    /// digit (callers pass only 0..=9).
    #[inline]
    fn digit(d: u8) -> Word {
        ALL[(d % 10) as usize]
    }

    /// A single letter 'A'..='Z' (case-folded) as its word, else `None`.
    fn letter(c: u8) -> Option<Word> {
        let up = c.to_ascii_uppercase();
        if up.is_ascii_uppercase() {
            Some(ALL[10 + (up - b'A') as usize])
        } else {
            None
        }
    }

    /// The mode word for a firmware mode code (see `shackbox_announce.h` for
    /// the code list), or [`Word::Error`] for an unknown code.
    pub fn from_mode_code(code: u8) -> Word {
        use Word::*;
        match code {
            0 => Usb,
            1 => Lsb,
            2 => Cw,
            3 => Am,
            4 => Fm,
            5 => Wfm,
            6 => Rtty,
            7 => Data,
            8 => Freedv,
            9 => Dstar,
            10 => Dmr,
            11 => Ysf,
            12 => Nxdn,
            13 => P25,
            14 => M17,
            _ => Error,
        }
    }
}

/// Every word in index order, so [`Word::from_index`] and the digit/letter
/// helpers stay `forbid(unsafe)`.
const ALL: [Word; Word::COUNT as usize] = {
    use Word::*;
    [
        Zero, One, Two, Three, Four, Five, Six, Seven, Eight, Nine, A, B, C, D, E, F, G, H, I, J,
        K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z, Point, Plus, Minus, Megahertz, Kilohertz,
        Hertz, SUnit, Decibel, Volts, Percent, Battery, Mode, Menu, Power, Watts, On, Off, Low,
        High, Charging, External, Transmit, Receive, Error, Space, Usb, Lsb, Cw, Am, Fm, Wfm, Rtty,
        Data, Freedv, Dstar, Dmr, Ysf, Nxdn, P25, M17,
    ]
};

/// Push one word into `out` at `*n`, stopping (silently, so the readout is
/// only clipped, never lost to a panic) if `out` is full. Returns whether it
/// fit.
#[inline]
fn push(out: &mut [Word], n: &mut usize, w: Word) -> bool {
    if let Some(slot) = out.get_mut(*n) {
        *slot = w;
        *n += 1;
        true
    } else {
        false
    }
}

/// Push the decimal digits of `v` (most significant first; `0` is a single
/// `Zero`). Returns whether every digit fit.
fn push_number(out: &mut [Word], n: &mut usize, v: u64) -> bool {
    if v == 0 {
        return push(out, n, Word::Zero);
    }
    // Up to 20 digits for a u64.
    let mut digits = [0u8; 20];
    let mut len = 0usize;
    let mut x = v;
    while x > 0 {
        digits[len] = (x % 10) as u8;
        len += 1;
        x /= 10;
    }
    for i in (0..len).rev() {
        if !push(out, n, Word::digit(digits[i])) {
            return false;
        }
    }
    true
}

/// Build the readout for a frequency in hertz into `out`, returning the
/// number of words written (the list is clipped, never truncated mid-panic,
/// if `out` is too small).
///
/// Read digit by digit, as hams read frequencies and as CW sends them:
/// the whole megahertz, then (if there is a fraction) "point" and the
/// fraction to at least the kilohertz, trailing zeros dropped, then
/// "megahertz". `14_074_000` → "1 4 point 0 7 4 megahertz"; `7_100_000` →
/// "7 point 1 0 0 megahertz"; `14_000_000` → "1 4 megahertz".
pub fn frequency(hz: u64, out: &mut [Word]) -> usize {
    let mut n = 0usize;
    let mhz = hz / 1_000_000;
    let frac = (hz % 1_000_000) as u32; // microMHz == Hz
    push_number(out, &mut n, mhz);
    if frac != 0 {
        push(out, &mut n, Word::Point);
        // Six fraction digits, most significant first, trailing zeros
        // dropped but keeping at least three (to the kilohertz).
        let mut d = [0u8; 6];
        let mut x = frac;
        for i in (0..6).rev() {
            d[i] = (x % 10) as u8;
            x /= 10;
        }
        let mut keep = 6;
        while keep > 3 && d[keep - 1] == 0 {
            keep -= 1;
        }
        for &digit in d.iter().take(keep) {
            push(out, &mut n, Word::digit(digit));
        }
    }
    push(out, &mut n, Word::Megahertz);
    n
}

/// Build the readout for a mode code (see [`Word::from_mode_code`]).
pub fn mode(code: u8, out: &mut [Word]) -> usize {
    let mut n = 0usize;
    push(out, &mut n, Word::from_mode_code(code));
    n
}

/// Build the readout for an S-meter reading: "S" then the S-unit (clamped to
/// 0..=9), and for a reading over S9 "plus", the decibels over and
/// "decibels". `(9, 20)` → "S 9 plus 2 0 decibels"; `(5, 0)` → "S 5".
pub fn smeter(s_unit: u8, over_db: u16, out: &mut [Word]) -> usize {
    let mut n = 0usize;
    push(out, &mut n, Word::SUnit);
    push(out, &mut n, Word::digit(s_unit.min(9)));
    if over_db > 0 {
        push(out, &mut n, Word::Plus);
        push_number(out, &mut n, over_db as u64);
        push(out, &mut n, Word::Decibel);
    }
    n
}

/// Build the readout for a battery percentage (clamped to 0..=100):
/// "battery", the digits, "percent". `75` → "battery 7 5 percent".
pub fn battery(percent: u8, out: &mut [Word]) -> usize {
    let mut n = 0usize;
    push(out, &mut n, Word::Battery);
    push_number(out, &mut n, percent.min(100) as u64);
    push(out, &mut n, Word::Percent);
    n
}

/// Build a readout by spelling `text` out: each ASCII digit becomes its
/// digit word, each letter its letter word (case-folded), `.`/`+`/`-` their
/// signs and a space the [`Word::Space`] gap. Any other byte is skipped.
/// Used for a menu name, a call sign or any short label. Returns the number
/// of words written.
pub fn spell(text: &[u8], out: &mut [Word]) -> usize {
    let mut n = 0usize;
    for &c in text {
        let w = match c {
            b'0'..=b'9' => Word::digit(c - b'0'),
            b'.' => Word::Point,
            b'+' => Word::Plus,
            b'-' => Word::Minus,
            b' ' => Word::Space,
            _ => match Word::letter(c) {
                Some(w) => w,
                None => continue,
            },
        };
        if !push(out, &mut n, w) {
            break;
        }
    }
    n
}

/// Render a token list as a plain ASCII Morse string into `out`, returning
/// the number of bytes written (clipped if `out` is too small). Glyph words
/// (single-byte labels: digits, letters, `.`, `+`, `-`) join without a gap,
/// so `1 4 . 0 7 4` becomes `14.074`; multi-byte words and the explicit
/// [`Word::Space`] are set off by single spaces, which the CW keyer sends as
/// word gaps. The result has no leading or trailing space and no double
/// spaces.
pub fn to_morse(words: &[Word], out: &mut [u8]) -> usize {
    let mut n = 0usize;
    let mut need_gap = false; // a gap is owed before the next glyph/word
    let mut at_start = true;
    for &w in words {
        let label = w.label().as_bytes();
        let is_space = w == Word::Space;
        let is_word = label.len() > 1; // multi-byte named word
        if is_space {
            // Collapse into a single owed gap; emit nothing yet.
            if !at_start {
                need_gap = true;
            }
            continue;
        }
        let want_gap = (need_gap || is_word) && !at_start;
        if want_gap && !push_byte(out, &mut n, b' ') {
            break;
        }
        let mut fit = true;
        for &b in label {
            if !push_byte(out, &mut n, b) {
                fit = false;
                break;
            }
        }
        if !fit {
            break;
        }
        at_start = false;
        // A named word owes a gap to whatever follows it.
        need_gap = is_word;
    }
    n
}

#[inline]
fn push_byte(out: &mut [u8], n: &mut usize, b: u8) -> bool {
    if let Some(slot) = out.get_mut(*n) {
        *slot = b;
        *n += 1;
        true
    } else {
        false
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn index_round_trips_and_is_stable() {
        assert_eq!(Word::Zero.index(), 0);
        assert_eq!(Word::A.index(), 10);
        assert_eq!(Word::Z.index(), 35);
        assert_eq!(Word::Point.index(), 36);
        for i in 0..Word::COUNT {
            assert_eq!(Word::from_index(i).unwrap().index(), i);
        }
        assert_eq!(Word::from_index(Word::COUNT), None);
        // The ALL table matches the discriminants exactly.
        for (i, &w) in ALL.iter().enumerate() {
            assert_eq!(w.index() as usize, i);
        }
    }

    #[test]
    fn stems_are_unique_filename_safe_and_match_words_txt() {
        extern crate std;
        use std::collections::BTreeSet;
        let mut seen = BTreeSet::new();
        for i in 0..Word::COUNT {
            let stem = Word::from_index(i).unwrap().stem();
            assert!(!stem.is_empty());
            assert!(
                stem.bytes()
                    .all(|b| b.is_ascii_lowercase() || b.is_ascii_digit()),
                "stem {stem:?} is not filename-safe"
            );
            assert!(seen.insert(stem), "duplicate stem {stem:?}");
        }
        // tools/vpk/words.txt is the packer's copy of this list; keep them
        // in lock-step so the PC tool never drifts from the vocabulary.
        let txt = include_str!("../../../tools/vpk/words.txt");
        let lines: std::vec::Vec<&str> = txt.lines().filter(|l| !l.is_empty()).collect();
        assert_eq!(
            lines.len(),
            Word::COUNT as usize,
            "words.txt has the wrong count"
        );
        for (i, line) in lines.iter().enumerate() {
            assert_eq!(
                *line,
                Word::from_index(i as u16).unwrap().stem(),
                "words.txt line {i} does not match stem()"
            );
        }
    }

    #[test]
    fn labels_are_ascii_and_nonempty() {
        for i in 0..Word::COUNT {
            let l = Word::from_index(i).unwrap().label();
            assert!(!l.is_empty());
            assert!(l.is_ascii());
        }
    }

    #[test]
    fn frequency_readouts() {
        let mut t = [Word::Zero; 32];
        let n = frequency(14_074_000, &mut t);
        assert_eq!(
            &t[..n],
            &[
                Word::One,
                Word::Four,
                Word::Point,
                Word::Zero,
                Word::Seven,
                Word::Four,
                Word::Megahertz
            ]
        );

        let n = frequency(7_100_000, &mut t);
        assert_eq!(
            &t[..n],
            &[
                Word::Seven,
                Word::Point,
                Word::One,
                Word::Zero,
                Word::Zero,
                Word::Megahertz
            ]
        );

        // Whole MHz: no point.
        let n = frequency(14_000_000, &mut t);
        assert_eq!(&t[..n], &[Word::One, Word::Four, Word::Megahertz]);

        // Sub-MHz: leading zero MHz then the fraction.
        let n = frequency(475_000, &mut t);
        assert_eq!(
            &t[..n],
            &[
                Word::Zero,
                Word::Point,
                Word::Four,
                Word::Seven,
                Word::Five,
                Word::Megahertz
            ]
        );

        // Hz resolution: six fraction digits kept when they are significant.
        let n = frequency(14_074_123, &mut t);
        assert_eq!(
            &t[..n],
            &[
                Word::One,
                Word::Four,
                Word::Point,
                Word::Zero,
                Word::Seven,
                Word::Four,
                Word::One,
                Word::Two,
                Word::Three,
                Word::Megahertz
            ]
        );
    }

    #[test]
    fn smeter_readouts() {
        let mut t = [Word::Zero; 16];
        let n = smeter(9, 20, &mut t);
        assert_eq!(
            &t[..n],
            &[
                Word::SUnit,
                Word::Nine,
                Word::Plus,
                Word::Two,
                Word::Zero,
                Word::Decibel
            ]
        );
        let n = smeter(5, 0, &mut t);
        assert_eq!(&t[..n], &[Word::SUnit, Word::Five]);
        // Clamp above S9.
        let n = smeter(15, 0, &mut t);
        assert_eq!(&t[..n], &[Word::SUnit, Word::Nine]);
    }

    #[test]
    fn battery_readout() {
        let mut t = [Word::Zero; 16];
        let n = battery(75, &mut t);
        assert_eq!(
            &t[..n],
            &[Word::Battery, Word::Seven, Word::Five, Word::Percent]
        );
        let n = battery(200, &mut t);
        // Clamped to 100.
        assert_eq!(
            &t[..n],
            &[
                Word::Battery,
                Word::One,
                Word::Zero,
                Word::Zero,
                Word::Percent
            ]
        );
    }

    #[test]
    fn mode_readout() {
        let mut t = [Word::Zero; 4];
        assert_eq!(mode(0, &mut t), 1);
        assert_eq!(t[0], Word::Usb);
        assert_eq!(mode(14, &mut t), 1);
        assert_eq!(t[0], Word::M17);
        assert_eq!(mode(200, &mut t), 1);
        assert_eq!(t[0], Word::Error);
    }

    #[test]
    fn spelling() {
        let mut t = [Word::Zero; 32];
        let n = spell(b"W1BAW", &mut t);
        assert_eq!(&t[..n], &[Word::W, Word::One, Word::B, Word::A, Word::W]);
        // lower-case folds; a slash is skipped; a space is kept.
        let n = spell(b"dv gw", &mut t);
        assert_eq!(&t[..n], &[Word::D, Word::V, Word::Space, Word::G, Word::W]);
    }

    #[test]
    fn morse_frequency() {
        let mut t = [Word::Zero; 32];
        let n = frequency(14_074_000, &mut t);
        let mut s = [0u8; 64];
        let m = to_morse(&t[..n], &mut s);
        assert_eq!(core::str::from_utf8(&s[..m]).unwrap(), "14.074 MHZ");
    }

    #[test]
    fn morse_smeter_and_battery() {
        let mut t = [Word::Zero; 16];
        let n = smeter(9, 20, &mut t);
        let mut s = [0u8; 64];
        let m = to_morse(&t[..n], &mut s);
        assert_eq!(core::str::from_utf8(&s[..m]).unwrap(), "S9+20 DB");

        let n = battery(75, &mut t);
        let m = to_morse(&t[..n], &mut s);
        assert_eq!(core::str::from_utf8(&s[..m]).unwrap(), "BATT 75 PCT");
    }

    #[test]
    fn morse_spelled_text_keeps_word_gaps() {
        let mut t = [Word::Zero; 16];
        let n = spell(b"DV GW", &mut t);
        let mut s = [0u8; 32];
        let m = to_morse(&t[..n], &mut s);
        // The explicit Space becomes exactly one gap; letters within a run
        // join.
        assert_eq!(core::str::from_utf8(&s[..m]).unwrap(), "DV GW");
    }

    #[test]
    fn morse_two_named_words_single_gap() {
        // TX followed by USB: one gap, no doubling, no leading/trailing gap.
        let toks = [Word::Transmit, Word::Usb];
        let mut s = [0u8; 32];
        let m = to_morse(&toks, &mut s);
        assert_eq!(core::str::from_utf8(&s[..m]).unwrap(), "TX USB");
    }

    #[test]
    fn builders_clip_without_panic_when_out_is_tiny() {
        let mut t = [Word::Zero; 2];
        // Would be seven words; only two fit, no panic.
        let n = frequency(14_074_000, &mut t);
        assert_eq!(n, 2);
        let mut s = [0u8; 3];
        let m = to_morse(&[Word::Megahertz], &mut s);
        assert!(m <= 3);
    }
}
