//! The 100 Hz subcarrier, 10 ms at a time, with its phase.
//!
//! One 100 Hz cycle (`rate / 100` samples) is multiplied with a 100 Hz
//! cosine and sine. One cycle alone hears anything from 0 to 200 Hz, voice
//! and noise too; but the subcarrier keeps its phase from second to second
//! (WWV and the radio's sample clock both come from good oscillators), so
//! [`crate::rx`] can add up whole bursts in phase and the rest averages out.

use libm::{cosf, sinf};

/// One completed 10 ms block: the subcarrier's two parts.
#[derive(Clone, Copy, Debug)]
pub struct Block {
    pub re: f32,
    pub im: f32,
}

/// Turns a stream of audio samples into one [`Block`] every `rate / 100`
/// samples.
pub struct Tone {
    step: (f32, f32),
    osc: (f32, f32),
    sum: (f32, f32),
    block: usize,
    i: usize,
}

impl Tone {
    /// `None` unless `rate` is 4000..=48000 and a multiple of 100 (so a
    /// block is a whole 100 Hz cycle). The ShackBox audio feed rates
    /// (8000, 12000, 16000, 24000, 48000) all qualify.
    pub fn new(rate: u32) -> Option<Self> {
        if !(4000..=48000).contains(&rate) || !rate.is_multiple_of(100) {
            return None;
        }
        let w = 2.0 * core::f32::consts::PI * 100.0 / rate as f32;
        Some(Tone {
            step: (cosf(w), sinf(w)),
            osc: (1.0, 0.0),
            sum: (0.0, 0.0),
            block: (rate / 100) as usize,
            i: 0,
        })
    }

    /// Samples per block (10 ms).
    pub fn block_len(&self) -> usize {
        self.block
    }

    /// Feed audio; `out` is called once per completed 10 ms block.
    pub fn push(&mut self, x: &[i16], mut out: impl FnMut(Block)) {
        for &s in x {
            let v = s as f32 / 32768.0;
            let (c, n) = self.osc;
            self.sum.0 += v * c;
            self.sum.1 -= v * n;
            self.osc = (
                c * self.step.0 - n * self.step.1,
                c * self.step.1 + n * self.step.0,
            );
            self.i += 1;
            if self.i >= self.block {
                let k = 2.0 / self.block as f32;
                out(Block {
                    re: self.sum.0 * k,
                    im: self.sum.1 * k,
                });
                self.i = 0;
                self.sum = (0.0, 0.0);
                self.osc = (1.0, 0.0); // a whole cycle: back at the start
            }
        }
    }
}
