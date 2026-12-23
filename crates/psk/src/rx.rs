//! PSK audio to text.
//!
//! The chain, for one signal near a chosen audio frequency:
//! 1. Mix to baseband with an oscillator at `centre + afc`, then a
//!    triangular (two-boxcar) filter and decimation to 16 points a symbol.
//! 2. A capture filter about +-(50 Hz + 1.5 baud) wide feeds the coarse
//!    AFC: the signal squared loses its BPSK modulation and becomes a line
//!    at twice the frequency error, measured from the phase step between
//!    points. This pulls a signal up to about 50 Hz away into the matched
//!    filter.
//! 3. A receive filter: the transmitted symbol is a raised-cosine pulse
//!    two symbols long (G3PLX's cosine shaping). The filter is a raised
//!    cosine 1.5 symbols long: in the noise tests it gave clearly fewer
//!    errors than the exact matched filter (2 symbols), whose overlap
//!    with the neighbouring symbols costs more than its extra noise
//!    rejection gains (PSK31 at -10 dB in 2500 Hz: 4 % against 12 %).
//! 4. Symbol timing: the matched filter's output dips at every reversal;
//!    the average level at each of the 16 points of a symbol is kept and
//!    the peak of its first harmonic is the symbol centre. A centre that
//!    wraps round the symbol takes one symbol extra or one fewer, so a
//!    slow or fast clock keeps its place.
//! 5. Differential detection: the product of a symbol and the one before;
//!    a negative real part is a reversal, a 0 bit. The squared product's
//!    angle gives the fine AFC.
//! 6. Squelch: the average of cos(2 x phase step) is 1 for a clean signal
//!    and about 0 for noise; text is printed only while it is high.

use crate::varicode::Decoder;
use crate::Mode;
use core::f32::consts::PI;

/// Points a symbol after decimation.
const P: usize = 16;
/// Receive filter length: a raised cosine 1.5 symbols long (see push).
const MF: usize = 3 * P / 2;
/// Capture filter length.
const CF: usize = 33;
/// Longest first-stage history: 2 x (48000 / 31.25 / 16).
const HMAX: usize = 192;
/// Strobe ring (decimated points kept).
const ZR: usize = 64;
/// Characters waiting to be read.
pub const OUT: usize = 256;

/// Symbols in the quick quality average.
const QUICK_N: f32 = 12.0;
/// Quick average that opens the squelch by itself.
const QUICK_OPEN: f32 = 0.75;
/// Quick average that keeps it open.
const QUICK_HOLD: f32 = 0.5;

/// The farthest the AFC moves from the centre it was given, Hz.
pub const AFC_RANGE: f32 = 60.0;

/// A complex number.
#[derive(Clone, Copy, Debug, Default, PartialEq)]
pub struct C {
    pub re: f32,
    pub im: f32,
}

impl C {
    const ZERO: C = C { re: 0.0, im: 0.0 };
    fn mul(self, o: C) -> C {
        C {
            re: self.re * o.re - self.im * o.im,
            im: self.re * o.im + self.im * o.re,
        }
    }
    fn conj(self) -> C {
        C {
            re: self.re,
            im: -self.im,
        }
    }
    fn scale(self, k: f32) -> C {
        C {
            re: self.re * k,
            im: self.im * k,
        }
    }
    fn add(self, o: C) -> C {
        C {
            re: self.re + o.re,
            im: self.im + o.im,
        }
    }
    fn norm2(self) -> f32 {
        self.re * self.re + self.im * self.im
    }
    fn arg(self) -> f32 {
        libm::atan2f(self.im, self.re)
    }
}

/// Counts for a quality display.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    pub symbols: u32,
    pub chars: u32,
    /// Varicode patterns not in the table, while open.
    pub bad_codes: u32,
    /// Symbols added or dropped by the timing.
    pub slips: u32,
    /// Characters dropped because nobody read them.
    pub lost: u32,
}

