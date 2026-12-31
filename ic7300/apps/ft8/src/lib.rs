//! FT8: receive, fifteen seconds at a time.
//!
//! A station sends from half a second into each quarter minute for 12.6
//! seconds. The only time this radio knows is that of its own clock, so the
//! operator can move ours by half seconds (CLK- and CLK+). The crate `ft8`
//! takes the sound; the decoding runs when most of the slot is in, while the
//! sound buffer holds what comes meanwhile. Receive only.
#![cfg_attr(target_os = "none", no_std)]

use core::mem::MaybeUninit;
use ft8::rx::{Receiver, FT8, MAX_SPOTS};
use kit::card;
use kit::gfx::{Rect, AMBER, BLACK, DARK, GREY, TEAL, W, WHITE};
use kit::{world, App, Clock, Ctl, Gfx, Text, RATE};

/// Dial frequencies, kHz, USB.
const BANDS: [u32; 10] = [
    1_840, 3_573, 7_074, 10_136, 14_074, 18_100, 21_074, 24_915, 28_074, 50_313,
];
const FILE: &str = "SBXFT8.TXT";
/// The clock's correction, tenths of a second.
const FAST_MAX: i32 = 50;
const FAST_STEP: i32 = 5;
/// Messages kept and shown.
const KEEP: usize = 9;
const ROW_H: u32 = 16;
/// A start missed by this much still leaves a whole transmission.
const LATE: u32 = RATE / 2;
const SLOT: u32 = 15 * RATE;
/// Frames (40 ms) after which the slot is decoded: 14 seconds in.
const DONE: usize = 347;
/// Search-and-subtract rounds.
const PASSES: usize = 2;
/// Locators kept for the map.
const PLACES: usize = 96;
const MAP: Rect = Rect::new(0, 46, W, 152);

/// What the middle of the screen shows.
const ALL: u8 = 0;
const CQ: u8 = 1;
const PLACE_MAP: u8 = 2;

/// The locator a message ends with (`CQ K1ABC FN42`), if it does.
fn locator(text: &str) -> Option<(i32, i32)> {
    let b = text.as_bytes();
    let n = b.len().checked_sub(5)?;
    let (&space, g) = b.get(n..)?.split_first()?;
    // RR73 looks like one and is a goodbye.
    (space == b' ' && g != b"RR73").then(|| world::grid4(g))?
}

pub struct Ft8 {
    rx: Receiver,
    /// The slot being taken: is there one, and its first sample.
    taking: bool,
    /// The next slot's first sample is known.
    known: bool,
    start: u32,
    /// The slot's time, hhmmss, by the radio's clock.
    hhmmss: u32,
    next: u32,
    /// The clock is fast by this, tenths of a second.
    fast: i32,
    log: bool,
    view: u8,
    /// Where the stations heard are, newest first, and how many of them the
    /// last slot brought.
    places: [(i16, i16); PLACES],
    held: usize,
    fresh: usize,
    band: usize,
    /// The last slot: how many, and how late they were (tenths of a second,
    /// the middle one).
    slots: u32,
    found: usize,
    late: i32,
    /// Newest first.
    list: [Text<41>; KEEP],
    count: u32,
    drawn: u32,
    bar: u32,
    lines: Text<3600>,
}

impl Ft8 {
    /// The messages on the screen, newest first.
    pub fn messages(&self) -> impl Iterator<Item = &str> {
        self.list
            .iter()
            .map(|t| t.as_str())
            .filter(|s| !s.is_empty())
    }

    /// How late the last slot's signals were, tenths of a second.
    pub fn late(&self) -> i32 {
        self.late
    }

    /// A slot starts here, by the radio's clock put right.
    fn learn(&mut self, at: u32, t: &Clock) {
        if self.taking {
            return;
        }
        let into = t.sec as u32 % 15;
        let fast = (self.fast * (RATE as i32 / 10)) as u32;
        let start = at.wrapping_sub(into * RATE).wrapping_add(fast);
        // The slot under way if it has only just begun, or the next one.
        let next = self.next.wrapping_sub(start) as i32 > LATE as i32;
        self.start = if next {
            start.wrapping_add(SLOT)
        } else {
            start
        };
        let s = (t.hour as u32 * 3600 + t.min as u32 * 60 + t.sec as u32 - into + next as u32 * 15)
            % 86_400;
        self.hhmmss = s / 3600 * 10_000 + s / 60 % 60 * 100 + s % 60;
        self.known = true;
    }

