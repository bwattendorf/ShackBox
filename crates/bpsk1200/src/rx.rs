//! 1200 bit/s BPSK audio to AX.25 frames.
//!
//! The chain, for one signal near a chosen audio frequency:
//! 1. A fixed oscillator at the chosen centre mixes the audio to complex
//!    baseband; a windowed-sinc low-pass (+-1900 Hz) filters it and keeps
//!    one point in `d`, so the baseband runs at 8 to 12 kHz (6.7 to 10
//!    points a symbol).
//! 2. A second, tracking oscillator (the carrier loop) turns the baseband
//!    by the remaining frequency and phase error, then a matched filter
//!    one symbol long (the transmitted symbol is taken as rectangular).
//! 3. Acquiring: a frequency-locked loop on the squared matched-filter
//!    output (squaring removes the BPSK modulation and leaves a line at
//!    twice the error; its phase step over half a symbol gives the error),
//!    which works up to [`PULL_IN_HZ`] away and moves nothing on noise
//!    alone. When the square is steady and the error under 8 Hz, a
//!    second-order Costas loop (I x Q, normalised by the average power)
//!    takes over and follows the phase and a Doppler that moves the
//!    carrier by up to about 300 Hz a second (loop 40 Hz; 500 Hz a second
//!    at 80 Hz). A lock detector, (I^2 - Q^2) / (I^2 + Q^2) at the symbol
//!    points, sends it back to acquiring when the carrier is lost.
//!    Gardner symbol timing runs on the in-phase output with linear
//!    interpolation between points.
//! 4. Each symbol's sign is a level; the G3RUH descrambler (if on) and an
//!    NRZI decoder turn levels into bits; `aprs::hdlc` finds frames with a
//!    good FCS, which wait in a small queue.
//!
//! Receive only.

use crate::scramble::{Descrambler, NrziDecoder};
use crate::BAUD;
use aprs::hdlc;
use core::f32::consts::PI;

/// How far from the centre the carrier is searched for, Hz.
pub const PULL_IN_HZ: f32 = 600.0;
/// Low-pass edge before decimation, Hz.
const LP_HZ: f32 = 1900.0;
/// Low-pass taps.
const NT: usize = 64;
/// Longest matched filter (points a symbol at the highest baseband rate).
const MF_MAX: usize = 16;
/// Frames that can wait to be read.
pub const QUEUE: usize = 4;
/// Longest frame, FCS removed.
pub const FRAME_MAX: usize = hdlc::RX_MAX;

/// Counts for a status display.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Counts {
    /// Symbols decided.
    pub symbols: u32,
    /// Frames with a good FCS.
    pub frames: u32,
    /// Good frames dropped because the queue was full.
    pub dropped: u32,
    /// Times the carrier loop gained lock.
    pub locks: u32,
}

#[derive(Clone, Copy)]
struct Slot {
    len: usize,
    buf: [u8; FRAME_MAX],
}

/// The receiver. About 3 kB (3008 bytes on the PC); keep it in static memory.
pub struct Receiver {
    rate: u32,
    d: u32,
    fs: f32,
    centre: f32,
    scrambled: bool,
    // Fixed mixer (a rotator, renormalised now and then).
    osc_re: f32,
    osc_im: f32,
    step_re: f32,
    step_im: f32,
    renorm: u32,
    // Low-pass and decimation.
    taps: [f32; NT],
    h_re: [f32; NT],
    h_im: [f32; NT],
    hpos: usize,
    dcount: u32,
    // Carrier loop.
    nco_ph: f32,
    nco_f: f32,
    max_f: f32,
    kp: f32,
    ki: f32,
    pavg: f32,
    fll_re: f32,
    fll_im: f32,
    // Squared points half a symbol back (the frequency detector's lag).
    zl_re: [f32; MF_MAX],
    zl_im: [f32; MF_MAX],
    zl_len: usize,
    zl_pos: usize,
    fll_count: u32,
    fll_abs: f32,
    coh_re: f32,
    coh_im: f32,
    coh_abs: f32,
    hand_over: f32,
    lock: f32,
    locked: bool,
    // Matched filter.
    mf_re: [f32; MF_MAX],
    mf_im: [f32; MF_MAX],
    mf_len: usize,
    mf_pos: usize,
    mf_sum_re: f32,
    mf_sum_im: f32,
    // Symbol timing.
    tph: f32,
    tstep: f32,
    y_prev: f32,
    q_prev: f32,
    y_mid: f32,
    y_last: f32,
    // Bits and frames.
    desc: Descrambler,
    nrzi: NrziDecoder,
    hdlc: hdlc::Receiver,
    q: [Slot; QUEUE],
    q_head: usize,
    q_n: usize,
    counts: Counts,
}

