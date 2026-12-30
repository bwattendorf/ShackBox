//! Weather fax: the charts stations send by radio, shown as they come and
//! saved to the card.
//!
//! A chart is 1810 dots wide (IOC 576). The screen is 480, so four lines are
//! averaged into one row to keep the shape, and that picture is what the
//! card gets. The crate `wefax` takes the sound. Receive only.
#![cfg_attr(target_os = "none", no_std)]

use core::mem::MaybeUninit;
use kit::card::{self, CardError};
use kit::gfx::{Rect, BLACK, DARK, W};
use kit::{App, Clock, Ctl, Gfx, Text};
use wefax::{Decoder, Event};

/// Dial frequencies, hundreds of Hz, USB: each 1.9 kHz under its station.
const BANDS: [u32; 12] = [
    42_331, 63_386, 91_081, 127_481, 43_160, 85_020, 127_880, 86_801, 38_531, 78_781, 138_806,
    77_931,
];
/// The picture's width, and the most rows kept of one chart.
pub const WIDE: usize = 480;
pub const TALL: usize = 600;
/// Rows on the screen: a chart wraps from the bottom back to the top.
const SHOWN: usize = 152;
const TOP: u32 = 42;

pub struct Fax {
    rx: Decoder,
    band: usize,
    /// Chart lines averaged into one row, and how many are in `sum` now.
    each: u16,
    have: u16,
    sum: [u16; WIDE],
    rows: usize,
    drawn: usize,
    /// The chart has ended and is to be saved.
    save: bool,
    saved: u32,
    picture: [[u8; WIDE]; TALL],
}

impl Fax {
    /// Rows of the chart so far.
    pub fn rows(&self) -> usize {
        self.rows
    }

    pub fn row(&self, y: usize) -> Option<&[u8; WIDE]> {
        self.picture.get(..self.rows)?.get(y)
    }

    /// The number of the last file written, 0 before any.
    pub fn saved(&self) -> u32 {
        self.saved
    }

    fn wipe(&mut self) {
        self.rows = 0;
        self.drawn = 0;
        self.have = 0;
        self.sum = [0; WIDE];
        self.save = false;
    }

    fn step_band(&mut self, c: &mut Ctl, by: usize) {
        self.band = (self.band + by) % BANDS.len();
        if let Some(&f) = BANDS.get(self.band) {
            c.set(c"band", self.band as i32);
            c.tune(f * 100);
            self.rx.reset();
        }
    }

    /// The picture as an 8-bit BMP under the next free name.
    fn write(&mut self, c: &mut Ctl) {
        self.save = false;
        if self.rows == 0 {
            return;
        }
        let (picture, rows) = (&self.picture, self.rows);
        for n in self.saved + 1..=999 {
            let mut name = Text::<16>::new();
            name.put("SBXFX").zeros(n, 3).put(".BMP");
            let made = card::create(name.as_str(), |w| {
                let pixels = (WIDE * rows) as u32;
                let start = 14 + 40 + 1024u32;
                let mut h = [0u8; 54];
                let fields: [(usize, u32); 8] = [
                    (2, start + pixels),
                    (10, start),
                    (14, 40),
                    (18, WIDE as u32),
                    // negative: the first row is the top one
                    (22, (rows as u32).wrapping_neg()),
                    (26, 1 | 8 << 16),
                    (34, pixels),
                    (46, 256),
                ];
                h[0] = b'B';
                h[1] = b'M';
                for (at, v) in fields {
                    if let Some(o) = h.get_mut(at..at + 4) {
                        o.copy_from_slice(&v.to_le_bytes());
                    }
                }
                w(&h);
                let mut pal = [0u8; 256];
                for part in 0..4 {
                    for (i, o) in pal.chunks_exact_mut(4).enumerate() {
                        let g = (part * 64 + i) as u8;
                        o.copy_from_slice(&[g, g, g, 0]);
                    }
                    w(&pal);
                }
                for row in picture.iter().take(rows) {
                    w(row);
                }
            });
            match made {
                Err(CardError::Exists) => continue,
                r => {
                    if r.is_ok() {
                        self.saved = n;
                    }
                    c.card(r);
                    return;
                }
            }
        }
    }
}

