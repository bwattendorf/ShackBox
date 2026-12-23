//! Scoring of head copy and copy tests: what was sent against what the
//! operator wrote (typed or keyed back), compared by Morse sound.
//!
//! The character error rate is the edit distance (characters left out,
//! added or wrong, word spaces included) over the characters sent. An
//! alignment of the two gives each sent character right or missed, for the
//! per-character statistics.

use crate::chars::{tokenize, Token, SPACE};
use crate::progress::Progress;

/// Longest text scored at once, characters and spaces (score word by word
/// or line by line).
pub const MAX_TOKENS: usize = 64;

#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct CopyScore {
    /// Characters sent (spaces not counted).
    pub sent: u16,
    /// Edits to turn the copy into what was sent.
    pub errors: u16,
    /// Errors per thousand characters sent (may pass 1000 when much extra
    /// was written).
    pub cer_permille: u32,
    /// Sent characters copied right.
    pub right: u16,
    /// Longest run of sent characters copied right.
    pub best_run: u16,
}

/// Longest text [`Scorer::score_long`] compares, characters and spaces.
pub const MAX_LONG_TOKENS: usize = 256;
/// Longest piece of the sent text compared at once by `score_long` (word
/// boundaries; leaves room in the table for a copy a little longer).
const SEGMENT: usize = 48;

/// Holds the comparison table (65 x 65 bytes) so it is not on the stack.
pub struct Scorer {
    d: [[u8; MAX_TOKENS + 1]; MAX_TOKENS + 1],
}

impl Default for Scorer {
    fn default() -> Self {
        Self::new()
    }
}

impl Scorer {
    pub const fn new() -> Self {
        Scorer {
            d: [[0; MAX_TOKENS + 1]; MAX_TOKENS + 1],
        }
    }

    /// Score `got` against `sent`; with `progress`, count each sent
    /// character right or missed. Text past [`MAX_TOKENS`] is not scored.
    pub fn score(&mut self, sent: &str, got: &str, progress: Option<&mut Progress>) -> CopyScore {
        let mut a = [0 as Token; MAX_TOKENS];
        let mut b = [0 as Token; MAX_TOKENS];
        let na = tokenize(sent, &mut a);
        let nb = tokenize(got, &mut b);
        let a = a.get(..na).unwrap_or(&[]);
        let b = b.get(..nb).unwrap_or(&[]);
        let mut right_at = [false; MAX_TOKENS];
        let errors = self.align(a, b, &mut right_at);
        let blank = nb == 0;
        summarise(a, &right_at, errors, blank, progress)
    }

