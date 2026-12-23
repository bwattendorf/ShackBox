//! Data slicer with clock recovery for direct-FM data (G3RUH, AIS).
//!
//! Discriminator samples in, one soft symbol out per bit:
//! 1. A windowed-sinc low-pass (edge at `lp_ratio` x the bit rate) takes
//!    off the noise above the data's band.
//! 2. DC removal: a first-order average over `dc_symbols` bits follows a
//!    frequency offset between the two stations (it shows as DC at the
//!    discriminator).
//! 3. Symbol timing: Gardner's detector on two points a symbol, taken by
//!    cubic (four-point Lagrange) interpolation between samples, so any
//!    rate of about 2.5 points a symbol or more works. A second-order loop
//!    (proportional and integral) follows a clock that is off by a few
//!    thousand ppm.
//! 4. An eye-opening measure (how far the points' magnitudes stray from
//!    their average) gives a data-carrier-detect.

use core::f32::consts::PI;

/// Low-pass taps at most.
const NT: usize = 33;
/// Samples kept for the interpolator.
const RING: usize = 8;

/// Slicer settings.
#[derive(Clone, Copy, Debug)]
pub struct Config {
    /// Input sample rate, Hz.
    pub rate: u32,
    /// Bit rate, per second.
    pub baud: u32,
    /// Low-pass edge as a fraction of the bit rate (0.5..1.0 useful).
    pub lp_ratio: f32,
    /// DC average length in bits.
    pub dc_symbols: f32,
    /// Timing loop: proportional gain per symbol (0.01..0.2).
    pub kp: f32,
}

impl Config {
    /// G3RUH 9600 defaults for a discriminator at `rate`.
    pub fn g3ruh(rate: u32) -> Self {
        Config {
            rate,
            baud: crate::BAUD,
            lp_ratio: 0.6,
            dc_symbols: 200.0,
            kp: 0.03,
        }
    }
}

/// The slicer. About 200 bytes.
pub struct Slicer {
    taps: [f32; NT],
    nt: usize,
    hist: [f32; NT],
    hpos: usize,
    dc: f32,
    dc_a: f32,
    ring: [f32; RING],
    w: usize,
    /// Position of the next timing event relative to the newest sample
    /// (0 = newest, -1 the one before).
    next: f32,
    half: f32,
    at_strobe: bool,
    kp: f32,
    ki: f32,
    integ: f32,
    corr: f32,
    corr_avg: f32,
    y_last: f32,
    y_mid: f32,
    pavg: f32,
    mavg: f32,
    eye: f32,
    warm: u32,
}

fn sinc(x: f32) -> f32 {
    if x.abs() < 1e-6 {
        1.0
    } else {
        libm::sinf(PI * x) / (PI * x)
    }
}

impl Slicer {
    /// `None` if the rate gives fewer than 2.2 points a symbol, or a
    /// setting is out of range.
    pub fn new(c: Config) -> Option<Self> {
        if c.baud == 0 || c.rate == 0 {
            return None;
        }
        let sps = c.rate as f32 / c.baud as f32;
        if !(2.2..=64.0).contains(&sps)
            || !(0.3..=1.2).contains(&c.lp_ratio)
            || !(4.0..=10_000.0).contains(&c.dc_symbols)
            || !(0.002..=0.3).contains(&c.kp)
        {
            return None;
        }
        let mut s = Slicer {
            taps: [0.0; NT],
            nt: 1,
            hist: [0.0; NT],
            hpos: 0,
            dc: 0.0,
            dc_a: 1.0 / (c.dc_symbols * sps),
            ring: [0.0; RING],
            w: 0,
            next: 0.0,
            half: sps / 2.0,
            at_strobe: false,
            kp: c.kp,
            ki: c.kp * c.kp / 4.0,
            integ: 0.0,
            corr: 0.0,
            corr_avg: 0.0,
            y_last: 0.0,
            y_mid: 0.0,
            pavg: 0.0,
            mavg: 0.0,
            eye: 1.0,
            warm: 0,
        };
        // Low-pass: Hamming-windowed sinc about six symbols long, odd.
        let nt = (((6.0 * sps) as usize) | 1).clamp(9, NT);
        let fc = c.lp_ratio * c.baud as f32 / c.rate as f32;
        let mid = (nt - 1) as f32 / 2.0;
        let mut sum = 0.0;
        for (k, t) in s.taps.iter_mut().take(nt).enumerate() {
            let x = k as f32 - mid;
            let w = 0.54 - 0.46 * libm::cosf(2.0 * PI * k as f32 / (nt - 1) as f32);
            *t = 2.0 * fc * sinc(2.0 * fc * x) * w;
            sum += *t;
        }
        if sum > 0.0 {
            for t in s.taps.iter_mut().take(nt) {
                *t /= sum;
            }
        }
        s.nt = nt;
        s.next = -1.5;
        Some(s)
    }

