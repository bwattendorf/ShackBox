//! Audio EQ presets for the microphone (and the same curves for receive):
//! "K9EID", "Ragchew", "Flat" and a user curve, as cascades of fixed-point
//! biquads at the radio's audio rates (8, 12, 24, 48 kHz).
//!
//! The K9EID preset is named in memory of Bob Heil, K9EID: a cut below
//! about 300 Hz and a lift of the 1.5-3 kHz presence range.
//!
//! Every curve is our own, from the textbook second-order filter formulas
//! (bilinear transform of the analogue prototypes: Butterworth high and
//! low pass, peaking and low-shelf sections, as written up in R.
//! Bristow-Johnson's public "Audio EQ Cookbook"); nothing is copied from
//! any product.
//!
//! The rule that keeps a transmitted SSB signal narrow: **no curve adds
//! gain above 3 kHz** (its response there is at most 0 dB). The presets
//! are designed to meet it, every curve ends in a fourth-order low pass at
//! 2.9 kHz (Flat has no sections at all), and [`design`] measures the
//! quantised curve and, if it would still rise above 0 dB there (a user
//! curve with the top bands boosted), lowers the whole curve until it does
//! not.
//!
//! Coefficients are Q2.28 (`i32`, a0 = 1); samples run through the filter
//! with 8 fractional bits. `no_std`, no allocation, no panics. The design
//! uses floating point inside (once, when a preset is chosen); running the
//! filter is integer only.
#![no_std]

/// Audio rates a curve can be made for.
pub const RATES: [u32; 4] = [8_000, 12_000, 24_000, 48_000];
/// Fraction bits of the coefficients.
pub const COEF_BITS: u32 = 28;
/// Fraction bits of the samples inside the filter.
const SAMPLE_BITS: u32 = 8;
/// Most sections in a curve.
pub const MAX_SECTIONS: usize = 8;
/// Centre frequencies of the user curve's bands, Hz.
pub const USER_BANDS: [u32; 5] = [150, 400, 800, 1400, 2200];
/// The user gains' hard range, tenths of a dB (refused outside).
pub const USER_MIN_DB10: i16 = -120;
pub const USER_MAX_DB10: i16 = 120;
/// Lowest frequency the "no gain" rule covers, Hz.
pub const NO_GAIN_ABOVE_HZ: u32 = 3_000;
/// Lowest frequency the microphone curve's "no gain anywhere" rule covers,
/// Hz (see [`design_mic`]): low enough to take in the whole voice band, so
/// the loudest point of a microphone curve is at most the level that went
/// in, never above it.
pub const MIC_CAP_FROM_HZ: u32 = 20;

/// A preset.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Preset {
    /// No change at all.
    Flat = 0,
    /// Presence: in memory of Bob Heil, K9EID.
    K9eid = 1,
    /// Fuller lows for a local chat.
    Ragchew = 2,
    /// The operator's own band gains ([`USER_BANDS`]).
    User = 3,
}

pub const PRESETS: [Preset; 4] = [Preset::Flat, Preset::K9eid, Preset::Ragchew, Preset::User];

impl Preset {
    /// The button's text.
    pub const fn name(self) -> &'static str {
        match self {
            Preset::Flat => "Flat",
            Preset::K9eid => "K9EID",
            Preset::Ragchew => "Ragchew",
            Preset::User => "User",
        }
    }

    pub fn from_code(c: u8) -> Option<Preset> {
        PRESETS.get(usize::from(c)).copied()
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum EqError {
    /// Not one of [`RATES`].
    BadRate = 2,
    /// A user gain outside [`USER_MIN_DB10`]..=[`USER_MAX_DB10`].
    GainOutOfRange = 3,
    /// A section's poles are not inside the unit circle once quantised.
    Unstable = 4,
    /// A coefficient does not fit Q2.28.
    Overflow = 5,
    /// The curve still rises above 0 dB above 3 kHz after lowering it.
    Widens = 6,
}

/// One section: y = b0 x + b1 x1 + b2 x2 - a1 y1 - a2 y2, Q2.28.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Biquad {
    pub b0: i32,
    pub b1: i32,
    pub b2: i32,
    pub a1: i32,
    pub a2: i32,
}

impl Biquad {
    /// Poles strictly inside the unit circle (the stability triangle,
    /// checked on the integers): |a2| < 1 and |a1| < 1 + a2.
    pub fn is_stable(&self) -> bool {
        let one = 1i64 << COEF_BITS;
        let a1 = i64::from(self.a1);
        let a2 = i64::from(self.a2);
        a2.abs() < one && a1.abs() < one + a2
    }
}

