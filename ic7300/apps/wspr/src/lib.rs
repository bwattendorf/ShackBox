//! WSPR: receive, a two-minute slot at a time.
//!
//! A WSPR station sends from one second into an even minute for 111 seconds
//! a call sign, a grid and a power. The only minute this radio knows is that
//! of its own clock, so the operator can move ours by half seconds (CLOCK -
//! and +); the WWV app says by how much. The crate `wspr` takes the sound and
//! decodes when the slot is in.
#![cfg_attr(target_os = "none", no_std)]

use core::mem::MaybeUninit;
use kit::card;
use kit::gfx::{Rect, BLACK, DARK, GREY, TEAL, W, WHITE};
use kit::{App, Clock, Ctl, Gfx, Text, RATE};
use wspr::rx::{Receiver, Spot, FRAMES, MAX_SPOTS};

/// Dial frequencies, hundreds of Hz, USB.
const BANDS: [u32; 9] = [
    18_366, 35_686, 70_386, 101_387, 140_956, 181_046, 210_946, 249_246, 281_246,
];
const FILE: &str = "SBXWSPR.TXT";
/// The clock's correction, tenths of a second.
const FAST_MAX: i32 = 50;
const FAST_STEP: i32 = 5;
/// Messages kept and shown.
const KEEP: usize = 8;
const ROW_H: u32 = 16;
/// A start missed by this much still leaves a whole transmission.
const LATE: u32 = RATE / 2;
/// The last sample a transmission needs is in by then: decode.
const END: u32 = 116 * RATE;
const SLOT: u32 = 120 * RATE;

pub struct Wspr {
    rx: Receiver,
    /// The minute being taken: is there one, and its first sample.
    taking: bool,
    /// The next minute's first sample is known.
    known: bool,
    start: u32,
    /// The minute's hour and minute, by the radio's clock.
    hhmm: u32,
    next: u32,
    /// The clock is fast by this, tenths of a second.
    fast: i32,
    log: bool,
    band: usize,
    /// The last minute: how many, how late they were (tenths of a second,
    /// the middle one), and how long the work took.
    minutes: u32,
    found: usize,
    late: i32,
    done_at: u32,
    timing: bool,
    took: u32,
    /// Samples of the slot taken.
    got: u32,
    /// Newest first.
    list: [Text<41>; KEEP],
    count: u32,
    drawn: u32,
    bar: u32,
    lines: Text<1600>,
}

impl Wspr {
    /// The messages on the screen, newest first.
    pub fn messages(&self) -> impl Iterator<Item = &str> {
        self.list
            .iter()
            .map(|t| t.as_str())
            .filter(|s| !s.is_empty())
    }

    /// How late the last minute's signals were, tenths of a second.
    pub fn late(&self) -> i32 {
        self.late
    }

    /// A minute starts here, by the radio's clock put right.
    fn learn(&mut self, at: u32, t: &Clock) {
        let back = ((t.min as u32 % 2) * 60 + t.sec as u32) * RATE;
        let fast = (self.fast * (RATE as i32 / 10)) as u32;
        let start = at.wrapping_sub(back).wrapping_add(fast);
        if self.taking {
            return;
        }
        // The minute under way if it has only just begun, or the next one.
        let gone = self.next.wrapping_sub(start) as i32;
        let next = gone > LATE as i32;
        self.start = if next {
            start.wrapping_add(SLOT)
        } else {
            start
        };
        let m = t.hour as u32 * 60 + (t.min as u32 & !1) + 2 * next as u32;
        self.hhmm = m / 60 % 24 * 100 + m % 60;
        self.known = true;
    }

