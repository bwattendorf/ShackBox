//! Memory chain: the radio sends a string of characters, the operator keys
//! it back; each time it is right the string grows by one character. The
//! first mistake ends the game; the score is the longest string repeated.

use crate::chars::{tokenize, Token, CHARS, N_CHARS, SPACE};
use crate::progress::{best, Progress};
use crate::util::{Rng, Text};

/// Longest chain.
pub const MAX_LEN: usize = 32;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum ChainResult {
    /// Right: the chain is now this long (send [`Chain::prompt`] again).
    Grew(u8),
    /// Wrong, or the longest chain was repeated: the game is over.
    Over(u8),
}

pub struct Chain {
    seq: [u8; MAX_LEN],
    len: usize,
    pool: u64,
    rng: Rng,
    over: bool,
    /// Longest chain repeated right.
    pub score: u8,
}

impl Chain {
    /// A game with characters from `pool` (a `CHARS` mask), one character
    /// long to start.
    pub fn new(seed: u32, pool: u64) -> Self {
        let mut c = Chain {
            seq: [0; MAX_LEN],
            len: 0,
            pool: if pool == 0 { 1 } else { pool },
            rng: Rng::new(seed),
            over: false,
            score: 0,
        };
        c.grow();
        c
    }

    fn grow(&mut self) {
        let k = self.rng.below(self.pool.count_ones());
        let ch = (0..N_CHARS)
            .filter(|&i| self.pool >> i & 1 == 1)
            .nth(k as usize)
            .unwrap_or(0);
        if let Some(s) = self.seq.get_mut(self.len) {
            *s = ch as u8;
            self.len += 1;
        }
    }

    pub fn over(&self) -> bool {
        self.over
    }

    /// The chain to send now, characters without spaces.
    pub fn prompt(&self) -> Text<{ MAX_LEN * 4 }> {
        let mut t = Text::new();
        for &c in self.seq.get(..self.len).unwrap_or(&[]) {
            t.push_str(CHARS.get(c as usize).copied().unwrap_or(""));
        }
        t
    }

    /// The operator's answer (spaces between characters are ignored).
    pub fn answer(&mut self, text: &str) -> ChainResult {
        if self.over {
            return ChainResult::Over(self.score);
        }
        let mut want = [0 as Token; MAX_LEN * 2];
        let mut got = [0 as Token; MAX_LEN * 2];
        let p = self.prompt();
        let nw = tokenize(p.as_str(), &mut want);
        let ng = tokenize(text, &mut got);
        let strip = |v: &[Token]| -> ([Token; MAX_LEN * 2], usize) {
            let mut o = [0 as Token; MAX_LEN * 2];
            let mut n = 0;
            for &t in v.iter().filter(|&&t| t != SPACE) {
                if let Some(s) = o.get_mut(n) {
                    *s = t;
                    n += 1;
                }
            }
            (o, n)
        };
        let (w, nw) = strip(want.get(..nw).unwrap_or(&[]));
        let (g, ng) = strip(got.get(..ng).unwrap_or(&[]));
        if w.get(..nw) != g.get(..ng) {
            self.over = true;
            return ChainResult::Over(self.score);
        }
        self.score = self.len as u8;
        if self.len >= MAX_LEN {
            self.over = true;
            return ChainResult::Over(self.score);
        }
        self.grow();
        ChainResult::Grew(self.len as u8)
    }

    /// Offer the score to the high scores; true for a new best.
    pub fn record(&self, p: &mut Progress) -> bool {
        p.offer(best::CHAIN, self.score as u32)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::chars::koch_mask;

    #[test]
    fn grows_while_right_and_ends_on_a_miss() {
        let mut c = Chain::new(4, koch_mask(10));
        let first = c.prompt();
        assert_eq!(first.len(), 1);
        for k in 2..=6u8 {
            let p = c.prompt();
            let spaced: String = p.as_str().chars().map(|ch| format!("{ch} ")).collect();
            assert_eq!(c.answer(&spaced.to_lowercase()), ChainResult::Grew(k));
            // The old chain is the start of the new one.
            assert!(c.prompt().as_str().starts_with(p.as_str()));
        }
        assert_eq!(c.answer("XXXXXXXXX"), ChainResult::Over(5));
        assert!(c.over());
        assert_eq!(c.answer(c.prompt().as_str()), ChainResult::Over(5));
        let mut p = Progress::new();
        assert!(c.record(&mut p));
        assert_eq!(p.best(best::CHAIN), 5);
    }

    #[test]
    fn stops_at_the_longest_chain_and_is_deterministic() {
        let mut c = Chain::new(1, 1 << 4); // only E
        let mut r = ChainResult::Grew(1);
        for _ in 0..MAX_LEN + 5 {
            let p = c.prompt();
            r = c.answer(p.as_str());
            if c.over() {
                break;
            }
        }
        assert_eq!(r, ChainResult::Over(MAX_LEN as u8));
        assert_eq!(
            Chain::new(7, koch_mask(30)).prompt(),
            Chain::new(7, koch_mask(30)).prompt()
        );
    }
}
