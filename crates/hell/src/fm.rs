//! FM Hell: the same picture as Feld Hell, but each pixel is a frequency
//! (up for ink, down for blank) and not a keyed tone, which is what the
//! radio's FM path does best.
//!
//! The transmitter gives frequency samples at 24 kHz in Open705's units (Q15
//! of 4000 Hz), 3 to a call; the receiver takes the FM discriminator at
//! 24 kHz (5 units a Hz). The shift between ink and blank is a setting; the
//! default of 245 Hz is the shift of IZ8BLY's FSK-Hell (980 Hz and 1225 Hz,
//! ink low there: see `set_ink_low`). This is NOT the "FM-Hell" of IZ8BLY and
//! ZL1BPU, which is MSK at 105 or 245 baud with a phase-continuous
//! single-sideband signal. No FSK-Hell implementation was available to test
//! against, so the two ends must agree on shift and polarity.

use crate::modulator::Modulator;
use crate::slicer::Slicer;
use crate::{Speed, ROWS};

/// Sample rate of both ends.
pub const RATE: u32 = 24_000;
/// Discriminator units a Hz.
pub const UNITS_PER_HZ: f32 = 5.0;
/// Frequency units (Q15 of 4000 Hz) a Hz.
const Q15_PER_HZ: f32 = 32768.0 / 4000.0;
/// Default shift between ink and blank, Hz.
pub const DEFAULT_SHIFT_HZ: f32 = 245.0;
/// One-pole smoothing of the frequency steps, about 1.5 ms.
const EDGE: f32 = 0.0277;

/// Transmitter: text in, frequency samples out.
pub struct FmModulator {
    m: Modulator,
    shift_hz: f32,
    centre_hz: f32,
    f: f32,
    ink_low: bool,
}

impl Default for FmModulator {
    fn default() -> Self {
        Self::new()
    }
}

impl FmModulator {
    pub const fn new() -> Self {
        FmModulator {
            m: Modulator::new(),
            shift_hz: DEFAULT_SHIFT_HZ,
            centre_hz: 0.0,
            f: 0.0,
            ink_low: false,
        }
    }

    /// Shift between ink and blank (20..=1000 Hz) and the middle of the two
    /// (Hz from the carrier). False, nothing changed, when the pair would not
    /// fit in +-3900 Hz or while sending.
    pub fn configure(&mut self, shift_hz: f32, centre_hz: f32) -> bool {
        if self.m.busy()
            || !(20.0..=1000.0).contains(&shift_hz)
            || centre_hz.abs() + shift_hz / 2.0 > 3900.0
        {
            return false;
        }
        self.shift_hz = shift_hz;
        self.centre_hz = centre_hz;
        true
    }

    /// Which frequency is ink. The default is the upper one; IZ8BLY's
    /// FSK-Hell sends ink (black) low (980 Hz) and blank (white) high
    /// (1225 Hz). False, nothing changed, while sending.
    pub fn set_ink_low(&mut self, ink_low: bool) -> bool {
        if self.m.busy() {
            return false;
        }
        self.ink_low = ink_low;
        true
    }

    /// Feld or Slow Hell pixel rate. False, nothing changed, while sending.
    pub fn set_speed(&mut self, speed: Speed) -> bool {
        self.m.set_speed(speed)
    }

    pub fn send(&mut self, text: &[u8]) -> usize {
        self.m.send(text)
    }

    pub fn queued(&self) -> usize {
        self.m.queued()
    }

    /// Begin sending the queue and end when it is out.
    pub fn start(&mut self) {
        let blank = if self.ink_low {
            self.shift_hz / 2.0
        } else {
            -self.shift_hz / 2.0
        };
        self.f = (self.centre_hz + blank) * Q15_PER_HZ;
        self.m.start();
        self.m.stop();
    }

    pub fn abort(&mut self) {
        self.m.abort();
    }

    pub fn busy(&self) -> bool {
        self.m.busy()
    }

    /// The next frequency sample, Q15 of 4000 Hz; `None` when finished.
    pub fn next_sample(&mut self) -> Option<i16> {
        let on = self.m.step_key()?;
        let half = self.shift_hz / 2.0;
        let up = on != self.ink_low;
        let target = (self.centre_hz + if up { half } else { -half }) * Q15_PER_HZ;
        self.f += (target - self.f) * EDGE;
        Some(self.f.clamp(-32768.0, 32767.0) as i16)
    }
}

