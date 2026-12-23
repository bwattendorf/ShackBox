//! Echo trainer: the radio sends an item, the operator keys (or types) it
//! back, it is compared by sound. A miss is sent again up to the repeat
//! setting; with adaptive speed a run of right answers speeds it up and a
//! miss slows it down.

use crate::chars::{tokenize, Token};
use crate::progress::{best, Progress};
use crate::settings::{f, Settings};
use crate::util::Text;

/// What the answer was.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Verdict {
    Right,
    /// Wrong; the item is sent again. `left`: further tries after this one
    /// (`u8::MAX` = until right).
    Again {
        left: u8,
    },
    /// Wrong and out of tries: move on to the next item.
    Missed,
    /// No item was waiting for an answer.
    NoPrompt,
}

const ITEM: usize = 128;

pub struct Echo {
    item: Text<ITEM>,
    waiting: bool,
    wpm: u16,
    streak: u16,
    misses: u8,
    pub right: u32,
    pub wrong: u32,
}

impl Echo {
    /// Start at the speed setting.
    pub fn new(s: &Settings) -> Self {
        Echo {
            item: Text::new(),
            waiting: false,
            wpm: s.get(f::WPM),
            streak: 0,
            misses: 0,
            right: 0,
            wrong: 0,
        }
    }

    /// The speed to send the next item at, WPM.
    pub fn wpm(&self) -> u16 {
        self.wpm
    }

    /// The item to send (again after a miss).
    pub fn item(&self) -> &str {
        self.item.as_str()
    }

    /// A new item to send and wait for. False (nothing changes) when it is
    /// too long or empty.
    pub fn prompt(&mut self, item: &str) -> bool {
        let mut t = [0 as Token; 64];
        match Text::of(item) {
            Some(it) if tokenize(item, &mut t) > 0 => {
                self.item = it;
                self.waiting = true;
                self.misses = 0;
                true
            }
            _ => false,
        }
    }

    fn top(s: &Settings) -> u16 {
        match s.get(f::ECHO_MAX_WPM) {
            0 => 60,
            m => m,
        }
    }

