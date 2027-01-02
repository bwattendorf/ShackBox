//! FSK audio to text.
//!
//! Four narrow filters (a complex mixer and a low-pass of four poles on each,
//! steep enough for a contest: a station 400 Hz away may be 30 dB stronger)
//! measure the energy at the mark tone, the space tone, and two reference
//! frequencies on either side of the signal. The reference energy, smoothed
//! over about a second, is the noise level, the quieter side's (a strong
//! station on the other side is not noise): a tone counts as present when it
//! is [`DEFAULT_SQUELCH`] times above it.
//!
//! `d = (mark - space) / (mark + space)` runs from +1 (mark) to -1 (space).
//! A start bit is d crossing zero downwards after d has been solidly
//! positive; the crossing time, interpolated between samples, anchors the
//! rest of the character: the bits are read at fixed times after it, and the
//! next character starts again from its own start bit. A clock error
//! therefore only matters over the 7.5 bits of one character.
//!
//! A character is printed only if the start bit read as space, the stop bit
//! as mark, and the tones were present at every sample point.

use crate::baudot::{self, Shift, FIGS, LTRS};
use crate::Baud;

/// Tone energy over noise energy needed (about 9 dB) for a tone to count.
pub const DEFAULT_SQUELCH: f32 = 8.0;

/// Where in a bit to read it, from the start-bit crossing, in bits. The
/// crossing comes a little after the true edge (the filter takes time to
/// swing), and the filter has settled by two thirds into a bit.
const READ_AT: f32 = 0.65;
/// d must have been above this before a start bit counts.
const ARM_AT: f32 = 0.3;
/// Time constant of each pole of the tone filters, in bits, and the poles.
/// Measured against one pole of 0.14: reads 4 dB further into the noise, and
/// beside a station 30 dB stronger where one pole read nothing at 20.
const TAU_BITS: f32 = 0.10;
const POLES: usize = 4;
/// Time constant of the noise estimate, seconds.
const NOISE_TAU: f32 = 0.7;
/// Before this much audio has gone by nothing is decoded: the noise
/// estimate has not settled.
const SETTLE_S: f32 = 0.4;

#[derive(Clone, Copy)]
struct Chan {
    pc: f32,
    ps: f32,
    wc: f32,
    ws: f32,
    i: [f32; POLES],
    q: [f32; POLES],
}

impl Chan {
    const fn new() -> Self {
        Chan {
            pc: 1.0,
            ps: 0.0,
            wc: 1.0,
            ws: 0.0,
            i: [0.0; POLES],
            q: [0.0; POLES],
        }
    }

    fn tune(&mut self, hz: f32, rate: f32) {
        let w = 2.0 * core::f32::consts::PI * hz / rate;
        self.wc = libm::cosf(w);
        self.ws = libm::sinf(w);
    }

    /// Mix one sample down, filter, and return the energy.
    #[inline]
    fn step(&mut self, x: f32, a: f32) -> f32 {
        let (mut u, mut v) = (x * self.pc, -x * self.ps);
        for (i, q) in self.i.iter_mut().zip(self.q.iter_mut()) {
            *i += a * (u - *i);
            *q += a * (v - *q);
            (u, v) = (*i, *q);
        }
        let c = self.pc * self.wc - self.ps * self.ws;
        self.ps = self.pc * self.ws + self.ps * self.wc;
        self.pc = c;
        u * u + v * v
    }

    fn renorm(&mut self) {
        let n = libm::sqrtf(self.pc * self.pc + self.ps * self.ps);
        if n > 0.0 {
            self.pc /= n;
            self.ps /= n;
        }
    }
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum State {
    Idle,
    /// Reading a character.
    Frame,
}

/// Counts for a signal display and for judging a channel.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    pub chars: u32,
    /// Characters thrown away: bad start or stop bit, or a tone missing.
    pub dropped: u32,
}

pub struct Decoder {
    rate: f32,
    baud: Baud,
    bit: f32,
    a: f32,
    na: f32,
    squelch: f32,
    mark: Chan,
    space: Chan,
    ref_lo: Chan,
    ref_hi: Chan,
    noise_lo: f32,
    noise_hi: f32,
    noise_ready: bool,
    settle: u32,
    renorm_in: u32,
    d_prev: f32,
    armed: bool,
    state: State,
    /// Samples until the next bit is read.
    timer: f32,
    k: u8,
    bits: u8,
    all_present: bool,
    start_ok: bool,
    shift: Shift,
    usos: bool,
    present: bool,
    stats: Stats,
}

impl Decoder {
    /// A decoder for audio at `sample_rate` (8000 to 48000 Hz), mark tone
    /// `mark_hz`, space `shift_hz` away (below it if `reverse`).
    pub fn new(sample_rate: u32, baud: Baud, mark_hz: f32, shift_hz: f32, reverse: bool) -> Self {
        let mut d = Decoder {
            rate: sample_rate as f32,
            baud,
            bit: 0.0,
            a: 0.0,
            na: 0.0,
            squelch: DEFAULT_SQUELCH,
            mark: Chan::new(),
            space: Chan::new(),
            ref_lo: Chan::new(),
            ref_hi: Chan::new(),
            noise_lo: 0.0,
            noise_hi: 0.0,
            noise_ready: false,
            settle: 0,
            renorm_in: 0,
            d_prev: 0.0,
            armed: false,
            state: State::Idle,
            timer: 0.0,
            k: 0,
            bits: 0,
            all_present: true,
            start_ok: false,
            shift: Shift::Letters,
            usos: true,
            present: false,
            stats: Stats {
                chars: 0,
                dropped: 0,
            },
        };
        d.tune(baud, mark_hz, shift_hz, reverse);
        d
    }

