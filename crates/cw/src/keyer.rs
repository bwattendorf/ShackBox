//! Text keyer: queued text to key states, one per tick.
//!
//! Timing is "PARIS": a dit is 1.2 / WPM seconds, a dah three dits, one
//! dit between elements, three between characters, seven between words.
//! Farnsworth: characters at `char_wpm`, the gaps stretched so the overall
//! speed is `wpm` (ARRL formula). Weight 50 is standard; above 50 lengthens
//! marks and shortens the gaps after them by the same amount.

use crate::morse::{code_of, prosign, Code};

const QUEUE: usize = 256;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Item {
    Code(Code),
    WordGap,
}

pub struct Keyer {
    ticks_per_sec: u32,
    wpm: f32,
    char_wpm: f32,
    weight: u8,
    // Ticks for each part, worked out from the settings.
    dit: u32,
    dah: u32,
    elem_gap: u32,
    char_gap: u32,
    word_gap: u32,
    queue: [u8; QUEUE],
    head: usize,
    tail: usize,
    current: Option<Item>,
    elem: u8,
    key: bool,
    left: u32,
    hang_ticks: u32,
    hang_left: u32,
    /// Extra dits added to every character gap and every word gap (trainer
    /// spacing, set with [`Keyer::set_extra_gaps`]).
    extra_char: u8,
    extra_word: u8,
}

impl Keyer {
    /// A keyer ticked `ticks_per_sec` times a second (1000 for a 1 ms tick,
    /// or the transmitter's sample rate).
    pub const fn new(ticks_per_sec: u32) -> Self {
        let mut k = Keyer {
            ticks_per_sec,
            wpm: 20.0,
            char_wpm: 20.0,
            weight: 50,
            dit: 0,
            dah: 0,
            elem_gap: 0,
            char_gap: 0,
            word_gap: 0,
            queue: [0; QUEUE],
            head: 0,
            tail: 0,
            current: None,
            elem: 0,
            key: false,
            left: 0,
            hang_ticks: ticks_per_sec / 5, // 200 ms
            hang_left: 0,
            extra_char: 0,
            extra_word: 0,
        };
        // Can't call the float maths in a const fn; `set_speed` fills these.
        k.dit = ticks_per_sec * 6 / 100;
        k.dah = k.dit * 3;
        k.elem_gap = k.dit;
        k.char_gap = k.dit * 3;
        k.word_gap = k.dit * 7;
        k
    }

    /// Overall speed `wpm`; characters sent at `char_wpm` (Farnsworth when
    /// it is higher; pass the same value for none). Weight 25..=75, 50 standard.
    pub fn set_speed(&mut self, wpm: f32, char_wpm: f32, weight: u8) {
        self.wpm = wpm.clamp(5.0, 60.0);
        self.char_wpm = char_wpm.clamp(self.wpm, 60.0);
        self.weight = weight.clamp(25, 75);
        let tps = self.ticks_per_sec as f32;
        let dit = 1.2 / self.char_wpm * tps;
        let w = (self.weight as f32 - 50.0) / 50.0 * dit; // extra mark length
        self.dit = (dit + w) as u32;
        self.dah = (3.0 * dit + w) as u32;
        self.elem_gap = (dit - w).max(1.0) as u32;
        if self.char_wpm > self.wpm {
            let (c, s) = (self.char_wpm, self.wpm);
            let ta = (60.0 * c - 37.2 * s) / (s * c); // seconds for 19 units
            self.char_gap = ((3.0 * ta / 19.0) * tps - w) as u32;
            self.word_gap = ((7.0 * ta / 19.0) * tps - w) as u32;
        } else {
            self.char_gap = (3.0 * dit - w) as u32;
            self.word_gap = (7.0 * dit - w) as u32;
        }
        let dit_ticks = dit as u32;
        self.char_gap += self.extra_char as u32 * dit_ticks;
        self.word_gap += (self.extra_char as u32 + self.extra_word as u32) * dit_ticks;
    }

    /// Stretch the spacing for copying practice: `char_dits` more dits in
    /// every gap between characters (0..=42, so 3..=45 in all) and
    /// `word_dits` more in every gap between words on top of that (0..=98).
    /// Dits at the character speed. Takes effect at the next
    /// [`Keyer::set_speed`]; values above the ranges are refused (false).
    pub fn set_extra_gaps(&mut self, char_dits: u8, word_dits: u8) -> bool {
        if char_dits > 42 || word_dits > 98 {
            return false;
        }
        self.extra_char = char_dits;
        self.extra_word = word_dits;
        true
    }

