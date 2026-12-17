//! Discriminator samples to POCSAG bits (integers only).
//!
//! 1. A moving average one bit long (the matched filter for square FSK
//!    bits seen through the discriminator).
//! 2. A decision level half-way between the averages (over about two
//!    bits) of the samples above it and of those below it. It follows the
//!    transmitter's frequency error, is not dragged by long runs of equal
//!    bits (POCSAG is not scrambled: during a run only one average moves),
//!    and does not depend on the bit clock. (Averages of the bits as
//!    decided were tried first: with a large frequency error they could
//!    settle with the clock half a bit out. Peak followers were worse in
//!    noise.)
//! 3. Bit clock: a phase counter in 1/65536 of a bit. A level change
//!    pulls it a quarter of the way towards the bit edge; a bit is read
//!    half-way between edges.

/// Longest smoothing average (samples a bit at most).
const SMOOTH: usize = 100;

/// The demodulator.
pub struct Demod {
    step: u32,
    ph: u32,
    ring: [i32; SMOOTH],
    n_smooth: usize,
    pos: usize,
    sum: i32,
    hi: i32,
    lo: i32,
    last: bool,
    decay: i32,
}

impl Demod {
    /// `rate` samples a second, `baud` bits a second: at least 8 samples a
    /// bit and at most 100. `None` if refused.
    pub fn new(rate: u32, baud: u32) -> Option<Self> {
        if baud == 0 || rate < 8 * baud || rate > 100 * baud {
            return None;
        }
        let step = ((baud as u64) << 16) / rate as u64;
        let n_smooth = ((rate / baud) as usize).clamp(1, SMOOTH);
        Some(Demod {
            step: step as u32,
            ph: 0,
            ring: [0; SMOOTH],
            n_smooth,
            pos: 0,
            sum: 0,
            hi: 0,
            lo: 0,
            last: false,
            decay: (2 * rate / baud).max(1) as i32,
        })
    }

    pub fn reset(&mut self) {
        self.ph = 0;
        self.ring = [0; SMOOTH];
        self.pos = 0;
        self.sum = 0;
        self.hi = 0;
        self.lo = 0;
        self.last = false;
    }

    /// The bit clock's phase, 1/65536 of a bit (0 = the edge).
    pub fn phase(&self) -> u32 {
        self.ph
    }

    /// The decision level (input units).
    pub fn centre(&self) -> i32 {
        (self.hi + self.lo) / 2
    }

    /// One sample in; a bit (1 = above the decision level) when one is due.
    pub fn push(&mut self, x: i16) -> Option<u8> {
        let x = x as i32;
        let old = self.ring.get(self.pos).copied().unwrap_or(0);
        if let Some(r) = self.ring.get_mut(self.pos) {
            *r = x;
        }
        self.pos = (self.pos + 1) % self.n_smooth;
        self.sum += x - old;
        let y = self.sum / self.n_smooth as i32;
        // Averages of the samples above and below the level: they depend
        // on the waveform, not on where the bit clock samples it.
        if y > self.centre() {
            self.hi += (y - self.hi) / self.decay;
        } else {
            self.lo += (y - self.lo) / self.decay;
        }
        let level = y > self.centre();
        if level != self.last {
            self.last = level;
            // Pull the phase towards the edge (0).
            if self.ph < 0x8000 {
                self.ph -= self.ph / 4;
            } else {
                self.ph += (0x1_0000 - self.ph) / 4;
            }
        }
        let before = self.ph;
        self.ph = (self.ph + self.step) & 0xFFFF;
        let mid = before < 0x8000 && (before + self.step) >= 0x8000;
        if !mid {
            return None;
        }
        Some(level as u8)
    }
}