/// Receiver: discriminator samples in, columns out.
pub struct FmDecoder {
    slicer: Slicer,
    lp: f32,
    x1: f32,
    x2: f32,
    pk: f32,
    vl: f32,
    hold: f32,
    up_a: f32,
    // Percentile trackers for the "is there a signal" test.
    hi: f32,
    lo: f32,
    rate: f32,
    boost: f32,
    boost_decay: f32,
    settled: u32,
    warm: u32,
    expect: f32,
    reverse: bool,
    allowed: bool,
    open: bool,
}

impl FmDecoder {
    /// `shift_hz` as the sender uses it; `reverse` when ink is the lower
    /// frequency.
    pub fn new(shift_hz: f32, reverse: bool) -> Self {
        Self::with_speed(shift_hz, reverse, Speed::Feld)
    }

    /// As [`FmDecoder::new`] for a sender at Feld or Slow Hell speed.
    pub fn with_speed(shift_hz: f32, reverse: bool, speed: Speed) -> Self {
        let fs = RATE as f32;
        FmDecoder {
            slicer: Slicer::with_pixel_rate(RATE, speed.pixel_rate()),
            lp: 1.0 - libm::expf(-2.0 * core::f32::consts::PI * 80.0 / fs),
            x1: 0.0,
            x2: 0.0,
            pk: 0.0,
            vl: 0.0,
            hold: 1.0 / (fs * 3.0),
            up_a: 1.0 - libm::expf(-1.0 / (fs * 0.004)),
            hi: 0.0,
            lo: 0.0,
            rate: 1.0 / (fs * 3.0),
            boost: 0.05,
            boost_decay: libm::expf(-1.0 / (fs * 0.3)),
            settled: 0,
            warm: (fs * 0.3) as u32,
            expect: shift_hz * UNITS_PER_HZ,
            reverse,
            allowed: true,
            open: false,
        }
    }

    /// Move the start of a column one pixel later.
    pub fn slip_one(&mut self) {
        self.slicer.slip_one();
    }

    /// The radio's own squelch: false holds the receiver closed whatever the
    /// samples look like. The internal test (spread between the low and high
    /// level close to the expected shift) is weak against FM noise, so use
    /// this where the radio has a squelch.
    pub fn allow(&mut self, open: bool) {
        self.allowed = open;
    }

    /// True while two levels about a shift apart are there.
    pub fn signal_present(&self) -> bool {
        self.open
    }

    /// Feed discriminator samples; finished columns go to `out`.
    pub fn push(&mut self, x: &[i16], out: &mut dyn FnMut(&[u8; ROWS])) {
        for &v in x {
            self.x1 += (v as f32 - self.x1) * self.lp;
            self.x2 += (self.x1 - self.x2) * self.lp;
            let e = self.x2;
            self.settled = self.settled.saturating_add(1);
            if self.settled == 1 {
                self.pk = e;
                self.vl = e;
                self.hi = e;
                self.lo = e;
            }
            // Scale: peak and valley, fast one way and slow the other.
            if e > self.pk {
                self.pk += (e - self.pk) * self.up_a;
            } else {
                self.pk -= (self.pk - e) * self.hold;
            }
            if e < self.vl {
                self.vl += (e - self.vl) * self.up_a;
            } else {
                self.vl += (e - self.vl) * self.hold;
            }
            // Percentiles (80% and 20%) for the signal test, in units.
            self.boost *= self.boost_decay;
            let u = self.rate + self.boost;
            let step = |x: &mut f32, e: f32, q: f32| {
                if e > *x {
                    *x += q * u * self.expect;
                } else {
                    *x -= (1.0 - q) * u * self.expect;
                }
            };
            let (mut hi, mut lo) = (self.hi, self.lo);
            step(&mut hi, e, 0.97);
            step(&mut lo, e, 0.03);
            self.hi = hi;
            self.lo = lo;
            let spread = self.hi - self.lo;
            let fits = spread > 0.5 * self.expect && spread < 2.0 * self.expect;
            if self.open && !(fits && self.allowed) {
                self.open = false;
            } else if !self.open && fits && self.allowed && self.settled > self.warm {
                self.open = true;
            }
            let mut level = if self.open {
                ((e - self.vl) / (self.pk - self.vl).max(1.0)).clamp(0.0, 1.0)
            } else {
                0.0
            };
            if self.reverse {
                level = 1.0 - level;
            }
            self.slicer.push(level, self.open, out);
        }
    }
}