impl App for Fax {
    const NAME: &'static str = "WEFAX";
    const HELP: &'static [&'static str] = &[
        "WEATHER CHARTS SENT BY RADIO.",
        "1 SET THE RADIO TO USB.",
        "2 BAND - OR + PICKS A STATION: USA,",
        "  GERMANY AND JAPAN.",
        "3 WAIT FOR A CHART TO START. IT DRAWS",
        "  FOR ABOUT TEN MINUTES, AT 120 LINES",
        "  A MINUTE.",
        "AT ITS END IT IS SAVED TO THE CARD AS",
        "SBXFX001.BMP AND ON. SAVE KEEPS WHAT",
        "HAS COME SO FAR.",
        "THE APP NEVER SENDS.",
    ];
    const BUTTONS: usize = 4;
    const STACK: u32 = 32_768;

    fn init(slot: &mut MaybeUninit<Self>) -> &mut Self {
        let p = slot.as_mut_ptr();
        // SAFETY: the memory is all zeros (the trait's promise), which is
        // valid for every field but the decoder: that one is made where it
        // lies. Both it and the picture are too large for the stack.
        unsafe {
            Decoder::init_at(core::ptr::addr_of_mut!((*p).rx));
            slot.assume_init_mut()
        }
    }

    fn start(&mut self, c: &mut Ctl) {
        self.band = c.setting(c"band").clamp(0, BANDS.len() as i32 - 1) as usize;
        if let Some(b) = BANDS.iter().position(|&f| f * 100 == c.freq) {
            self.band = b;
        }
        self.saved = 0;
        self.each = 4;
        self.wipe();
        self.rx.reset();
    }

    fn stop(&mut self, _: &mut Ctl) {}

    fn audio(&mut self, c: &mut Ctl, _: u32, x: &[i16]) {
        let rx = &mut self.rx;
        rx.set_width(WIDE as u16);
        let (picture, sum) = (&mut self.picture, &mut self.sum);
        let (rows, have, each) = (&mut self.rows, &mut self.have, &mut self.each);
        let (drawn, save) = (&mut self.drawn, &mut self.save);
        rx.push(x, |e| match e {
            Event::Start { ioc } => {
                *each = if ioc == 288 { 2 } else { 4 };
                (*rows, *drawn, *have, *save) = (0, 0, 0, false);
                *sum = [0; WIDE];
            }
            Event::Line { grey, .. } => {
                for (s, &g) in sum.iter_mut().zip(grey) {
                    *s += g as u16;
                }
                *have += 1;
                if *have >= *each {
                    if let Some(row) = picture.get_mut(*rows) {
                        for (o, s) in row.iter_mut().zip(sum.iter()) {
                            *o = (*s / *have) as u8;
                        }
                        *rows += 1;
                    }
                    *have = 0;
                    *sum = [0; WIDE];
                }
            }
            Event::End | Event::Lost => *save = true,
        });
        if self.save {
            self.write(c);
        }
    }

    fn second(&mut self, _: &mut Ctl, _: u32, _: &Clock) {}

    fn press(&mut self, c: &mut Ctl, b: usize) {
        match b {
            0 => self.step_band(c, BANDS.len() - 1),
            1 => self.step_band(c, 1),
            2 => self.write(c),
            _ => self.wipe(),
        }
    }

    fn button(&self, i: usize, w: &mut Text<12>) -> bool {
        w.put(match i {
            0 => "BAND-",
            1 => "BAND+",
            2 => "SAVE",
            _ => "CLEAR",
        });
        false
    }

    fn status(&self, _: &Ctl, line: &mut Text<41>) {
        if self.rx.in_picture() {
            line.put("DRAWING, ROW ").num(self.rows as i32);
        } else if self.rx.busy() {
            line.put("A CHART IS STARTING");
        } else if self.saved > 0 {
            line.put("SAVED SBXFX")
                .zeros(self.saved, 3)
                .put(".BMP. WAITING.");
        } else {
            line.put("WAITING FOR A CHART. IN USB?");
        }
    }

    fn draw(&mut self, g: &mut Gfx, all: bool) {
        if all || self.rows < self.drawn || (self.rows == 0 && self.drawn == 0) {
            if !all && self.drawn == 0 && self.rows == 0 {
                return;
            }
            g.fill(Rect::new(0, TOP, W, SHOWN as u32), BLACK);
            self.drawn = self.rows.saturating_sub(SHOWN);
        }
        // Not more than a few rows a time: each is many boxes.
        for _ in 0..8 {
            if self.drawn >= self.rows {
                break;
            }
            let y = TOP + (self.drawn % SHOWN) as u32;
            if let Some(row) = self.picture.get(self.drawn) {
                let mut from = 0;
                while from < WIDE {
                    let level = row.get(from).copied().unwrap_or(0) >> 5;
                    let mut to = from + 1;
                    while row.get(to).is_some_and(|&v| v >> 5 == level) {
                        to += 1;
                    }
                    let v = level as u32 * 36;
                    let ink = 0xFF00_0000 | v << 16 | v << 8 | v;
                    g.fill(Rect::new(from as u32, y, (to - from) as u32, 1), ink);
                    from = to;
                }
            }
            self.drawn += 1;
            // A line ahead of the drawing shows where it is.
            let next = TOP + (self.drawn % SHOWN) as u32;
            g.fill(Rect::new(0, next, W, 1), DARK);
        }
    }
}

kit::app!(Fax, 16384);