    fn finish(&mut self, c: &mut Ctl) {
        self.taking = false;
        self.known = false;
        self.done_at = self.next;
        self.timing = true;
        let mut spots: [Option<Spot>; MAX_SPOTS] = [None; MAX_SPOTS];
        self.rx.finish(&mut spots);
        self.minutes = self.minutes.wrapping_add(1);
        self.lines.clear();
        let mut late = [0i32; MAX_SPOTS];
        let mut n = 0;
        let k = c.clock;
        for d in spots.iter().flatten() {
            let dt = (d.dt_s * 10.0) as i32;
            if let Some(o) = late.get_mut(n) {
                *o = dt;
            }
            n += 1;
            let m = &d.message;
            let mut t = Text::<41>::new();
            t.zeros(self.hhmm, 4).byte(b' ').right(d.snr_db as i32, 3);
            t.byte(b' ').right(d.freq_hz as i32, 4).put("  ");
            t.put(m.call())
                .byte(b' ')
                .put(m.grid())
                .byte(b' ')
                .num(m.dbm as i32);
            self.list.rotate_right(1);
            if let Some(o) = self.list.first_mut() {
                *o = t;
            }
            self.count = self.count.wrapping_add(1);
            let l = &mut self.lines;
            l.zeros(k.year as u32, 4).byte(b'-').two(k.month as u32);
            l.byte(b'-').two(k.day as u32).byte(b' ');
            l.zeros(self.hhmm, 4).byte(b' ').freq(c.freq).byte(b' ');
            l.right(d.snr_db as i32, 3).byte(b' ').tenths(dt);
            l.byte(b' ').right(d.freq_hz as i32, 4).put(" WSPR ");
            l.put(m.call())
                .byte(b' ')
                .put(m.grid())
                .byte(b' ')
                .num(m.dbm as i32);
            l.put("\r\n");
        }
        self.found = n;
        if let Some(got) = late.get_mut(..n) {
            got.sort_unstable();
            self.late = got.get(n / 2).copied().unwrap_or(0);
        }
        if self.log && n > 0 {
            c.card(card::append(FILE, self.lines.as_bytes()));
        }
    }

    fn step_band(&mut self, c: &mut Ctl, by: usize) {
        self.band = (self.band + by) % BANDS.len();
        if let Some(&f) = BANDS.get(self.band) {
            c.set(c"band", self.band as i32);
            c.tune(f * 100);
            // What came in so far was another band.
            self.taking = false;
            self.known = false;
        }
    }

    fn step_clock(&mut self, c: &mut Ctl, by: i32) {
        self.fast = (self.fast + by).clamp(-FAST_MAX, FAST_MAX);
        c.set(c"fast", self.fast);
        self.taking = false;
        self.known = false;
    }
}