    /// Score a copy of a longer text (up to [`MAX_LONG_TOKENS`]: a whole
    /// over of a QSO). The error count and rate are exact (a two-row edit
    /// distance over the whole text). Which characters were copied right
    /// (for the statistics and the best run) comes from pieces: the sent
    /// text is cut at word spaces into pieces of at most 48 characters and
    /// spaces, and each piece is lined up with the stretch of the copy,
    /// ending at a word space, that matches it best (the last piece with
    /// the rest of the copy). For texts that fit in [`MAX_TOKENS`] the
    /// result is the same as [`Scorer::score`]. Text past
    /// [`MAX_LONG_TOKENS`] is not scored.
    pub fn score_long(
        &mut self,
        sent: &str,
        got: &str,
        progress: Option<&mut Progress>,
    ) -> CopyScore {
        let mut a = [0 as Token; MAX_LONG_TOKENS];
        let mut b = [0 as Token; MAX_LONG_TOKENS];
        let na = tokenize(sent, &mut a);
        let nb = tokenize(got, &mut b);
        if na <= MAX_TOKENS && nb <= MAX_TOKENS {
            return self.score(sent, got, progress);
        }
        let a = a.get(..na).unwrap_or(&[]);
        let b = b.get(..nb).unwrap_or(&[]);
        let mut right_at = [false; MAX_LONG_TOKENS];
        let (mut i, mut j) = (0usize, 0usize);
        while i < na {
            // This piece of the sent text: up to SEGMENT, ending before a
            // word space when there is one in reach.
            let rest = a.get(i..).unwrap_or(&[]);
            let last = rest.len() <= SEGMENT;
            let len = if last {
                rest.len()
            } else {
                rest.get(..=SEGMENT)
                    .and_then(|r| r.iter().rposition(|&t| t == SPACE))
                    .filter(|&p| p > 0)
                    .unwrap_or(SEGMENT)
            };
            let piece = rest.get(..len).unwrap_or(&[]);
            let copy = b.get(j..).unwrap_or(&[]);
            let mut flags = [false; MAX_TOKENS];
            let take = if last {
                copy.len().min(MAX_TOKENS)
            } else {
                // Try every end at a word space (and the end of the copy)
                // that fits the table; keep the best, the shortest on a tie.
                let mut best = (u32::MAX, 0usize);
                for end in 0..=copy.len().min(MAX_TOKENS) {
                    let at_boundary = end == copy.len() || copy.get(end) == Some(&SPACE);
                    if !at_boundary {
                        continue;
                    }
                    let e = self.align(piece, copy.get(..end).unwrap_or(&[]), &mut flags) as u32;
                    if e < best.0 {
                        best = (e, end);
                    }
                }
                best.1
            };
            self.align(piece, copy.get(..take).unwrap_or(&[]), &mut flags);
            for (k, &f) in flags.iter().take(len).enumerate() {
                if let Some(r) = right_at.get_mut(i + k) {
                    *r = f;
                }
            }
            // Step over the word spaces where the texts were cut.
            i += len;
            if a.get(i) == Some(&SPACE) {
                i += 1;
            }
            j += take;
            if b.get(j) == Some(&SPACE) {
                j += 1;
            }
        }
        let errors = edit_distance(a, b);
        summarise(a, &right_at, errors, nb == 0, progress)
    }

    /// Edit distance between `a` and `b` (each at most [`MAX_TOKENS`]),
    /// with each token of `a` copied right marked in `right_at`.
    fn align(&mut self, a: &[Token], b: &[Token], right_at: &mut [bool]) -> u16 {
        let (na, nb) = (a.len().min(MAX_TOKENS), b.len().min(MAX_TOKENS));
        let a = a.get(..na).unwrap_or(&[]);
        let b = b.get(..nb).unwrap_or(&[]);
        self.fill(a, b);
        let errors = self.cell(na, nb) as u16;
        right_at.iter_mut().for_each(|r| *r = false);

        // Walk back through the table: a diagonal step with equal tokens is
        // a sent character copied right.
        let (mut i, mut j) = (na, nb);
        while i > 0 || j > 0 {
            let here = self.cell(i, j);
            let same = i > 0 && j > 0 && a.get(i - 1) == b.get(j - 1);
            if i > 0 && j > 0 && here == self.cell(i - 1, j - 1) + u8::from(!same) {
                if same {
                    if let Some(r) = right_at.get_mut(i - 1) {
                        *r = true;
                    }
                }
                i -= 1;
                j -= 1;
            } else if i > 0 && here == self.cell(i - 1, j) + 1 {
                i -= 1;
            } else {
                j = j.saturating_sub(1);
            }
        }
        errors
    }

    fn cell(&self, i: usize, j: usize) -> u8 {
        self.d
            .get(i)
            .and_then(|r| r.get(j))
            .copied()
            .unwrap_or(u8::MAX)
    }

    fn fill(&mut self, a: &[Token], b: &[Token]) {
        for i in 0..=a.len() {
            for j in 0..=b.len() {
                let v = if i == 0 {
                    j as u8
                } else if j == 0 {
                    i as u8
                } else {
                    let same = a.get(i - 1) == b.get(j - 1);
                    let sub = self.cell(i - 1, j - 1).saturating_add(u8::from(!same));
                    let del = self.cell(i - 1, j).saturating_add(1);
                    let ins = self.cell(i, j - 1).saturating_add(1);
                    sub.min(del).min(ins)
                };
                if let Some(c) = self.d.get_mut(i).and_then(|r| r.get_mut(j)) {
                    *c = v;
                }
            }
        }
    }
}

