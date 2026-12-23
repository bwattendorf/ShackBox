//! 100 baud, 170 Hz FSK audio to bits (M.476-5 Annex 1 §§ 1.2, 1.4).
//!
//! Each tone is mixed to zero by its own oscillator and summed over exactly
//! one bit (a boxcar: the matched filter for a tone that lasts one bit).
//! `s = (B - Y) / (B + Y)` of the two sums' energies is +1 for the higher
//! tone (B) and -1 for the lower (Y).
//!
//! Bit timing: with a one-bit boxcar, `s` is at its extreme when the window
//! lies exactly over a bit, and crosses zero half a bit after the end of a
//! bit that the next one differs from. Until the decoder is in step, each
//! zero crossing pulls the sampling instant towards half a bit before it
//! (quick to find the timing, but noise makes crossings of its own). Once
//! in step, `s` half-way between two bit readings that differ is used
//! instead (a Gardner-style detector: zero there when the timing is right,
//! its sign saying early or late), which noise does not bias; with a small
//! second-order term for a clock that is a little off.
//!
//! Frequency: while the caller says the signal is locked (the decoder is
//! in step with it), the turn of a tone's sum from one bit to the next,
//! when both bits are that tone, measures how far the signal is from the
//! oscillators (2 pi x offset / 100 radians a bit: unambiguous to 50 Hz).
//! The turns are added up over 32 bits, weighted by their strength, and a
//! quarter of the offset they show is corrected (AFC), up to
//! [`AFC_MAX_HZ`].

/// Element rate, M.476-5 Annex 1 § 1.2.
pub const BAUD: u32 = 100;
/// Frequency shift, M.476-5 Annex 1 § 1.4.
pub const SHIFT_HZ: f32 = 170.0;
/// The AFC goes no further than this from the centre it was given.
pub const AFC_MAX_HZ: f32 = 60.0;
/// Most samples in a bit (16 kHz).
pub const MAX_BIT: usize = 160;

const AFC_BITS: u32 = 32;

#[derive(Clone, Copy)]
struct Nco {
    c: f32,
    s: f32,
    wc: f32,
    ws: f32,
}

impl Nco {
    const fn new() -> Self {
        Nco {
            c: 1.0,
            s: 0.0,
            wc: 1.0,
            ws: 0.0,
        }
    }

    fn tune(&mut self, hz: f32, rate: f32) {
        let w = 2.0 * core::f32::consts::PI * hz / rate;
        self.wc = libm::cosf(w);
        self.ws = libm::sinf(w);
    }

    #[inline]
    fn next(&mut self) -> (f32, f32) {
        let out = (self.c, self.s);
        let c = self.c * self.wc - self.s * self.ws;
        self.s = self.c * self.ws + self.s * self.wc;
        self.c = c;
        out
    }

    fn renorm(&mut self) {
        let n = libm::sqrtf(self.c * self.c + self.s * self.s);
        if n > 0.0 {
            self.c /= n;
            self.s /= n;
        }
    }
}

/// One tone: oscillator, the last bit's mixed samples and their sum.
#[derive(Clone, Copy)]
struct Tone {
    nco: Nco,
    ring: [(f32, f32); MAX_BIT],
    sum: (f32, f32),
    /// The sum when the last bit was read.
    last: (f32, f32),
}

impl Tone {
    const fn new() -> Self {
        Tone {
            nco: Nco::new(),
            ring: [(0.0, 0.0); MAX_BIT],
            sum: (0.0, 0.0),
            last: (0.0, 0.0),
        }
    }

    #[inline]
    fn step(&mut self, x: f32, at: usize) -> f32 {
        let (c, s) = self.nco.next();
        let v = (x * c, -x * s);
        let old = self.ring[at];
        self.ring[at] = v;
        self.sum.0 += v.0 - old.0;
        self.sum.1 += v.1 - old.1;
        self.sum.0 * self.sum.0 + self.sum.1 * self.sum.1
    }

    /// The sum afresh from the ring (rounding drift), and the oscillator's
    /// length back to 1.
    fn refresh(&mut self, n: usize) {
        let mut a = (0.0, 0.0);
        for v in &self.ring[..n] {
            a.0 += v.0;
            a.1 += v.1;
        }
        self.sum = a;
        self.nco.renorm();
    }

    /// This bit's sum times the conjugate of the last bit's, and this
    /// bit's sum kept for the next.
    fn turn(&mut self) -> (f32, f32) {
        let (a, b) = (self.sum, self.last);
        self.last = a;
        (a.0 * b.0 + a.1 * b.1, a.1 * b.0 - a.0 * b.1)
    }
}

/// A bit: `b` true for B (the higher tone), `soft` from -1 to 1.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Bit {
    pub b: bool,
    pub soft: f32,
}

pub struct Demod {
    rate: f32,
    n: usize,
    period: f32,
    center: f32,
    afc: f32,
    hi: Tone,
    lo: Tone,
    at: usize,
    /// Samples since the last bit was read.
    t: f32,
    /// Second-order term: the bit length's correction.
    drift: f32,
    s_prev: f32,
    /// `s` half-way between bit readings, once taken for this bit.
    s_mid: Option<f32>,
    /// `s` at the last bit reading.
    s_last: f32,
    locked: bool,
    turn: (f32, f32),
    turns: u32,
    last_b: bool,
    level: f32,
}

