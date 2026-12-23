//! Audio scope for ShackBox: the receive audio's spectrum as lines of
//! 0..255 levels, like the band scope's, for a spectrum display and a
//! waterfall (stock IC-705 parity: the "audio scope").
//!
//! 1. A Blackman-windowed-sinc low-pass and decimation by `d` (when the
//!    audio's rate is well above twice the span) so the FFT spends its
//!    points on the span; the filter is flat over the span and stops
//!    what would fold into it.
//! 2. A 1024-point FFT with a Hann window every 512 points (half
//!    overlap).
//! 3. Each of `width` columns takes the highest FFT bin it covers (so a
//!    narrow CW signal is never lost between columns), in dB.
//! 4. Optional averaging over `avg` lines (exponential), then dB to
//!    0..255: `top_db` (full scale sine = 0 dB) at 255, `top_db -
//!    range_db` at 0.
//!
//! The audio is whatever the radio's audio feed gives (after its AGC), so
//! the levels are relative. `no_std`, no allocation; `libm` for log10,
//! sin and cos.
#![cfg_attr(not(test), no_std)]

use core::f32::consts::PI;

/// FFT size.
pub const N: usize = 1024;
/// Widest line.
pub const WIDTH_MAX: usize = 512;
const TAPS: usize = 63;

/// Settings.
#[derive(Clone, Copy, Debug)]
pub struct Config {
    /// Audio sample rate, Hz (8000..=48000).
    pub rate: u32,
    /// Span shown, 0 Hz to this (500..=rate / 2).
    pub span_hz: u32,
    /// Columns a line (16..=512).
    pub width: usize,
    /// Level shown as 255, dB relative to a full-scale sine (-40..=20).
    pub top_db: i32,
    /// dB from 255 down to 0 (20..=120).
    pub range_db: i32,
    /// Lines averaged (1 = none, up to 32).
    pub avg: u32,
}

/// The scope. About 17 kB; keep it in static memory.
pub struct Scope {
    c: Config,
    d: u32,
    rate_d: f32,
    taps: [f32; TAPS],
    hist: [f32; TAPS],
    hpos: usize,
    dcount: u32,
    buf: [f32; N],
    fill: usize,
    window: [f32; N],
    re: [f32; N],
    im: [f32; N],
    avg_db: [f32; WIDTH_MAX],
    primed: bool,
    line: [u8; WIDTH_MAX],
    fresh: bool,
    lines: u32,
}

fn sinc(x: f32) -> f32 {
    if x.abs() < 1e-6 {
        1.0
    } else {
        libm::sinf(PI * x) / (PI * x)
    }
}

/// In-place radix-2 FFT (decimation in time).
fn fft(re: &mut [f32; N], im: &mut [f32; N]) {
    let bits = N.trailing_zeros();
    for i in 0..N {
        let j = (i.reverse_bits() >> (usize::BITS - bits)) & (N - 1);
        if j > i {
            re.swap(i, j);
            im.swap(i, j);
        }
    }
    let mut len = 2;
    while len <= N {
        let ang = -2.0 * PI / len as f32;
        let (ws, wc) = (libm::sinf(ang), libm::cosf(ang));
        let mut i = 0;
        while i < N {
            let (mut wr, mut wi) = (1.0f32, 0.0f32);
            for k in 0..len / 2 {
                let a = i + k;
                let b = a + len / 2;
                let (Some(&br), Some(&bi)) = (re.get(b), im.get(b)) else {
                    return;
                };
                let (Some(&ar), Some(&ai)) = (re.get(a), im.get(a)) else {
                    return;
                };
                let tr = br * wr - bi * wi;
                let ti = br * wi + bi * wr;
                if let (Some(x), Some(y)) = (re.get_mut(b), im.get_mut(b)) {
                    *x = ar - tr;
                    *y = ai - ti;
                }
                if let (Some(x), Some(y)) = (re.get_mut(a), im.get_mut(a)) {
                    *x = ar + tr;
                    *y = ai + ti;
                }
                let nwr = wr * wc - wi * ws;
                wi = wr * ws + wi * wc;
                wr = nwr;
            }
            i += len;
        }
        len *= 2;
    }
}

