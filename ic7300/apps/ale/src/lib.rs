//! 2G ALE receive: the stations heard on an amateur ALE channel. The crate
//! `ale` does the work; receive only, it never answers a call.
#![cfg_attr(target_os = "none", no_std)]

use ale::rx::Receiver;
use ale::word::WordType;
use core::mem::MaybeUninit;
use kit::card;
use kit::gfx::{Rect, BLACK, DARK, GREY, TEAL, W, WHITE};
use kit::{App, Clock, Ctl, Gfx, Text, RATE};

/// Amateur ALE channels, dial kHz, USB.
const BANDS: [u32; 9] = [
    1_843, 3_596, 7_102, 10_145, 14_109, 18_106, 21_096, 24_926, 28_146,
];
const FILE: &str = "SBXALE.TXT";
const KEEP: usize = 8;

pub struct Ale {
    rx: Option<Receiver>,
    /// The next sample wanted.
    at: u32,
    band: usize,
    log: bool,
    /// Address sections already written down.
    sections: u32,
    /// Newest first.
    list: [Text<41>; KEEP],
    count: u32,
    drawn: u32,
}

impl Ale {
    /// The stations on the screen, newest first.
    pub fn heard(&self) -> impl Iterator<Item = &str> {
        self.list
            .iter()
            .map(|t| t.as_str())
            .filter(|s| !s.is_empty())
    }

    fn take(&mut self, c: &mut Ctl) {
        let Some(rx) = self.rx.as_ref() else { return };
        if rx.sections() == self.sections {
            return;
        }
        self.sections = rx.sections();
        let Some(h) = rx.heard().iter().max_by_key(|h| h.last_seconds) else {
            return;
        };
        let k = c.clock;
        let mut call = Text::<16>::new();
        for &b in h.call() {
            call.byte(b);
        }
        let what = if h.sounding {
            "SOUNDING"
        } else if h.kind == WordType::To {
            "CALLED"
        } else {
            "CALLING"
        };
        let mut t = Text::<41>::new();
        t.two(k.hour as u32).byte(b':').two(k.min as u32).byte(b' ');
        t.put(call.as_str()).pad(22).put(what).pad(31);
        t.byte(b'Q').num(h.quality as i32);
        // The same station again in the same minute takes its row.
        let same = self
            .list
            .first()
            .is_some_and(|o| o.as_str().get(..31) == t.as_str().get(..31));
        if !same {
            self.list.rotate_right(1);
            self.count = self.count.wrapping_add(1);
        }
        if let Some(o) = self.list.first_mut() {
            *o = t;
        }
        if same {
            self.count = self.count.wrapping_add(1); // its Q may differ
        }
        if self.log && !same {
            let mut l = Text::<96>::new();
            l.zeros(k.year as u32, 4).byte(b'-').two(k.month as u32);
            l.byte(b'-').two(k.day as u32).byte(b' ');
            l.two(k.hour as u32).byte(b':').two(k.min as u32).byte(b' ');
            l.freq(c.freq).put(" ALE ").put(call.as_str());
            l.byte(b' ').put(what).put("\r\n");
            c.card(card::append(FILE, l.as_bytes()));
        }
    }

    fn restart(&mut self) {
        if let Some(rx) = self.rx.as_mut() {
            rx.reset();
        }
        self.sections = 0;
    }

    fn step_band(&mut self, c: &mut Ctl, by: usize) {
        self.band = (self.band + by) % BANDS.len();
        if let Some(&khz) = BANDS.get(self.band) {
            c.set(c"band", self.band as i32);
            c.tune(khz * 1000);
            self.restart();
        }
    }
}

impl App for Ale {
    const NAME: &'static str = "ALE";
    const HELP: &'static [&'static str] = &[
        "2G ALE: STATIONS THAT CALL OR SOUND",
        "BY THEMSELVES. THIS APP LISTS THEM.",
        "1 SET THE RADIO TO USB, WIDEST FILTER.",
        "2 TOUCH BAND - OR + FOR AN ALE CHANNEL.",
        "3 WAIT. SOUNDINGS CAN BE AN HOUR APART.",
        "ROWS: TIME, CALL, WHAT IT WAS, AND Q,",
        "HOW WELL IT WAS HEARD (31 IS BEST).",
        "TIMES ARE THE RADIO'S OWN CLOCK.",
        "LOG ADDS EACH ONE TO SBXALE.TXT.",
        "THE APP NEVER ANSWERS OR SENDS.",
    ];
    const BUTTONS: usize = 4;
    const STACK: u32 = 16_384;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        slot.write(Ale {
            rx: None,
            at: 0,
            band: 4,
            log: true,
            sections: 0,
            list: [Text::new(); KEEP],
            count: 0,
            drawn: 0,
        })
    }

    fn start(&mut self, c: &mut Ctl) {
        self.rx = Receiver::new(RATE);
        self.sections = 0;
        self.log = c.setting(c"log") != 0;
        self.band = c.setting(c"band").clamp(0, BANDS.len() as i32 - 1) as usize;
        if let Some(b) = BANDS.iter().position(|&k| k * 1000 == c.freq) {
            self.band = b;
        }
    }

    fn stop(&mut self, _: &mut Ctl) {}

    fn audio(&mut self, c: &mut Ctl, at: u32, x: &[i16]) {
        if at != self.at {
            self.restart(); // sound was lost, or this is the first
        }
        self.at = at.wrapping_add(x.len() as u32);
        if let Some(rx) = self.rx.as_mut() {
            rx.push(x);
        }
        self.take(c);
    }

    fn second(&mut self, _: &mut Ctl, _: u32, _: &Clock) {}

    fn press(&mut self, c: &mut Ctl, b: usize) {
        match b {
            0 => self.step_band(c, BANDS.len() - 1),
            1 => self.step_band(c, 1),
            2 => {
                self.log = !self.log;
                c.set(c"log", self.log as i32);
            }
            _ => {
                self.list = [Text::new(); KEEP];
                self.count = self.count.wrapping_add(1);
                self.restart();
            }
        }
    }

    fn button(&self, i: usize, w: &mut Text<12>) -> bool {
        w.put(match i {
            0 => "BAND-",
            1 => "BAND+",
            2 => "LOG",
            _ => "CLEAR",
        });
        i == 2 && self.log
    }

    fn status(&self, _: &Ctl, line: &mut Text<41>) {
        let words = self.rx.as_ref().map_or(0, |r| r.words());
        if words == 0 {
            line.put("WAITING FOR AN ALE SIGNAL. IN USB?");
        } else {
            line.put("ALE WORDS READ: ").num(words as i32);
        }
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        if all {
            g.fill(Rect::new(0, 40, W, 18), DARK);
            let head = Rect::new(4, 41, W - 8, 16);
            g.label(head, "TIME  CALL            HEARD    HOW", 2, TEAL, DARK);
        }
        if !all && self.drawn == self.count {
            return;
        }
        self.drawn = self.count;
        for (i, row) in self.list.iter().enumerate() {
            let r = Rect::new(4, 62 + i as u32 * 17, W - 8, 16);
            let ink = if i == 0 { WHITE } else { GREY };
            g.label(r, row.as_str(), 2, ink, BLACK);
        }
    }
}

kit::app!(Ale, 16384);
