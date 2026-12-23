//! Falling letters: characters drop from the top of the screen; key each one
//! before it reaches the ground. A state machine with no drawing: the
//! screen reads [`Falling::letters`] and the events, and plays each new
//! letter's Morse through the sidetone.
//!
//! Positions are in thousandths of the play area: `x` 0..=1000 across,
//! `y` 0 (top) to 1000 (ground). Every 10 letters cleared is a level: the
//! letters fall 10% faster and come 10% more often. A letter that lands
//! costs a life and eases the speed back 5% (never below the start).
//!
//! Accuracy counts too: every [`STREAK`] letters cleared in a row, with no
//! wrong key and no landing between them, the letters fall another 5%
//! faster. A wrong key (a character that matches no falling letter) or a
//! landing ends the run; a wrong key costs nothing else. Hits, wrong keys
//! and landings are counted for an accuracy figure.
//!
//! A game in progress can be saved as [`GAME_BYTES`] bytes
//! ([`Falling::save`]) and resumed ([`Falling::load`]): score, level,
//! cleared, lives, speeds, spawn timing, the letter pool, the random
//! generator and the counters come back; letters in flight are dropped, so
//! the screen starts clear. A damaged record, one from a newer layout, or
//! one with an impossible value is refused.

use crate::chars::{char_token, tokenize, Token, CHARS, N_CHARS};
use crate::progress::{best, Progress};
use crate::util::{crc32, Rng};

