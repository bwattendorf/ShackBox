//! Biquad sections and the common front end: a 4th-order Butterworth
//! low-pass at 300 Hz, then decimation to about 2 kHz. Sub-audible
//! signalling (CTCSS 67-254 Hz, DCS at 134.4 bit/s) lives below 300 Hz;
//! the low-pass keeps the voice out and stops it aliasing into the band.

use core::f32::consts::PI;

/// One second-order section (transposed direct form II).
#[derive(Clone, Copy, Debug)]
pub struct Biquad {
    b0: f32,
    b1: f32,
    b2: f32,
    a1: f32,
    a2: f32,
    z1: f32,
    z2: f32,
}

impl Biquad {
    fn from(b0: f32, b1: f32, b2: f32, a0: f32, a1: f32, a2: f32) -> Self {
        Self {
            b0: b0 / a0,
            b1: b1 / a0,
            b2: b2 / a0,
            a1: a1 / a0,
            a2: a2 / a0,
            z1: 0.0,
            z2: 0.0,
        }
    }

    /// Low-pass at `fc` Hz for sample rate `fs`, quality `q` (the
    /// bilinear-transform section of the RBJ audio EQ cookbook).
    pub fn lowpass(fs: f32, fc: f32, q: f32) -> Self {
        let w = 2.0 * PI * fc / fs;
        let (s, c) = (libm::sinf(w), libm::cosf(w));
        let al = s / (2.0 * q);
        Self::from(
            (1.0 - c) / 2.0,
            1.0 - c,
            (1.0 - c) / 2.0,
            1.0 + al,
            -2.0 * c,
            1.0 - al,
        )
    }

    /// High-pass at `fc` Hz, as [`Biquad::lowpass`].
    pub fn highpass(fs: f32, fc: f32, q: f32) -> Self {
        let w = 2.0 * PI * fc / fs;
        let (s, c) = (libm::sinf(w), libm::cosf(w));
        let al = s / (2.0 * q);
        Self::from(
            (1.0 + c) / 2.0,
            -(1.0 + c),
            (1.0 + c) / 2.0,
            1.0 + al,
            -2.0 * c,
            1.0 - al,
        )
    }

    /// One sample through.
    pub fn run(&mut self, x: f32) -> f32 {
        let y = self.b0 * x + self.z1;
        self.z1 = self.b1 * x - self.a1 * y + self.z2;
        self.z2 = self.b2 * x - self.a2 * y;
        y
    }
}

/// Quality factors of a 4th-order Butterworth as two sections.
pub const BUTTER4_Q: [f32; 2] = [0.541_196_1, 1.306_563];

/// Corner of the front end's low-pass.
pub const LOWPASS_HZ: f32 = 300.0;

/// Lowest and highest input rate accepted.
pub const RATE_MIN: u32 = 8000;
/// See [`RATE_MIN`].
pub const RATE_MAX: u32 = 96000;

/// Low-pass and decimate to about 2 kHz.
#[derive(Clone, Copy, Debug)]
pub struct Front {
    lp: [Biquad; 2],
    d: u32,
    k: u32,
    out_rate: f32,
}

impl Front {
    /// `rate` Hz in (8000 to 96000). `None` if out of range.
    pub fn new(rate: u32) -> Option<Self> {
        if !(RATE_MIN..=RATE_MAX).contains(&rate) {
            return None;
        }
        let fs = rate as f32;
        let d = (rate + 1000) / 2000;
        Some(Self {
            lp: [
                Biquad::lowpass(fs, LOWPASS_HZ, BUTTER4_Q[0]),
                Biquad::lowpass(fs, LOWPASS_HZ, BUTTER4_Q[1]),
            ],
            d,
            k: 0,
            out_rate: fs / d as f32,
        })
    }

    /// The decimated rate (1920 to 2133 Hz).
    pub fn out_rate(&self) -> f32 {
        self.out_rate
    }

    /// One input sample (Q15); a decimated sample every so often.
    pub fn push(&mut self, x: i16) -> Option<f32> {
        let v = f32::from(x) * (1.0 / 32768.0);
        let y0 = self.lp[0].run(v);
        let y = self.lp[1].run(y0);
        self.k += 1;
        if self.k >= self.d {
            self.k = 0;
            Some(y)
        } else {
            None
        }
    }
}
