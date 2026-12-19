//! The characters the trainer works with, their classes, the Koch order,
//! and a tokenizer that compares text by its Morse sound.

use cw::morse::{code_of, prosign, Code};

/// Every character the trainer sends, by index (a `u64` bit mask selects a
/// set of them). Letters 0..26, digits 26..36, punctuation 36..50,
/// prosigns 50..56.
pub const CHARS: [&str; 56] = [
    "A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P", "Q", "R",
    "S", "T", "U", "V", "W", "X", "Y", "Z", //
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", //
    ".", ",", "?", "/", "=", "+", "-", "'", "\"", ":", "@", "(", ")", "!", //
    "<AR>", "<BT>", "<KN>", "<SK>", "<BK>", "<AS>",
];

pub const N_CHARS: usize = CHARS.len();

/// Character classes (bits of the `CHARSET` setting).
pub const CLASS_ALPHA: u8 = 1;
pub const CLASS_DIGIT: u8 = 2;
pub const CLASS_PUNCT: u8 = 4;
pub const CLASS_PROSIGN: u8 = 8;

/// Mask of every character in the classes `classes`.
pub fn class_mask(classes: u8) -> u64 {
    let mut m = 0u64;
    if classes & CLASS_ALPHA != 0 {
        m |= (1u64 << 26) - 1;
    }
    if classes & CLASS_DIGIT != 0 {
        m |= ((1u64 << 10) - 1) << 26;
    }
    if classes & CLASS_PUNCT != 0 {
        m |= ((1u64 << 14) - 1) << 36;
    }
    if classes & CLASS_PROSIGN != 0 {
        m |= ((1u64 << 6) - 1) << 50;
    }
    m
}

/// Mask of every character.
pub const ALL: u64 = (1u64 << N_CHARS) - 1;

/// ShackBox's own Koch order (chosen for this project, 2026-12-19): lesson 1
/// has the first two characters, each later lesson adds the next. It starts
/// with two characters of different rhythm and length, puts characters that
/// are easy to confuse (dit/dah mirrors such as A/N, D/U, K/R, B/V) several
/// lessons apart where it can, brings in the common letters first, then
/// digits, punctuation and prosigns. Characters that sound the same as one
/// already in it (+ = ( sound like <AR> <BT> <KN>) are left out.
pub const KOCH: [&str; 53] = [
    "K", "T", "O", "E", "S", "M", "R", "I", "N", "W", "U", "L", "C", "A", "H", "G", "D", "Y",
    "F", "P", "B", "Q", "V", "J", "X", "Z", //
    "5", "0", "1", "9", "2", "8", "3", "7", "4", "6", //
    ".", "?", ",", "/", "-", ":", "'", "\"", "@", ")", "!", //
    "<BT>", "<AR>", "<SK>", "<KN>", "<BK>", "<AS>",
];

/// Lessons in the Koch course (lesson 1 has two characters).
pub const KOCH_LESSONS: u16 = (KOCH.len() - 1) as u16;

/// Index in [`CHARS`] of a character or prosign written as in the table
/// (case-insensitive).
pub fn index_of(s: &str) -> Option<usize> {
    CHARS.iter().position(|c| c.eq_ignore_ascii_case(s))
}

/// Mask of the characters learned by Koch lesson `lesson` (1-based).
pub fn koch_mask(lesson: u16) -> u64 {
    let n = (lesson as usize + 1).min(KOCH.len());
    KOCH.iter()
        .take(n)
        .filter_map(|c| index_of(c))
        .fold(0u64, |m, i| m | 1u64 << i)
}

/// The character a Koch lesson adds (lesson 1 adds two; this gives the
/// second).
pub fn koch_new_char(lesson: u16) -> Option<&'static str> {
    KOCH.get(lesson as usize).copied()
}

/// One Morse sound, or a word space (0). Characters that sound the same
/// (+ and <AR>) give the same token, so text is compared by what is heard.
pub type Token = u16;

pub const SPACE: Token = 0;

fn token_of(code: Code) -> Token {
    (code.len as u16) << 8 | code.bits as u16
}

/// The token of a character index.
pub fn char_token(i: usize) -> Option<Token> {
    CHARS.get(i).and_then(|s| code_of_text(s)).map(token_of)
}