pub const MAX_LETTERS: usize = 8;
pub const LIVES: u8 = 3;
/// Letters cleared per level.
pub const PER_LEVEL: u32 = 10;
/// y scale inside: millionths of the height, so a 1 ms tick moves smoothly.
const GROUND: u32 = 1_000_000;
/// Letters cleared in a row (no wrong key, no landing) for a speed-up.
pub const STREAK: u16 = 5;
/// Fastest fall, thousandths of the height per second (two screens a
/// second): far past playable, it only keeps the arithmetic in range.
pub const MAX_SPEED: u32 = 2000;
/// Shortest and longest time between letters, ms.
const SPAWN_MIN: u32 = 400;
const SPAWN_MAX: u32 = 3000;
/// Size of a saved game ([`Falling::save`]).
pub const GAME_BYTES: usize = 64;
const GAME_MAGIC: [u8; 2] = *b"MG";
const GAME_VERSION: u8 = 1;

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
    Cleared {
        slot: u8,
        points: u32,
    },
    Landed(u8),
    LevelUp(u16),
    /// [`STREAK`] letters in a row without a slip: a little faster. The
    /// number is the run so far.
    Streak(u16),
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
    /// Letters cleared, wrong keys and landings, for the accuracy figure.
    hits: u32,
    wrong: u32,
    landed: u32,
    /// Letters cleared in a row with no wrong key or landing.
    run: u16,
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
            spawn_ms: SPAWN_MAX.saturating_sub(150 * gs).max(800),
            until_spawn: 0,
            over: false,
            hits: 0,
            wrong: 0,
            landed: 0,
            run: 0,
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

    /// Letters cleared (same as `cleared`, kept with the other counters).
    pub fn hits(&self) -> u32 {
        self.hits
    }

    /// Characters keyed that matched no falling letter.
    pub fn wrong(&self) -> u32 {
        self.wrong
    }

    /// Letters that reached the ground.
    pub fn landed(&self) -> u32 {
        self.landed
    }

    /// Letters cleared in a row since the last wrong key or landing.
    pub fn run(&self) -> u16 {
        self.run
    }

    /// Hits per thousand of hits, wrong keys and landings; 1000 before
    /// anything has happened.
    pub fn accuracy_permille(&self) -> u32 {
        let all = self.hits as u64 + self.wrong as u64 + self.landed as u64;
        if all == 0 {
            return 1000;
        }
        (self.hits as u64 * 1000 / all) as u32
    }

    /// The game as [`GAME_BYTES`] bytes: "MG", version, lives, then the
    /// counters, speeds, pool and random state (little-endian), zero
    /// padding and a CRC-32 of the first 60 bytes. Letters in flight are
    /// not kept.
    pub fn save(&self) -> [u8; GAME_BYTES] {
        let mut b = [0u8; GAME_BYTES];
        let mut w = Writer { b: &mut b, at: 0 };
        w.bytes(&GAME_MAGIC);
        w.bytes(&[GAME_VERSION, self.lives]);
        for v in [
            self.score,
            self.cleared,
            self.hits,
            self.wrong,
            self.landed,
            self.base_speed,
            self.speed,
            self.spawn_ms,
            self.until_spawn,
        ] {
            w.bytes(&v.to_le_bytes());
        }
        w.bytes(&self.pool.to_le_bytes());
        w.bytes(&self.rng.state().to_le_bytes());
        w.bytes(&self.level.to_le_bytes());
        w.bytes(&self.run.to_le_bytes());
        w.bytes(&[u8::from(self.over)]);
        let crc = crc32(b.get(..GAME_BYTES - 4).unwrap_or(&[]));
        if let Some(c) = b.get_mut(GAME_BYTES - 4..) {
            c.copy_from_slice(&crc.to_le_bytes());
        }
        b
    }

    /// A game saved by [`Falling::save`], with no letters in flight and no
    /// events waiting. None for a short, damaged or newer record, or one
    /// holding a value a game cannot reach.
    pub fn load(data: &[u8]) -> Option<Self> {
        let b = data.get(..GAME_BYTES)?;
        let (body, tail) = b.split_at(GAME_BYTES - 4);
        if u32::from_le_bytes(tail.try_into().ok()?) != crc32(body) {
            return None;
        }
        let mut r = Reader { b: body, at: 0 };
        if r.take::<2>()? != GAME_MAGIC {
            return None;
        }
        let [version, lives] = r.take::<2>()?;
        if version != GAME_VERSION {
            return None;
        }
        let mut u = [0u32; 9];
        for v in u.iter_mut() {
            *v = u32::from_le_bytes(r.take::<4>()?);
        }
        let [score, cleared, hits, wrong, landed, base_speed, speed, spawn_ms, until_spawn] = u;
        let pool = u64::from_le_bytes(r.take::<8>()?);
        let rng = u32::from_le_bytes(r.take::<4>()?);
        let level = u16::from_le_bytes(r.take::<2>()?);
        let run = u16::from_le_bytes(r.take::<2>()?);
        let [over] = r.take::<1>()?;
        let pad = r.take::<3>()?;
        let pool_ok = pool != 0 && (N_CHARS >= 64 || pool >> N_CHARS == 0);
        let ok = lives <= LIVES
            && level >= 1
            && pool_ok
            && (1..=MAX_SPEED).contains(&base_speed)
            && (base_speed..=MAX_SPEED).contains(&speed)
            && (SPAWN_MIN..=SPAWN_MAX).contains(&spawn_ms)
            && until_spawn <= spawn_ms
            && hits == cleared
            && over <= 1
            && (over == 1) == (lives == 0)
            && pad == [0; 3];
        if !ok {
            return None;
        }
        Some(Falling {
            letters: [Letter::default(); MAX_LETTERS],
            rng: Rng::from_state(rng),
            pool,
            score,
            lives,
            level,
            cleared,
            base_speed,
            speed,
            spawn_ms,
            until_spawn,
            over: over == 1,
            hits,
            wrong,
            landed,
            run,
            ev: [Event::GameOver; EVENTS],
            ev_head: 0,
            ev_len: 0,
        })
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
            let Some(l) = self.letters.get_mut(i) else {
                continue;
            };
            if !l.active {
                continue;
            }
            l.y = l.y.saturating_add(self.speed * ms);
            if l.y >= GROUND {
                l.active = false;
                self.lives = self.lives.saturating_sub(1);
                self.landed = self.landed.saturating_add(1);
                self.run = 0;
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
            *l = Letter {
                ch,
                x,
                y: 0,
                active: true,
            };
        }
        self.until_spawn = self.spawn_ms;
        self.push(Event::Spawn(slot as u8));
    }

    /// The operator keyed `text` (one character). Clears the lowest letter
    /// with that sound; returns the points, or None for a miss. A single
    /// character that matches no falling letter counts as a wrong key and
    /// ends the run; anything that is not one character is ignored.
    pub fn key(&mut self, text: &str) -> Option<u32> {
        if self.over {
            return None;
        }
        let mut t = [0 as Token; 2];
        if tokenize(text, &mut t) != 1 {
            return None;
        }
        let want = t.first().copied()?;
        let found = self
            .letters
            .iter()
            .enumerate()
            .filter(|(_, l)| l.active && char_token(l.ch as usize) == Some(want))
            .max_by_key(|(_, l)| l.y)
            .map(|(i, _)| i);
        let Some(slot) = found else {
            self.wrong = self.wrong.saturating_add(1);
            self.run = 0;
            return None;
        };
        let l = self.letters.get_mut(slot)?;
        l.active = false;
        // Points: 10 a level, plus a bonus for clearing it high up.
        let points = 10 * self.level as u32 + (GROUND - l.y.min(GROUND)) / 100_000;
        self.score = self.score.saturating_add(points);
        self.cleared = self.cleared.saturating_add(1);
        self.hits = self.hits.saturating_add(1);
        self.run = self.run.saturating_add(1);
        self.push(Event::Cleared {
            slot: slot as u8,
            points,
        });
        if self.cleared.is_multiple_of(PER_LEVEL) {
            self.level = self.level.saturating_add(1);
            self.speed = (self.speed + self.speed / 10).min(MAX_SPEED);
            self.spawn_ms = (self.spawn_ms - self.spawn_ms / 10).max(SPAWN_MIN);
            self.push(Event::LevelUp(self.level));
        }
        if self.run.is_multiple_of(STREAK) {
            self.speed = (self.speed + self.speed.div_ceil(20)).min(MAX_SPEED);
            self.push(Event::Streak(self.run));
        }
        Some(points)
    }

    /// Offer the score to the high scores; true for a new best.
    pub fn record(&self, p: &mut Progress) -> bool {
        p.offer(best::FALLING, self.score)
    }
}