    fn finish(&mut self, c: &mut Ctl) {
        self.taking = false;
        self.known = false;
        let mut spots = [None; MAX_SPOTS];
        self.rx.finish_passes(&mut spots, PASSES);
        self.slots = self.slots.wrapping_add(1);
        self.lines.clear();
        self.fresh = 0;
        let mut late = [0i32; MAX_SPOTS];
        let mut n = 0;
        let k = c.clock;
        for d in spots.iter().flatten() {
            let dt = (d.dt_s * 10.0) as i32;
            // Kept in order as they come, for the middle one.
            let mut i = n;
            while i > 0 && late.get(i - 1).is_some_and(|&v| v > dt) {
                if let Some(v) = late.get(i - 1).copied() {
                    if let Some(o) = late.get_mut(i) {
                        *o = v;
                    }
                }
                i -= 1;
            }
            if let Some(o) = late.get_mut(i) {
                *o = dt;
            }
            n += 1;
            let text = d.text.as_str();
            let l = &mut self.lines;
            l.zeros(k.year as u32, 4).byte(b'-').two(k.month as u32);
            l.byte(b'-').two(k.day as u32).byte(b' ');
            l.zeros(self.hhmmss, 6).byte(b' ').freq(c.freq).byte(b' ');
            l.right(d.snr_db as i32, 3).byte(b' ').tenths(dt);
            l.byte(b' ').right(d.freq_hz as i32, 4).put(" FT8 ");
            l.put(text).put("\r\n");
            if let Some(p) = locator(text) {
                self.place(p);
            }
            if self.view == CQ && !text.starts_with("CQ ") {
                continue;
            }
            let mut t = Text::<41>::new();
            t.zeros(self.hhmmss, 6).right(d.snr_db as i32, 4);
            t.byte(b' ').right(d.freq_hz as i32, 4).byte(b' ').put(text);
            self.list.rotate_right(1);
            if let Some(o) = self.list.first_mut() {
                *o = t;
            }
            self.count = self.count.wrapping_add(1);
        }
        self.found = n;
        self.late = late.get(n / 2).copied().unwrap_or(0);
        if self.log && n > 0 {
            c.card(card::append(FILE, self.lines.as_bytes()));
        }
    }

    /// A station is here: to the front of the list, once.
    fn place(&mut self, (lat, lon): (i32, i32)) {
        let p = (lat as i16, lon as i16);
        let held = self.held.min(PLACES);
        let at = self.places.iter().take(held).position(|&q| q == p);
        // Where the gap to close is: its old place, the end, or the last.
        let end = match at {
            Some(i) => i,
            None => {
                self.held = (held + 1).min(PLACES);
                held.min(PLACES - 1)
            }
        };
        if at.is_none_or(|i| i >= self.fresh) {
            self.fresh += 1;
        }
        if let Some(part) = self.places.get_mut(..=end) {
            part.rotate_right(1);
        }
        if let Some(o) = self.places.first_mut() {
            *o = p;
        }
    }

    /// The places on the map, this slot's in yellow.
    pub fn places(&self) -> usize {
        self.held
    }

    fn drop_slot(&mut self) {
        self.taking = false;
        self.known = false;
    }

    fn step_band(&mut self, c: &mut Ctl, by: usize) {
        self.band = (self.band + by) % BANDS.len();
        if let Some(&khz) = BANDS.get(self.band) {
            c.set(c"band", self.band as i32);
            c.tune(khz * 1000);
            // What came in so far was another band.
            self.drop_slot();
        }
    }

    fn silence(&mut self, mut n: u32) {
        while n > 0 {
            let k = n.min(240);
            self.rx.push([0i16; 240].get(..k as usize).unwrap_or(&[]));
            n -= k;
        }
    }
}

