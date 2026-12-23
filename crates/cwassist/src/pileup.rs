//! Where is the DX listening? A guess for split pile-ups.
//!
//! A DX working split sends on one frequency and listens somewhere above
//! (or below), often moving after each contact. Each caller it works
//! answers with a report ("599", "5NN") on the frequency the DX was
//! listening on, so the skimmer hearing a report away from the DX's own
//! frequency marks where the DX listened. From the last few of those
//! marks [`PileUp::guess`] says where it will probably listen next:
//!
//! - two marks close together ([`FIXED_HZ`]): it listens in one place;
//! - steps one way: it is moving up (or down) by about that step;
//! - steps that go up and back by about the same amount: it swings
//!   between two places, so next is the one before.
//!
//! The DX's own reports (on its own frequency, within [`DX_GUARD_HZ`])
//! are not counted. Marks older than [`PileUp::max_age_ms`] are dropped.
//! Only a guess for the operator to look at; tuning the transmit side to
//! it is the operator's choice, and calling goes through the keyer and
//! `tx_guard` like any other sending.

/// Marks kept.
pub const HISTORY: usize = 4;
/// Steps smaller than this count as listening in one place, Hz.
pub const FIXED_HZ: u32 = 150;
/// Reports this close to the DX's own frequency are the DX's, Hz.
pub const DX_GUARD_HZ: u32 = 60;
/// A report this close to the last mark and this soon after it is the
/// same caller repeating it ("5NN TU 5NN").
pub const SAME_HZ: u32 = 40;
pub const SAME_MS: u32 = 8_000;
/// Default age after which marks are dropped, ms (three minutes).
pub const MAX_AGE_MS: u32 = 180_000;

/// How the DX's listening frequency moves.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Pattern {
    Fixed,
    Up,
    Down,
    /// Swinging between two places.
    BackAndForth,
}

/// The guess.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Guess {
    /// The mark before the last, and the last, Hz.
    pub previous_hz: u32,
    pub last_hz: u32,
    /// From the last mark to the guess, Hz (negative = down).
    pub step_hz: i32,
    /// Where it will probably listen next, Hz.
    pub next_hz: u32,
    pub pattern: Pattern,
}

#[derive(Clone, Copy, Default)]
struct Mark {
    hz: u32,
    t_ms: u32,
}

/// The marks of one pile-up.
pub struct PileUp {
    m: [Mark; HISTORY],
    n: usize,
    dx_hz: Option<u32>,
    pub max_age_ms: u32,
}

impl Default for PileUp {
    fn default() -> Self {
        Self::new()
    }
}

/// Is `word` a CW signal report as callers send it in a pile-up: 599 or
/// its cut forms (5NN, 59N, 5N9)?
pub fn is_report(word: &[u8]) -> bool {
    matches!(word, [b'5', a, b] if matches!(a.to_ascii_uppercase(), b'9' | b'N') && matches!(b.to_ascii_uppercase(), b'9' | b'N'))
}

/// Does decoded text hold a report word?
pub fn has_report(text: &[u8]) -> bool {
    text.split(|c| !c.is_ascii_alphanumeric()).any(is_report)
}

fn dist(a: u32, b: u32) -> u32 {
    a.abs_diff(b)
}

fn signed(a: u32, b: u32) -> i64 {
    i64::from(b) - i64::from(a)
}

fn clamp_hz(x: i64) -> u32 {
    u32::try_from(x.max(0)).unwrap_or(u32::MAX)
}

fn clamp_i32(x: i64) -> i32 {
    i32::try_from(x).unwrap_or(if x < 0 { i32::MIN } else { i32::MAX })
}

impl PileUp {
    pub const fn new() -> Self {
        PileUp {
            m: [Mark { hz: 0, t_ms: 0 }; HISTORY],
            n: 0,
            dx_hz: None,
            max_age_ms: MAX_AGE_MS,
        }
    }

    /// Forget every mark (a new DX, a band change).
    pub fn clear(&mut self) {
        self.n = 0;
    }

    /// The DX's own frequency, if known (its reports are then ignored).
    pub fn set_dx(&mut self, hz: Option<u32>) {
        self.dx_hz = hz;
    }

    fn marks(&self) -> &[Mark] {
        self.m.get(..self.n).unwrap_or(&[])
    }

    fn drop_old(&mut self, now_ms: u32) {
        let max = self.max_age_ms;
        let keep = self
            .marks()
            .iter()
            .filter(|m| now_ms.wrapping_sub(m.t_ms) < max)
            .count();
        let from = self.n - keep;
        self.m.copy_within(from..self.n, 0);
        self.n = keep;
    }

    /// A report was decoded at `hz` (time `t_ms`, increasing). Was it
    /// counted as a new mark?
    pub fn report(&mut self, hz: u32, t_ms: u32) -> bool {
        if self.dx_hz.is_some_and(|dx| dist(dx, hz) <= DX_GUARD_HZ) {
            return false;
        }
        self.drop_old(t_ms);
        if let Some(last) = self.n.checked_sub(1).and_then(|i| self.m.get_mut(i)) {
            if dist(last.hz, hz) <= SAME_HZ && t_ms.wrapping_sub(last.t_ms) < SAME_MS {
                last.t_ms = t_ms;
                return false;
            }
        }
        if self.n == HISTORY {
            self.m.copy_within(1.., 0);
            self.n -= 1;
        }
        if let Some(s) = self.m.get_mut(self.n) {
            *s = Mark { hz, t_ms };
            self.n += 1;
        }
        true
    }