/// The receiver.
pub struct Receiver {
    mode: Mode,
    rate: u32,
    d: usize,
    fs_d: f32,
    centre: f32,
    afc: f32,
    lo: f32,
    // first stage
    hist: [C; HMAX],
    hpos: usize,
    tri: [f32; HMAX],
    tri_n: usize,
    phase_in: usize,
    // capture and matched filters
    cap_h: [f32; CF],
    cap_x: [C; CF],
    mf_h: [f32; MF],
    mf_x: [C; MF],
    xpos_c: usize,
    xpos_m: usize,
    // coarse AFC
    w_prev: C,
    acc: C,
    // timing
    bins: [f32; P],
    zr: [C; ZR],
    m: u32,
    last: Option<u32>,
    prev_z: C,
    // detection
    quality: f32,
    /// A quicker average of the same, for a fast start on a strong signal.
    quick: f32,
    sq_open: f32,
    open: bool,
    vd: Decoder,
    out: [u8; OUT],
    oh: usize,
    ol: usize,
    stats: Stats,
}

impl Receiver {
    /// A receiver for `mode` at `rate` Hz (8000, 12000, 16000, 24000 or
    /// 48000), listening at `centre_hz`. `None` if refused.
    pub fn new(mode: Mode, rate: u32, centre_hz: u32) -> Option<Self> {
        let sps = mode.symbol_samples(rate)? as usize;
        let d = sps / P;
        if d * 2 > HMAX || d == 0 {
            return None;
        }
        let fs_d = mode.baud() * P as f32;
        let mut r = Receiver {
            mode,
            rate,
            d,
            fs_d,
            centre: 0.0,
            afc: 0.0,
            lo: 0.0,
            hist: [C::ZERO; HMAX],
            hpos: 0,
            tri: [0.0; HMAX],
            tri_n: 2 * d - 1,
            phase_in: 0,
            cap_h: [0.0; CF],
            cap_x: [C::ZERO; CF],
            mf_h: [0.0; MF],
            mf_x: [C::ZERO; MF],
            xpos_c: 0,
            xpos_m: 0,
            w_prev: C::ZERO,
            acc: C::ZERO,
            bins: [0.0; P],
            zr: [C::ZERO; ZR],
            m: 0,
            last: None,
            prev_z: C::ZERO,
            quality: 0.0,
            quick: 0.0,
            sq_open: 0.45,
            open: false,
            vd: Decoder::new(),
            out: [0; OUT],
            oh: 0,
            ol: 0,
            stats: Stats::default(),
        };
        if !r.retune(centre_hz) {
            return None;
        }
        // Triangle of 2d-1 taps, unit DC gain.
        let mut s = 0.0;
        for i in 0..r.tri_n {
            let v = (d - (i as isize - (d as isize - 1)).unsigned_abs()) as f32;
            r.tri[i] = v;
            s += v;
        }
        for v in r.tri[..r.tri_n].iter_mut() {
            *v /= s;
        }
        // Capture: Hamming-windowed sinc, cutoff 50 Hz + 1.5 baud.
        let fc = ((AFC_RANGE + 1.5 * mode.baud()) / fs_d).min(0.45);
        let mut s = 0.0;
        for (i, h) in r.cap_h.iter_mut().enumerate() {
            let k = i as f32 - (CF as f32 - 1.0) / 2.0;
            let sinc = if k == 0.0 {
                2.0 * fc
            } else {
                libm::sinf(2.0 * PI * fc * k) / (PI * k)
            };
            let w = 0.54 - 0.46 * libm::cosf(2.0 * PI * i as f32 / (CF as f32 - 1.0));
            *h = sinc * w;
            s += *h;
        }
        for h in r.cap_h.iter_mut() {
            *h /= s;
        }
        // Receive filter: a raised cosine 1.5 symbols long.
        let mut s = 0.0;
        for (i, h) in r.mf_h.iter_mut().enumerate() {
            *h = 0.5 - 0.5 * libm::cosf(2.0 * PI * (i as f32 + 0.5) / MF as f32);
            s += *h;
        }
        for h in r.mf_h.iter_mut() {
            *h /= s;
        }
        Some(r)
    }

    /// The mode.
    pub fn mode(&self) -> Mode {
        self.mode
    }

