//! Paddle keyer: dit and dah paddle contacts to a tone on/off, one tick at
//! a time (a 1 ms tick on the radio).
//!
//! For the Morse trainer the output only switches the speaker sidetone; it
//! is not a key line. Modes:
//!
//! - [`PaddleMode::IambicA`]: squeezing both paddles alternates dits and
//!   dahs; when both are let go the element being sent finishes and the
//!   keyer stops. A quick tap of the other paddle while the first is *not*
//!   held is remembered and sent next.
//! - [`PaddleMode::IambicB`]: as A, but a press of the other paddle during
//!   an element (squeeze or not) is remembered, so letting go of a squeeze
//!   gives one more, opposite element. The memory only latches once the
//!   element has run `dit_pct` (dits) or `dah_pct` (dahs) percent of its
//!   length: 0 is plain B, 100 makes it behave like A for squeezes.
//! - [`PaddleMode::Ultimatic`]: with both paddles held, the one pressed last
//!   repeats (no alternation).
//! - [`PaddleMode::NonSqueeze`]: with both held, the one pressed first keeps
//!   going; the other is ignored until the first is let go (like a single
//!   lever paddle).
//! - [`PaddleMode::Straight`]: either contact sounds the tone while closed.
//!
//! Latency: the paddles are read for the next element `latency` eighths of
//! a dit into the gap after an element (0 = at once, 7 = near the end).
//! Auto character space: when set (2, 3 or 4), a new character cannot
//! start until that many dits after the last element ended.

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum PaddleMode {
    IambicA,
    IambicB,
    Ultimatic,
    NonSqueeze,
    Straight,
}