/// A designed curve: `n` sections in cascade.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Curve {
    pub n: usize,
    pub sections: [Biquad; MAX_SECTIONS],
    pub rate: u32,
}

impl Curve {
    pub fn sections(&self) -> &[Biquad] {
        self.sections.get(..self.n).unwrap_or(&[])
    }

    /// Gain in dB at `f_hz`, of the quantised coefficients.
    pub fn response_db(&self, f_hz: f64) -> f64 {
        response_db(self.sections(), self.rate, f_hz)
    }

    pub fn is_stable(&self) -> bool {
        self.sections().iter().all(Biquad::is_stable)
    }

    /// The largest gain from 3 kHz up to just below half the rate, on a
    /// grid of `step_hz`.
    pub fn max_db_above_3k(&self, step_hz: u32) -> f64 {
        max_from(self.sections(), self.rate, NO_GAIN_ABOVE_HZ, step_hz)
    }

    /// The largest gain from `from_hz` up to just below half the rate, on a
    /// grid of `step_hz`.
    pub fn max_db_from(&self, from_hz: u32, step_hz: u32) -> f64 {
        max_from(self.sections(), self.rate, from_hz, step_hz)
    }
}

fn response_db(s: &[Biquad], rate: u32, f_hz: f64) -> f64 {
    let w = 2.0 * core::f64::consts::PI * f_hz / f64::from(rate);
    let (c1, s1) = (libm::cos(w), libm::sin(w));
    let (c2, s2) = (libm::cos(2.0 * w), libm::sin(2.0 * w));
    let k = 1.0 / f64::from(1u32 << COEF_BITS);
    let mut db = 0.0;
    for q in s {
        let (b0, b1, b2) = (
            f64::from(q.b0) * k,
            f64::from(q.b1) * k,
            f64::from(q.b2) * k,
        );
        let (a1, a2) = (f64::from(q.a1) * k, f64::from(q.a2) * k);
        // H(e^jw) with z^-1 = cos w - j sin w
        let nr = b0 + b1 * c1 + b2 * c2;
        let ni = -(b1 * s1 + b2 * s2);
        let dr = 1.0 + a1 * c1 + a2 * c2;
        let di = -(a1 * s1 + a2 * s2);
        let num = nr * nr + ni * ni;
        let den = dr * dr + di * di;
        if den <= 0.0 || num <= 0.0 {
            return f64::NEG_INFINITY;
        }
        db += 10.0 * libm::log10(num / den);
    }
    db
}

fn max_from(s: &[Biquad], rate: u32, from_hz: u32, step_hz: u32) -> f64 {
    let step = step_hz.max(1);
    let top = rate / 2;
    let mut f = from_hz.max(1);
    let mut max = f64::NEG_INFINITY;
    while f < top {
        let db = response_db(s, rate, f64::from(f));
        if db > max {
            max = db;
        }
        f += step;
    }
    // and just below Nyquist
    let db = response_db(s, rate, f64::from(top) - 0.5);
    if db > max {
        max = db;
    }
    max
}

/// The analogue-prototype sections, before quantising.
#[derive(Clone, Copy)]
enum Kind {
    HighPass,
    LowPass,
    Peak(f64),
    LowShelf(f64),
}

#[derive(Clone, Copy)]
struct Spec {
    kind: Kind,
    f0: f64,
    q: f64,
}

/// Q of the two sections of a fourth-order Butterworth.
const BW4_Q: [f64; 2] = [0.541_196_100_146_197, 1.306_562_964_876_377];
const BW2_Q: f64 = core::f64::consts::FRAC_1_SQRT_2;
const LOWPASS_HZ: f64 = 2_900.0;