impl Scope {
    /// `None` if a setting is out of range.
    pub fn new(c: Config) -> Option<Self> {
        if !(8000..=48_000).contains(&c.rate)
            || !(500..=c.rate / 2).contains(&c.span_hz)
            || !(16..=WIDTH_MAX).contains(&c.width)
            || !(-40..=20).contains(&c.top_db)
            || !(20..=120).contains(&c.range_db)
            || !(1..=32).contains(&c.avg)
        {
            return None;
        }
        // Decimate as far as the low-pass allows: it must be flat to the
        // span and stop (Blackman, about 5.5 x rate / taps wide) before
        // the decimated rate minus the span, which would fold into it.
        let tw = 5.5 * c.rate as f32 / TAPS as f32;
        let d = (c.rate as f32 / (2.0 * c.span_hz as f32 + tw)).max(1.0) as u32;
        let d = d.clamp(1, 16);
        let mut s = Scope {
            c,
            d,
            rate_d: c.rate as f32 / d as f32,
            taps: [0.0; TAPS],
            hist: [0.0; TAPS],
            hpos: 0,
            dcount: 0,
            buf: [0.0; N],
            fill: 0,
            window: [0.0; N],
            re: [0.0; N],
            im: [0.0; N],
            avg_db: [0.0; WIDTH_MAX],
            primed: false,
            line: [0; WIDTH_MAX],
            fresh: false,
            lines: 0,
        };
        // Low-pass at half the decimated rate, Blackman window (none if d = 1).
        if d > 1 {
            let fc = 0.5 / d as f32;
            let mid = (TAPS - 1) as f32 / 2.0;
            let mut sum = 0.0;
            for (k, t) in s.taps.iter_mut().enumerate() {
                let x = k as f32 - mid;
                let ph = 2.0 * PI * k as f32 / (TAPS - 1) as f32;
                let w = 0.42 - 0.5 * libm::cosf(ph) + 0.08 * libm::cosf(2.0 * ph);
                *t = 2.0 * fc * sinc(2.0 * fc * x) * w;
                sum += *t;
            }
            for t in s.taps.iter_mut() {
                *t /= sum;
            }
        }
        // Hann window, scaled so a full-scale sine reads 0 dB.
        let mut wsum = 0.0;
        for (k, w) in s.window.iter_mut().enumerate() {
            *w = 0.5 - 0.5 * libm::cosf(2.0 * PI * k as f32 / N as f32);
            wsum += *w;
        }
        let g = 2.0 / wsum;
        for w in s.window.iter_mut() {
            *w *= g;
        }
        Some(s)
    }

    /// The settings.
    pub fn config(&self) -> Config {
        self.c
    }

    /// The audio frequency at the centre of column `col`, Hz.
    pub fn column_hz(&self, col: usize) -> u32 {
        ((col as u64 * 2 + 1) * self.c.span_hz as u64 / (2 * self.c.width as u64)) as u32
    }

    /// Lines made so far.
    pub fn lines(&self) -> u32 {
        self.lines
    }

    /// Audio in (signed 16-bit mono at the configured rate).
    pub fn push(&mut self, x: &[i16]) {
        for &v in x {
            self.sample(v as f32 * (1.0 / 32768.0));
        }
    }

    /// The newest line (`width` values) if one was made since the last
    /// call; for a waterfall, call after every push.
    pub fn read_line(&mut self, out: &mut [u8]) -> Option<usize> {
        if !self.fresh {
            return None;
        }
        self.fresh = false;
        let n = self.c.width.min(out.len());
        out.get_mut(..n)?.copy_from_slice(self.line.get(..n)?);
        Some(n)
    }

    fn sample(&mut self, x: f32) {
        let y = if self.d == 1 {
            x
        } else {
            if let Some(h) = self.hist.get_mut(self.hpos) {
                *h = x;
            }
            self.hpos = (self.hpos + 1) % TAPS;
            self.dcount += 1;
            if self.dcount < self.d {
                return;
            }
            self.dcount = 0;
            let (new, old) = self.hist.split_at(self.hpos);
            self.taps
                .iter()
                .zip(old.iter().chain(new.iter()))
                .map(|(t, v)| t * v)
                .sum()
        };
        if let Some(b) = self.buf.get_mut(self.fill) {
            *b = y;
        }
        self.fill += 1;
        if self.fill == N {
            self.spectrum();
            // Keep the second half: half overlap.
            self.buf.copy_within(N / 2.., 0);
            self.fill = N / 2;
        }
    }

    fn spectrum(&mut self) {
        for ((r, i), (b, w)) in self
            .re
            .iter_mut()
            .zip(self.im.iter_mut())
            .zip(self.buf.iter().zip(self.window.iter()))
        {
            *r = b * w;
            *i = 0.0;
        }
        fft(&mut self.re, &mut self.im);
        let bin_hz = self.rate_d / N as f32;
        let a = 1.0 / self.c.avg as f32;
        let top = self.c.top_db as f32;
        let range = self.c.range_db as f32;
        for col in 0..self.c.width {
            let f0 = col as f32 * self.c.span_hz as f32 / self.c.width as f32;
            let f1 = (col + 1) as f32 * self.c.span_hz as f32 / self.c.width as f32;
            let b0 = libm::roundf(f0 / bin_hz) as usize;
            let b1 = (libm::roundf(f1 / bin_hz) as usize).max(b0 + 1).min(N / 2);
            let mut p = 0.0f32;
            for k in b0..b1 {
                if let (Some(r), Some(i)) = (self.re.get(k), self.im.get(k)) {
                    p = p.max(r * r + i * i);
                }
            }
            let db = 10.0 * libm::log10f(p.max(1e-20));
            if let Some(av) = self.avg_db.get_mut(col) {
                *av = if self.primed {
                    *av + (db - *av) * a
                } else {
                    db
                };
                let v = ((*av - (top - range)) / range * 255.0).clamp(0.0, 255.0);
                if let Some(l) = self.line.get_mut(col) {
                    *l = libm::roundf(v) as u8;
                }
            }
        }
        self.primed = true;
        self.fresh = true;
        self.lines = self.lines.wrapping_add(1);
    }
}