    /// Clear the state (settings kept).
    pub fn reset(&mut self) {
        self.hist = [0.0; NT];
        self.ring = [0.0; RING];
        self.dc = 0.0;
        self.next = -1.5;
        self.at_strobe = false;
        self.integ = 0.0;
        self.corr = 0.0;
        self.corr_avg = 0.0;
        self.y_last = 0.0;
        self.y_mid = 0.0;
        self.pavg = 0.0;
        self.mavg = 0.0;
        self.eye = 1.0;
        self.warm = 0;
    }

    /// Start the DC average again from the next samples (for bursts).
    pub fn set_dc(&mut self, dc: f32) {
        self.dc = dc;
    }

    /// The DC level being removed (input units).
    pub fn dc(&self) -> f32 {
        self.dc
    }

    /// Clock correction found by the timing loop, parts per million
    /// (positive: the sender's clock is slow).
    pub fn clock_ppm(&self) -> f32 {
        // The average stretch of the bit interval (proportional and
        // integral parts together, averaged over about 500 bits).
        self.corr_avg * 1e6
    }

    /// Eye opening 0 (noise) .. 1 (clean).
    pub fn eye(&self) -> f32 {
        (1.0 - self.eye).clamp(0.0, 1.0)
    }

    /// Data carrier detect: a clean eye for a while.
    pub fn dcd(&self) -> bool {
        self.warm > 16 && self.eye < 0.35
    }

    fn at(&self, pos: i32) -> f32 {
        // pos 0 = newest; the ring's newest is at w - 1.
        let k = (self.w as i32 - 1 + pos).rem_euclid(RING as i32) as usize;
        self.ring.get(k).copied().unwrap_or(0.0)
    }

    fn interp(&self, p: f32) -> f32 {
        let i0 = libm::floorf(p);
        let mu = p - i0;
        let i0 = i0 as i32;
        let (ym1, y0, y1, y2) = (
            self.at(i0 - 1),
            self.at(i0),
            self.at(i0 + 1),
            self.at(i0 + 2),
        );
        let a = -mu * (mu - 1.0) * (mu - 2.0) / 6.0;
        let b = (mu + 1.0) * (mu - 1.0) * (mu - 2.0) / 2.0;
        let c = -(mu + 1.0) * mu * (mu - 2.0) / 2.0;
        let d = (mu + 1.0) * mu * (mu - 1.0) / 6.0;
        a * ym1 + b * y0 + c * y1 + d * y2
    }

    /// One discriminator sample in; a soft symbol (the DC-free level at
    /// the bit's centre) when one is due.
    pub fn push(&mut self, x: f32) -> Option<f32> {
        if let Some(h) = self.hist.get_mut(self.hpos) {
            *h = x;
        }
        self.hpos = (self.hpos + 1) % self.nt;
        let (new, old) = self.hist.split_at(self.hpos);
        let mut y = 0.0;
        for (t, v) in self.taps.iter().zip(
            old.iter()
                .take(self.nt.saturating_sub(self.hpos))
                .chain(new.iter()),
        ) {
            y += t * v;
        }
        self.dc += (y - self.dc) * self.dc_a;
        if let Some(r) = self.ring.get_mut(self.w) {
            *r = y - self.dc;
        }
        self.w = (self.w + 1) % RING;
        self.next -= 1.0;
        let mut out = None;
        // An event needs the two samples after it: position below -1.
        while self.next < -1.0 {
            let p = self.next;
            let v = self.interp(p);
            if self.at_strobe {
                out = Some(self.strobe(v));
            } else {
                self.y_mid = v;
            }
            self.at_strobe = !self.at_strobe;
            self.next = p + self.half * (1.0 + self.corr);
        }
        out
    }

    fn strobe(&mut self, y: f32) -> f32 {
        let p = y * y;
        self.pavg += (p - self.pavg) * (1.0 / 32.0);
        let m = libm::sqrtf(p);
        self.mavg += (m - self.mavg) * (1.0 / 32.0);
        if self.mavg > 1e-9 {
            let d = libm::fabsf(m / self.mavg - 1.0);
            self.eye += (d.min(1.0) - self.eye) * (1.0 / 16.0);
        }
        self.warm = self.warm.saturating_add(1);
        if self.pavg > 1e-12 {
            // Gardner: positive when the points come early.
            let e = ((self.y_last - y) * self.y_mid / self.pavg).clamp(-1.0, 1.0);
            self.integ = (self.integ + self.ki * e).clamp(-0.01, 0.01);
            self.corr = (self.kp * e + self.integ).clamp(-0.3, 0.3);
        }
        self.corr_avg += (self.corr - self.corr_avg) * (1.0 / 512.0);
        self.y_last = y;
        y
    }
}