/// Little-endian writer into a fixed buffer (writes past the end are
/// dropped; the layout fits by construction).
struct Writer<'a> {
    b: &'a mut [u8],
    at: usize,
}

impl Writer<'_> {
    fn bytes(&mut self, v: &[u8]) {
        if let Some(d) = self.b.get_mut(self.at..self.at + v.len()) {
            d.copy_from_slice(v);
        }
        self.at += v.len();
    }
}

struct Reader<'a> {
    b: &'a [u8],
    at: usize,
}

impl Reader<'_> {
    fn take<const N: usize>(&mut self) -> Option<[u8; N]> {
        let v = self.b.get(self.at..self.at + N)?.try_into().ok()?;
        self.at += N;
        Some(v)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::chars::{index_of, koch_mask};

    /// Play: key every letter at once when it appears (a perfect player).
    fn clear_all(g: &mut Falling) {
        let live: Vec<&str> = g
            .letters()
            .iter()
            .filter(|l| l.active)
            .map(|l| l.text())
            .collect();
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
        let lowest = g
            .letters()
            .iter()
            .filter(|l| l.active)
            .map(|l| l.y())
            .max()
            .unwrap();
        g.key("e").unwrap();
        assert!(g
            .letters()
            .iter()
            .filter(|l| l.active)
            .all(|l| l.y() <= lowest));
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

    /// Key the lowest falling letter right (one hit). False if none.
    fn hit_one(g: &mut Falling) -> bool {
        let t = g
            .letters()
            .iter()
            .filter(|l| l.active)
            .max_by_key(|l| l.y())
            .map(|l| l.text());
        t.is_some_and(|t| g.key(t).is_some())
    }

    /// A character in the pool that is not falling now, if any.
    fn not_falling(g: &Falling) -> Option<&'static str> {
        (0..N_CHARS)
            .filter(|&i| g.pool >> i & 1 == 1)
            .map(|i| CHARS[i])
            .find(|c| !g.letters().iter().any(|l| l.active && l.text() == *c))
    }

    #[test]
    fn an_accurate_run_speeds_up_and_a_wrong_key_ends_it() {
        // Two players, same game: one clears STREAK letters in a row, the
        // other slips in a wrong key after the first. Before any level-up.
        let play = |slip: bool| {
            let mut g = Falling::new(11, koch_mask(20), 2);
            let mut done = 0;
            while done < STREAK {
                g.tick(50);
                if g.letters().iter().any(|l| l.active) && hit_one(&mut g) {
                    done += 1;
                    if slip && done == 1 {
                        let w = not_falling(&g).unwrap();
                        assert_eq!(g.key(w), None);
                        assert_eq!(g.run(), 0);
                    }
                }
            }
            g
        };
        let good = play(false);
        let slipped = play(true);
        assert_eq!(good.level, 1);
        assert_eq!(good.run(), STREAK);
        assert!(good.speed() > slipped.speed(), "the clean run is faster");
        assert_eq!(
            slipped.speed(),
            slipped.base_speed,
            "a wrong key gives no speed-up"
        );
        assert_eq!((good.wrong(), slipped.wrong()), (0, 1));
        assert_eq!(good.accuracy_permille(), 1000);
        assert!(slipped.accuracy_permille() < 1000);
        assert_eq!(slipped.hits(), STREAK as u32);
        // A wrong key costs no points, lives or speed.
        let mut g = Falling::new(12, koch_mask(20), 2);
        g.tick(10);
        let (sc, li, sp) = (g.score, g.lives, g.speed());
        let w = not_falling(&g).unwrap();
        g.key(w);
        assert_eq!((g.score, g.lives, g.speed()), (sc, li, sp));
        // Not one character: ignored, not counted.
        g.key("EE");
        g.key("");
        assert_eq!(g.wrong(), 1);
    }

    #[test]
    fn landing_ends_the_run_and_counts_against_accuracy() {
        let mut g = Falling::new(13, koch_mask(10), 5);
        while g.run() < 3 {
            g.tick(20);
            hit_one(&mut g);
        }
        let acc = g.accuracy_permille();
        while g.landed() == 0 {
            g.tick(20);
        }
        assert_eq!(g.run(), 0);
        assert!(g.accuracy_permille() < acc);
    }

    #[test]
    fn saved_game_resumes_with_the_same_state() {
        let mut g = Falling::new(21, koch_mask(15), 4);
        for k in 0..4000 {
            g.tick(20);
            if k % 3 == 0 {
                hit_one(&mut g);
            }
            if k % 97 == 0 {
                if let Some(w) = not_falling(&g) {
                    g.key(w);
                }
            }
            if g.level >= 2 && g.wrong() > 0 && g.landed() > 0 && g.lives > 0 {
                break;
            }
        }
        assert!(g.level >= 2 && !g.over(), "a game in progress to save");
        let b = g.save();
        let r = Falling::load(&b).expect("loads");
        assert_eq!(
            (
                r.score,
                r.level,
                r.cleared,
                r.lives,
                r.speed(),
                r.spawn_ms(),
                r.base_speed
            ),
            (
                g.score,
                g.level,
                g.cleared,
                g.lives,
                g.speed(),
                g.spawn_ms(),
                g.base_speed
            )
        );
        assert_eq!(
            (
                r.hits(),
                r.wrong(),
                r.landed(),
                r.run(),
                r.accuracy_permille()
            ),
            (
                g.hits(),
                g.wrong(),
                g.landed(),
                g.run(),
                g.accuracy_permille()
            )
        );
        assert!(
            r.letters().iter().all(|l| !l.active),
            "the screen starts clear"
        );
        assert_eq!(r.save(), b, "saving again gives the same bytes");
        // It continues the same game: the next new letter is the one the
        // original would have dropped next.
        let first_spawn = |g: &mut Falling| loop {
            let before = *g.letters();
            g.tick(10);
            if let Some(i) = (0..MAX_LETTERS).find(|&i| {
                g.letters()[i].active && (!before[i].active || g.letters()[i].y() < before[i].y())
            }) {
                let l = g.letters()[i];
                break (l.ch, l.x);
            }
        };
        let mut orig = g;
        let mut resumed = r;
        assert_eq!(first_spawn(&mut orig), first_spawn(&mut resumed));
        // Keys keep scoring from where it was.
        let before = resumed.score;
        while !hit_one(&mut resumed) {
            resumed.tick(10);
        }
        assert!(resumed.score > before);
    }

    #[test]
    fn damaged_newer_or_impossible_records_are_refused() {
        let mut g = Falling::new(5, koch_mask(8), 3);
        for _ in 0..300 {
            g.tick(20);
            hit_one(&mut g);
        }
        let b = g.save();
        assert!(Falling::load(&b).is_some());
        for i in 0..GAME_BYTES {
            for bit in 0..8 {
                let mut d = b;
                d[i] ^= 1 << bit;
                assert!(Falling::load(&d).is_none(), "byte {i} bit {bit}");
            }
        }
        for n in 0..GAME_BYTES {
            assert!(Falling::load(&b[..n]).is_none());
        }
        // A newer version or an impossible value with a good CRC.
        let reseal = |mut d: [u8; GAME_BYTES]| {
            let c = crc32(&d[..GAME_BYTES - 4]);
            d[GAME_BYTES - 4..].copy_from_slice(&c.to_le_bytes());
            d
        };
        let mut newer = b;
        newer[2] = GAME_VERSION + 1;
        assert!(Falling::load(&reseal(newer)).is_none());
        let mut lives = b;
        lives[3] = LIVES + 1;
        assert!(Falling::load(&reseal(lives)).is_none());
        let mut nopool = b;
        nopool[40..48].fill(0);
        assert!(Falling::load(&reseal(nopool)).is_none());
        let mut fast = b;
        fast[28..32].copy_from_slice(&(MAX_SPEED + 1).to_le_bytes());
        assert!(Falling::load(&reseal(fast)).is_none());
        assert!(
            Falling::load(&reseal(b)).is_some(),
            "resealing alone is fine"
        );
    }
}
