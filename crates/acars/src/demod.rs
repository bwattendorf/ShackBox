//! Audio to tone decisions, one per bit.
//!
//! Our own design. ACARS is MSK at 2400 bit/s with tones of 1200 and
//! 2400 Hz (centre 1800 Hz, shift 1200 Hz): over one bit the phase of the
//! signal turns by +90 degrees (2400 Hz) or -90 degrees (1200 Hz) against
//! the 1800 Hz centre. So:
//! 1. a DC blocker (the AM detector's output carries DC);
//! 2. mix down by 1800 Hz to a complex signal and low-pass it (a 25-tap
//!    windowed-sinc FIR, cut-off 1700 Hz) to drop the image;
//! 3. a one-bit differential detector: `d = Im(z[n] conj(z[n - 5]))`
//!    (5 samples = one bit at 12 kHz) is positive for 2400 Hz, negative
//!    for 1200 Hz. It does not care about the audio's level or polarity,
//!    and a tone offset of 50 Hz only turns it by 7.5 degrees;
//! 4. a clock loop: `d` crosses zero half-way between two best sampling
//!    points, so each crossing pulls the bit clock's phase towards 0.5,
//!    and each time the phase wraps, `d` is read (interpolated between the
//!    two samples) for one decision. The phase to start a block with comes
//!    from the sync search in [`crate::rx`].

use libm::{cosf, sinf};

/// The sample rate taken (the firmware converts its feed to this).
pub const RATE: u32 = 12_000;
/// Bits per second.
pub const BAUD: u32 = 2400;
/// The centre between the two tones, Hz.
pub const CENTRE_HZ: u32 = 1800;

const TAPS: usize = 25;
/// Samples per bit (12000 / 2400).
const SPB: usize = (RATE / BAUD) as usize;
/// The mixer's period: 1800 Hz at 12 kHz repeats every 20 samples.
const LO_LEN: usize = 20;
/// The clock loop's gain (the sync search sets the phase to start with).
const GAIN: f32 = 0.12;

pub struct Demod {
    lo: [(f32, f32); LO_LEN],
    lo_at: usize,
    h: [f32; TAPS],
    br: [f32; TAPS],
    bi: [f32; TAPS],
    at: usize,
    zr: [f32; SPB],
    zi: [f32; SPB],
    zat: usize,
    dc_x: f32,
    dc_y: f32,
    d_prev: f32,
    /// The bit clock's phase, in bits (0..1); a decision at each wrap.
    phase: f32,
    step: f32,
}

impl Default for Demod {
    fn default() -> Self {
        Self::new()
    }
}

impl Demod {
    pub fn new() -> Demod {
        let mut lo = [(0.0, 0.0); LO_LEN];
        for (n, v) in lo.iter_mut().enumerate() {
            let a = 2.0 * core::f32::consts::PI * CENTRE_HZ as f32 * n as f32 / RATE as f32;
            *v = (cosf(a), -sinf(a));
        }
        // Windowed sinc (Hamming), unity gain at DC.
        let mut h = [0.0f32; TAPS];
        let fc = 1700.0 / RATE as f32;
        let mut sum = 0.0;
        for (k, v) in h.iter_mut().enumerate() {
            let t = k as f32 - (TAPS - 1) as f32 / 2.0;
            let x = 2.0 * core::f32::consts::PI * fc * t;
            let sinc = if t == 0.0 { 1.0 } else { sinf(x) / x };
            let w = 0.54 - 0.46 * cosf(2.0 * core::f32::consts::PI * k as f32 / (TAPS - 1) as f32);
            *v = sinc * w;
            sum += *v;
        }
        for v in h.iter_mut() {
            *v /= sum;
        }
        Demod {
            lo,
            lo_at: 0,
            h,
            br: [0.0; TAPS],
            bi: [0.0; TAPS],
            at: 0,
            zr: [0.0; SPB],
            zi: [0.0; SPB],
            zat: 0,
            dc_x: 0.0,
            dc_y: 0.0,
            d_prev: 0.0,
            phase: 0.0,
            step: BAUD as f32 / RATE as f32,
        }
    }

