//! NCDXF/IARU beacons: which station is on each of the five bands now, and
//! a key that follows one station up the bands.
//!
//! The cycle is 180 seconds and begins with the UTC hour. Every time zone is
//! a whole number of quarter hours from UTC, so the radio's local clock
//! gives the same place in the cycle and no zone has to be asked for. The
//! clock must be right to a second or two.
#![cfg_attr(target_os = "none", no_std)]

use core::mem::MaybeUninit;
use kit::gfx::{Rect, BLACK, GREEN, W, WHITE};
use kit::{App, Clock, Ctl, Gfx, Text};
use ncdxf::{beacon_on, secs_into_slot, slot_at, BANDS, BEACONS, N_BANDS, SLOT_SECS};

pub struct Ncdxf {
    /// Seconds of the day, once the clock was read.
    now: Option<u32>,
    follow: bool,
    /// The band being followed.
    step: usize,
    /// The slot last tuned in.
    slot: usize,
    freq: u32,
    shown: [(Text<41>, bool); N_BANDS + 1],
}

impl Ncdxf {
    fn tune(&mut self, c: &mut Ctl, i: usize) {
        if let Some(b) = BANDS.get(i) {
            self.step = i;
            self.freq = b.khz() * 1000;
            c.tune(self.freq);
        }
    }
}

impl App for Ncdxf {
    const NAME: &'static str = "BEACONS";
    const HELP: &'static [&'static str] = &[
        "THE NCDXF/IARU BEACONS: 18 STATIONS",
        "TAKE TURNS OF 10 S ON 5 BANDS.",
        "1 SET THE RADIO TO CW.",
        "2 TOUCH A BAND AND LISTEN.",
        "FOLLOW TUNES UP THE BANDS WITH ONE",
        "STATION: 10 S ON EACH, THEN THE NEXT.",
        "EACH SENDS ITS CALL, THEN 4 DASHES,",
        "100, 10, 1 AND 0.1 WATT.",
        "THE RADIO'S CLOCK MUST BE RIGHT TO",
        "A SECOND OR TWO. ANY TIME ZONE.",
        "THE APP NEVER SENDS.",
    ];
    const BUTTONS: usize = 6;
    const STACK: u32 = 8192;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        slot.write(Ncdxf {
            now: None,
            follow: false,
            step: 0,
            slot: 0,
            freq: 0,
            shown: [(Text::new(), false); N_BANDS + 1],
        })
    }

    fn start(&mut self, c: &mut Ctl) {
        self.now = None;
        self.follow = false;
        self.freq = c.freq;
    }

    fn stop(&mut self, _: &mut Ctl) {
        self.follow = false;
    }

    fn audio(&mut self, _: &mut Ctl, _: u32, _: &[i16]) {}

    fn second(&mut self, c: &mut Ctl, _: u32, t: &Clock) {
        let now = t.of_day();
        self.now = Some(now);
        self.freq = c.freq;
        if self.follow && slot_at(now) != self.slot {
            self.slot = slot_at(now);
            self.tune(c, (self.step + 1) % N_BANDS);
        }
    }

    fn press(&mut self, c: &mut Ctl, b: usize) {
        if b < N_BANDS {
            self.follow = false;
            self.tune(c, b);
        } else {
            self.follow = !self.follow;
            if self.follow {
                self.slot = self.now.map_or(0, slot_at);
                self.tune(c, 0);
            }
        }
    }

    fn button(&self, i: usize, w: &mut Text<12>) -> bool {
        match BANDS.get(i) {
            Some(b) => {
                w.put(b.name());
                self.freq == b.khz() * 1000
            }
            None => {
                w.put("FOLLOW");
                self.follow
            }
        }
    }

    fn status(&self, _: &Ctl, line: &mut Text<41>) {
        match self.now {
            Some(now) => {
                line.put("NEXT STATIONS IN ");
                line.num((SLOT_SECS - secs_into_slot(now)) as i32).put(" S");
            }
            None => {
                line.put("READING THE CLOCK");
            }
        }
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        for (i, (band, old)) in BANDS.iter().zip(self.shown.iter_mut()).enumerate() {
            let mut t = Text::<41>::new();
            t.put(band.name()).pad(4).freq(band.khz() * 1000).pad(15);
            if let Some(now) = self.now {
                if let Some(s) = BEACONS.get(beacon_on(now, *band)) {
                    t.put(s.call).pad(22);
                    // The country too where it fits, else the place alone.
                    let place = if s.qth.len() <= 17 {
                        s.qth
                    } else {
                        s.qth.split(',').next().unwrap_or("")
                    };
                    for &c in place.as_bytes().iter().take(17) {
                        t.byte(c.to_ascii_uppercase());
                    }
                }
            }
            let tuned = self.freq == band.khz() * 1000;
            if !all && (t, tuned) == *old {
                continue;
            }
            *old = (t, tuned);
            let r = Rect::new(4, 46 + i as u32 * 30, W - 8, 24);
            let ink = if tuned { GREEN } else { WHITE };
            g.label(r, t.as_str(), 2, ink, BLACK);
        }
        if all {
            let r = Rect::new(4, 40 + N_BANDS as u32 * 30, W - 8, 8);
            g.fill(r, BLACK);
        }
    }
}

kit::app!(Ncdxf, 4096);
