//! Falling letters: characters drop from the top of the screen; key each one
//! before it reaches the ground. A state machine with no drawing: the
//! screen reads [`Falling::letters`] and the events, and plays each new
//! letter's Morse through the sidetone.
//!
//! Positions are in thousandths of the play area: `x` 0..=1000 across,
//! `y` 0 (top) to 1000 (ground). Every 10 letters cleared is a level: the
//! letters fall 10% faster and come 10% more often. A letter that lands
//! costs a life and eases the speed back 5% (never below the start).

use crate::chars::{char_token, tokenize, Token, CHARS, N_CHARS};
use crate::progress::{best, Progress};
use crate::util::Rng;

pub const MAX_LETTERS: usize = 8;
pub const LIVES: u8 = 3;
/// Letters cleared per level.
pub const PER_LEVEL: u32 = 10;
/// y scale inside: millionths of the height, so a 1 ms tick moves smoothly.
const GROUND: u32 = 1_000_000;

#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Letter {
    /// Index into [`CHARS`].
    pub ch: u8,
    pub x: u16,
    y: u32,
    pub active: bool,
}

impl Letter {
    /// Height fallen, thousandths (0 top, 1000 ground).
    pub fn y(&self) -> u16 {
        (self.y / 1000) as u16
    }

    pub fn text(&self) -> &'static str {
        CHARS.get(self.ch as usize).copied().unwrap_or("")
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Event {
    /// A new letter in this slot: play its Morse.
    Spawn(u8),
    Cleared { slot: u8, points: u32 },
    Landed(u8),
    LevelUp(u16),
    GameOver,
}

const EVENTS: usize = 16;

pub struct Falling {
    letters: [Letter; MAX_LETTERS],
    rng: Rng,
    pool: u64,
    pub score: u32,
    pub lives: u8,
    pub level: u16,
    pub cleared: u32,
    base_speed: u32,
    /// Thousandths of the height per second.
    speed: u32,
    spawn_ms: u32,
    until_spawn: u32,
    over: bool,
    ev: [Event; EVENTS],
    ev_head: usize,
    ev_len: usize,
}

impl Falling {
    /// A game with letters from `pool` (a [`CHARS`] mask; the Koch
    /// characters learned is a good choice) at `game_speed` 1..=10.
    pub fn new(seed: u32, pool: u64, game_speed: u16) -> Self {
        let gs = game_speed.clamp(1, 10) as u32;
        let speed = 40 + 15 * gs;
        Falling {
            letters: [Letter::default(); MAX_LETTERS],
            rng: Rng::new(seed),
            pool: if pool == 0 { 1 } else { pool },
            score: 0,
            lives: LIVES,
            level: 1,
            cleared: 0,
            base_speed: speed,
            speed,
            spawn_ms: 3000u32.saturating_sub(150 * gs).max(800),
            until_spawn: 0,
            over: false,
            ev: [Event::GameOver; EVENTS],
            ev_head: 0,
            ev_len: 0,
        }
    }

    pub fn letters(&self) -> &[Letter; MAX_LETTERS] {
        &self.letters
    }

    pub fn over(&self) -> bool {
        self.over
    }

    /// Fall speed, thousandths of the height per second.
    pub fn speed(&self) -> u32 {
        self.speed
    }

    /// Time between new letters, ms.
    pub fn spawn_ms(&self) -> u32 {
        self.spawn_ms
    }

    fn push(&mut self, e: Event) {
        if self.ev_len == EVENTS {
            self.ev_head = (self.ev_head + 1) % EVENTS;
            self.ev_len -= 1;
        }
        if let Some(s) = self.ev.get_mut((self.ev_head + self.ev_len) % EVENTS) {
            *s = e;
            self.ev_len += 1;
        }
    }

    /// The next event, oldest first.
    pub fn event(&mut self) -> Option<Event> {
        if self.ev_len == 0 {
            return None;
        }
        let e = self.ev.get(self.ev_head).copied();
        self.ev_head = (self.ev_head + 1) % EVENTS;
        self.ev_len -= 1;
        e
    }

    fn pick_char(&mut self) -> u8 {
        let n = self.pool.count_ones();
        let k = self.rng.below(n);
        (0..N_CHARS)
            .filter(|&i| self.pool >> i & 1 == 1)
            .nth(k as usize)
            .unwrap_or(0) as u8
    }

    /// Let `ms` milliseconds pass (up to 1000 at a time).
    pub fn tick(&mut self, ms: u32) {
        if self.over {
            return;
        }
        let ms = ms.min(1000);
        for i in 0..MAX_LETTERS {
            let Some(l) = self.letters.get_mut(i) else { continue };
            if !l.active {
                continue;
            }
            l.y = l.y.saturating_add(self.speed * ms);
            if l.y >= GROUND {
                l.active = false;
                self.lives = self.lives.saturating_sub(1);
                self.push(Event::Landed(i as u8));
                self.speed = (self.speed - self.speed / 20).max(self.base_speed);
                if self.lives == 0 {
                    self.over = true;
                    self.push(Event::GameOver);
                    return;
                }
            }
        }
        if self.until_spawn > ms {
            self.until_spawn -= ms;
            return;
        }
        let Some(slot) = self.letters.iter().position(|l| !l.active) else {
            return; // full: wait for a free slot
        };
        let ch = self.pick_char();
        let x = self.rng.range(50, 950) as u16;
        if let Some(l) = self.letters.get_mut(slot) {
            *l = Letter { ch, x, y: 0, active: true };
        }
        self.until_spawn = self.spawn_ms;
        self.push(Event::Spawn(slot as u8));
    }

