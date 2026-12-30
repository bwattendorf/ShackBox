//! CW: Morse to text, from the tone in the audio.
//!
//! Receive only.
#![cfg_attr(target_os = "none", no_std)]

use core::mem::MaybeUninit;
use cw::matched::MatchedDecoder;
use kit::card;
use kit::{App, Clock, Ctl, Gfx, Term, Text, RATE};

/// Dial frequencies, hertz: where the slower CW is.
const BANDS: [u32; 9] = [
    3_550_000, 7_030_000, 10_116_000, 14_050_000, 18_080_000, 21_050_000, 24_900_000,
    28_050_000, 50_090_000,
];
const PITCH_MIN: i32 = 300;
const PITCH_MAX: i32 = 900;
const PITCH_STEP: i32 = 50;
const FILE: &str = "SBXCW.TXT";

pub struct Cw {
    term: Term,
    band: usize,
    pitch: i32,
    log: bool,
    rx: Option<MatchedDecoder>,
}

impl Cw {
    /// The lines on the screen, oldest first.
    pub fn lines(&self) -> impl Iterator<Item = &str> {
        self.term.lines()
    }

    fn restart(&mut self) {
        self.rx = Some(MatchedDecoder::new(RATE, self.pitch as f32));
    }

    fn step_band(&mut self, c: &mut Ctl, by: usize) {
        self.band = (self.band + by) % BANDS.len();
        if let Some(&f) = BANDS.get(self.band) {
            c.set(c"band", self.band as i32);
            c.tune(f);
            self.restart();
        }
    }

    fn step_pitch(&mut self, c: &mut Ctl, by: i32) {
        self.pitch = (self.pitch + by).clamp(PITCH_MIN, PITCH_MAX);
        c.set(c"pitch", self.pitch);
        self.restart();
    }
}

impl App for Cw {
    const NAME: &'static str = "CW";
    const HELP: &'static [&'static str] = &[
        "MORSE TO TEXT.",
        "1 SET THE RADIO TO CW.",
        "2 TOUCH TONE- OR TONE+ UNTIL IT IS",
        "  THE RADIO'S CW PITCH (600 AS IT",
        "  COMES FROM ICOM).",
        "3 TUNE THE SIGNAL TO THAT PITCH.",
        "A NARROW FILTER HELPS. * IS A SIGN",
        "IT COULD NOT READ.",
        "LOG ADDS EACH LINE TO SBXCW.TXT.",
        "THE APP NEVER SENDS.",
    ];
    const BUTTONS: usize = 6;
    const STACK: u32 = 32768;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        slot.write(Cw {
            term: Term::new(),
            band: 0,
            pitch: 600,
            log: true,
            rx: None,
        })
    }

    fn start(&mut self, c: &mut Ctl) {
        self.log = c.setting(c"log") != 0;
        self.band = c.setting(c"band").clamp(0, BANDS.len() as i32 - 1) as usize;
        if let Some(b) = BANDS.iter().position(|&f| f == c.freq) {
            self.band = b;
        }
        self.pitch = c.setting(c"pitch").clamp(PITCH_MIN, PITCH_MAX);
        self.restart();
    }

    fn stop(&mut self, _: &mut Ctl) {}

    fn audio(&mut self, c: &mut Ctl, _: u32, x: &[i16]) {
        let Some(rx) = self.rx.as_mut() else { return };
        let (term, log, k, hz) = (&mut self.term, self.log, c.clock, c.freq);
        let mut wrote = None;
        rx.push(x, &mut |s| {
            for ch in s.bytes() {
                if let Some(l) = term.put(ch) {
                    if log {
                        wrote = Some(card::log(FILE, &k, hz, l.as_str()));
                    }
                }
            }
        });
        if let Some(r) = wrote {
            c.card(r);
        }
    }

    fn second(&mut self, _: &mut Ctl, _: u32, _: &Clock) {}

    fn press(&mut self, c: &mut Ctl, b: usize) {
        match b {
            0 => self.step_band(c, BANDS.len() - 1),
            1 => self.step_band(c, 1),
            2 => self.step_pitch(c, -PITCH_STEP),
            3 => self.step_pitch(c, PITCH_STEP),
            4 => {
                self.log = !self.log;
                c.set(c"log", self.log as i32);
            }
            _ => self.term.clear(),
        }
    }

    fn button(&self, i: usize, w: &mut Text<12>) -> bool {
        match i {
            0 => w.put("BAND-"),
            1 => w.put("BAND+"),
            2 => w.put("TONE-"),
            3 => w.put("TONE+"),
            4 => w.put("LOG"),
            _ => w.put("CLEAR"),
        };
        i == 4 && self.log
    }

    fn status(&self, _: &Ctl, line: &mut Text<41>) {
        line.put("TONE ").num(self.pitch).put(" HZ");
        if let Some(rx) = self.rx.as_ref() {
            if rx.levels().2 {
                line.put("  SIGNAL  ").num(rx.wpm() as i32).put(" WPM");
            }
        }
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        self.term.draw(g, all);
    }
}

kit::app!(Cw, 16384);