    /// One sample in; at each bit, `Some(true)` for 2400 Hz, `Some(false)`
    /// for 1200 Hz.
    pub fn push(&mut self, x: i16) -> Option<bool> {
        let d = self.detect(x);
        self.clock(d)
    }

    /// The detector alone: one sample in, `d` out (positive: 2400 Hz).
    pub fn detect(&mut self, x: i16) -> f32 {
        // DC blocker.
        let x = x as f32;
        let y = x - self.dc_x + 0.995 * self.dc_y;
        self.dc_x = x;
        self.dc_y = y;
        // Mix down and low-pass.
        let (c, s) = self.lo[self.lo_at];
        self.lo_at = (self.lo_at + 1) % LO_LEN;
        self.br[self.at] = y * c;
        self.bi[self.at] = y * s;
        self.at = (self.at + 1) % TAPS;
        let (mut zr, mut zi) = (0.0f32, 0.0f32);
        let mut j = self.at;
        for &hk in self.h.iter() {
            zr += hk * self.br[j];
            zi += hk * self.bi[j];
            j = if j + 1 == TAPS { 0 } else { j + 1 };
        }
        // One-bit differential detector.
        let (pr, pi) = (self.zr[self.zat], self.zi[self.zat]);
        self.zr[self.zat] = zr;
        self.zi[self.zat] = zi;
        self.zat = (self.zat + 1) % SPB;
        zi * pr - zr * pi
    }

    /// The bit clock: the detector's output for each sample in; a decision
    /// at each bit.
    pub fn clock(&mut self, d: f32) -> Option<bool> {
        let dp = self.d_prev;
        self.d_prev = d;
        // A zero crossing should fall at phase 0.5.
        let p = self.phase;
        let mut err = 0.0;
        if (dp < 0.0) != (d < 0.0) && dp != d {
            let f = dp / (dp - d);
            let mut e = p + f * self.step - 0.5;
            if e >= 0.5 {
                e -= 1.0;
            } else if e < -0.5 {
                e += 1.0;
            }
            err = e;
        }
        let mut out = None;
        let mut np = p + self.step;
        if np >= 1.0 {
            let f = ((1.0 - p) / self.step).clamp(0.0, 1.0);
            out = Some(dp + f * (d - dp) > 0.0);
            np -= 1.0;
        }
        // No wrapping here: a correction never adds or drops a decision.
        self.phase = np - GAIN * err;
        out
    }

    /// Put the next decision `samples` samples ahead (on that sample's
    /// detector output), as found by a sync search.
    pub fn align(&mut self, samples: u32) {
        self.phase = 1.0 + 1e-3 - samples as f32 * self.step;
    }
}
#[cfg(test)]
mod tests {
    use super::*;

    fn tone(f: f32, n: usize) -> impl Iterator<Item = i16> {
        (0..n).map(move |k| {
            (8000.0 * sinf(2.0 * core::f32::consts::PI * f * k as f32 / RATE as f32)) as i16
        })
    }

    #[test]
    fn steady_tones_give_steady_decisions_at_the_bit_rate() {
        for (f, want) in [
            (2400.0, true),
            (1200.0, false),
            (2450.0, true),
            (1150.0, false),
        ] {
            let mut d = Demod::new();
            let v: Vec<bool> = tone(f, 12_000).filter_map(|x| d.push(x)).collect();
            assert!(
                (2390..=2410).contains(&v.len()),
                "{f}: {} decisions",
                v.len()
            );
            assert!(v[100..].iter().all(|&b| b == want), "{f} Hz");
        }
    }

    #[test]
    fn silence_does_not_panic_or_stop_the_clock() {
        let mut d = Demod::new();
        let n = (0..12_000).filter_map(|_| d.push(0)).count();
        assert!((2390..=2410).contains(&n));
    }
}