    /// Judge the operator's answer.
    pub fn answer(
        &mut self,
        s: &Settings,
        answer: &str,
        progress: Option<&mut Progress>,
    ) -> Verdict {
        if !self.waiting {
            return Verdict::NoPrompt;
        }
        let mut want = [0 as Token; 64];
        let mut got = [0 as Token; 64];
        let nw = tokenize(self.item.as_str(), &mut want);
        let ng = tokenize(answer, &mut got);
        let want = want.get(..nw).unwrap_or(&[]);
        let got = got.get(..ng).unwrap_or(&[]);
        let right = want == got;
        if let Some(p) = progress {
            if s.get(f::KEEP_STATS) == 1 {
                for (k, &t) in want.iter().enumerate() {
                    p.record_token(t, got.get(k) == Some(&t));
                }
            }
            if right {
                p.offer(best::ECHO_WPM, self.wpm as u32);
            }
        }
        let adaptive = s.get(f::ECHO_ADAPTIVE) == 1;
        let step = s.get(f::ECHO_STEP);
        if right {
            self.right += 1;
            self.waiting = false;
            self.streak += 1;
            if adaptive && self.streak >= s.get(f::ECHO_AFTER) {
                self.wpm = (self.wpm + step).min(Self::top(s));
                self.streak = 0;
            }
            return Verdict::Right;
        }
        self.wrong += 1;
        self.streak = 0;
        if adaptive {
            self.wpm = self.wpm.saturating_sub(step).max(5);
        }
        self.misses = self.misses.saturating_add(1);
        let repeats = s.get(f::ECHO_REPEATS) as u8;
        if repeats == 7 {
            return Verdict::Again { left: u8::MAX };
        }
        if self.misses > repeats {
            self.waiting = false;
            Verdict::Missed
        } else {
            Verdict::Again {
                left: repeats - self.misses,
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::chars::index_of;

    fn settings() -> Settings {
        let mut s = Settings::new();
        s.set(f::WPM, 15).unwrap();
        s
    }

    #[test]
    fn right_answers_speed_up_misses_slow_down() {
        let mut s = settings();
        s.set(f::ECHO_AFTER, 3).unwrap();
        s.set(f::ECHO_STEP, 2).unwrap();
        let mut e = Echo::new(&s);
        let mut speeds = vec![e.wpm()];
        for k in 0..9 {
            assert!(e.prompt("PARIS"));
            let v = e.answer(&s, if k == 7 { "PARIZ" } else { "paris" }, None);
            assert!(matches!(v, Verdict::Right | Verdict::Again { .. }));
            if v != Verdict::Right {
                assert_eq!(e.answer(&s, "PARIS", None), Verdict::Right);
            }
            speeds.push(e.wpm());
        }
        // Relations, not constants: no change until a run of three, then
        // faster; never faster after a miss.
        assert_eq!(speeds[1], speeds[0]);
        assert_eq!(speeds[2], speeds[0]);
        assert!(speeds[3] > speeds[2]);
        assert!(speeds[6] > speeds[3]);
        // Item 8 missed once (slower) then right: not faster than before.
        assert!(speeds[8] <= speeds[7], "{speeds:?}");
        assert_eq!(e.right, 9);
        assert_eq!(e.wrong, 1);
    }

    #[test]
    fn speed_stays_put_when_not_adaptive_and_respects_the_cap() {
        let mut s = settings();
        s.set(f::ECHO_ADAPTIVE, 0).unwrap();
        let mut e = Echo::new(&s);
        for _ in 0..10 {
            e.prompt("E");
            e.answer(&s, "E", None);
            e.prompt("E");
            e.answer(&s, "T", None);
        }
        assert_eq!(e.wpm(), 15);
        let mut s = settings();
        s.set(f::ECHO_MAX_WPM, 20).unwrap();
        let mut e = Echo::new(&s);
        for _ in 0..30 {
            e.prompt("E");
            e.answer(&s, "E", None);
        }
        assert_eq!(e.wpm(), 20);
        // Misses never take it below 5.
        let mut e = Echo::new(&s);
        for _ in 0..30 {
            e.prompt("E");
            e.answer(&s, "I", None);
        }
        assert_eq!(e.wpm(), 5);
    }

    #[test]
    fn repeats_then_moves_on() {
        let mut s = settings();
        s.set(f::ECHO_REPEATS, 2).unwrap();
        let mut e = Echo::new(&s);
        assert_eq!(e.answer(&s, "X", None), Verdict::NoPrompt);
        e.prompt("K1ABC");
        assert_eq!(e.answer(&s, "K1AB", None), Verdict::Again { left: 1 });
        assert_eq!(e.item(), "K1ABC", "sent again");
        assert_eq!(e.answer(&s, "K1AB", None), Verdict::Again { left: 0 });
        assert_eq!(e.answer(&s, "K1AB", None), Verdict::Missed);
        assert_eq!(e.answer(&s, "K1ABC", None), Verdict::NoPrompt);
        s.set(f::ECHO_REPEATS, 0).unwrap();
        e.prompt("E");
        assert_eq!(e.answer(&s, "I", None), Verdict::Missed);
        s.set(f::ECHO_REPEATS, 7).unwrap();
        e.prompt("E");
        for _ in 0..50 {
            assert_eq!(e.answer(&s, "I", None), Verdict::Again { left: u8::MAX });
        }
        assert!(!e.prompt(""));
        assert!(!e.prompt(&"E".repeat(200)));
    }

    #[test]
    fn records_statistics_and_best_speed() {
        let s = settings();
        let mut e = Echo::new(&s);
        let mut p = Progress::new();
        e.prompt("AB");
        e.answer(&s, "AN", Some(&mut p));
        e.answer(&s, "AB", Some(&mut p));
        assert_eq!(p.stats(index_of("A").unwrap()), (2, 0));
        assert_eq!(p.stats(index_of("B").unwrap()), (2, 1));
        assert!(p.best(best::ECHO_WPM) > 0);
    }
}