fn sinc(x: f32) -> f32 {
    if x.abs() < 1e-6 {
        1.0
    } else {
        libm::sinf(PI * x) / (PI * x)
    }
}

impl Receiver {
    /// A receiver for audio at `rate` Hz (8000, 12000, 16000, 24000 or
    /// 48000) with the carrier near `centre_hz` (between 1000 Hz and
    /// rate/2 - 1900 Hz). `scrambled`: G3RUH descrambling on (most
    /// satellites) or off (plain NRZI). `None` if refused.
    pub fn new(rate: u32, centre_hz: u32, scrambled: bool) -> Option<Self> {
        let d = match rate {
            8000 | 12000 | 16000 => 1,
            24000 => 2,
            48000 => 4,
            _ => return None,
        };
        if centre_hz < 1000 || centre_hz + 1900 > rate / 2 {
            return None;
        }
        let fs = (rate / d) as f32;
        let mut r = Receiver {
            rate,
            d,
            fs,
            centre: centre_hz as f32,
            scrambled,
            osc_re: 1.0,
            osc_im: 0.0,
            step_re: 1.0,
            step_im: 0.0,
            renorm: 0,
            taps: [0.0; NT],
            h_re: [0.0; NT],
            h_im: [0.0; NT],
            hpos: 0,
            dcount: 0,
            nco_ph: 0.0,
            nco_f: 0.0,
            max_f: 2.0 * PI * PULL_IN_HZ / fs,
            kp: 0.0,
            ki: 0.0,
            pavg: 0.0,
            fll_re: 0.0,
            fll_im: 0.0,
            zl_re: [0.0; MF_MAX],
            zl_im: [0.0; MF_MAX],
            zl_len: 1,
            zl_pos: 0,
            fll_count: 0,
            fll_abs: 0.0,
            coh_re: 0.0,
            coh_im: 0.0,
            coh_abs: 0.0,
            hand_over: 2.0 * PI * 8.0 / fs,
            lock: 0.0,
            locked: false,
            mf_re: [0.0; MF_MAX],
            mf_im: [0.0; MF_MAX],
            mf_len: 1,
            mf_pos: 0,
            mf_sum_re: 0.0,
            mf_sum_im: 0.0,
            tph: 0.0,
            tstep: BAUD as f32 / fs,
            y_prev: 0.0,
            q_prev: 0.0,
            y_mid: 0.0,
            y_last: 0.0,
            desc: Descrambler::new(),
            nrzi: NrziDecoder::new(),
            hdlc: hdlc::Receiver::new(),
            q: [Slot {
                len: 0,
                buf: [0; FRAME_MAX],
            }; QUEUE],
            q_head: 0,
            q_n: 0,
            counts: Counts::default(),
        };
        // Low-pass: Hamming-windowed sinc, unity gain at 0 Hz.
        let fc = LP_HZ / rate as f32;
        let mid = (NT - 1) as f32 / 2.0;
        let mut sum = 0.0;
        for (k, t) in r.taps.iter_mut().enumerate() {
            let x = k as f32 - mid;
            let w = 0.54 - 0.46 * libm::cosf(2.0 * PI * k as f32 / (NT - 1) as f32);
            *t = 2.0 * fc * sinc(2.0 * fc * x) * w;
            sum += *t;
        }
        if sum > 0.0 {
            for t in r.taps.iter_mut() {
                *t /= sum;
            }
        }
        let w = -2.0 * PI * r.centre / rate as f32;
        r.step_re = libm::cosf(w);
        r.step_im = libm::sinf(w);
        let sps = fs / BAUD as f32;
        r.mf_len = ((sps + 0.5) as usize).clamp(1, MF_MAX);
        r.zl_len = (r.mf_len / 2).max(1);
        r.set_loop_bw(40);
        Some(r)
    }

    /// Carrier loop noise bandwidth in Hz (10..200; default 40). Wider
    /// follows a faster Doppler change, narrower copes with more noise.
    pub fn set_loop_bw(&mut self, hz: u32) {
        let bn = hz.clamp(10, 200) as f32;
        let zeta = 0.707_f32;
        let wn = 2.0 * bn / (zeta + 1.0 / (4.0 * zeta));
        let t = 1.0 / self.fs;
        self.kp = 2.0 * zeta * wn * t;
        self.ki = (wn * t) * (wn * t);
    }

    /// Start again (the loops and the frame queue are cleared; the
    /// settings are kept).
    pub fn reset(&mut self) {
        if let Some(mut r) = Receiver::new(self.rate, self.centre as u32, self.scrambled) {
            r.kp = self.kp;
            r.ki = self.ki;
            *self = r;
        }
    }

    /// True while the carrier loop holds the carrier.
    pub fn locked(&self) -> bool {
        self.locked
    }

