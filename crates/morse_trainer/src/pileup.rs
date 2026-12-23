//! Pileup game: several made-up stations call at once, each at its own
//! pitch offset, speed and start delay; the operator picks out and works
//! them one at a time. The firmware plays the callers (several sidetones,
//! or one after another); this holds who is calling and scores the answers.
//!
//! Answers: a full call works that station; a part of a call with `?`
//! ("K1?") asks the stations whose call holds that part to call again;
//! "QRZ" asks everyone left to call again.

use crate::chars::{tokenize, Token};
use crate::content;
use crate::progress::{best, Progress};
use crate::util::{Rng, Text};

pub const MAX_CALLERS: usize = 6;

#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Caller {
    pub call: Text<12>,
    /// Hz above (or below) the operator's pitch.
    pub pitch_offset: i16,
    pub wpm: u16,
    /// When this caller starts after the operator's CQ, ms.
    pub delay_ms: u16,
    pub worked: bool,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Answer {
    /// Worked this caller (index); points scored.
    Worked { caller: u8, points: u32 },
    /// These callers (bit mask) call again.
    Again(u8),
    /// No caller matches.
    Nil,
}

pub struct Pileup {
    callers: [Caller; MAX_CALLERS],
    n: usize,
    rng: Rng,
    base_wpm: u16,
    region: u8,
    /// Rounds finished.
    pub round: u16,
    pub score: u32,
}

fn tokens(s: &str, out: &mut [Token; 16]) -> usize {
    tokenize(s, out)
}

impl Pileup {
    /// A game around `wpm`, calls from `region` (0 = anywhere). The first
    /// round is ready.
    pub fn new(seed: u32, wpm: u16, region: u8) -> Self {
        let mut p = Pileup {
            callers: [Caller::default(); MAX_CALLERS],
            n: 0,
            rng: Rng::new(seed),
            base_wpm: wpm.clamp(5, 60),
            region,
            round: 0,
            score: 0,
        };
        p.new_round();
        p
    }

    /// Callers this round: 2 in the first rounds, one more every two
    /// rounds, at most six.
    fn size(&self) -> usize {
        (2 + self.round as usize / 2).min(MAX_CALLERS)
    }

    fn new_round(&mut self) {
        self.n = self.size();
        for i in 0..self.n {
            let mut call = content::callsign(&mut self.rng, self.region, 0);
            // No two the same in one pileup.
            while self
                .callers
                .get(..i)
                .is_some_and(|c| c.iter().any(|x| x.call == call))
            {
                call = content::callsign(&mut self.rng, self.region, 0);
            }
            let spread = 4 + self.round.min(8);
            let wpm = self.rng.range(
                self.base_wpm.saturating_sub(spread).max(5) as u32,
                (self.base_wpm + spread).min(60) as u32,
            ) as u16;
            if let Some(c) = self.callers.get_mut(i) {
                *c = Caller {
                    call,
                    pitch_offset: self.rng.range(0, 500) as i16 - 250,
                    wpm,
                    delay_ms: self.rng.range(0, 1500) as u16,
                    worked: false,
                };
            }
        }
    }

    pub fn callers(&self) -> &[Caller] {
        self.callers.get(..self.n).unwrap_or(&[])
    }

    /// Callers not yet worked, as a bit mask.
    pub fn left(&self) -> u8 {
        self.callers()
            .iter()
            .enumerate()
            .filter(|(_, c)| !c.worked)
            .fold(0, |m, (i, _)| m | 1 << i)
    }

