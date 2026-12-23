//! The 7-unit code of ITU-R M.476-5 (CCIR 476, also ITU-R M.625).
//!
//! Every signal has seven elements, four "B" and three "Y" (B is the higher
//! emitted frequency, Y the lower: Table 1, note 1), so 35 of the 128
//! patterns are signals and any other is a detected error.
//!
//! The table below is built from Rec. ITU-R M.476-5, Annex 1, § 2: Table 1
//! (the 32 traffic information signals: combination number, letter case,
//! figure case, ITA2 code, emitted 7-unit signal) and Table 2 (the service
//! information signals that Mode B uses: idle signal alpha, idle signal
//! beta and signal repetition; in Mode B, alpha is "phasing signal 1" and
//! signal repetition "phasing signal 2"). Each row is written as the
//! standard prints it, a string of B and Y in the order emitted, and turned
//! into bits by [`code`]. The ITA2 column is kept too, so a test can check
//! the letters against our own ITA2 table (the `rtty` crate).
//!
//! A code here is a `u8` holding the seven elements, the first emitted in
//! bit 6 and the last in bit 0, B = 1.

/// Seven elements written as B and Y, first emitted first, to a code.
pub const fn code(s: &[u8; 7]) -> u8 {
    let mut v = 0u8;
    let mut i = 0;
    while i < 7 {
        v = (v << 1) | (s[i] == b'B') as u8;
        i += 1;
    }
    v
}

/// ITA2 code written as Z and A, element 1 first (Z = 1), to the five-bit
/// value with element 1 in bit 0 (the order the `rtty` crate uses).
pub const fn ita2(s: &[u8; 5]) -> u8 {
    let mut v = 0u8;
    let mut i = 0;
    while i < 5 {
        v |= ((s[i] == b'Z') as u8) << i;
        i += 1;
    }
    v
}

/// Markers in the letter/figure columns for the signals that are not
/// printing characters.
pub const CR: u8 = b'\r';
pub const LF: u8 = b'\n';
/// Letter shift (combination 29).
pub const LTRS: u8 = 0x0F;
/// Figure shift (combination 30).
pub const FIGS: u8 = 0x0E;
/// Combination 32, "unperforated tape": prints nothing.
pub const BLANK: u8 = 0;
/// Figure case of D, the "who are you" signal: prints nothing here.
pub const WRU: u8 = 0x05;
/// Figure case of J, "audible signal" (bell).
pub const BELL: u8 = 0x07;
/// Figure case of F, G and H: "at present unassigned" (Table 1, note 2).
pub const UNASSIGNED: u8 = 0x1A;

/// One row of Table 1.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Entry {
    /// The emitted 7-unit signal.
    pub code: u8,
    /// The ITA2 five-unit code it stands for.
    pub ita2: u8,
    pub letter: u8,
    pub figure: u8,
}

const fn e(ita: &[u8; 5], sig: &[u8; 7], letter: u8, figure: u8) -> Entry {
    Entry {
        code: code(sig),
        ita2: ita2(ita),
        letter,
        figure,
    }
}

/// Table 1, in combination-number order (index 0 is combination No. 1).
pub const TABLE: [Entry; 32] = [
    e(b"ZZAAA", b"BBBYYYB", b'A', b'-'),
    e(b"ZAAZZ", b"YBYYBBB", b'B', b'?'),
    e(b"AZZZA", b"BYBBBYY", b'C', b':'),
    e(b"ZAAZA", b"BBYYBYB", b'D', WRU),
    e(b"ZAAAA", b"YBBYBYB", b'E', b'3'),
    e(b"ZAZZA", b"BBYBBYY", b'F', UNASSIGNED),
    e(b"AZAZZ", b"BYBYBBY", b'G', UNASSIGNED),
    e(b"AAZAZ", b"BYYBYBB", b'H', UNASSIGNED),
    e(b"AZZAA", b"BYBBYYB", b'I', b'8'),
    e(b"ZZAZA", b"BBBYBYY", b'J', BELL),
    e(b"ZZZZA", b"YBBBBYY", b'K', b'('),
    e(b"AZAAZ", b"BYBYYBB", b'L', b')'),
    e(b"AAZZZ", b"BYYBBBY", b'M', b'.'),
    e(b"AAZZA", b"BYYBBYB", b'N', b','),
    e(b"AAAZZ", b"BYYYBBB", b'O', b'9'),
    e(b"AZZAZ", b"BYBBYBY", b'P', b'0'),
    e(b"ZZZAZ", b"YBBBYBY", b'Q', b'1'),
    e(b"AZAZA", b"BYBYBYB", b'R', b'4'),
    e(b"ZAZAA", b"BBYBYYB", b'S', b'\''),
    e(b"AAAAZ", b"YYBYBBB", b'T', b'5'),
    e(b"ZZZAA", b"YBBBYYB", b'U', b'7'),
    e(b"AZZZZ", b"YYBBBBY", b'V', b'='),
    e(b"ZZAAZ", b"BBBYYBY", b'W', b'2'),
    e(b"ZAZZZ", b"YBYBBBY", b'X', b'/'),
    e(b"ZAZAZ", b"BBYBYBY", b'Y', b'6'),
    e(b"ZAAAZ", b"BBYYYBB", b'Z', b'+'),
    e(b"AAAZA", b"YYYBBBB", CR, CR),
    e(b"AZAAA", b"YYBBYBB", LF, LF),
    e(b"ZZZZZ", b"YBYBBYB", LTRS, LTRS),
    e(b"ZZAZZ", b"YBBYBBY", FIGS, FIGS),
    e(b"AAZAA", b"YYBBBYB", b' ', b' '),
    e(b"AAAAA", b"YBYBYBB", BLANK, BLANK),
];