impl App for Wspr {
    const NAME: &'static str = "WSPR";
    const HELP: &'static [&'static str] = &[
        "RECEIVES WSPR: WHO IS HEARD, AND HOW",
        "WELL, FROM VERY SMALL SIGNALS.",
        "1 SET THE RADIO TO USB, WIDEST FILTER.",
        "2 TOUCH BAND - OR + FOR A CHANNEL.",
        "3 WAIT: IT DECODES EVERY TWO MINUTES.",
        "THE CLOCK MUST BE RIGHT TO 2 SECONDS:",
        "SEE THE WWV APP, AND CLK - AND +.",
        "ROWS: TIME, DB, HZ, CALL, GRID, DBM.",
        "LOG ADDS THEM TO SBXWSPR.TXT.",
        "THE APP NEVER SENDS.",
    ];
    const BUTTONS: usize = 6;
    const STACK: u32 = 32_768;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        // SAFETY: the memory is all zeros (the trait's promise); zeros are a
        // valid wspr Receiver (numbers, arrays of them, and `ready: false`:
        // `start` makes its filter), and valid numbers, `false`, and empty Texts.
        unsafe { slot.assume_init_mut() }
    }

    fn start(&mut self, c: &mut Ctl) {
        self.taking = false;
        self.known = false;
        self.timing = false;
        self.minutes = 0;
        self.fast = c.setting(c"fast").clamp(-FAST_MAX, FAST_MAX);
        self.log = c.setting(c"log") != 0;
        self.band = c.setting(c"band").clamp(0, BANDS.len() as i32 - 1) as usize;
        if let Some(b) = BANDS.iter().position(|&f| f * 100 == c.freq) {
            self.band = b;
        }
    }

    fn stop(&mut self, _: &mut Ctl) {
        self.taking = false;
        self.known = false;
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
            self.got = 0;
            // The minute's first samples, silent if they were lost.
            let have = (into as usize).min(x.len());
            self.silence(into as u32 - have as u32);
            self.take(x.get(x.len() - have..).unwrap_or(&[]));
            return;
        }
        let lost = at.wrapping_sub(expected);
        if lost > 0 {
            if lost > SLOT {
                self.taking = false;
                self.known = false;
                return;
            }
            self.silence(lost);
        }
        self.take(x);
        if self.got >= END {
            self.finish(c);
        }
    }

    fn second(&mut self, _: &mut Ctl, at: u32, t: &Clock) {
        if self.timing {
            self.timing = false;
            // The first new second after the work: right to a second.
            self.took = at.wrapping_sub(self.done_at) / RATE;
        }
        self.learn(at, t);
    }

    fn press(&mut self, c: &mut Ctl, b: usize) {
        match b {
            0 => self.step_band(c, BANDS.len() - 1),
            1 => self.step_band(c, 1),
            2 => self.step_clock(c, -FAST_STEP),
            3 => self.step_clock(c, FAST_STEP),
            4 => {
                self.log = !self.log;
                c.set(c"log", self.log as i32);
            }
            _ => {
                self.list = [Text::new(); KEEP];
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
            4 => "LOG",
            _ => "CLEAR",
        });
        i == 4 && self.log
    }

    fn status(&self, _: &Ctl, line: &mut Text<41>) {
        line.put("CLOCK ")
            .put(if self.fast < 0 { "-" } else { "+" });
        line.tenths(self.fast.abs()).put(" S  ");
        if self.minutes == 0 {
            line.put(if self.taking {
                "TAKING A SLOT"
            } else {
                "WAITING: EVEN MINUTE"
            });
        } else if self.found == 0 {
            line.put("NOTHING LAST SLOT");
        } else {
            line.put("GOT ").num(self.found as i32).put(", TIME ");
            line.put(if self.late < 0 { "-" } else { "+" });
            line.tenths(self.late.abs()).put(" S");
        }
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        const TOP: u32 = 38;
        // How far into the minute.
        let into = if self.taking {
            (self.rx.frames() as u32 * W / FRAMES as u32).min(W)
        } else {
            0
        };
        if all || into != self.bar {
            self.bar = into;
            g.fill(Rect::new(0, TOP, into, 6), TEAL);
            g.fill(Rect::new(into, TOP, W - into, 6), DARK);
        }
        if all {
            let r = Rect::new(0, TOP + 8, W, ROW_H);
            g.label(r, "TIME  DB   HZ  CALL GRID DBM", 2, GREY, BLACK);
        }
        if all || self.count != self.drawn {
            self.drawn = self.count;
            for (i, t) in self.list.iter().enumerate() {
                let y = TOP + 8 + ROW_H * (i as u32 + 1);
                g.label(Rect::new(0, y, W, ROW_H), t.as_str(), 2, WHITE, BLACK);
            }
        }
    }
}

impl Wspr {
    fn take(&mut self, x: &[i16]) {
        self.got = self.got.saturating_add(x.len() as u32);
        self.rx.push(x);
    }

    fn silence(&mut self, mut n: u32) {
        while n > 0 {
            let k = n.min(240);
            self.take([0i16; 240].get(..k as usize).unwrap_or(&[]));
            n -= k;
        }
    }

    /// Whole seconds the last decoding took, by the sound that came in
    /// meanwhile.
    pub fn took(&self) -> u32 {
        self.took
    }
}

// Half of JT9's sound buffer (2.7 s): the whole must fit. A decoding longer
// than that loses the start of the next slot.
kit::app!(Wspr, 32768);