    /// The operator keyed `text` (one character). Clears the lowest letter
    /// with that sound; returns the points, or None for a miss.
    pub fn key(&mut self, text: &str) -> Option<u32> {
        if self.over {
            return None;
        }
        let mut t = [0 as Token; 2];
        if tokenize(text, &mut t) != 1 {
            return None;
        }
        let want = t.first().copied()?;
        let slot = self
            .letters
            .iter()
            .enumerate()
            .filter(|(_, l)| l.active && char_token(l.ch as usize) == Some(want))
            .max_by_key(|(_, l)| l.y)
            .map(|(i, _)| i)?;
        let l = self.letters.get_mut(slot)?;
        l.active = false;
        // Points: 10 a level, plus a bonus for clearing it high up.
        let points = 10 * self.level as u32 + (GROUND - l.y.min(GROUND)) / 100_000;
        self.score += points;
        self.cleared += 1;
        self.push(Event::Cleared { slot: slot as u8, points });
        if self.cleared.is_multiple_of(PER_LEVEL) {
            self.level = self.level.saturating_add(1);
            self.speed += self.speed / 10;
            self.spawn_ms = (self.spawn_ms - self.spawn_ms / 10).max(400);
            self.push(Event::LevelUp(self.level));
        }
        Some(points)
    }

    /// Offer the score to the high scores; true for a new best.
    pub fn record(&self, p: &mut Progress) -> bool {
        p.offer(best::FALLING, self.score)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::chars::{index_of, koch_mask};

    /// Play: key every letter at once when it appears (a perfect player).
    fn clear_all(g: &mut Falling) {
        let live: Vec<&str> = g.letters().iter().filter(|l| l.active).map(|l| l.text()).collect();
        for t in live {
            g.key(t);
        }
    }

    #[test]
    fn a_good_player_levels_up_and_it_gets_harder() {
        let mut g = Falling::new(1, koch_mask(10), 3);
        let (s0, sp0) = (g.speed(), g.spawn_ms());
        for _ in 0..200_000 {
            g.tick(10);
            clear_all(&mut g);
            if g.cleared >= 30 {
                break;
            }
        }
        assert!(g.cleared >= 30);
        assert_eq!(g.lives, LIVES);
        assert!(g.level >= 4);
        assert!(g.speed() > s0 && g.spawn_ms() < sp0);
        let mut levels = 0;
        while let Some(e) = g.event() {
            if matches!(e, Event::LevelUp(_)) {
                levels += 1;
            }
        }
        assert!(levels >= 1, "events kept (oldest may drop)");
    }

    #[test]
    fn letters_land_lose_lives_ease_speed_and_end_the_game() {
        let mut g = Falling::new(2, koch_mask(5), 5);
        // Raise the speed by clearing a level first.
        while g.level < 2 {
            g.tick(10);
            clear_all(&mut g);
        }
        let fast = g.speed();
        // Now do nothing: letters land.
        let mut landed = 0;
        let mut speed_after_first = None;
        for _ in 0..100_000 {
            g.tick(10);
            while let Some(e) = g.event() {
                if let Event::Landed(_) = e {
                    landed += 1;
                    speed_after_first.get_or_insert(g.speed());
                }
            }
            if g.over() {
                break;
            }
        }
        assert!(g.over());
        assert_eq!(landed, LIVES as usize);
        assert_eq!(g.lives, 0);
        assert!(speed_after_first.unwrap() < fast, "a miss eases the speed");
        assert!(g.speed() >= g.base_speed);
        // Nothing moves after game over.
        let before = *g.letters();
        g.tick(500);
        assert_eq!(before, *g.letters());
        assert_eq!(g.key("E"), None);
        let mut p = Progress::new();
        assert_eq!(g.record(&mut p), g.score > 0);
    }

    #[test]
    fn wrong_key_scores_nothing_and_lowest_match_goes_first() {
        let e = index_of("E").unwrap();
        let mut g = Falling::new(3, 1u64 << e, 10);
        g.tick(0);
        g.tick(2000);
        g.tick(2000);
        let live = g.letters().iter().filter(|l| l.active).count();
        assert!(live >= 2);
        assert_eq!(g.key("T"), None);
        assert_eq!(g.key("ET"), None, "one character only");
        let lowest = g.letters().iter().filter(|l| l.active).map(|l| l.y()).max().unwrap();
        g.key("e").unwrap();
        assert!(g.letters().iter().filter(|l| l.active).all(|l| l.y() <= lowest));
        assert_eq!(g.letters().iter().filter(|l| l.active).count(), live - 1);
    }

    #[test]
    fn same_seed_same_game_and_faster_setting_falls_faster() {
        let run = |seed| {
            let mut g = Falling::new(seed, koch_mask(20), 4);
            let mut v = Vec::new();
            for _ in 0..500 {
                g.tick(20);
                v.push(*g.letters());
            }
            v
        };
        assert_eq!(run(9), run(9));
        assert_ne!(run(9), run(10));
        assert!(Falling::new(1, 1, 8).speed() > Falling::new(1, 1, 2).speed());
        assert!(Falling::new(1, 1, 8).spawn_ms() < Falling::new(1, 1, 2).spawn_ms());
    }
}