impl PaddleMode {
    pub fn from_u8(v: u8) -> Option<Self> {
        Some(match v {
            0 => PaddleMode::IambicA,
            1 => PaddleMode::IambicB,
            2 => PaddleMode::Ultimatic,
            3 => PaddleMode::NonSqueeze,
            4 => PaddleMode::Straight,
            _ => return None,
        })
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum State {
    Idle,
    /// Sending an element; `t` ticks done of `len`.
    Mark {
        dah: bool,
        t: u32,
        len: u32,
    },
    /// The gap after an element.
    Gap {
        dah: bool,
        t: u32,
        len: u32,
    },
}

pub struct Paddle {
    mode: PaddleMode,
    ticks_per_sec: u32,
    dit: u32,
    weight: u32,
    dit_pct: u32,
    dah_pct: u32,
    latency: u32,
    autochar: u32,
    reverse: bool,
    state: State,
    /// Remembered next element (true = dah).
    mem: Option<bool>,
    /// Paddles as read at the latency point of the current gap.
    sampled: (bool, bool),
    prev: (bool, bool),
    /// Paddle pressed most recently (Ultimatic).
    last: Option<bool>,
    /// Paddle pressed first and still held (non-squeeze).
    first: Option<bool>,
    /// Ticks since the last element's mark ended.
    since_mark: u32,
}

impl Paddle {
    /// A keyer ticked `ticks_per_sec` times a second, Iambic B at 20 WPM.
    pub const fn new(ticks_per_sec: u32) -> Self {
        Paddle {
            mode: PaddleMode::IambicB,
            ticks_per_sec,
            dit: ticks_per_sec * 6 / 100,
            weight: 50,
            dit_pct: 0,
            dah_pct: 0,
            latency: 4,
            autochar: 0,
            reverse: false,
            state: State::Idle,
            mem: None,
            sampled: (false, false),
            prev: (false, false),
            last: None,
            first: None,
            since_mark: u32::MAX,
        }
    }

    pub fn set_mode(&mut self, mode: PaddleMode) {
        self.mode = mode;
    }

    /// Speed 5..=60 WPM and weight 25..=75; false (nothing changed) when out
    /// of range.
    pub fn set_speed(&mut self, wpm: u32, weight: u32) -> bool {
        if !(5..=60).contains(&wpm) || !(25..=75).contains(&weight) {
            return false;
        }
        self.dit = (self.ticks_per_sec as u64 * 12 / (10 * wpm as u64)).max(1) as u32;
        self.weight = weight;
        true
    }

    /// Iambic B latch points, percent of the element (0..=100 each).
    pub fn set_latch_pct(&mut self, dit_pct: u32, dah_pct: u32) -> bool {
        if dit_pct > 100 || dah_pct > 100 {
            return false;
        }
        self.dit_pct = dit_pct;
        self.dah_pct = dah_pct;
        true
    }

    /// Eighths of a dit into the gap at which the paddles are read (0..=7).
    pub fn set_latency(&mut self, eighths: u32) -> bool {
        if eighths > 7 {
            return false;
        }
        self.latency = eighths;
        true
    }

    /// Minimum dits between characters: 0 (off), 2, 3 or 4.
    pub fn set_autochar(&mut self, dits: u32) -> bool {
        if !matches!(dits, 0 | 2 | 3 | 4) {
            return false;
        }
        self.autochar = dits;
        true
    }

    /// Swap the dit and dah paddles.
    pub fn set_reverse(&mut self, reverse: bool) {
        self.reverse = reverse;
    }

    /// Dit length in ticks.
    pub fn dit_ticks(&self) -> u32 {
        self.dit
    }

    /// Stop at once: tone off, memory cleared.
    pub fn reset(&mut self) {
        self.state = State::Idle;
        self.mem = None;
        self.since_mark = u32::MAX;
    }

    /// Weighting, ticks: added to each mark and taken from the gap after it
    /// (negative for a light weight).
    fn weight_ticks(&self) -> i64 {
        self.dit as i64 * (self.weight as i64 - 50) / 50
    }

    fn mark_len(&self, dah: bool) -> u32 {
        let base = if dah {
            self.dit as i64 * 3
        } else {
            self.dit as i64
        };
        (base + self.weight_ticks()).max(1) as u32
    }

    fn gap_len(&self) -> u32 {
        (self.dit as i64 - self.weight_ticks()).max(1) as u32
    }

    /// Element to start from the paddles alone, or None.
    fn choose(&self, dit: bool, dah: bool, after_dah: Option<bool>) -> Option<bool> {
        match (dit, dah) {
            (false, false) => None,
            (true, false) => Some(false),
            (false, true) => Some(true),
            (true, true) => match self.mode {
                PaddleMode::IambicA | PaddleMode::IambicB => {
                    Some(after_dah.map(|d| !d).unwrap_or(false))
                }
                PaddleMode::Ultimatic => Some(self.last.unwrap_or(false)),
                PaddleMode::NonSqueeze => Some(self.first.unwrap_or(false)),
                PaddleMode::Straight => None,
            },
        }
    }

    /// Advance one tick with the paddle contacts as they are now; returns
    /// whether the tone is on during this tick.
    pub fn tick(&mut self, dit_in: bool, dah_in: bool) -> bool {
        let (dit, dah) = if self.reverse {
            (dah_in, dit_in)
        } else {
            (dit_in, dah_in)
        };
        if dit && !self.prev.0 {
            self.last = Some(false);
        }
        if dah && !self.prev.1 {
            self.last = Some(true);
        }
        self.first = match self.first {
            Some(false) if dit => Some(false),
            Some(true) if dah => Some(true),
            _ => match (dit, dah) {
                (true, true) => self.last.map(|l| !l),
                (true, false) => Some(false),
                (false, true) => Some(true),
                (false, false) => None,
            },
        };
        let (pdit, pdah) = self.prev;
        self.prev = (dit, dah);

        if self.mode == PaddleMode::Straight {
            self.state = State::Idle;
            return dit || dah;
        }

        match self.state {
            State::Idle => {
                self.since_mark = self.since_mark.saturating_add(1);
                let Some(e) = self.choose(dit, dah, None) else {
                    return false;
                };
                if self.autochar > 0 && self.since_mark < self.autochar * self.dit {
                    return false; // wait for the character space
                }
                self.start(e);
                true
            }
            State::Mark { dah: cur, t, len } => {
                self.remember(cur, t, len, (dit, dah), (pdit, pdah));
                let t = t + 1;
                if t >= len {
                    self.since_mark = 0;
                    self.sampled = (dit, dah);
                    self.state = State::Gap {
                        dah: cur,
                        t: 0,
                        len: self.gap_len(),
                    };
                } else {
                    self.state = State::Mark { dah: cur, t, len };
                }
                true
            }
            State::Gap { dah: cur, t, len } => {
                self.since_mark = self.since_mark.saturating_add(1);
                self.remember(cur, len, len, (dit, dah), (pdit, pdah));
                if t == self.latency * len / 8 {
                    self.sampled = (dit, dah);
                }
                let t = t + 1;
                if t < len {
                    self.state = State::Gap { dah: cur, t, len };
                    return false;
                }
                let held = self.sampled;
                let next = self
                    .mem
                    .take()
                    .or_else(|| self.choose(held.0, held.1, Some(cur)));
                self.state = State::Idle;
                if let Some(e) = next {
                    self.state = State::Mark {
                        dah: e,
                        t: 0,
                        len: self.mark_len(e),
                    };
                }
                false
            }
        }
    }

    fn start(&mut self, dah: bool) {
        self.mem = None;
        self.state = State::Mark {
            dah,
            t: 1,
            len: self.mark_len(dah),
        };
        if self.mark_len(dah) <= 1 {
            self.state = State::Gap {
                dah,
                t: 0,
                len: self.gap_len(),
            };
        }
    }

    /// Element memory for a press of the opposite paddle at tick `t` of `len`.
    fn remember(&mut self, cur: bool, t: u32, len: u32, now: (bool, bool), prev: (bool, bool)) {
        let ((dit, dah), (pdit, pdah)) = (now, prev);
        let (opp, opp_new, same) = if cur {
            (dit, dit && !pdit, dah)
        } else {
            (dah, dah && !pdah, dit)
        };
        if !opp {
            return;
        }
        match self.mode {
            PaddleMode::IambicA => {
                // A tap of the other paddle alone, not a squeeze.
                if opp_new && !same {
                    self.mem = Some(!cur);
                }
            }
            PaddleMode::IambicB => {
                let pct = if cur { self.dah_pct } else { self.dit_pct };
                if t as u64 * 100 >= pct as u64 * len as u64 {
                    self.mem = Some(!cur);
                }
            }
            PaddleMode::Ultimatic | PaddleMode::NonSqueeze => {
                if opp_new && !same {
                    self.mem = Some(!cur);
                }
            }
            PaddleMode::Straight => {}
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Drive the keyer with paddle states per tick (closure of the tick
    /// number) for `n` ticks; the elements sent as ".-" text.
    fn play(p: &mut Paddle, n: u32, mut f: impl FnMut(u32) -> (bool, bool)) -> String {
        let mut out = String::new();
        let mut run = 0u32;
        let mut on = false;
        for i in 0..n {
            let (a, b) = f(i);
            let k = p.tick(a, b);
            if k {
                run += 1;
            } else if on {
                out.push(if run > p.dit_ticks() * 2 { '-' } else { '.' });
                run = 0;
            }
            on = k;
        }
        out
    }

    fn keyer(mode: PaddleMode) -> Paddle {
        let mut p = Paddle::new(1000);
        p.set_mode(mode);
        assert!(p.set_speed(20, 50));
        p
    }

    #[test]
    fn tap_gives_one_element_and_holding_repeats() {
        let mut p = keyer(PaddleMode::IambicB);
        assert_eq!(play(&mut p, 400, |i| (i == 0, false)), ".");
        let mut p = keyer(PaddleMode::IambicB);
        // Held for 5 dits + a bit: dits at 60 on / 60 off.
        assert_eq!(play(&mut p, 1000, |i| (i < 290, false)), "...");
        let mut p = keyer(PaddleMode::IambicB);
        assert_eq!(play(&mut p, 1000, |i| (false, i < 10)), "-");
    }

    #[test]
    fn squeeze_release_iambic_a_versus_b() {
        // Squeeze starting with a dit, let both go during the second
        // element (the dah, ticks 120..300).
        let squeeze = |i: u32| (i < 200, i < 200);
        let mut a = keyer(PaddleMode::IambicA);
        let mut b = keyer(PaddleMode::IambicB);
        assert_eq!(play(&mut a, 1500, squeeze), ".-");
        assert_eq!(play(&mut b, 1500, squeeze), ".-.");
    }

    #[test]
    fn curtis_latch_percent_moves_b_towards_a() {
        // Dah paddle squeezed only in the first 20% of the dit.
        let early = |i: u32| (i < 50, i < 10);
        let mut b0 = keyer(PaddleMode::IambicB);
        assert_eq!(play(&mut b0, 1500, early), ".-");
        let mut b50 = keyer(PaddleMode::IambicB);
        assert!(b50.set_latch_pct(50, 50));
        // The early squeeze is ignored with a 50% latch point...
        assert_eq!(play(&mut b50, 1500, early), ".");
        // ...but one past half the dit is remembered.
        let mut b50 = keyer(PaddleMode::IambicB);
        assert!(b50.set_latch_pct(50, 50));
        assert_eq!(
            play(&mut b50, 1500, |i| (i < 50, (35..45).contains(&i))),
            ".-"
        );
        assert!(!b50.set_latch_pct(101, 0));
    }

    #[test]
    fn ultimatic_last_paddle_wins_and_non_squeeze_first() {
        // Dit held from 0, dah added at 30 and both held for a long time.
        let both = |i: u32| (i < 700, (30..700).contains(&i));
        let mut u = keyer(PaddleMode::Ultimatic);
        let s = play(&mut u, 1500, both);
        assert!(s.starts_with(".--"), "{s}");
        assert!(!s[1..].contains('.'), "{s}");
        let mut n = keyer(PaddleMode::NonSqueeze);
        let s = play(&mut n, 1500, both);
        assert!(s.len() > 3 && !s.contains('-'), "{s}");
        let mut i = keyer(PaddleMode::IambicA);
        let s = play(&mut i, 1500, both);
        assert!(s.starts_with(".-.-"), "{s}");
    }

    #[test]
    fn straight_key_and_reverse() {
        let mut p = keyer(PaddleMode::Straight);
        let mut on = 0;
        for i in 0..300 {
            if p.tick((50..250).contains(&i), false) {
                on += 1;
            }
        }
        assert_eq!(on, 200);
        let mut r = keyer(PaddleMode::IambicB);
        r.set_reverse(true);
        assert_eq!(play(&mut r, 600, |i| (i < 10, false)), "-");
    }

    #[test]
    fn autochar_space_delays_the_next_character() {
        // Two dit taps 130 ticks apart: without auto space the second dit
        // follows straight away; with 3 dits it waits until 180 after the
        // first dit ended (ticks 60 + 180).
        let taps = |i: u32| (i == 0 || (130..140).contains(&i), false);
        let mut p = keyer(PaddleMode::IambicB);
        let mut start2 = None;
        for i in 0..1000u32 {
            if p.tick(taps(i).0, false) && i > 100 && start2.is_none() {
                start2 = Some(i);
            }
        }
        assert_eq!(start2, Some(130));
        let mut p = keyer(PaddleMode::IambicB);
        assert!(p.set_autochar(3));
        assert!(!p.set_autochar(5));
        let mut start2 = None;
        for i in 0..1000u32 {
            let held = i == 0 || (130..400).contains(&i);
            if p.tick(held, false) && i > 100 && start2.is_none() {
                start2 = Some(i);
            }
        }
        let s = start2.unwrap();
        assert!((239..=241).contains(&s), "second dit at {s}");
    }

    #[test]
    fn latency_sets_when_the_paddle_is_read() {
        // Dit paddle let go 5 ticks into the gap after the first dit: read
        // at the start of the gap (latency 0) it counts as held and a second
        // dit follows; read late (7/8 of the gap) it does not.
        let mut p = keyer(PaddleMode::IambicB);
        assert!(p.set_latency(0));
        assert_eq!(play(&mut p, 600, |i| (i < 65, false)), "..");
        let mut p = keyer(PaddleMode::IambicB);
        assert!(p.set_latency(7));
        assert_eq!(play(&mut p, 600, |i| (i < 65, false)), ".");
    }

    #[test]
    fn speed_and_weight_ranges() {
        let mut p = Paddle::new(1000);
        assert!(!p.set_speed(4, 50));
        assert!(!p.set_speed(61, 50));
        assert!(!p.set_speed(20, 76));
        assert!(p.set_speed(30, 50));
        assert_eq!(p.dit_ticks(), 40);
        // Heavier weight: longer marks, the element period stays the same.
        assert!(p.set_speed(20, 70));
        let mut marks = 0;
        let mut total = 0;
        for i in 0..240 {
            if p.tick(i < 150, false) {
                marks += 1;
            }
            total += 1;
        }
        assert_eq!(total, 240);
        assert_eq!(marks, 2 * 84, "two dits of 60 x 70/50");
        assert!(!p.set_latency(8));
    }
}
