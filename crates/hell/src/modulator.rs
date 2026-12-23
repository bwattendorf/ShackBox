//! Feld Hell transmitter: text in, 24 kHz audio samples out (a tone keyed
//! on and off by the pixels, with soft edges so the keying does not click).
//!
//! The pixel stream is: for each character, seven columns (five of the glyph
//! then two blank); for each column, seven pixels from the bottom row up.
//! Open705's transmit path takes frequency, not audio, so this gives audio
//! for an SSB audio path that does not exist in the ShackBox firmware yet.

use crate::font::{glyph, pixel};
use crate::{Speed, CELL_COLS, ROWS};

/// Output sample rate.
pub const RATE: u32 = 24_000;
const QUEUE: usize = 128;
const AMPLITUDE: f32 = 8000.0;
/// One-pole smoothing of the keying envelope, about 1.5 ms.
const EDGE: f32 = 0.0277;
/// Blank pixels after the last character, so the envelope dies away.
const TAIL: u8 = 4;

pub struct Modulator {
    q: [u8; QUEUE],
    head: usize,
    len: usize,
    cur: Option<[u8; 7]>,
    col: usize,
    row: usize,
    tail: u8,
    /// Position in the current pixel, 0..1.
    frac: f32,
    on: bool,
    env: f32,
    phase: f32,
    w: f32,
    speed: Speed,
    running: bool,
    ending: bool,
}

impl Default for Modulator {
    fn default() -> Self {
        Self::new()
    }
}

impl Modulator {
    pub const fn new() -> Self {
        Modulator {
            q: [0; QUEUE],
            head: 0,
            len: 0,
            cur: None,
            col: 0,
            row: 0,
            tail: 0,
            frac: 0.0,
            on: false,
            env: 0.0,
            phase: 0.0,
            w: 0.2563, // 980 Hz
            speed: Speed::Feld,
            running: false,
            ending: false,
        }
    }

    /// Tone frequency, Hz (clamped to 300..3000).
    pub fn set_tone(&mut self, hz: f32) {
        let hz = hz.clamp(300.0, 3000.0);
        self.w = 2.0 * core::f32::consts::PI * hz / RATE as f32;
    }

    /// Feld or Slow Hell. False, nothing changed, while sending.
    pub fn set_speed(&mut self, speed: Speed) -> bool {
        if self.running {
            return false;
        }
        self.speed = speed;
        true
    }

    /// The speed set.
    pub fn speed(&self) -> Speed {
        self.speed
    }

    /// Queue text; returns the bytes taken. Characters the font lacks are
    /// dropped, and lower case is sent as upper.
    pub fn send(&mut self, text: &[u8]) -> usize {
        let mut taken = 0;
        for &c in text {
            if glyph(c).is_none() {
                taken += 1;
                continue;
            }
            if self.len == QUEUE {
                break;
            }
            self.q[(self.head + self.len) % QUEUE] = c.to_ascii_uppercase();
            self.len += 1;
            taken += 1;
        }
        taken
    }

    pub fn queued(&self) -> usize {
        self.len + self.cur.is_some() as usize
    }

    /// Begin sending (and keep the line open until `stop`).
    pub fn start(&mut self) {
        self.running = true;
        self.ending = false;
        // The first sample begins the first pixel.
        self.frac = 1.0;
    }

    /// Finish what is queued, then end.
    pub fn stop(&mut self) {
        self.ending = true;
    }

    /// End now.
    pub fn abort(&mut self) {
        *self = Modulator {
            w: self.w,
            speed: self.speed,
            ..Modulator::new()
        };
    }

    pub fn busy(&self) -> bool {
        self.running
    }

    /// The next pixel: true for tone on. `None` once everything is sent and
    /// the tail is out, when it was asked to end.
    fn next_pixel(&mut self) -> Option<bool> {
        if self.cur.is_none() && self.len > 0 {
            self.cur = glyph(self.q[self.head]);
            self.head = (self.head + 1) % QUEUE;
            self.len -= 1;
            self.col = 0;
            self.row = 0;
            self.tail = TAIL;
        }
        match self.cur {
            Some(g) => {
                let v = pixel(&g, self.col, self.row);
                self.row += 1;
                if self.row == ROWS {
                    self.row = 0;
                    self.col += 1;
                    if self.col == CELL_COLS {
                        self.cur = None;
                    }
                }
                Some(v)
            }
            None if self.ending && self.tail == 0 => None,
            None => {
                self.tail = self.tail.saturating_sub(1);
                Some(false)
            }
        }
    }

    /// Advance one output sample of the pixel clock: whether the key is down,
    /// or `None` when not running or finished (the modulator then resets).
    pub(crate) fn step_key(&mut self) -> Option<bool> {
        if !self.running {
            return None;
        }
        self.frac += self.speed.pixel_rate() / RATE as f32;
        if self.frac >= 1.0 {
            self.frac -= 1.0;
            match self.next_pixel() {
                Some(v) => self.on = v,
                None => {
                    self.running = false;
                    *self = Modulator {
                        w: self.w,
                        speed: self.speed,
                        ..Modulator::new()
                    };
                    return None;
                }
            }
        }
        Some(self.on)
    }

    /// The next audio sample, or `None` when not running or finished.
    pub fn next_sample(&mut self) -> Option<i16> {
        let on = self.step_key()?;
        let target = if on { 1.0 } else { 0.0 };
        self.env += (target - self.env) * EDGE;
        self.phase += self.w;
        if self.phase > 2.0 * core::f32::consts::PI {
            self.phase -= 2.0 * core::f32::consts::PI;
        }
        Some((AMPLITUDE * self.env * libm::sinf(self.phase)) as i16)
    }
}
