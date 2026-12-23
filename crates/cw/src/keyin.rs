//! Keyed-input decoder: the on/off state of a key (a straight key, or the
//! paddle keyer's output), one sample per tick, to text.
//!
//! For the trainer's echo, QSO and game modes, where the operator's own
//! sending is read back. A mark longer than two dits is a dah; a gap of two
//! dits or more ends a character, five or more ends a word. The dit length
//! starts from the speed given and, unless fixed, follows the sender (for a
//! straight key, whose speed wanders).

use crate::morse::{text_of, Code};

/// What the decoder read.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum KeyOut {
    /// A character or prosign ("A", "<SK>").
    Text(&'static str),
    /// A pattern that is no character.
    Unknown,
    /// The gap between two words.
    Space,
}

const QUEUE: usize = 16;

pub struct KeyDecoder {
    ticks_per_sec: u32,
    /// Dit length estimate, ticks x 16.
    dit16: u32,
    follow: bool,
    key: bool,
    run: u32,
    code: Code,
    /// A character was ended and no word space has been given yet.
    in_word: bool,
    out: [KeyOut; QUEUE],
    head: usize,
    len: usize,
}

impl KeyDecoder {
    /// A decoder ticked `ticks_per_sec` times a second, expecting `wpm`
    /// (5..=60, others clamped). `follow`: adapt the dit length to what
    /// arrives (a straight key); false keeps it fixed (the paddle keyer,
    /// whose timing is exact).
    pub fn new(ticks_per_sec: u32, wpm: u32, follow: bool) -> Self {
        let wpm = wpm.clamp(5, 60);
        KeyDecoder {
            ticks_per_sec,
            dit16: (ticks_per_sec as u64 * 12 * 16 / (10 * wpm as u64)).max(16) as u32,
            follow,
            key: false,
            run: 0,
            code: Code { len: 0, bits: 0 },
            in_word: false,
            out: [KeyOut::Space; QUEUE],
            head: 0,
            len: 0,
        }
    }

    /// The speed the decoder now expects, WPM.
    pub fn wpm(&self) -> u32 {
        (self.ticks_per_sec as u64 * 12 * 16 / (10 * self.dit16.max(1) as u64)) as u32
    }

    fn push(&mut self, o: KeyOut) {
        if self.len == QUEUE {
            // Full: drop the oldest.
            self.head = (self.head + 1) % QUEUE;
            self.len -= 1;
        }
        if let Some(slot) = self.out.get_mut((self.head + self.len) % QUEUE) {
            *slot = o;
            self.len += 1;
        }
    }

    /// The next decoded item, oldest first.
    pub fn pop(&mut self) -> Option<KeyOut> {
        if self.len == 0 {
            return None;
        }
        let o = self.out.get(self.head).copied();
        self.head = (self.head + 1) % QUEUE;
        self.len -= 1;
        o
    }

    fn end_char(&mut self) {
        if self.code.len == 0 {
            return;
        }
        let o = text_of(self.code)
            .map(KeyOut::Text)
            .unwrap_or(KeyOut::Unknown);
        self.push(o);
        self.code = Code { len: 0, bits: 0 };
        self.in_word = true;
    }

    /// Finish what is in progress now (the operator stopped): the last
    /// character is given out, without a word space.
    pub fn flush(&mut self) {
        self.end_char();
        self.in_word = false;
    }

    /// One tick with the key as it is now.
    pub fn tick(&mut self, key: bool) {
        if key == self.key {
            self.run = self.run.saturating_add(1);
            if !key {
                let gap16 = self.run.saturating_mul(16);
                if gap16 >= self.dit16 * 2 && self.code.len > 0 {
                    self.end_char();
                }
                if gap16 >= self.dit16 * 5 && self.in_word {
                    self.push(KeyOut::Space);
                    self.in_word = false;
                }
            }
            return;
        }
        // A run ended.
        let run16 = self.run.saturating_mul(16);
        if self.key {
            let dah = run16 > self.dit16 * 2;
            if self.code.len < 8 {
                if dah {
                    self.code.bits |= 1 << self.code.len;
                }
                self.code.len += 1;
            } else {
                self.code.len = 9; // too long: unknown
            }
            if self.follow {
                let est = if dah { run16 / 3 } else { run16 };
                self.dit16 = ((self.dit16 * 3 + est) / 4).max(16);
            }
        }
        self.key = key;
        self.run = 1;
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::keyer::Keyer;

    fn decode(d: &mut KeyDecoder) -> String {
        let mut s = String::new();
        while let Some(o) = d.pop() {
            match o {
                KeyOut::Text(t) => s.push_str(t),
                KeyOut::Unknown => s.push('*'),
                KeyOut::Space => s.push(' '),
            }
        }
        s
    }

    #[test]
    fn reads_the_keyer_back_at_several_speeds() {
        for wpm in [5u32, 13, 20, 35, 60] {
            let mut k = Keyer::new(1000);
            k.set_speed(wpm as f32, wpm as f32, 50);
            k.send("CQ DE K1ABC <SK>");
            let mut d = KeyDecoder::new(1000, wpm, false);
            while k.busy() {
                d.tick(k.tick());
            }
            for _ in 0..2000 {
                d.tick(false);
            }
            d.flush();
            assert_eq!(decode(&mut d).trim_end(), "CQ DE K1ABC <SK>", "{wpm} WPM");
        }
    }

    #[test]
    fn follows_a_straight_key_off_speed() {
        // Sent at 12 WPM with sloppy timing (dahs 2.6 dits, gaps long),
        // decoder told 25 WPM and left to follow.
        let dit = 100u32;
        let mut d = KeyDecoder::new(1000, 25, true);
        let send = |pattern: &str, d: &mut KeyDecoder| {
            for (i, e) in pattern.chars().enumerate() {
                if i > 0 {
                    (0..dit + 10).for_each(|_| d.tick(false));
                }
                let len = if e == '-' { dit * 26 / 10 } else { dit - 10 };
                (0..len).for_each(|_| d.tick(true));
            }
            (0..dit * 3 + 40).for_each(|_| d.tick(false));
        };
        for p in ["-.-.", "--.-", "-.-.", "--.-", "-.-.", "--.-"] {
            send(p, &mut d);
        }
        d.flush();
        let s = decode(&mut d);
        // The first characters may go wrong while it learns; the end reads.
        assert!(s.ends_with("CQCQ"), "{s}");
        assert!((10..=14).contains(&d.wpm()), "{} WPM", d.wpm());
    }

    #[test]
    fn unknown_and_queue_limits() {
        let mut d = KeyDecoder::new(1000, 20, false);
        // Nine dits: no character.
        for _ in 0..9 {
            (0..60).for_each(|_| d.tick(true));
            (0..60).for_each(|_| d.tick(false));
        }
        (0..200).for_each(|_| d.tick(false));
        assert_eq!(d.pop(), Some(KeyOut::Unknown));
        // Twenty characters: the oldest are dropped, no panic.
        for _ in 0..20 {
            (0..60).for_each(|_| d.tick(true));
            (0..200).for_each(|_| d.tick(false));
        }
        let mut n = 0;
        while d.pop().is_some() {
            n += 1;
        }
        assert_eq!(n, QUEUE);
    }
}