    /// The guess at `now_ms`, once there are two marks.
    pub fn guess(&mut self, now_ms: u32) -> Option<Guess> {
        self.drop_old(now_ms);
        let m = self.marks();
        let [.., p, l] = m else { return None };
        let step = signed(p.hz, l.hz);
        let fixed = |s: i64| s.unsigned_abs() < u64::from(FIXED_HZ);
        let base = |pattern, to: i64| Guess {
            previous_hz: p.hz,
            last_hz: l.hz,
            step_hz: clamp_i32(to - i64::from(l.hz)),
            next_hz: clamp_hz(to),
            pattern,
        };
        if fixed(step) {
            return Some(base(Pattern::Fixed, i64::from(l.hz)));
        }
        if let [.., q, _, _] = m {
            let before = signed(q.hz, p.hz);
            let similar = before.unsigned_abs().abs_diff(step.unsigned_abs())
                <= u64::from(FIXED_HZ).max(step.unsigned_abs() / 4);
            if !fixed(before) && (before > 0) != (step > 0) && similar {
                return Some(base(Pattern::BackAndForth, i64::from(p.hz)));
            }
        }
        let pattern = if step > 0 { Pattern::Up } else { Pattern::Down };
        Some(base(pattern, i64::from(l.hz) + step))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn report_words() {
        for w in [&b"599"[..], b"5NN", b"5nn", b"59N", b"5N9"] {
            assert!(is_report(w), "{:?}", w);
        }
        for w in [&b"579"[..], b"5999", b"NN", b"TU", b"", b"559"] {
            assert!(!is_report(w), "{:?}", w);
        }
        assert!(has_report(b"K1ABC 5NN TU"));
        assert!(!has_report(b"CQ DE K1ABC K"));
    }

    #[test]
    fn needs_two_marks() {
        let mut p = PileUp::new();
        assert_eq!(p.guess(0), None);
        p.report(7_027_400, 0);
        assert_eq!(p.guess(1), None);
    }

    #[test]
    fn moving_up_guesses_one_more_step() {
        let mut p = PileUp::new();
        p.report(7_027_400, 0);
        p.report(7_028_500, 20_000);
        let g = p.guess(21_000).unwrap();
        assert_eq!(
            g,
            Guess {
                previous_hz: 7_027_400,
                last_hz: 7_028_500,
                step_hz: 1_100,
                next_hz: 7_029_600,
                pattern: Pattern::Up
            }
        );
        p.report(7_027_900, 40_000);
        let g = p.guess(41_000).unwrap();
        assert_eq!((g.pattern, g.next_hz), (Pattern::Down, 7_027_300));
    }

    #[test]
    fn small_steps_are_a_fixed_listener() {
        let mut p = PileUp::new();
        p.report(14_027_000, 0);
        p.report(14_027_100, 30_000);
        let g = p.guess(30_000).unwrap();
        assert_eq!(
            (g.pattern, g.next_hz, g.step_hz),
            (Pattern::Fixed, 14_027_100, 0)
        );
    }

    #[test]
    fn swinging_between_two_places() {
        let mut p = PileUp::new();
        p.report(7_027_400, 0);
        p.report(7_028_500, 20_000);
        p.report(7_027_450, 40_000);
        let g = p.guess(40_000).unwrap();
        assert_eq!((g.pattern, g.next_hz), (Pattern::BackAndForth, 7_028_500));
        assert_eq!(g.step_hz, 1_050);
    }

    #[test]
    fn the_dx_own_reports_and_repeats_are_not_marks() {
        let mut p = PileUp::new();
        p.set_dx(Some(7_025_000));
        assert!(!p.report(7_025_030, 0), "the DX's own 5NN");
        assert!(p.report(7_027_000, 1_000));
        assert!(!p.report(7_027_020, 3_000), "the caller repeating it");
        assert!(
            p.report(7_027_020, 30_000),
            "another contact on the same spot later"
        );
        assert_eq!(p.guess(30_000).map(|g| g.pattern), Some(Pattern::Fixed));
    }

    #[test]
    fn old_marks_drop_out_and_history_is_bounded() {
        let mut p = PileUp::new();
        p.report(7_027_000, 0);
        p.report(7_028_000, 10_000);
        assert!(
            p.guess(10_000 + MAX_AGE_MS).is_none(),
            "both too old by then"
        );
        for i in 0..10u32 {
            p.report(7_020_000 + i * 1_000, 200_000 + i * 20_000);
        }
        let g = p.guess(400_000).unwrap();
        assert_eq!(
            (g.previous_hz, g.last_hz, g.next_hz),
            (7_028_000, 7_029_000, 7_030_000)
        );
        p.clear();
        assert!(p.guess(400_000).is_none());
    }

    #[test]
    fn edges_saturate_instead_of_wrapping() {
        let mut p = PileUp::new();
        p.report(1_000, 0);
        p.report(200, 10_000);
        let g = p.guess(10_000).unwrap();
        assert_eq!((g.pattern, g.next_hz), (Pattern::Down, 0));
        let mut p = PileUp::new();
        p.report(u32::MAX - 1_000, 0);
        p.report(u32::MAX - 100, 10_000);
        assert_eq!(p.guess(10_000).unwrap().next_hz, u32::MAX);
    }
}