    /// How long the transmit/receive switching stays on after the key goes
    /// up for the last time (semi break-in), milliseconds.
    pub fn set_hang_ms(&mut self, ms: u32) {
        self.hang_ticks = (ms as u64 * self.ticks_per_sec as u64 / 1000) as u32;
    }

    /// Hold the transmitter in transmit: the key is down, or text is still
    /// being sent (so it does not drop in the gaps between words), or the
    /// hang time after the last key-down has not run out. Separate from the
    /// key itself, which only follows the dots and dashes.
    pub fn ptt(&self) -> bool {
        self.key || self.busy() || self.hang_left > 0
    }

    pub fn wpm(&self) -> f32 {
        self.wpm
    }

    /// Queue text. Unknown characters are skipped; "<AR>" style prosigns
    /// are sent run together. Returns the bytes accepted (stops when full).
    pub fn send(&mut self, text: &str) -> usize {
        let mut n = 0;
        for &b in text.as_bytes() {
            let next = (self.tail + 1) % QUEUE;
            if next == self.head {
                break;
            }
            self.queue[self.tail] = b;
            self.tail = next;
            n += 1;
        }
        n
    }

    /// Something queued or being sent.
    pub fn busy(&self) -> bool {
        self.head != self.tail || self.current.is_some() || self.left > 0
    }

    /// Stop at once (key up) and drop the queue.
    pub fn abort(&mut self) {
        self.head = self.tail;
        self.current = None;
        self.key = false;
        self.left = 0;
        self.hang_left = 0; // stop means stop: release at once
    }

    fn pop_byte(&mut self) -> Option<u8> {
        (self.head != self.tail).then(|| {
            let b = self.queue[self.head];
            self.head = (self.head + 1) % QUEUE;
            b
        })
    }

    fn next_item(&mut self) -> Option<Item> {
        loop {
            let b = self.pop_byte()?;
            match b {
                b' ' | b'\n' | b'\r' | b'\t' => return Some(Item::WordGap),
                b'<' => {
                    // Prosign: read to '>'.
                    let mut name = [0u8; 8];
                    let mut n = 0;
                    while let Some(c) = self.pop_byte() {
                        if c == b'>' {
                            break;
                        }
                        if n < name.len() {
                            name[n] = c;
                            n += 1;
                        }
                    }
                    if let Some(code) = core::str::from_utf8(&name[..n]).ok().and_then(prosign) {
                        return Some(Item::Code(code));
                    }
                }
                _ => {
                    if let Some(code) = code_of(b as char) {
                        return Some(Item::Code(code));
                    }
                }
            }
        }
    }

    /// Advance one tick; returns whether the key is down during it.
    pub fn tick(&mut self) -> bool {
        let key = self.step();
        if key {
            self.hang_left = self.hang_ticks;
        } else {
            self.hang_left = self.hang_left.saturating_sub(1);
        }
        key
    }