/// Table 2: idle signal alpha, Mode B's "phasing signal 1" (sent in the RX
/// position while phasing; three in the DX position end an emission).
pub const ALPHA: u8 = code(b"BBBBYYY");
/// Table 2: idle signal beta (between messages in selective Mode B).
pub const BETA: u8 = code(b"BBYYBBY");
/// Table 2: signal repetition, Mode B's "phasing signal 2" (sent in the DX
/// position while phasing).
pub const REP: u8 = code(b"YBBYYBB");

/// What a received code is.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Sym {
    /// A traffic signal: index into [`TABLE`] (combination number - 1).
    Traffic(u8),
    Alpha,
    Beta,
    Rep,
}

const fn build_inverse() -> [u8; 128] {
    let mut t = [0u8; 128];
    let mut i = 0;
    while i < 32 {
        t[TABLE[i].code as usize] = i as u8 + 1;
        i += 1;
    }
    t[ALPHA as usize] = 33;
    t[BETA as usize] = 34;
    t[REP as usize] = 35;
    t
}

static INVERSE: [u8; 128] = build_inverse();

/// The signal a 7-bit code is, or `None` for a mutilated one (not four B
/// and three Y, which no signal of the table is not).
pub fn lookup(c: u8) -> Option<Sym> {
    match INVERSE.get(c as usize).copied().unwrap_or(0) {
        0 => None,
        33 => Some(Sym::Alpha),
        34 => Some(Sym::Beta),
        35 => Some(Sym::Rep),
        n => Some(Sym::Traffic(n - 1)),
    }
}

/// Four B and three Y: an unmutilated signal.
pub fn valid(c: u8) -> bool {
    c < 128 && c.count_ones() == 4
}

/// The code with every element inverted (B for Y): what a receiver with
/// its tones the wrong way round sees, and also the 3B/4Y form selective
/// Mode B sends (M.476-5 § 3.2.3.2).
pub fn invert(c: u8) -> u8 {
    !c & 0x7F
}

/// The code for a character in the given case: `Some((code, figures))`
/// where `figures` says which case it needs (`None` when either case does,
/// as for CR, LF, space). Used by the test encoder.
pub fn find(ch: u8) -> Option<(u8, Option<bool>)> {
    for t in TABLE.iter() {
        if t.letter == ch && t.figure == ch {
            return Some((t.code, None));
        }
    }
    for t in TABLE.iter() {
        if t.letter == ch {
            return Some((t.code, Some(false)));
        }
        if t.figure == ch {
            return Some((t.code, Some(true)));
        }
    }
    None
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_35_signals_are_all_the_four_b_three_y_patterns() {
        let mut seen = [false; 128];
        let all = TABLE.iter().map(|t| t.code).chain([ALPHA, BETA, REP]);
        for c in all {
            assert!(valid(c), "{c:07b} is not 4B/3Y");
            assert!(!seen[c as usize], "{c:07b} twice");
            seen[c as usize] = true;
        }
        let n4 = (0u8..128).filter(|c| c.count_ones() == 4).count();
        assert_eq!(n4, 35);
        assert_eq!(seen.iter().filter(|&&s| s).count(), n4);
        for c in 0u8..128 {
            assert_eq!(lookup(c).is_some(), valid(c), "{c:07b}");
        }
    }

    #[test]
    fn inverse_round_trips() {
        for (i, t) in TABLE.iter().enumerate() {
            assert_eq!(lookup(t.code), Some(Sym::Traffic(i as u8)));
        }
        assert_eq!(lookup(ALPHA), Some(Sym::Alpha));
        assert_eq!(lookup(BETA), Some(Sym::Beta));
        assert_eq!(lookup(REP), Some(Sym::Rep));
    }

    #[test]
    fn an_inverted_signal_is_never_a_signal() {
        for c in 0u8..128 {
            if valid(c) {
                assert!(!valid(invert(c)));
            }
        }
    }

    #[test]
    fn ita2_column_is_the_32_five_bit_codes() {
        let mut seen = [false; 32];
        for t in TABLE.iter() {
            assert!(!seen[t.ita2 as usize]);
            seen[t.ita2 as usize] = true;
        }
    }

    #[test]
    fn letters_match_our_ita2_table_in_the_rtty_crate() {
        use rtty::baudot::{decode, Shift, FIGS as RF, LTRS as RL};
        for t in TABLE.iter() {
            match t.letter {
                LTRS => assert_eq!(t.ita2, RL),
                FIGS => assert_eq!(t.ita2, RF),
                BLANK => assert_eq!(t.ita2, 0),
                c => assert_eq!(decode(t.ita2, Shift::Letters), c, "letter {}", c as char),
            }
            if t.figure.is_ascii_digit() {
                assert_eq!(
                    decode(t.ita2, Shift::Figures),
                    t.figure,
                    "figure {}",
                    t.figure as char
                );
            }
        }
    }

    #[test]
    fn find_gives_back_the_case() {
        assert_eq!(find(b'A'), Some((TABLE[0].code, Some(false))));
        assert_eq!(find(b'-'), Some((TABLE[0].code, Some(true))));
        assert_eq!(find(b' '), Some((TABLE[30].code, None)));
        assert_eq!(find(b'#'), None);
        for c in (b'A'..=b'Z').chain(b'0'..=b'9') {
            let (code, _) = find(c).unwrap();
            let Some(Sym::Traffic(i)) = lookup(code) else {
                panic!()
            };
            let t = TABLE[i as usize];
            assert!(t.letter == c || t.figure == c);
        }
    }
}