/// Edit distance in two rows (any length up to [`MAX_LONG_TOKENS`]).
fn edit_distance(a: &[Token], b: &[Token]) -> u16 {
    let b = b.get(..b.len().min(MAX_LONG_TOKENS)).unwrap_or(&[]);
    let mut prev = [0u16; MAX_LONG_TOKENS + 1];
    let mut cur = [0u16; MAX_LONG_TOKENS + 1];
    for (j, p) in prev.iter_mut().enumerate().take(b.len() + 1) {
        *p = j as u16;
    }
    for (i, &ta) in a.iter().enumerate() {
        if let Some(c) = cur.first_mut() {
            *c = (i + 1) as u16;
        }
        for (j, &tb) in b.iter().enumerate() {
            let sub = prev
                .get(j)
                .copied()
                .unwrap_or(u16::MAX)
                .saturating_add(u16::from(ta != tb));
            let del = prev
                .get(j + 1)
                .copied()
                .unwrap_or(u16::MAX)
                .saturating_add(1);
            let ins = cur.get(j).copied().unwrap_or(u16::MAX).saturating_add(1);
            if let Some(c) = cur.get_mut(j + 1) {
                *c = sub.min(del).min(ins);
            }
        }
        core::mem::swap(&mut prev, &mut cur);
    }
    prev.get(b.len()).copied().unwrap_or(u16::MAX)
}