    /// The carrier's offset from the centre the loop has found, Hz
    /// (positive: the signal is above the centre).
    pub fn offset_hz(&self) -> f32 {
        self.nco_f * self.fs / (2.0 * PI)
    }

    /// Counts so far.
    pub fn counts(&self) -> Counts {
        self.counts
    }

    /// Frames waiting to be read.
    pub fn frames_waiting(&self) -> usize {
        self.q_n
    }

    /// Copy the oldest waiting frame (address field first, FCS removed)
    /// into `out` and return its length; `None` if no frame waits. A frame
    /// longer than `out` is cut to fit.
    pub fn read_frame(&mut self, out: &mut [u8]) -> Option<usize> {
        if self.q_n == 0 {
            return None;
        }
        let slot = self.q.get(self.q_head)?;
        let n = slot.len.min(out.len());
        out.get_mut(..n)?.copy_from_slice(slot.buf.get(..n)?);
        self.q_head = (self.q_head + 1) % QUEUE;
        self.q_n -= 1;
        Some(n)
    }

    /// Audio in (signed 16-bit mono at the rate given to `new`).
    pub fn push(&mut self, x: &[i16]) {
        for &s in x {
            self.sample(s as f32 * (1.0 / 32768.0));
        }
    }

    fn sample(&mut self, x: f32) {
        // Fixed mixer.
        let re = x * self.osc_re;
        let im = x * self.osc_im;
        let o_re = self.osc_re * self.step_re - self.osc_im * self.step_im;
        let o_im = self.osc_re * self.step_im + self.osc_im * self.step_re;
        self.osc_re = o_re;
        self.osc_im = o_im;
        self.renorm += 1;
        if self.renorm >= 512 {
            self.renorm = 0;
            let g = 1.5 - 0.5 * (o_re * o_re + o_im * o_im);
            self.osc_re *= g;
            self.osc_im *= g;
        }
        if let (Some(a), Some(b)) = (self.h_re.get_mut(self.hpos), self.h_im.get_mut(self.hpos)) {
            *a = re;
            *b = im;
        }
        self.hpos = (self.hpos + 1) % NT;
        self.dcount += 1;
        if self.dcount < self.d {
            return;
        }
        self.dcount = 0;
        // Low-pass at the decimated rate (x2: the mixer halves the level).
        let mut acc_re = 0.0;
        let mut acc_im = 0.0;
        // Oldest point first: the ring's write position onwards, then the start.
        let (re_new, re_old) = self.h_re.split_at(self.hpos);
        let (im_new, im_old) = self.h_im.split_at(self.hpos);
        let ring_re = re_old.iter().chain(re_new.iter());
        let ring_im = im_old.iter().chain(im_new.iter());
        for ((t, a), b) in self.taps.iter().zip(ring_re).zip(ring_im) {
            acc_re += t * a;
            acc_im += t * b;
        }
        self.baseband(2.0 * acc_re, 2.0 * acc_im);
    }

