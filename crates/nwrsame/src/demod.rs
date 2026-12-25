//! SAME AFSK audio to bits (47 CFR 11.31(c)).
//!
//! The modulation is 520.83 bits per second, mark 2083.3 Hz (a binary one)
//! and space 1562.5 Hz (a binary zero), so each bit is a whole number of
//! carrier cycles (four of the mark, three of the space) lasting 1.92 ms.
//!
//! Each tone is mixed to zero by its own oscillator and summed over about
//! one bit (a sliding matched filter); `s = (em - es) / (em + es)` is +1 for
//! a clean mark and -1 for a clean space. One bit is read every bit period
//! at the bit boundary, where the sliding window covers the bit just ended.
//! A clock recovery loop keeps the read instants on the boundaries: each
//! tone edge (a sign change of `s`, with hysteresis) marks a boundary, and
//! the loop nudges the phase so a read lands there. Reading exactly one bit
//! per period keeps the bit count the same from one transmission to the
//! next, so the three copies line up for the 2-of-3 vote.

use libm::{cosf, sinf};

/// Modulation rate, bits per second (11.31(c)).
pub const BAUD: f32 = 520.833_3;
/// Mark frequency, Hz (binary one).
pub const MARK_HZ: f32 = 2083.3;
/// Space frequency, Hz (binary zero).
pub const SPACE_HZ: f32 = 1562.5;
/// Most samples in one bit (24 kHz gives ~46, 12 kHz ~23).
pub const MAX_BIT: usize = 48;
/// At most one bit is produced per sample; callers size their buffer to
/// this.
pub const MAX_RUN: usize = 1;
/// Hysteresis on `s` for a tone edge (used by the clock loop).
const HYST: f32 = 0.2;
/// Clock loop: proportional and integral gains.
const LOOP_KP: f32 = 0.25;
const LOOP_KI: f32 = 0.003;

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
        self.wc = cosf(w);
        self.ws = sinf(w);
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

/// One tone: oscillator, the sliding window's mixed samples in a ring and
/// their running sum.
#[derive(Clone, Copy)]
struct Tone {
    nco: Nco,
    ring: [(f32, f32); MAX_BIT],
    sum: (f32, f32),
}

impl Tone {
    const fn new() -> Self {
        Tone {
            nco: Nco::new(),
            ring: [(0.0, 0.0); MAX_BIT],
            sum: (0.0, 0.0),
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

    fn renorm(&mut self) {
        self.nco.renorm();
    }
}

/// One decoded bit.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Bit {
    /// True for mark (a binary one).
    pub mark: bool,
    /// The tone strength at the edge: `(em - es) / (em + es)`, +1 clean
    /// mark, -1 clean space.
    pub soft: f32,
    /// The received energy (mark + space) over the window: the level.
    pub esum: f32,
}

pub struct Demod {
    n: usize,
    period: f32,
    mark: Tone,
    space: Tone,
    at: usize,
    sample_ct: u32,
    /// Phase within the bit, 0..period; a bit is read when it wraps.
    t: f32,
    /// The tone held now: +1 mark, -1 space, 0 before the first edge.
    level: i8,
    /// The last bit read; the loop's learned rate correction.
    last_mark: bool,
    freq: f32,
    lvl: f32,
}

impl Demod {
    /// `rate` must be 8000, 12000, 16000 or 24000 Hz; `None` otherwise.
    pub fn new(rate: u32) -> Option<Demod> {
        if !matches!(rate, 8000 | 12_000 | 16_000 | 24_000) {
            return None;
        }
        let period = rate as f32 / BAUD;
        let n = ((period + 0.5) as usize).clamp(2, MAX_BIT);
        let mut d = Demod {
            n,
            period,
            mark: Tone::new(),
            space: Tone::new(),
            at: 0,
            sample_ct: 0,
            t: 0.0,
            level: 0,
            last_mark: false,
            freq: 0.0,
            lvl: 0.0,
        };
        d.mark.nco.tune(MARK_HZ, rate as f32);
        d.space.nco.tune(SPACE_HZ, rate as f32);
        Some(d)
    }

    /// The received level, smoothed. Zero when silent.
    pub fn level(&self) -> f32 {
        self.lvl
    }

    /// One audio sample. Any bits that the edge completes are written to
    /// `out` (newest run last); returns how many (0 usually, up to
    /// [`MAX_RUN`]). `out` must hold at least [`MAX_RUN`] bits.
    pub fn sample(&mut self, x: i16, out: &mut [Bit]) -> usize {
        let x = x as f32;
        let em = self.mark.step(x, self.at);
        let es = self.space.step(x, self.at);
        self.at += 1;
        if self.at == self.n {
            self.at = 0;
        }
        self.sample_ct = self.sample_ct.wrapping_add(1);
        if self.sample_ct.is_multiple_of(256) {
            self.mark.renorm();
            self.space.renorm();
        }

        let esum = em + es;
        self.lvl += 0.02 * (esum - self.lvl);
        let s = (em - es) / (esum + 1e-3);
        // Advance the bit phase, including the loop's learned rate
        // correction.
        self.t += 1.0 + self.freq;

        // Clock recovery (a second-order PI loop). An edge (a sign change of
        // `s` past the hysteresis, while the signal is strong) marks a bit
        // boundary; the sliding window lags the true boundary by about half
        // its length, so at an edge the phase should be n/2 past a read.
        // The proportional term pulls the phase; the integrator learns a
        // steady rate and averages out the per-edge noise.
        let strong = esum > self.lvl * 0.4;
        let now = if strong && s > HYST {
            1i8
        } else if strong && s < -HYST {
            -1i8
        } else {
            self.level
        };
        if now != 0 && now != self.level {
            if self.level != 0 {
                let target = self.n as f32 / 2.0;
                let mut err = self.t - target;
                if err > self.period / 2.0 {
                    err -= self.period;
                } else if err < -self.period / 2.0 {
                    err += self.period;
                }
                self.t -= LOOP_KP * err;
                self.freq -= LOOP_KI * err;
                self.freq = self.freq.clamp(-0.1, 0.1);
            }
            self.level = now;
        }

        if self.t < self.period {
            return 0;
        }
        self.t -= self.period;
        if out.is_empty() {
            return 0;
        }
        let mark = s > 0.0;
        self.last_mark = mark;
        out[0] = Bit {
            mark,
            soft: s,
            esum,
        };
        1
    }
}