impl Demod {
    /// `rate` 8000, 12000 or 16000 Hz; `center_hz` the audio frequency
    /// half-way between the tones. `None` for another rate or a centre that
    /// puts a tone outside 200 Hz .. rate/2 - 200 Hz.
    pub fn new(rate: u32, center_hz: u32) -> Option<Demod> {
        if !matches!(rate, 8000 | 12_000 | 16_000) {
            return None;
        }
        let half = SHIFT_HZ / 2.0 + AFC_MAX_HZ;
        let c = center_hz as f32;
        if c - half < 200.0 || c + half > rate as f32 / 2.0 - 200.0 {
            return None;
        }
        let n = (rate / BAUD) as usize;
        let mut d = Demod {
            rate: rate as f32,
            n,
            period: n as f32,
            center: c,
            afc: 0.0,
            hi: Tone::new(),
            lo: Tone::new(),
            at: 0,
            t: 0.0,
            drift: 0.0,
            s_prev: 0.0,
            s_mid: None,
            s_last: 0.0,
            locked: false,
            turn: (0.0, 0.0),
            turns: 0,
            last_b: false,
            level: 0.0,
        };
        d.retune();
        Some(d)
    }

    fn retune(&mut self) {
        let f = self.center + self.afc;
        self.hi.nco.tune(f + SHIFT_HZ / 2.0, self.rate);
        self.lo.nco.tune(f - SHIFT_HZ / 2.0, self.rate);
    }

    /// The decoder is (1) or is not (0) in step with a signal: the clock
    /// loop tightens and the AFC runs only while it is.
    pub fn set_locked(&mut self, on: bool) {
        self.locked = on;
        self.s_mid = None;
        if !on {
            self.drift = 0.0;
        }
        self.turn = (0.0, 0.0);
        self.turns = 0;
    }

    /// The AFC's correction now, Hz (positive: the signal is higher).
    pub fn afc_hz(&self) -> f32 {
        self.afc
    }

    /// The bigger tone sum's energy, smoothed, for a level display (0 when
    /// silent; arbitrary units, the square of 16-bit samples times a bit).
    pub fn level(&self) -> f32 {
        self.level
    }

    /// One sample; a bit when one is read.
    pub fn sample(&mut self, x: i16) -> Option<Bit> {
        let x = x as f32;
        let eh = self.hi.step(x, self.at);
        let el = self.lo.step(x, self.at);
        self.at += 1;
        if self.at == self.n {
            self.at = 0;
            self.hi.refresh(self.n);
            self.lo.refresh(self.n);
        }
        let s = (eh - el) / (eh + el + 1e-3);
        self.t += 1.0;
        let len = self.period + self.drift;
        if !self.locked {
            if (self.s_prev > 0.0) != (s > 0.0) && self.s_prev != 0.0 {
                // The crossing, between this sample and the last.
                let frac = self.s_prev / (self.s_prev - s);
                let tc = self.t - 1.0 + frac;
                let mut err = tc - self.period / 2.0;
                if err > self.period / 2.0 {
                    err -= self.period;
                } else if err < -self.period / 2.0 {
                    err += self.period;
                }
                self.t -= 0.15 * err;
            }
        } else if self.s_mid.is_none() && self.t >= len / 2.0 {
            self.s_mid = Some(s);
        }
        self.s_prev = s;
        if self.t < len {
            return None;
        }
        self.t -= len;
        if let Some(mid) = self.s_mid.take() {
            if (s > 0.0) != (self.s_last > 0.0) {
                // s runs between +-1 over a bit, so s at the middle is
                // about 2 x lateness / bit; its sign by the way it went.
                let late = -mid * (self.s_last - s) / 2.0 * self.period / 2.0;
                self.t += 0.08 * late;
                self.drift =
                    (self.drift - 0.002 * late).clamp(-0.02 * self.period, 0.02 * self.period);
            }
        }
        self.s_last = s;
        let b = s > 0.0;
        let e = if b { eh } else { el };
        self.level += 0.05 * (e - self.level);
        let (th, tl) = (self.hi.turn(), self.lo.turn());
        if self.locked {
            self.afc_step(b, if b { th } else { tl });
        }
        self.last_b = b;
        Some(Bit { b, soft: s })
    }

    fn afc_step(&mut self, b: bool, t: (f32, f32)) {
        if b == self.last_b {
            // Weighted by the energy (the product's size), as noise-free a
            // sum as any: a strong turn counts more than a weak one.
            self.turn.0 += t.0;
            self.turn.1 += t.1;
        }
        self.turns += 1;
        if self.turns < AFC_BITS {
            return;
        }
        if self.turn.0 != 0.0 || self.turn.1 != 0.0 {
            let w = libm::atan2f(self.turn.1, self.turn.0);
            let hz = w * BAUD as f32 / (2.0 * core::f32::consts::PI);
            self.afc = (self.afc + 0.25 * hz).clamp(-AFC_MAX_HZ, AFC_MAX_HZ);
            self.retune();
        }
        self.turn = (0.0, 0.0);
        self.turns = 0;
    }
}
