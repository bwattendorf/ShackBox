//! FSK audio to elements, for both DSC channels (ITU-R M.493-8 Annex 1
//! §§ 1.2, 1.4): MF/HF at 100 Bd with a 170 Hz shift, and VHF (channel 70)
//! at 1200 Bd with a 1300/2100 Hz sub-carrier (an 800 Hz shift). In both,
//! B is the higher tone (binary 0) and Y the lower (binary 1).
//!
//! Each tone is mixed to zero by its own oscillator and summed over one
//! element (a boxcar matched filter). `s = (B - Y)/(B + Y)` of the two
//! sums' energies is +1 for the higher tone, -1 for the lower.
//!
//! Bit timing follows the approach of ShackBox's NAVTEX demodulator: while
//! not locked, each zero crossing of `s` pulls the sampling instant towards
//! half an element before it (quick to find timing from the dot pattern);
//! once locked, a Gardner-style reading of `s` half-way between two
//! differing elements corrects timing without a noise bias, with a small
//! second-order term. While locked an AFC measures the signal's offset from
//! the oscillators and corrects a quarter of it.

/// The AFC goes no further than this from the centre it was given.
pub const AFC_MAX_HZ: f32 = 60.0;
/// Most samples in an element (16 kHz, 100 Bd).
pub const MAX_BIT: usize = 160;

const AFC_BITS: u32 = 32;

/// A DSC channel's modulation.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Channel {
    /// MF/HF: 100 Bd, 170 Hz shift.
    Mf,
    /// VHF channel 70: 1200 Bd, 1300/2100 Hz (800 Hz shift).
    Vhf,
}

impl Channel {
    pub fn baud(self) -> f32 {
        match self {
            Channel::Mf => 100.0,
            Channel::Vhf => 1200.0,
        }
    }

    pub fn shift_hz(self) -> f32 {
        match self {
            Channel::Mf => 170.0,
            Channel::Vhf => 800.0,
        }
    }
}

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

#[derive(Clone, Copy)]
struct Tone {
    nco: Nco,
    ring: [(f32, f32); MAX_BIT],
    sum: (f32, f32),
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

    fn refresh(&mut self, n: usize) {
        let mut a = (0.0, 0.0);
        for v in &self.ring[..n] {
            a.0 += v.0;
            a.1 += v.1;
        }
        self.sum = a;
        self.nco.renorm();
    }

    fn turn(&mut self) -> (f32, f32) {
        let (a, b) = (self.sum, self.last);
        self.last = a;
        (a.0 * b.0 + a.1 * b.1, a.1 * b.0 - a.0 * b.1)
    }
}

/// An element: `b` true for B (the higher tone, binary 0), `soft` -1..1.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Elem {
    pub b: bool,
    pub soft: f32,
}

impl Elem {
    /// The binary value (B = 0, Y = 1).
    pub fn bit(self) -> u8 {
        u8::from(!self.b)
    }
}

pub struct Demod {
    rate: f32,
    baud: f32,
    shift: f32,
    n: usize,
    period: f32,
    center: f32,
    afc: f32,
    hi: Tone,
    lo: Tone,
    at: usize,
    t: f32,
    drift: f32,
    s_prev: f32,
    s_mid: Option<f32>,
    s_last: f32,
    locked: bool,
    turn: (f32, f32),
    turns: u32,
    last_b: bool,
    level: f32,
}

impl Demod {
    /// `rate` 8000, 12000 or 16000 Hz; `center_hz` the audio frequency
    /// half-way between the tones (1700 for a standard DSC sub-carrier).
    /// `None` for another rate, fewer than 6 samples an element, or a
    /// centre that puts a tone outside 200 Hz .. rate/2 - 200 Hz.
    pub fn new(ch: Channel, rate: u32, center_hz: u32) -> Option<Demod> {
        if !matches!(rate, 8000 | 12_000 | 16_000) {
            return None;
        }
        let baud = ch.baud();
        let shift = ch.shift_hz();
        let period = rate as f32 / baud;
        if period < 6.0 {
            return None;
        }
        let n = libm::roundf(period) as usize;
        if n == 0 || n > MAX_BIT {
            return None;
        }
        let half = shift / 2.0 + AFC_MAX_HZ;
        let c = center_hz as f32;
        if c - half < 200.0 || c + half > rate as f32 / 2.0 - 200.0 {
            return None;
        }
        let mut d = Demod {
            rate: rate as f32,
            baud,
            shift,
            n,
            period,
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
        self.hi.nco.tune(f + self.shift / 2.0, self.rate);
        self.lo.nco.tune(f - self.shift / 2.0, self.rate);
    }

    /// Tell the demodulator the framer is (1) or is not (0) in step: the
    /// clock loop tightens and the AFC runs only while it is.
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

    /// The bigger tone sum's energy, smoothed, for a level display.
    pub fn level(&self) -> f32 {
        self.level
    }

    /// One sample; an element when one is read.
    pub fn sample(&mut self, x: i16) -> Option<Elem> {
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
        Some(Elem { b, soft: s })
    }

    fn afc_step(&mut self, b: bool, t: (f32, f32)) {
        if b == self.last_b {
            self.turn.0 += t.0;
            self.turn.1 += t.1;
        }
        self.turns += 1;
        if self.turns < AFC_BITS {
            return;
        }
        if self.turn.0 != 0.0 || self.turn.1 != 0.0 {
            let w = libm::atan2f(self.turn.1, self.turn.0);
            let hz = w * self.baud / (2.0 * core::f32::consts::PI);
            self.afc = (self.afc + 0.25 * hz).clamp(-AFC_MAX_HZ, AFC_MAX_HZ);
            self.retune();
        }
        self.turn = (0.0, 0.0);
        self.turns = 0;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rejects_bad_rates_and_tight_timing() {
        assert!(Demod::new(Channel::Mf, 44_100, 1700).is_none());
        assert!(Demod::new(Channel::Mf, 12_000, 1700).is_some());
        assert!(Demod::new(Channel::Vhf, 12_000, 1700).is_some());
        // tone would fall below 200 Hz
        assert!(Demod::new(Channel::Vhf, 12_000, 300).is_none());
    }

    #[test]
    fn elem_bit_maps_b_to_zero() {
        assert_eq!(Elem { b: true, soft: 1.0 }.bit(), 0);
        assert_eq!(
            Elem {
                b: false,
                soft: -1.0
            }
            .bit(),
            1
        );
    }
}
