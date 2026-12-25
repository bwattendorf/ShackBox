//! The 100 Hz subcarrier envelope: the power at 100 Hz in each 10 ms block,
//! so the receiver can tell the subcarrier burst on from off.
//!
//! A Goertzel over exactly one 100 Hz cycle (`rate / 100` samples) gives one
//! power value every 10 ms — enough resolution to measure the 170/470/770 ms
//! burst lengths and the 30 ms hole. The window is only one cycle, so its
//! frequency resolution is coarse (a ~100 Hz main lobe); a reference bin a
//! few tens of hertz away would catch most of the 100 Hz tone's own energy
//! and be useless. The receiver instead tracks the *absolute* 100 Hz power,
//! whose contrast between a burst and a gap is enormous (a thousandfold on a
//! clean signal), with an adaptive follower that copes with the audio level.

use libm::cosf;

/// One Goertzel bin, reset each block.
struct Goertzel {
    coeff: f32,
    s1: f32,
    s2: f32,
}

impl Goertzel {
    fn new(freq: f32, rate: f32) -> Self {
        Goertzel {
            coeff: 2.0 * cosf(2.0 * core::f32::consts::PI * freq / rate),
            s1: 0.0,
            s2: 0.0,
        }
    }
    #[inline]
    fn feed(&mut self, x: f32) {
        let s0 = x + self.coeff * self.s1 - self.s2;
        self.s2 = self.s1;
        self.s1 = s0;
    }
    /// Power in this bin, then reset for the next block.
    fn power_reset(&mut self) -> f32 {
        let p = self.s1 * self.s1 + self.s2 * self.s2 - self.coeff * self.s1 * self.s2;
        self.s1 = 0.0;
        self.s2 = 0.0;
        p.max(0.0)
    }
}

/// One completed 10 ms block.
#[derive(Clone, Copy, Debug)]
pub struct Block {
    /// Power at 100 Hz (the subcarrier).
    pub p100: f32,
}

/// Turns a stream of audio samples into one [`Block`] every `rate / 100`
/// samples.
pub struct Tone {
    g100: Goertzel,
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
        let r = rate as f32;
        Some(Tone {
            g100: Goertzel::new(100.0, r),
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
            // Scale to roughly ±1 so the power stays in a comfortable f32
            // range; the receiver uses contrast, not the absolute level.
            let v = s as f32 / 32768.0;
            self.g100.feed(v);
            self.i += 1;
            if self.i >= self.block {
                self.i = 0;
                out(Block {
                    p100: self.g100.power_reset(),
                });
            }
        }
    }
}