    fn step(&mut self) -> bool {
        while self.left == 0 {
            match self.current {
                None => match self.next_item() {
                    None => {
                        self.key = false;
                        return false;
                    }
                    Some(Item::WordGap) => {
                        // A word gap after a character: the character gap
                        // already ran, so add the rest.
                        self.current = None;
                        self.key = false;
                        self.left = self.word_gap.saturating_sub(self.char_gap).max(1);
                    }
                    Some(item) => {
                        self.current = Some(item);
                        self.elem = 0;
                    }
                },
                Some(Item::Code(code)) => {
                    if self.key {
                        // A mark ended: gap after it.
                        self.key = false;
                        self.elem += 1;
                        if self.elem >= code.len {
                            self.current = None;
                            self.left = self.char_gap;
                        } else {
                            self.left = self.elem_gap;
                        }
                    } else {
                        self.key = true;
                        self.left = if code.dah(self.elem) {
                            self.dah
                        } else {
                            self.dit
                        };
                    }
                }
                Some(Item::WordGap) => self.current = None,
            }
        }
        self.left -= 1;
        self.key
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Run the keyer to the end; the marks and gaps it made, in ticks.
    fn runs(k: &mut Keyer) -> Vec<(bool, u32)> {
        let mut v: Vec<(bool, u32)> = Vec::new();
        while k.busy() {
            let s = k.tick();
            match v.last_mut() {
                Some((st, n)) if *st == s => *n += 1,
                _ => v.push((s, 1)),
            }
        }
        v
    }

    #[test]
    fn paris_timing() {
        let mut k = Keyer::new(1000);
        k.set_speed(20.0, 20.0, 50);
        k.send("PARIS ");
        let total: u32 = runs(&mut k).iter().map(|r| r.1).sum();
        // PARIS plus the word gap is 50 dits = 3 s at 20 WPM (60 ms a dit).
        assert_eq!(total, 3000);
    }

    #[test]
    fn elements_and_gaps() {
        let mut k = Keyer::new(1000);
        k.set_speed(20.0, 20.0, 50);
        k.send("A");
        let r = runs(&mut k);
        assert_eq!(r, vec![(true, 60), (false, 60), (true, 180), (false, 180)]);
    }

    #[test]
    fn prosign_and_unknown_characters() {
        let mut k = Keyer::new(1000);
        k.set_speed(20.0, 20.0, 50);
        k.send("#<SK>");
        let marks: Vec<u32> = runs(&mut k).iter().filter(|r| r.0).map(|r| r.1).collect();
        assert_eq!(marks, vec![60, 60, 60, 180, 60, 180]); // ...-.-
    }

    #[test]
    fn ptt_holds_through_a_message_then_drops_after_the_hang_time() {
        let mut k = Keyer::new(1000);
        k.set_speed(20.0, 20.0, 50);
        k.set_hang_ms(300);
        assert!(!k.ptt());
        k.send("E E");
        let (mut ptt_dropped_during, mut last_key_tick, mut t) = (false, 0u32, 0u32);
        while k.busy() {
            let key = k.tick();
            t += 1;
            if key {
                last_key_tick = t;
            }
            if !k.ptt() {
                ptt_dropped_during = true;
            }
        }
        assert!(!ptt_dropped_during, "PTT must hold across the word gap");
        // After the text, PTT stays for the hang time and then releases.
        let mut after = 0;
        while k.ptt() {
            k.tick();
            after += 1;
            assert!(after < 2000);
        }
        let since_key = t + after - last_key_tick;
        assert!(
            (299..=301).contains(&since_key),
            "{since_key} ms after the last mark"
        );
    }

    #[test]
    fn abort_releases_ptt_at_once() {
        let mut k = Keyer::new(1000);
        k.send("CQ CQ");
        k.tick();
        assert!(k.ptt());
        k.abort();
        assert!(!k.ptt() && !k.busy());
    }

    #[test]
    fn extra_gaps_stretch_only_the_gaps() {
        let mut k = Keyer::new(1000);
        assert!(!k.set_extra_gaps(43, 0));
        assert!(!k.set_extra_gaps(0, 99));
        assert!(k.set_extra_gaps(2, 4));
        k.set_speed(20.0, 20.0, 50);
        k.send("EE E");
        let r = runs(&mut k);
        // Marks unchanged; character gap 3 + 2 dits; word gap 7 + 2 + 4.
        assert_eq!(
            r,
            vec![
                (true, 60),
                (false, 300),
                (true, 60),
                (false, 780),
                (true, 60),
                (false, 300)
            ]
        );
        // Plain spacing again.
        assert!(k.set_extra_gaps(0, 0));
        k.set_speed(20.0, 20.0, 50);
        k.send("PARIS ");
        assert_eq!(runs(&mut k).iter().map(|x| x.1).sum::<u32>(), 3000);
    }

    #[test]
    fn farnsworth_stretches_gaps_only() {
        let mut k = Keyer::new(1000);
        k.set_speed(10.0, 20.0, 50);
        k.send("PARIS ");
        let r = runs(&mut k);
        assert_eq!(r[0], (true, 60)); // characters still at 20 WPM
        let total: u32 = r.iter().map(|x| x.1).sum();
        assert!(
            (total as i32 - 6000).abs() < 30,
            "{total} ms, want 6 s at 10 WPM"
        );
    }
}