impl App for Ft8 {
    const NAME: &'static str = "FT8";
    const HELP: &'static [&'static str] = &[
        "RECEIVES FT8.",
        "1 SET THE RADIO TO USB, WIDEST FILTER.",
        "2 TOUCH BAND - OR + FOR AN FT8 CHANNEL.",
        "3 WAIT: IT DECODES EVERY 15 SECONDS.",
        "THE CLOCK MUST BE RIGHT TO 1 SECOND.",
        "IF THE TIME SHOWN IS FAR FROM 0, TOUCH",
        "CLK- OR CLK+ UNTIL IT IS SMALL.",
        "CQ: CALLS FOR ANYONE, THEN A MAP.",
        "ROWS: TIME, DB, HZ, MESSAGE.",
        "EVERY MESSAGE IS LOGGED TO SBXFT8.TXT.",
        "THE APP NEVER SENDS.",
    ];
    const BUTTONS: usize = 6;
    const STACK: u32 = 57_344;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        // SAFETY: the memory is all zeros (the trait's promise); zeros are a
        // valid ft8 Receiver (its module's doc), and valid numbers, `false`,
        // and empty Texts.
        unsafe { slot.assume_init_mut() }
    }

    fn start(&mut self, c: &mut Ctl) {
        self.rx.start_as(&FT8);
        self.drop_slot();
        self.slots = 0;
        self.view = ALL;
        self.held = 0;
        self.fresh = 0;
        self.fast = c.setting(c"fast").clamp(-FAST_MAX, FAST_MAX);
        self.band = c.setting(c"band").clamp(0, BANDS.len() as i32 - 1) as usize;
        if let Some(b) = BANDS.iter().position(|&k| k * 1000 == c.freq) {
            self.band = b;
        }
        self.log = c.setting(c"log") != 0;
    }

    fn stop(&mut self, _: &mut Ctl) {
        self.drop_slot();
    }

    fn audio(&mut self, c: &mut Ctl, at: u32, x: &[i16]) {
        let end = at.wrapping_add(x.len() as u32);
        let expected = self.next;
        self.next = end;
        if !self.taking {
            let into = end.wrapping_sub(self.start) as i32;
            if !self.known || into <= 0 {
                return;
            }
            if into as u32 > LATE + x.len() as u32 {
                self.known = false; // missed: the next second finds the next
                return;
            }
            self.taking = true;
            self.rx.start();
            // The slot's first samples, silent if they were lost.
            let have = (into as usize).min(x.len());
            self.silence(into as u32 - have as u32);
            self.rx.push(x.get(x.len() - have..).unwrap_or(&[]));
            return;
        }
        let lost = at.wrapping_sub(expected);
        if lost > 0 {
            if lost > SLOT {
                self.drop_slot();
                return;
            }
            self.silence(lost);
        }
        self.rx.push(x);
        if self.rx.frames() >= DONE {
            self.finish(c);
        }
    }

    fn second(&mut self, _: &mut Ctl, at: u32, t: &Clock) {
        self.learn(at, t);
    }

    fn press(&mut self, c: &mut Ctl, b: usize) {
        match b {
            0 => self.step_band(c, BANDS.len() - 1),
            1 => self.step_band(c, 1),
            2 | 3 => {
                let by = if b == 2 { -FAST_STEP } else { FAST_STEP };
                self.fast = (self.fast + by).clamp(-FAST_MAX, FAST_MAX);
                c.set(c"fast", self.fast);
                self.drop_slot();
            }
            4 => {
                self.view = (self.view + 1) % 3;
                self.count = self.count.wrapping_add(1);
            }
            _ => {
                self.list = [Text::new(); KEEP];
                self.held = 0;
                self.fresh = 0;
                self.count = self.count.wrapping_add(1);
            }
        }
    }

    fn button(&self, i: usize, w: &mut Text<12>) -> bool {
        w.put(match i {
            0 => "BAND-",
            1 => "BAND+",
            2 => "CLK-",
            3 => "CLK+",
            4 if self.view == PLACE_MAP => "MAP",
            4 => "CQ",
            _ => "CLEAR",
        });
        i == 4 && self.view != ALL
    }

    fn status(&self, _: &Ctl, line: &mut Text<41>) {
        line.put("CLOCK ")
            .put(if self.fast < 0 { "-" } else { "+" });
        line.tenths(self.fast.abs()).put("  ");
        if self.slots == 0 {
            line.put(if self.taking {
                "TAKING A SLOT"
            } else {
                "WAITING"
            });
        } else if self.found == 0 {
            line.put("NOTHING LAST TIME");
        } else {
            line.put("GOT ").num(self.found as i32).put(", TIME ");
            line.put(if self.late < 0 { "-" } else { "+" });
            line.tenths(self.late.abs());
        }
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        const TOP: u32 = 38;
        // How far into the slot.
        let into = if self.taking {
            (self.rx.frames() as u32 * W / DONE as u32).min(W)
        } else {
            0
        };
        if all || into != self.bar {
            self.bar = into;
            g.fill(Rect::new(0, TOP, into, 6), TEAL);
            g.fill(Rect::new(into, TOP, W - into, 6), DARK);
        }
        if !all && self.count == self.drawn {
            return;
        }
        self.drawn = self.count;
        if self.view == PLACE_MAP {
            world::draw(
                g,
                MAP,
                |_, _, land| {
                    if land {
                        0xFF3C_6C50
                    } else {
                        0xFF10_2850
                    }
                },
            );
            // Oldest first, so that the new ones are on top.
            let held = self.held.min(PLACES);
            for (i, &(lat, lon)) in self.places.iter().take(held).enumerate().rev() {
                let ink = if i < self.fresh { AMBER } else { WHITE };
                world::dot(g, MAP, lat as i32, lon as i32, 5, ink);
            }
        } else {
            // Under the last row, where only the map draws.
            g.fill(Rect::new(0, 190, W, 8), BLACK);
            for (i, t) in self.list.iter().enumerate() {
                let y = TOP + 8 + ROW_H * i as u32;
                // Calls for anyone stand out.
                let cq = t.as_str().as_bytes().windows(4).any(|w| w == b" CQ ");
                let ink = if cq { WHITE } else { GREY };
                g.label(Rect::new(0, y, W, ROW_H), t.as_str(), 2, ink, BLACK);
            }
        }
    }
}

kit::app!(Ft8, 65536);