/// The score from the sent tokens, which of them were copied right and the
/// edit count. `blank`: nothing was copied.
fn summarise(
    a: &[Token],
    right_at: &[bool],
    errors: u16,
    blank: bool,
    progress: Option<&mut Progress>,
) -> CopyScore {
    let sent_chars = a.iter().filter(|&&t| t != SPACE).count() as u16;
    let mut score = CopyScore {
        sent: sent_chars,
        errors,
        cer_permille: if sent_chars == 0 {
            if blank {
                0
            } else {
                1000
            }
        } else {
            errors as u32 * 1000 / sent_chars as u32
        },
        ..CopyScore::default()
    };
    let mut run = 0u16;
    let mut prog = progress;
    for (k, &t) in a.iter().enumerate() {
        if t == SPACE {
            continue;
        }
        let ok = right_at.get(k).copied().unwrap_or(false);
        if let Some(p) = prog.as_deref_mut() {
            p.record_token(t, ok);
        }
        if ok {
            score.right += 1;
            run += 1;
            score.best_run = score.best_run.max(run);
        } else {
            run = 0;
        }
    }
    score
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::chars::index_of;

    #[test]
    fn perfect_and_wrong_copies() {
        let mut s = Scorer::new();
        let r = s.score("CQ DE K1ABC", "cq de k1abc", None);
        assert_eq!(
            (r.sent, r.errors, r.cer_permille, r.right, r.best_run),
            (9, 0, 0, 9, 9)
        );
        // One wrong letter.
        let r = s.score("K1ABC", "K1AVC", None);
        assert_eq!(
            (r.errors, r.cer_permille, r.right, r.best_run),
            (1, 200, 4, 3)
        );
        // One left out, one added.
        assert_eq!(s.score("PARIS", "PRIS", None).errors, 1);
        assert_eq!(s.score("PARIS", "PARRIS", None).errors, 1);
        // Missing word space counts too.
        assert_eq!(s.score("AB CD", "ABCD", None).errors, 1);
        // Nothing copied: every character missed.
        let r = s.score("TEST", "", None);
        assert_eq!((r.errors, r.cer_permille, r.right), (4, 1000, 0));
        assert_eq!(s.score("", "", None).cer_permille, 0);
        assert_eq!(s.score("", "XYZ", None).cer_permille, 1000);
        // Same sound counts as right (+ is <AR>).
        assert_eq!(s.score("<AR>", "+", None).errors, 0);
    }

    #[test]
    fn statistics_per_character() {
        let mut s = Scorer::new();
        let mut p = Progress::new();
        s.score("HELLO", "HFLLO", Some(&mut p));
        s.score("EEL", "EEL", Some(&mut p));
        let e = index_of("E").unwrap();
        let l = index_of("L").unwrap();
        assert_eq!(p.stats(e), (3, 1));
        assert_eq!(p.stats(l), (3, 0));
        assert_eq!(
            p.stats(index_of("F").unwrap()),
            (0, 0),
            "only sent characters count"
        );
    }

    #[test]
    fn error_rate_grows_with_errors() {
        let mut s = Scorer::new();
        let sent = "THE QUICK BROWN FOX";
        let mut last = 0;
        let mut got = sent.to_string();
        for k in 0..6 {
            let pos = [1, 5, 8, 12, 14, 17][k];
            got.replace_range(pos..pos + 1, "J");
            let r = s.score(sent, &got, None);
            assert!(r.cer_permille > last, "{got}");
            last = r.cer_permille;
        }
        // Too long: only the first 64 tokens are compared, no panic.
        let long = "E".repeat(200);
        let r = s.score(&long, &long, None);
        assert_eq!(r.sent as usize, MAX_TOKENS);
        assert_eq!(r.errors, 0);
    }

    const OVER: &str = "K1ABC DE W9XYZ GM TNX FER CALL UR RST 579 579 NAME BOB BOB \
QTH ELMTON ELMTON HW? K1ABC DE W9XYZ KN";

    #[test]
    fn long_text_scores_like_short_text() {
        let mut s = Scorer::new();
        // Short texts: the same answer as score().
        for (a, b) in [
            ("CQ DE K1ABC", "CQ DE K1ABD"),
            ("PARIS", ""),
            ("AB CD", "ABCD"),
        ] {
            assert_eq!(s.score_long(a, b, None), s.score(a, b, None));
        }
        // A whole over, copied perfectly.
        let r = s.score_long(OVER, OVER, None);
        assert!(r.sent as usize > MAX_TOKENS);
        assert_eq!((r.errors, r.cer_permille), (0, 0));
        assert_eq!(r.right, r.sent);
        assert_eq!(r.best_run, r.sent);
        // Every added error raises the count by one, wherever it is.
        let mut got = OVER.to_string();
        let mut last = 0;
        let spots: Vec<usize> = (0..OVER.len())
            .filter(|&i| &OVER[i..i + 1] != " ")
            .step_by(13)
            .collect();
        assert!(spots.len() >= 6);
        for pos in spots {
            got.replace_range(pos..pos + 1, "J");
            let r = s.score_long(OVER, &got, None);
            assert_eq!(r.errors, last + 1, "{got}");
            assert_eq!(
                r.right,
                r.sent - r.errors,
                "each wrong letter is the one missed"
            );
            last = r.errors;
        }
        // A word left out, a word added.
        let dropped = OVER.replacen("NAME BOB ", "", 1);
        assert_eq!(
            s.score_long(OVER, &dropped, None).errors,
            9,
            "four letters, three letters, two spaces"
        );
        let added = OVER.replacen("HW?", "HW? FB", 1);
        assert_eq!(s.score_long(OVER, &added, None).errors, 3);
        // Nothing copied, or far too much: no panic, errors counted.
        let r = s.score_long(OVER, "", None);
        assert_eq!(r.right, 0);
        assert!(r.errors >= r.sent);
        let junk = "E ".repeat(300);
        let r = s.score_long(OVER, &junk, None);
        assert!(r.cer_permille >= 1000);
        // Per-character statistics count every sent character once.
        let mut p = Progress::new();
        s.score_long(OVER, OVER, Some(&mut p));
        let k = crate::chars::index_of("K").unwrap();
        assert_eq!(p.stats(k), (3, 0));
    }
}