/// Second-order section coefficients (b0, b1, b2, a1, a2), a0 = 1.
fn coefs(s: Spec, rate: u32) -> [f64; 5] {
    let w = 2.0 * core::f64::consts::PI * s.f0 / f64::from(rate);
    let (c, sn) = (libm::cos(w), libm::sin(w));
    let al = sn / (2.0 * s.q);
    let (b, a) = match s.kind {
        Kind::HighPass => (
            [(1.0 + c) / 2.0, -(1.0 + c), (1.0 + c) / 2.0],
            [1.0 + al, -2.0 * c, 1.0 - al],
        ),
        Kind::LowPass => (
            [(1.0 - c) / 2.0, 1.0 - c, (1.0 - c) / 2.0],
            [1.0 + al, -2.0 * c, 1.0 - al],
        ),
        Kind::Peak(db) => {
            let g = libm::pow(10.0, db / 40.0);
            (
                [1.0 + al * g, -2.0 * c, 1.0 - al * g],
                [1.0 + al / g, -2.0 * c, 1.0 - al / g],
            )
        }
        Kind::LowShelf(db) => {
            let g = libm::pow(10.0, db / 40.0);
            let sa = 2.0 * libm::sqrt(g) * al;
            (
                [
                    g * ((g + 1.0) - (g - 1.0) * c + sa),
                    2.0 * g * ((g - 1.0) - (g + 1.0) * c),
                    g * ((g + 1.0) - (g - 1.0) * c - sa),
                ],
                [
                    (g + 1.0) + (g - 1.0) * c + sa,
                    -2.0 * ((g - 1.0) + (g + 1.0) * c),
                    (g + 1.0) + (g - 1.0) * c - sa,
                ],
            )
        }
    };
    let [a0, a1, a2] = a;
    let [b0, b1, b2] = b;
    [b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0]
}

fn quant(v: f64) -> Result<i32, EqError> {
    let x = libm::round(v * f64::from(1u32 << COEF_BITS));
    if !x.is_finite() || x >= 2_147_483_647.0 || x <= -2_147_483_648.0 {
        return Err(EqError::Overflow);
    }
    Ok(x as i32)
}

fn quantise(c: [f64; 5]) -> Result<Biquad, EqError> {
    let [b0, b1, b2, a1, a2] = c;
    let q = Biquad {
        b0: quant(b0)?,
        b1: quant(b1)?,
        b2: quant(b2)?,
        a1: quant(a1)?,
        a2: quant(a2)?,
    };
    if q.is_stable() {
        Ok(q)
    } else {
        Err(EqError::Unstable)
    }
}

/// Design `preset` at `rate`. `user_db10` (tenths of a dB, one per
/// [`USER_BANDS`]) is used only by [`Preset::User`], and checked against
/// the hard range even then.
///
/// The curve is lowered as a whole until it has no gain above
/// [`NO_GAIN_ABOVE_HZ`] (the rule that keeps a transmitted SSB signal
/// narrow). For a microphone curve that must never raise the level at any
/// frequency, use [`design_mic`] instead.
pub fn design(preset: Preset, rate: u32, user_db10: &[i16; 5]) -> Result<Curve, EqError> {
    design_capped(preset, rate, user_db10, NO_GAIN_ABOVE_HZ, 10)
}

/// Design `preset` at `rate` as a microphone curve: the same shape as
/// [`design`], but lowered as a whole until **no frequency is above 0 dB**
/// (the cap runs from [`MIC_CAP_FROM_HZ`] up). So its loudest point is at
/// most the level that went in; a preset that would lift a band (the
/// presence or low-shelf curves) becomes that shape cut down, never a
/// boost, so it cannot overdrive the modulator or widen the signal.
pub fn design_mic(preset: Preset, rate: u32, user_db10: &[i16; 5]) -> Result<Curve, EqError> {
    design_capped(preset, rate, user_db10, MIC_CAP_FROM_HZ, 5)
}