    /// Listen at a new audio frequency; the AFC starts again from 0. False
    /// (nothing changed) outside 100 Hz .. rate/2 - 200 Hz.
    pub fn retune(&mut self, centre_hz: u32) -> bool {
        if centre_hz < 100 || centre_hz + 200 > self.rate / 2 {
            return false;
        }
        self.centre = centre_hz as f32;
        self.afc = 0.0;
        self.acc = C::ZERO;
        self.open = false;
        self.quality = 0.0;
        self.quick = 0.0;
        self.vd.reset();
        true
    }

    /// Squelch level: the quality (0.0..1.0) above which text prints. The
    /// default 0.45 printed nothing on 40 minutes of white noise per mode
    /// (tests/probe.rs: the highest noise reading was 0.35; the quick
    /// average, which opens at 0.75 by itself, reached 0.64).
    pub fn set_squelch(&mut self, level: f32) {
        self.sq_open = level.clamp(0.0, 1.0);
    }

    /// The squelch level.
    pub fn squelch(&self) -> f32 {
        self.sq_open
    }

    /// The AFC's correction, Hz (positive: the signal is above the centre).
    pub fn afc_hz(&self) -> f32 {
        self.afc
    }

    /// Signal quality, 0 (noise) .. 1 (clean).
    pub fn quality(&self) -> f32 {
        self.quality
    }

    /// The quick (12-symbol) quality average.
    pub fn quick(&self) -> f32 {
        self.quick
    }

    /// Whether the squelch is open.
    pub fn open(&self) -> bool {
        self.open
    }

    /// Counts since `new`.
    pub fn stats(&self) -> Stats {
        self.stats
    }

    /// Audio in.
    pub fn push(&mut self, x: &[i16]) {
        let mut step = (self.centre + self.afc) / self.rate as f32;
        for &s in x {
            let v = s as f32 * (1.0 / 32768.0);
            let a = 2.0 * PI * self.lo;
            let bb = C {
                re: v * libm::cosf(a),
                im: -v * libm::sinf(a),
            };
            self.lo += step;
            if self.lo >= 1.0 {
                self.lo -= 1.0;
            }
            self.hist[self.hpos] = bb;
            self.hpos = (self.hpos + 1) % HMAX;
            self.phase_in += 1;
            if self.phase_in == self.d {
                self.phase_in = 0;
                let mut y = C::ZERO;
                for k in 0..self.tri_n {
                    let idx = (self.hpos + HMAX - 1 - k) % HMAX;
                    y = y.add(self.hist[idx].scale(self.tri[k]));
                }
                // 2x: the mixer halves a real signal.
                self.decimated(y.scale(2.0));
                step = (self.centre + self.afc) / self.rate as f32;
            }
        }
    }

    fn decimated(&mut self, y: C) {
        // Capture filter and coarse AFC.
        self.cap_x[self.xpos_c] = y;
        self.mf_x[self.xpos_m] = y;
        let mut c = C::ZERO;
        for k in 0..CF {
            c = c.add(self.cap_x[(self.xpos_c + CF - k) % CF].scale(self.cap_h[k]));
        }
        let mut z = C::ZERO;
        for k in 0..MF {
            z = z.add(self.mf_x[(self.xpos_m + MF - k) % MF].scale(self.mf_h[k]));
        }
        self.xpos_c = (self.xpos_c + 1) % CF;
        self.xpos_m = (self.xpos_m + 1) % MF;
        let w = c.mul(c);
        let p = w.mul(self.w_prev.conj());
        self.w_prev = w;
        let b = 0.02;
        self.acc = self.acc.scale(1.0 - b).add(p.scale(b));

        // Timing profile.
        let ph = (self.m % P as u32) as usize;
        let mag = libm::sqrtf(z.norm2());
        let a = 0.08;
        self.bins[ph] = self.bins[ph] * (1.0 - a) + a * mag;
        self.zr[(self.m % ZR as u32) as usize] = z;
        if ph == P - 1 {
            self.window_end();
        }
        self.m = self.m.wrapping_add(1);
    }