    fn baseband(&mut self, re: f32, im: f32) {
        // Tracking oscillator.
        let (s, c) = (libm::sinf(self.nco_ph), libm::cosf(self.nco_ph));
        let w_re = re * c + im * s;
        let w_im = im * c - re * s;

        // Matched filter (one symbol long).
        let old_re = self.mf_re.get(self.mf_pos).copied().unwrap_or(0.0);
        let old_im = self.mf_im.get(self.mf_pos).copied().unwrap_or(0.0);
        if let (Some(a), Some(b)) = (
            self.mf_re.get_mut(self.mf_pos),
            self.mf_im.get_mut(self.mf_pos),
        ) {
            *a = w_re;
            *b = w_im;
        }
        self.mf_pos = (self.mf_pos + 1) % self.mf_len;
        self.mf_sum_re += w_re - old_re;
        self.mf_sum_im += w_im - old_im;
        if self.mf_pos == 0 {
            // Stop rounding errors building up in the running sums.
            self.mf_sum_re = self.mf_re.iter().take(self.mf_len).sum();
            self.mf_sum_im = self.mf_im.iter().take(self.mf_len).sum();
        }
        let i = self.mf_sum_re;
        let q = self.mf_sum_im;

        // Acquiring: a frequency-locked loop on the squared matched-filter
        // output (the oscillator only turns at its set frequency, so the
        // measured beat is the whole error). Squaring removes the BPSK
        // modulation; the phase step of the square is twice the error.
        let z_re = i * i - q * q;
        let z_im = 2.0 * i * q;
        if !self.locked {
            let o_re = self.zl_re.get(self.zl_pos).copied().unwrap_or(0.0);
            let o_im = self.zl_im.get(self.zl_pos).copied().unwrap_or(0.0);
            let p_re = z_re * o_re + z_im * o_im;
            let p_im = z_im * o_re - z_re * o_im;
            self.fll_re += p_re;
            self.fll_im += p_im;
            self.fll_abs += libm::sqrtf(p_re * p_re + p_im * p_im);
            self.coh_re += z_re;
            self.coh_im += z_im;
            self.coh_abs += libm::sqrtf(z_re * z_re + z_im * z_im);
            self.fll_count += 1;
            // 16 symbols: about 13 ms.
            if self.fll_count >= 16 * self.mf_len as u32 {
                // A steady phase step means a carrier; noise alone gives
                // steps all round the circle and moves nothing.
                let steady = libm::sqrtf(self.fll_re * self.fll_re + self.fll_im * self.fll_im)
                    / self.fll_abs.max(1e-20);
                if steady > 0.3 {
                    let err = libm::atan2f(self.fll_im, self.fll_re) / (2.0 * self.zl_len as f32);
                    self.nco_f = (self.nco_f + 0.7 * err).clamp(-self.max_f, self.max_f);
                    // A steady square (its phase still over the window)
                    // and a small error: hand over to the Costas loop.
                    let coh = libm::sqrtf(self.coh_re * self.coh_re + self.coh_im * self.coh_im)
                        / self.coh_abs.max(1e-20);
                    if coh > 0.6 && err.abs() < self.hand_over {
                        self.locked = true;
                        self.lock = 0.5;
                        self.counts.locks = self.counts.locks.wrapping_add(1);
                    }
                }
                self.fll_re = 0.0;
                self.fll_im = 0.0;
                self.fll_abs = 0.0;
                self.coh_re = 0.0;
                self.coh_im = 0.0;
                self.coh_abs = 0.0;
                self.fll_count = 0;
            }
        }
        if let (Some(a), Some(b)) = (
            self.zl_re.get_mut(self.zl_pos),
            self.zl_im.get_mut(self.zl_pos),
        ) {
            *a = z_re;
            *b = z_im;
        }
        self.zl_pos = (self.zl_pos + 1) % self.zl_len;

        // Tracking: a second-order Costas loop.
        let p = i * i + q * q;
        self.pavg += (p - self.pavg) * 0.002;
        if self.locked && self.pavg > 1e-12 {
            let e = (i * q / self.pavg).clamp(-1.0, 1.0);
            self.nco_f = (self.nco_f + self.ki * e).clamp(-self.max_f, self.max_f);
            self.nco_ph += self.nco_f + self.kp * e;
        } else {
            self.nco_ph += self.nco_f;
        }
        if self.nco_ph > PI {
            self.nco_ph -= 2.0 * PI;
        } else if self.nco_ph < -PI {
            self.nco_ph += 2.0 * PI;
        }

        // Symbol timing (Gardner), linear interpolation.
        let before = self.tph;
        self.tph += self.tstep;
        if before < 0.5 && self.tph >= 0.5 {
            let f = (0.5 - before) / self.tstep;
            self.y_mid = self.y_prev + f * (i - self.y_prev);
        }
        if self.tph >= 1.0 {
            let f = (1.0 - before) / self.tstep;
            let y = self.y_prev + f * (i - self.y_prev);
            let yq = self.q_prev + f * (q - self.q_prev);
            self.tph -= 1.0;
            if self.pavg > 1e-12 {
                let e = ((self.y_last - y) * self.y_mid / self.pavg).clamp(-1.0, 1.0);
                self.tph -= 0.02 * e;
            }
            self.y_last = y;
            self.symbol(y, yq);
        }
        self.y_prev = i;
        self.q_prev = q;
    }

    fn symbol(&mut self, y: f32, yq: f32) {
        self.counts.symbols = self.counts.symbols.wrapping_add(1);
        // Lock detector: (I^2 - Q^2) / (I^2 + Q^2) is near 1 when the
        // carrier is held and near 0 for noise or a spinning phase.
        let p = y * y + yq * yq;
        if p > 1e-12 {
            self.lock += ((y * y - yq * yq) / p - self.lock) * (1.0 / 32.0);
        }
        if self.locked && self.lock < 0.2 {
            // Lost it: search again from here.
            self.locked = false;
        }
        let level = (y > 0.0) as u8;
        let l = if self.scrambled {
            self.desc.push(level)
        } else {
            level
        };
        let bit = self.nrzi.push(l);
        if let Some(n) = self.hdlc.push(bit) {
            self.counts.frames = self.counts.frames.wrapping_add(1);
            if self.q_n >= QUEUE {
                self.counts.dropped = self.counts.dropped.wrapping_add(1);
                return;
            }
            let at = (self.q_head + self.q_n) % QUEUE;
            if let (Some(slot), Some(src)) = (self.q.get_mut(at), self.hdlc.frame().get(..n)) {
                if let Some(dst) = slot.buf.get_mut(..n) {
                    dst.copy_from_slice(src);
                    slot.len = n;
                    self.q_n += 1;
                }
            }
        }
    }
}