/// Design `preset`, lowering the whole curve until it has no gain above
/// `cap_from_hz` (scanned on a `scan_step` Hz grid).
fn design_capped(
    preset: Preset,
    rate: u32,
    user_db10: &[i16; 5],
    cap_from_hz: u32,
    scan_step: u32,
) -> Result<Curve, EqError> {
    if !RATES.contains(&rate) {
        return Err(EqError::BadRate);
    }
    let mut specs = [Spec {
        kind: Kind::LowPass,
        f0: 0.0,
        q: 0.0,
    }; MAX_SECTIONS];
    let mut n = 0;
    let mut push = |s: Spec| {
        if let Some(d) = specs.get_mut(n) {
            *d = s;
            n += 1;
        }
    };
    let lowpass = |push: &mut dyn FnMut(Spec)| {
        for q in BW4_Q {
            push(Spec {
                kind: Kind::LowPass,
                f0: LOWPASS_HZ,
                q,
            });
        }
    };
    match preset {
        Preset::Flat => {}
        Preset::K9eid => {
            push(Spec {
                kind: Kind::HighPass,
                f0: 300.0,
                q: BW2_Q,
            });
            push(Spec {
                kind: Kind::Peak(6.0),
                f0: 2_000.0,
                q: 1.2,
            });
            lowpass(&mut push);
        }
        Preset::Ragchew => {
            push(Spec {
                kind: Kind::HighPass,
                f0: 100.0,
                q: BW2_Q,
            });
            push(Spec {
                kind: Kind::LowShelf(4.0),
                f0: 250.0,
                q: BW2_Q,
            });
            lowpass(&mut push);
        }
        Preset::User => {
            if user_db10
                .iter()
                .any(|g| !(USER_MIN_DB10..=USER_MAX_DB10).contains(g))
            {
                return Err(EqError::GainOutOfRange);
            }
            push(Spec {
                kind: Kind::HighPass,
                f0: 80.0,
                q: BW2_Q,
            });
            for (f, g) in USER_BANDS.iter().zip(user_db10.iter()) {
                if *g != 0 {
                    push(Spec {
                        kind: Kind::Peak(f64::from(*g) / 10.0),
                        f0: f64::from(*f),
                        q: 1.4,
                    });
                }
            }
            lowpass(&mut push);
        }
    }
    let mut c = Curve {
        n,
        sections: [Biquad::default(); MAX_SECTIONS],
        rate,
    };
    for (d, s) in c.sections.iter_mut().zip(specs.iter()).take(n) {
        *d = quantise(coefs(*s, rate))?;
    }
    if n == 0 {
        return Ok(c);
    }
    // The no-gain rule, on the quantised curve: lower the whole curve (by
    // scaling the first section) until nothing above `cap_from_hz` is over
    // 0 dB. Scaling one section's numerator scales the cascade's magnitude
    // by the same factor at every frequency.
    let max = c.max_db_from(cap_from_hz, scan_step);
    if max > 0.0 {
        let k = libm::pow(10.0, -(max + 0.05) / 20.0);
        if let (Some(q), Some(s)) = (c.sections.first_mut(), specs.first()) {
            let [b0, b1, b2, a1, a2] = coefs(*s, rate);
            *q = quantise([b0 * k, b1 * k, b2 * k, a1, a2])?;
        }
        if c.max_db_from(cap_from_hz, scan_step) > 0.0 {
            return Err(EqError::Widens);
        }
    }
    Ok(c)
}

/// A curve with its filter state, run on 16-bit samples.
#[derive(Clone, Copy, Debug)]
pub struct Filter {
    curve: Curve,
    /// x1, x2, y1, y2 per section, samples with 8 fraction bits.
    z: [[i32; 4]; MAX_SECTIONS],
}

/// Inside the filter a sample is kept within +-2^28 (32 times full scale
/// with the 8 fraction bits), so no product sum can overflow 64 bits.
const LIMIT: i64 = 1 << 28;

impl Filter {
    pub fn new(curve: Curve) -> Self {
        Filter {
            curve,
            z: [[0; 4]; MAX_SECTIONS],
        }
    }

    /// A filter that goes on from saved state (the C side keeps it).
    pub fn with_state(curve: Curve, z: [[i32; 4]; MAX_SECTIONS]) -> Self {
        Filter { curve, z }
    }

    /// The state, to save between blocks.
    pub fn state(&self) -> [[i32; 4]; MAX_SECTIONS] {
        self.z
    }

    pub fn curve(&self) -> &Curve {
        &self.curve
    }

    pub fn reset(&mut self) {
        self.z = [[0; 4]; MAX_SECTIONS];
    }

    /// One sample through every section (the output saturates at 16 bits).
    pub fn sample(&mut self, x: i16) -> i16 {
        let mut v = i64::from(x) << SAMPLE_BITS;
        for (q, z) in self
            .curve
            .sections
            .iter()
            .zip(self.z.iter_mut())
            .take(self.curve.n)
        {
            let [x1, x2, y1, y2] = z.map(i64::from);
            let acc = i64::from(q.b0) * v + i64::from(q.b1) * x1 + i64::from(q.b2) * x2
                - i64::from(q.a1) * y1
                - i64::from(q.a2) * y2;
            // Magnitude truncation (towards zero), not rounding: with
            // rounding the 80..300 Hz high passes hold a small DC offset
            // for ever after the input stops (a zero-input limit cycle);
            // truncation lets every state decay to 0.
            let y = if acc >= 0 {
                acc >> COEF_BITS
            } else {
                -((-acc) >> COEF_BITS)
            };
            let y = y.clamp(-LIMIT, LIMIT);
            *z = [v as i32, x1 as i32, y as i32, y1 as i32];
            v = y;
        }
        let out = (v + (1 << (SAMPLE_BITS - 1))) >> SAMPLE_BITS;
        out.clamp(i64::from(i16::MIN), i64::from(i16::MAX)) as i16
    }

    /// A block in place.
    pub fn run(&mut self, buf: &mut [i16]) {
        for s in buf.iter_mut() {
            *s = self.sample(*s);
        }
    }
}