fn code_of_text(s: &str) -> Option<Code> {
    if let Some(inner) = s.strip_prefix('<').and_then(|r| r.strip_suffix('>')) {
        return prosign(inner);
    }
    let mut it = s.chars();
    let c = it.next()?;
    if it.next().is_some() {
        return None;
    }
    code_of(c)
}

/// Can Morse send this byte as a character (letters in either case)?
pub fn sendable(b: u8) -> bool {
    b.is_ascii() && code_of(b as char).is_some()
}

/// Split text into tokens: runs of white space become one [`SPACE`]
/// (none at the ends), `<XX>` prosigns one token, other characters their
/// own; characters Morse cannot send are skipped. Writes up to `out.len()`
/// tokens and returns how many; the rest of the text is dropped.
pub fn tokenize(text: &str, out: &mut [Token]) -> usize {
    let b = text.as_bytes();
    let mut n = 0;
    let mut i = 0;
    let mut space = false;
    while i < b.len() && n < out.len() {
        let c = b.get(i).copied().unwrap_or(b' ');
        i += 1;
        if c.is_ascii_whitespace() {
            space = n > 0;
            continue;
        }
        let code = if c == b'<' {
            let rest = b.get(i..).unwrap_or(&[]);
            match rest.iter().position(|&x| x == b'>') {
                Some(end) if end <= 4 => {
                    let name = core::str::from_utf8(rest.get(..end).unwrap_or(&[])).unwrap_or("");
                    i += end + 1;
                    prosign(name)
                }
                _ => None,
            }
        } else {
            code_of(c as char)
        };
        let Some(code) = code else { continue };
        if space {
            if let Some(slot) = out.get_mut(n) {
                *slot = SPACE;
                n += 1;
            }
            space = false;
            if n >= out.len() {
                break;
            }
        }
        if let Some(slot) = out.get_mut(n) {
            *slot = token_of(code);
            n += 1;
        }
    }
    n
}

/// The index in [`CHARS`] of the first character with this sound.
pub fn token_index(t: Token) -> Option<usize> {
    (0..N_CHARS).find(|&i| char_token(i) == Some(t))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn every_char_is_sendable_and_listed_once() {
        for (i, c) in CHARS.iter().enumerate() {
            assert!(char_token(i).is_some(), "{c}");
            assert_eq!(index_of(c), Some(i));
        }
        assert_eq!(class_mask(15), ALL);
        assert_eq!(class_mask(CLASS_ALPHA).count_ones(), 26);
        assert_eq!(class_mask(CLASS_DIGIT).count_ones(), 10);
        assert_eq!(class_mask(CLASS_PUNCT).count_ones(), 14);
        assert_eq!(class_mask(CLASS_PROSIGN).count_ones(), 6);
    }

    #[test]
    fn koch_order_covers_every_distinct_sound_once() {
        let mut seen = std::collections::HashSet::new();
        for k in KOCH {
            let i = index_of(k).unwrap();
            assert!(seen.insert(char_token(i).unwrap()), "{k} twice");
        }
        // Every sound in CHARS is in the course.
        for (i, c) in CHARS.iter().enumerate() {
            assert!(seen.contains(&char_token(i).unwrap()), "{c} missing");
        }
        assert_eq!(koch_mask(1).count_ones(), 2);
        assert_eq!(koch_mask(KOCH_LESSONS).count_ones() as usize, KOCH.len());
        // Each lesson adds exactly one.
        for l in 1..KOCH_LESSONS {
            assert_eq!(koch_mask(l + 1).count_ones(), koch_mask(l).count_ones() + 1);
            assert_eq!(koch_mask(l + 1) & koch_mask(l), koch_mask(l));
        }
        assert_eq!(koch_new_char(1), Some("T"));
    }

    #[test]
    fn tokenize_by_sound() {
        let mut a = [0; 16];
        let mut b = [0; 16];
        let na = tokenize("  cq  de k1abc <AR> ", &mut a);
        let nb = tokenize("CQ DE K1ABC +", &mut b);
        assert_eq!(&a[..na], &b[..nb]);
        assert_eq!(na, 2 + 1 + 2 + 1 + 5 + 1 + 1);
        // Unsendable skipped, too-long prosign skipped, output limit kept.
        let n = tokenize("A#B <XYZW>C", &mut a);
        assert_eq!(n, 4);
        let mut small = [0; 3];
        assert_eq!(tokenize("ABCDEF", &mut small), 3);
        assert_eq!(tokenize("", &mut a), 0);
        assert_eq!(token_index(a[0]), Some(0));
    }
}