    /// Change rate and tones. Forgets the character in progress.
    pub fn tune(&mut self, baud: Baud, mark_hz: f32, shift_hz: f32, reverse: bool) {
        self.baud = baud;
        self.bit = baud.bit_samples(self.rate as u32);
        self.a = 1.0 - libm::expf(-1.0 / (TAU_BITS * self.bit));
        self.na = 1.0 - libm::expf(-1.0 / (NOISE_TAU * self.rate));
        let shift = shift_hz.max(10.0);
        let space = if reverse {
            mark_hz - shift
        } else {
            mark_hz + shift
        };
        let (lo, hi) = if space < mark_hz {
            (space, mark_hz)
        } else {
            (mark_hz, space)
        };
        // Reference filters two shifts outside the pair, kept inside the
        // audio passband.
        let top = 0.45 * self.rate;
        let r_lo = (lo - 2.0 * shift).clamp(300.0, top);
        let r_hi = (hi + 2.0 * shift).clamp(300.0, top);
        self.mark.tune(mark_hz, self.rate);
        self.space.tune(space, self.rate);
        self.ref_lo.tune(r_lo, self.rate);
        self.ref_hi.tune(r_hi, self.rate);
        self.restart();
    }

    fn restart(&mut self) {
        self.state = State::Idle;
        self.armed = false;
        self.noise_ready = false;
        self.settle = (SETTLE_S * self.rate) as u32;
    }

    /// Tone-over-noise ratio needed to count a tone as present (default 8).
    pub fn set_squelch(&mut self, ratio: f32) {
        self.squelch = ratio.max(1.5);
    }

    /// Unshift on space: after a space, go back to letters (on by default,
    /// as most amateur RTTY software sends it).
    pub fn set_usos(&mut self, on: bool) {
        self.usos = on;
    }

    pub fn stats(&self) -> Stats {
        self.stats
    }

    /// True while a tone is above the squelch.
    pub fn signal_present(&self) -> bool {
        self.present
    }

    /// Feed audio. `out` gets each decoded character (ASCII; LF as `\n`,
    /// CR as `\r`, BEL as 7).
    pub fn push(&mut self, x: &[i16], out: &mut dyn FnMut(u8)) {
        for &v in x {
            self.sample(v as f32, out);
        }
    }

    fn sample(&mut self, x: f32, out: &mut dyn FnMut(u8)) {
        let a = self.a;
        let em = self.mark.step(x, a);
        let es = self.space.step(x, a);
        let (e_lo, e_hi) = (self.ref_lo.step(x, a), self.ref_hi.step(x, a));
        self.renorm_in += 1;
        if self.renorm_in >= 1024 {
            self.renorm_in = 0;
            self.mark.renorm();
            self.space.renorm();
            self.ref_lo.renorm();
            self.ref_hi.renorm();
        }
        if !self.noise_ready {
            self.noise_lo = e_lo;
            self.noise_hi = e_hi;
            self.noise_ready = true;
        } else {
            self.noise_lo += self.na * (e_lo - self.noise_lo);
            self.noise_hi += self.na * (e_hi - self.noise_hi);
        }
        let noise = self.noise_lo.min(self.noise_hi);
        if self.settle > 0 {
            self.settle -= 1;
            self.d_prev = 0.0;
            return;
        }
        let tone = em.max(es);
        self.present = tone > self.squelch * noise.max(1e-3);
        let d = (em - es) / (em + es + 1e-3);

        match self.state {
            State::Idle => {
                if d > ARM_AT {
                    self.armed = true;
                }
                if self.armed && self.d_prev > 0.0 && d <= 0.0 {
                    // Start-bit edge. How long ago, between the samples?
                    let frac = self.d_prev / (self.d_prev - d); // of the way from the last sample
                    let since = 1.0 - frac;
                    self.state = State::Frame;
                    self.k = 0;
                    self.bits = 0;
                    self.all_present = true;
                    self.start_ok = false;
                    self.timer = READ_AT * self.bit - since;
                    self.armed = false;
                }
            }
            State::Frame => {
                self.timer -= 1.0;
                if self.timer <= 0.0 {
                    self.timer += self.bit;
                    self.read_bit(d, out);
                }
            }
        }
        self.d_prev = d;
    }

    fn read_bit(&mut self, d: f32, out: &mut dyn FnMut(u8)) {
        self.all_present &= self.present;
        match self.k {
            0 => self.start_ok = d < 0.0,
            1..=5 => {
                if d > 0.0 {
                    self.bits |= 1 << (self.k - 1);
                }
            }
            _ => {
                // The stop bit: mark.
                self.state = State::Idle;
                if self.start_ok && d > 0.0 && self.all_present {
                    self.stats.chars += 1;
                    self.emit(self.bits, out);
                } else {
                    self.stats.dropped += 1;
                }
                return;
            }
        }
        if self.k == 0 && !self.start_ok {
            // Not a start bit: a noise blip. Back to waiting, quietly.
            self.state = State::Idle;
            return;
        }
        self.k += 1;
    }

    fn emit(&mut self, code: u8, out: &mut dyn FnMut(u8)) {
        match code {
            LTRS => self.shift = Shift::Letters,
            FIGS => self.shift = Shift::Figures,
            _ => {
                let c = baudot::decode(code, self.shift);
                if c != 0 {
                    out(c);
                }
                if c == b' ' && self.usos {
                    self.shift = Shift::Letters;
                }
            }
        }
    }
}