    fn window_end(&mut self) {
        // Coarse AFC, once a symbol, gentler while locked.
        if self.acc.norm2() > 0.0 {
            let err = self.acc.arg() / (2.0 * PI) * self.fs_d / 2.0;
            let g = if self.open { 0.01 } else { 0.08 };
            self.set_afc(self.afc + g * err);
        }
        // Symbol centre from the timing profile's first harmonic.
        let mut s = C::ZERO;
        for (p, &b) in self.bins.iter().enumerate() {
            let a = -2.0 * PI * p as f32 / P as f32;
            s = s.add(C {
                re: b * libm::cosf(a),
                im: b * libm::sinf(a),
            });
        }
        let mut c = -s.arg() / (2.0 * PI) * P as f32;
        if c < 0.0 {
            c += P as f32;
        }
        let idx = ((c + 0.5) as u32) % P as u32;
        let start = self.m.wrapping_sub(P as u32 - 1);
        let t = start.wrapping_add(idx);
        match self.last {
            None => self.strobe(t),
            Some(l) => {
                let gap = t.wrapping_sub(l);
                if gap < (P / 2) as u32 || gap > u32::MAX / 2 {
                    self.stats.slips += 1;
                } else if gap > (3 * P / 2) as u32 {
                    self.stats.slips += 1;
                    self.strobe(l.wrapping_add(P as u32));
                    self.strobe(t);
                } else {
                    self.strobe(t);
                }
            }
        }
    }

    fn set_afc(&mut self, v: f32) {
        self.afc = v.clamp(-AFC_RANGE, AFC_RANGE);
    }

    fn strobe(&mut self, t: u32) {
        self.last = Some(t);
        let z = self.zr[(t % ZR as u32) as usize];
        let d = z.mul(self.prev_z.conj());
        self.prev_z = z;
        self.stats.symbols = self.stats.symbols.wrapping_add(1);
        let n = d.norm2();
        if n <= 0.0 {
            return;
        }
        let d2 = d.mul(d);
        let cos2 = d2.re / n;
        let g = 1.0 / 48.0;
        self.quality = self.quality * (1.0 - g) + g * cos2;
        let g = 1.0 / QUICK_N;
        self.quick = self.quick * (1.0 - g) + g * cos2;
        let was = self.open;
        // Open on the slow average, or at once on a clearly clean signal
        // (the quick average high); stay open until both have fallen.
        self.open = if was {
            self.quality > self.sq_open - 0.1 || self.quick > QUICK_HOLD
        } else {
            self.quality > self.sq_open || self.quick > QUICK_OPEN
        };
        if self.open {
            // Fine AFC: d^2's angle is twice the phase step from the error.
            let t_sym = 1.0 / self.mode.baud();
            let err = d2.arg() / (4.0 * PI * t_sym);
            self.set_afc(self.afc + 0.05 * err);
        }
        let bit = d.re > 0.0;
        if !self.open {
            self.vd.reset();
            return;
        }
        if !was {
            self.vd.reset();
        }
        let before = self.vd;
        match self.vd.push(bit) {
            Some(c) => self.emit(c),
            None => {
                // A finished pattern that was not a character.
                if !bit && before.pending_code() {
                    self.stats.bad_codes += 1;
                }
            }
        }
    }

    fn emit(&mut self, c: u8) {
        self.stats.chars = self.stats.chars.wrapping_add(1);
        let c = match c {
            b'\r' => return,
            b'\n' | 32..=126 => c,
            _ => return,
        };
        if self.ol == OUT {
            self.stats.lost += 1;
            return;
        }
        self.out[(self.oh + self.ol) % OUT] = c;
        self.ol += 1;
    }

    /// Take decoded text (printable ASCII and LF; CR dropped); returns
    /// how many bytes were written.
    pub fn read(&mut self, out: &mut [u8]) -> usize {
        let n = self.ol.min(out.len());
        for o in out[..n].iter_mut() {
            *o = self.out[self.oh];
            self.oh = (self.oh + 1) % OUT;
        }
        self.ol -= n;
        n
    }
}
