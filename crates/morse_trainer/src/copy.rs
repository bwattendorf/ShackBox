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
        Scorer { d: [[0; MAX_TOKENS + 1]; MAX_TOKENS + 1] }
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
        self.fill(a, b);
        let errors = self.cell(na, nb) as u16;
        let sent_chars = a.iter().filter(|&&t| t != SPACE).count() as u16;

        // Walk back through the table: a diagonal step with equal tokens is
        // a sent character copied right.
        let mut right_at = [false; MAX_TOKENS];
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
        let mut score = CopyScore {
            sent: sent_chars,
            errors,
            cer_permille: if sent_chars == 0 {
                if nb == 0 { 0 } else { 1000 }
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

    fn cell(&self, i: usize, j: usize) -> u8 {
        self.d.get(i).and_then(|r| r.get(j)).copied().unwrap_or(u8::MAX)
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

#[cfg(test)]
mod tests {
    use super::*;
    use crate::chars::index_of;

    #[test]
    fn perfect_and_wrong_copies() {
        let mut s = Scorer::new();
        let r = s.score("CQ DE K1ABC", "cq de k1abc", None);
        assert_eq!((r.sent, r.errors, r.cer_permille, r.right, r.best_run), (9, 0, 0, 9, 9));
        // One wrong letter.
        let r = s.score("K1ABC", "K1AVC", None);
        assert_eq!((r.errors, r.cer_permille, r.right, r.best_run), (1, 200, 4, 3));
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
        assert_eq!(p.stats(index_of("F").unwrap()), (0, 0), "only sent characters count");
    }

    #[test]
    fn error_rate_grows_with_errors() {
        let mut s = Scorer::new();
        let sent = "THE QUICK BROWN FOX";
        let mut last = 0;
        let mut got = sent.to_string();
        for k in 0..6 {
            let pos = [1, 5, 8, 12, 14, 17][k];
            got.replace_range(pos..pos + 1, "X");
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
}
