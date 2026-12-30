//! CW skimmer: every CW signal in the receive passband decoded at once, and
//! the call signs listed. The crate `skimmer` does the work.
//!
//! The app can not read the radio's mode, so the operator says whether it is
//! CW or USB: that decides what frequency a spot is shown at.
#![cfg_attr(target_os = "none", no_std)]

use core::mem::MaybeUninit;
use kit::card;
use kit::gfx::{Rect, BLACK, DARK, GREY, TEAL, W, WHITE};
use kit::{App, Clock, Ctl, Gfx, Text};
use skimmer::{Skimmer, CHANNELS};

/// Where CW is found on each band, dial kHz.
const BANDS: [u32; 9] = [
    1_820, 3_530, 7_030, 10_116, 14_030, 18_080, 21_030, 24_900, 28_030,
];
/// The radio's usual CW pitch, Hz.
const PITCH: i32 = 600;
const FILE: &str = "SBXSKIM.TXT";
const KEEP: usize = 8;

pub struct Skim {
    sk: Skimmer,
    band: usize,
    usb: bool,
    log: bool,
    signals: u32,
    /// Newest first.
    list: [Text<41>; KEEP],
    count: u32,
    drawn: u32,
}

impl Skim {
    /// The spots on the screen, newest first.
    pub fn spots(&self) -> impl Iterator<Item = &str> {
        self.list
            .iter()
            .map(|t| t.as_str())
            .filter(|s| !s.is_empty())
    }

    fn take(&mut self, c: &mut Ctl) {
        while let Some(s) = self.sk.spot() {
            let audio = s.offset_hz as i32;
            let off = if self.usb { audio } else { audio - PITCH };
            let hz = c.freq.saturating_add_signed(off);
            let k = c.clock;
            let mut t = Text::<41>::new();
            t.two(k.hour as u32).byte(b':').two(k.min as u32).byte(b' ');
            t.right((hz / 1000) as i32, 5).byte(b'.');
            t.num((hz / 100 % 10) as i32).byte(b' ');
            t.put(s.call()).pad(27).right(s.wpm as i32, 2).put(" WPM ");
            t.right(s.snr_db as i32, 3).put("DB");
            self.list.rotate_right(1);
            if let Some(o) = self.list.first_mut() {
                *o = t;
            }
            self.count = self.count.wrapping_add(1);
            if self.log {
                let mut l = Text::<96>::new();
                l.zeros(k.year as u32, 4).byte(b'-').two(k.month as u32);
                l.byte(b'-').two(k.day as u32).byte(b' ');
                l.two(k.hour as u32).byte(b':').two(k.min as u32).byte(b' ');
                l.freq(hz).put(" CW ").put(s.call()).byte(b' ');
                l.num(s.wpm as i32).put(" WPM ").num(s.snr_db as i32);
                l.put(" DB\r\n");
                c.card(card::append(FILE, l.as_bytes()));
            }
        }
    }

    fn step_band(&mut self, c: &mut Ctl, by: usize) {
        self.band = (self.band + by) % BANDS.len();
        if let Some(&khz) = BANDS.get(self.band) {
            c.set(c"band", self.band as i32);
            c.tune(khz * 1000);
            self.sk.reset();
        }
    }
}

impl App for Skim {
    const NAME: &'static str = "SKIMMER";
    const HELP: &'static [&'static str] = &[
        "DECODES MANY CW SIGNALS AT ONCE AND",
        "LISTS THE CALL SIGNS.",
        "1 SET THE RADIO TO CW OR USB, AND A",
        "  WIDE FILTER. TOUCH CW/USB TO MATCH.",
        "2 TOUCH BAND - OR + FOR A CW SEGMENT.",
        "A CALL IS LISTED AFTER IT WAS HEARD",
        "TWICE. FREQUENCIES ARE IN KHZ; IN CW",
        "THEY TAKE THE PITCH TO BE 600 HZ.",
        "LOG ADDS EACH ONE TO SBXSKIM.TXT.",
        "THE APP NEVER SENDS.",
    ];
    const BUTTONS: usize = 5;
    const STACK: u32 = 32_768;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        // SAFETY: the memory is all zeros (the trait's promise), which is a
        // valid value of every field; `start` calls the skimmer's reset,
        // which writes all it uses before anything reads it.
        unsafe { slot.assume_init_mut() }
    }

    fn start(&mut self, c: &mut Ctl) {
        self.sk.reset();
        self.signals = 0;
        self.usb = c.setting(c"usb") != 0;
        self.log = c.setting(c"log") != 0;
        self.band = c.setting(c"band").clamp(0, BANDS.len() as i32 - 1) as usize;
        if let Some(b) = BANDS.iter().position(|&k| k * 1000 == c.freq) {
            self.band = b;
        }
    }

    fn stop(&mut self, _: &mut Ctl) {}

    fn audio(&mut self, c: &mut Ctl, _: u32, x: &[i16]) {
        self.sk.push(x);
        self.take(c);
    }

    fn second(&mut self, _: &mut Ctl, _: u32, _: &Clock) {
        self.signals = (0..CHANNELS)
            .filter(|&i| self.sk.channel(i).is_some())
            .count() as u32;
    }

    fn press(&mut self, c: &mut Ctl, b: usize) {
        match b {
            0 => self.step_band(c, BANDS.len() - 1),
            1 => self.step_band(c, 1),
            2 => {
                self.usb = !self.usb;
                c.set(c"usb", self.usb as i32);
            }
            3 => {
                self.log = !self.log;
                c.set(c"log", self.log as i32);
            }
            _ => {
                self.list = [Text::new(); KEEP];
                self.count = self.count.wrapping_add(1);
                self.sk.reset();
            }
        }
    }

    fn button(&self, i: usize, w: &mut Text<12>) -> bool {
        w.put(match i {
            0 => "BAND-",
            1 => "BAND+",
            2 if self.usb => "USB",
            2 => "CW",
            3 => "LOG",
            _ => "CLEAR",
        });
        i == 3 && self.log
    }

    fn status(&self, _: &Ctl, line: &mut Text<41>) {
        if self.signals == 0 {
            line.put("LISTENING FOR CW");
        } else {
            line.put("SIGNALS FOLLOWED: ").num(self.signals as i32);
        }
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        if all {
            g.fill(Rect::new(0, 40, W, 18), DARK);
            let head = Rect::new(4, 41, W - 8, 16);
            g.label(head, "TIME    KHZ   CALL       SPEED  SNR", 2, TEAL, DARK);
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

kit::app!(Skim, 32768);