    /// The operator's answer. Working the last caller scores the round and
    /// starts the next (bigger) one.
    pub fn answer(&mut self, text: &str) -> Answer {
        let t = upper(text.trim());
        let t = t.as_str();
        if t == "QRZ" || t == "QRZ?" {
            return Answer::Again(self.left());
        }
        if let Some(part) = t.strip_suffix('?') {
            if part.is_empty() {
                return Answer::Again(self.left());
            }
            let m = self
                .callers()
                .iter()
                .enumerate()
                .filter(|(_, c)| !c.worked && c.call.as_str().contains(part))
                .fold(0u8, |m, (i, _)| m | 1 << i);
            return if m == 0 {
                Answer::Nil
            } else {
                Answer::Again(m)
            };
        }
        let mut want = [0 as Token; 16];
        let nw = tokens(t, &mut want);
        let hit = self.callers().iter().position(|c| {
            let mut ct = [0 as Token; 16];
            let nc = tokens(c.call.as_str(), &mut ct);
            !c.worked && nc == nw && ct.get(..nc) == want.get(..nw)
        });
        let Some(i) = hit else { return Answer::Nil };
        let points =
            10 + 2 * self.round as u32 + self.callers().get(i).map_or(0, |c| c.wpm as u32 / 5);
        if let Some(c) = self.callers.get_mut(i) {
            c.worked = true;
        }
        self.score += points;
        if self.left() == 0 {
            self.round += 1;
            self.new_round();
        }
        Answer::Worked {
            caller: i as u8,
            points,
        }
    }

    /// Offer the score to the high scores; true for a new best.
    pub fn record(&self, p: &mut Progress) -> bool {
        p.offer(best::PILEUP, self.score)
    }
}

/// `s` in upper case (the first 32 bytes).
fn upper(s: &str) -> Text<32> {
    let mut t = Text::new();
    for b in s.bytes().take(32) {
        t.push(b.to_ascii_uppercase());
    }
    t
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn work_everyone_and_the_pileup_grows() {
        let mut p = Pileup::new(5, 20, 0);
        let mut sizes = vec![p.callers().len()];
        for _ in 0..8 {
            let calls: Vec<String> = p
                .callers()
                .iter()
                .map(|c| c.call.as_str().to_lowercase())
                .collect();
            for c in calls {
                assert!(matches!(p.answer(&c), Answer::Worked { .. }), "{c}");
            }
            sizes.push(p.callers().len());
        }
        assert_eq!(p.round, 8);
        // Never smaller, bigger in the end, at most six.
        assert!(sizes.windows(2).all(|w| w[1] >= w[0]), "{sizes:?}");
        assert!(sizes.last() > sizes.first());
        assert!(sizes.iter().all(|&n| n <= MAX_CALLERS));
        assert!(p.score > 0);
        let mut pr = Progress::new();
        assert!(p.record(&mut pr));
    }

    #[test]
    fn partial_calls_qrz_and_nil() {
        let mut p = Pileup::new(11, 25, 0);
        let first = p.callers()[0].call;
        let part = &first.as_str()[..3];
        match p.answer(&format!("{part}?")) {
            Answer::Again(m) => assert!(m & 1 == 1),
            a => panic!("{a:?}"),
        }
        assert_eq!(p.answer("QRZ"), Answer::Again(p.left()));
        assert_eq!(p.answer("N0CALLX"), Answer::Nil);
        assert_eq!(p.answer("ZZZZ?"), Answer::Nil);
        let before = p.left();
        assert!(matches!(
            p.answer(first.as_str()),
            Answer::Worked { caller: 0, .. }
        ));
        assert_eq!(p.left(), before & !1);
        // Working the same one again: nothing.
        assert_eq!(p.answer(first.as_str()), Answer::Nil);
    }

    #[test]
    fn callers_differ_and_spread_out() {
        let p = Pileup::new(3, 20, 0);
        for c in p.callers() {
            assert!((-250..=250).contains(&c.pitch_offset));
            assert!((5..=60).contains(&c.wpm));
            assert!(c.delay_ms <= 1500);
            assert!(content::looks_like_call(c.call.as_str()));
        }
        let a = Pileup::new(3, 20, 0);
        assert_eq!(a.callers(), p.callers());
    }
}
