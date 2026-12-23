//! From a stream of pixel levels to columns: the pixel clock and the
//! grouping, shared by the receivers (tone envelope for Feld Hell,
//! discriminator for FM Hell).
//!
//! A clock at 122.5 pixels a second samples the level in the middle of each
//! pixel and is nudged toward every on/off edge, in phase and in rate. The
//! first edge after the signal opens sets the clock outright, and no pixel is
//! read before it. Pixels are grouped seven to a column; where a column
//! starts is not in the signal, so [`Slicer::slip_one`] moves it a pixel.

use crate::{PIXEL_RATE, ROWS};

/// Rate correction per unit of phase error at an edge, as a fraction of the
/// nominal rate.
const FREQ_GAIN: f32 = 0.005;

pub struct Slicer {
    inc: f32,
    nominal: f32,
    p: f32,
    was_on: bool,
    fresh: bool,
    count: usize,
    slip: usize,
    col: [u8; ROWS],
}

impl Slicer {
    /// For levels arriving at `sample_rate` Hz.
    pub fn new(sample_rate: u32) -> Self {
        Self::with_pixel_rate(sample_rate, PIXEL_RATE)
    }

    /// For a sender whose pixel rate is not 122.5 a second (some Hell
    /// modes run at twice that).
    pub fn with_pixel_rate(sample_rate: u32, pixel_rate: f32) -> Self {
        let nominal = pixel_rate / sample_rate as f32;
        Slicer {
            inc: nominal,
            nominal,
            p: 0.0,
            was_on: false,
            fresh: true,
            count: 0,
            slip: 0,
            col: [0; ROWS],
        }
    }

    /// Move the start of a column one pixel later.
    pub fn slip_one(&mut self) {
        self.slip = (self.slip + 1) % ROWS;
        self.count = self.slip;
        self.col = [0; ROWS];
    }

    /// One sample: `level` 0 (off) to 1 (on); `open` false when no signal.
    /// Finished columns (top pixel first, 0..255) go to `out`.
    pub fn push(&mut self, level: f32, open: bool, out: &mut dyn FnMut(&[u8; ROWS])) {
        let on = level > 0.5;
        if on != self.was_on {
            self.was_on = on;
            if open {
                let err = if self.p < 0.5 { self.p } else { self.p - 1.0 };
                // The first edge of a signal sets the clock outright.
                let gain = if self.fresh { 1.0 } else { 0.1 };
                self.fresh = false;
                self.p -= gain * err;
                // The sender's clock is never exactly ours: follow its
                // rate too, so a long blank does not drift a pixel.
                let fix = self.inc - FREQ_GAIN * self.nominal * err;
                self.inc = fix.clamp(0.98 * self.nominal, 1.02 * self.nominal);
                if self.p >= 1.0 {
                    self.p -= 1.0;
                } else if self.p < 0.0 {
                    self.p += 1.0;
                }
            }
        }
        let before = self.p;
        self.p += self.inc;
        if self.p >= 1.0 {
            self.p -= 1.0;
        } else if self.p < 0.0 {
            self.p += 1.0;
        }
        if before < 0.5 && self.p >= 0.5 {
            // No pixel is read until an edge has set the clock.
            if open && !self.fresh {
                // Row 0 is the bottom pixel and comes first.
                self.col[ROWS - 1 - self.count] = (level * 255.0 + 0.5) as u8;
                self.count += 1;
                if self.count == ROWS {
                    self.count = 0;
                    out(&self.col);
                    self.col = [0; ROWS];
                }
            } else if !open {
                self.fresh = true;
                self.count = self.slip;
                self.col = [0; ROWS];
            }
        }
    }
}
