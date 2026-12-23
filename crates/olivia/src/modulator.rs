//! Olivia transmitter: queued text to audio samples, or to the frequency
//! samples of Open705's FM-modulated digital path (`fill_freq`).
//!
//! Each symbol is a tone burst two symbols long with a Hann
//! (raised-cosine) envelope, starting one symbol after the previous one,
//! so neighbouring bursts overlap by half and the envelopes add to a
//! constant on a steady tone. Each burst's phase is the previous one's
//! plus or minus 90 degrees (each burst's phase is counted from its
//! own start), chosen by a pseudo-random sequence. Text
//! goes in blocks of `bits` characters (padded with NUL, which the
//! receiver drops); while the queue is empty and the transmission is not
//! finishing, blocks of NUL keep the signal up.
//!
//! It keys nothing. The firmware's transmit switch, power cap and watchdog
//! decide whether it may go out; the audio needs the SSB audio transmit
//! path, the frequency samples the digital (FREQ) path.

use crate::code::encode_block;
use crate::{Mode, BLOCK, MAX_BITS};
use core::f32::consts::PI;

/// Bytes the text queue holds.
pub const QUEUE: usize = 256;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum State {
    Off,
    Running,
    Finishing,
}

/// Rate of Open705's transmitter frequency samples ([`Modulator::fill_freq`]).
pub const FREQ_RATE: u32 = 24_000;
/// The highest tone the frequency output is used for: Open705's scale is
/// +-4000 Hz, and the audio's own rule keeps 100 Hz clear of the edge.
pub const FREQ_MAX_HZ: u32 = 3_900;

#[derive(Clone, Copy, Debug)]
struct Burst {
    on: bool,
    phase: f32,
    step: f32,
    /// The tone, Hz (the frequency output).
    hz: f32,
}

const NO_BURST: Burst = Burst {
    on: false,
    phase: 0.0,
    step: 0.0,
    hz: 0.0,
};

/// The transmitter.
pub struct Modulator {
    mode: Mode,
    n: u32,
    rate: u32,
    centre: f32,
    level: f32,
    q: [u8; QUEUE],
    q_head: usize,
    q_len: usize,
    block: [u8; BLOCK],
    sym: usize,
    cur: Burst,
    prev: Burst,
    m: u32,
    state: State,
    rng: u32,
}

impl Modulator {
    /// A transmitter for `mode` at sample rate `rate`, the band centred
    /// on `centre` Hz, peak level `level` (0..32767). `None` when the
    /// symbol is not a whole number of samples at `rate` or the band does
    /// not fit between 100 Hz and `rate / 2 - 100` Hz.
    pub fn new(mode: Mode, rate: u32, centre: u32, level: i16) -> Option<Modulator> {
        let n = mode.symbol_samples(rate)?;
        let lo = centre as f32 - mode.bandwidth() as f32 / 2.0;
        let hi = centre as f32 + mode.bandwidth() as f32 / 2.0;
        if lo < 100.0 || hi > rate as f32 / 2.0 - 100.0 {
            return None;
        }
        Some(Modulator {
            mode,
            n,
            rate,
            centre: centre as f32,
            level: level.max(0) as f32,
            q: [0; QUEUE],
            q_head: 0,
            q_len: 0,
            block: [0; BLOCK],
            sym: BLOCK,
            cur: NO_BURST,
            prev: NO_BURST,
            m: 0,
            state: State::Off,
            rng: 0x1D87_2B41,
        })
    }

    /// The mode.
    pub fn mode(&self) -> Mode {
        self.mode
    }

    fn push(&mut self, b: u8) -> bool {
        if self.q_len >= QUEUE {
            return false;
        }
        self.q[(self.q_head + self.q_len) % QUEUE] = b;
        self.q_len += 1;
        true
    }

    /// Queue text: LF goes out as CR LF, bytes above 127 as '?'. Returns
    /// the bytes taken (fewer when the queue is full).
    pub fn send(&mut self, text: &[u8]) -> usize {
        let mut taken = 0;
        for &b in text {
            if b == b'\n' {
                if QUEUE - self.q_len < 2 {
                    break;
                }
                self.push(b'\r');
                self.push(b'\n');
            } else {
                let c = if b > 127 { b'?' } else { b };
                if !self.push(c) {
                    break;
                }
            }
            taken += 1;
        }
        taken
    }

    /// Bytes still waiting (CR LF counts two).
    pub fn queued(&self) -> usize {
        self.q_len
    }

    /// Begin sending (blocks of NUL while the queue is empty).
    pub fn start(&mut self) {
        if self.state == State::Off {
            self.sym = BLOCK;
            self.cur = NO_BURST;
            self.prev = NO_BURST;
            self.m = 0;
            self.state = State::Running;
            self.next_symbol();
        }
    }

    /// End once the queue has gone out (the last block is completed with
    /// NUL, then the last burst fades).
    pub fn finish(&mut self) {
        if self.state == State::Running {
            self.state = State::Finishing;
        }
    }

    /// Stop at once and drop the queue.
    pub fn stop(&mut self) {
        self.state = State::Off;
        self.q_len = 0;
        self.cur = NO_BURST;
        self.prev = NO_BURST;
    }

    /// True from `start` until the last burst has faded out.
    pub fn active(&self) -> bool {
        self.state != State::Off
    }

    fn random_bit(&mut self) -> bool {
        // 32-bit xorshift
        let mut x = self.rng;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        self.rng = x;
        x & 1 == 1
    }

    /// Load the next block if needed. False at the end of the text when
    /// finishing.
    fn load_block(&mut self) -> bool {
        let bits = self.mode.bits();
        if self.q_len == 0 && self.state == State::Finishing {
            return false;
        }
        let mut chars = [0u8; MAX_BITS];
        for c in chars[..bits].iter_mut() {
            if self.q_len > 0 {
                *c = self.q[self.q_head];
                self.q_head = (self.q_head + 1) % QUEUE;
                self.q_len -= 1;
            }
        }
        self.sym = 0;
        encode_block(&chars[..bits], bits, &mut self.block)
    }

    fn next_symbol(&mut self) {
        self.prev = self.cur;
        if self.sym >= BLOCK && !self.load_block() {
            self.cur = NO_BURST;
            return;
        }
        let k = self.block[self.sym] as usize;
        self.sym += 1;
        let f = self.mode.tone_hz(self.centre, k);
        let quarter = if self.random_bit() {
            PI / 2.0
        } else {
            -PI / 2.0
        };
        let mut phase = self.prev.phase + quarter;
        if phase > PI {
            phase -= 2.0 * PI;
        } else if phase < -PI {
            phase += 2.0 * PI;
        }
        self.cur = Burst {
            on: true,
            phase,
            step: 2.0 * PI * f / self.rate as f32,
            hz: f,
        };
    }

    fn sample(&self) -> f32 {
        let n = self.n as f32;
        let m = self.m as f32;
        let mut v = 0.0;
        if self.cur.on {
            let w = libm::sinf(PI * m / (2.0 * n));
            v += w * w * libm::sinf(self.cur.phase + self.cur.step * m);
        }
        if self.prev.on {
            // the previous burst started one symbol ago
            let u = m + n;
            let w = libm::sinf(PI * u / (2.0 * n));
            v += w * w * libm::sinf(self.prev.phase + self.prev.step * u);
        }
        v * self.level
    }

    /// The frequency at this sample, Hz: each symbol's tone held for one
    /// symbol centred on the middle of its audio burst (one symbol after
    /// the burst starts), and a raised-cosine glide over the middle half
    /// of the symbol from one tone to the next. The first symbol's tone is
    /// held from the start, the last one's to the end.
    fn freq_hz(&self) -> f32 {
        match (self.prev.on, self.cur.on) {
            (true, true) => {
                let n = self.n as f32;
                // The glide runs from n/4 to 3n/4 of this symbol.
                let x = ((self.m as f32 - n / 4.0) / (n / 2.0)).clamp(0.0, 1.0);
                let w = 0.5 - 0.5 * libm::cosf(PI * x);
                self.prev.hz + (self.cur.hz - self.prev.hz) * w
            }
            (true, false) => self.prev.hz,
            (_, true) => self.cur.hz,
            (false, false) => 0.0,
        }
    }

    /// True when the frequency output may be used: the rate is
    /// [`FREQ_RATE`] and the band's top is at most [`FREQ_MAX_HZ`].
    pub fn freq_fits(&self) -> bool {
        self.rate == FREQ_RATE
            && self.centre + self.mode.bandwidth() as f32 / 2.0 <= FREQ_MAX_HZ as f32
    }

    /// Fill `out` with audio; returns the samples written (fewer than
    /// `out.len()` only at the end, 0 when not active).
    pub fn fill(&mut self, out: &mut [i16]) -> usize {
        self.run(out, |m| {
            libm::roundf(m.sample()).clamp(-32768.0, 32767.0) as i16
        })
    }

    /// Fill `out` with frequency samples instead of audio, as Open705's
    /// transmitter takes them (Q15 of 4000 Hz, 8.192 units a hertz, at
    /// [`FREQ_RATE`]): one constant-envelope tone at a time, the same
    /// symbols at the same times as the audio (see `freq_hz`). Returns the
    /// samples written (fewer than `out.len()` only at the end, 0 when not
    /// active or when [`Modulator::freq_fits`] is false).
    ///
    /// Not the audio's waveform: the audio's bursts overlap (two tones at
    /// once for part of each symbol) and step their phase by +-90 degrees;
    /// one frequency can do neither, so the tones glide into each other
    /// instead. Our receiver reads both (tests); no other Olivia program
    /// has been tried on either.
    pub fn fill_freq(&mut self, out: &mut [i16]) -> usize {
        if !self.freq_fits() {
            return 0;
        }
        self.run(out, |m| {
            libm::roundf(m.freq_hz() * 8.192).clamp(-32768.0, 32767.0) as i16
        })
    }

    /// Step through the symbols, a sample at a time, writing `value` of
    /// each into `out`.
    fn run(&mut self, out: &mut [i16], value: impl Fn(&Self) -> i16) -> usize {
        let mut k = 0;
        while k < out.len() && self.state != State::Off {
            if !self.cur.on && !self.prev.on {
                self.state = State::Off;
                break;
            }
            out[k] = value(self);
            k += 1;
            self.m += 1;
            if self.m >= self.n {
                self.m = 0;
                self.next_symbol();
            }
        }
        k
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn run(t: &mut Modulator) -> Vec<i16> {
        let mut a = Vec::new();
        let mut b = [0i16; 333];
        loop {
            let n = t.fill(&mut b);
            a.extend_from_slice(&b[..n]);
            if n < b.len() {
                break;
            }
        }
        a
    }

    #[test]
    fn length_is_whole_blocks_plus_one_symbol() {
        for m in [Mode::O8_500, Mode::O32_1000, Mode::O4_250] {
            let mut t = Modulator::new(m, 8000, 1500, 10_000).unwrap();
            let text = b"0123456789";
            assert_eq!(t.send(text), 10);
            t.start();
            t.finish();
            let a = run(&mut t);
            assert!(!t.active());
            let blocks = text.len().div_ceil(m.bits());
            let n = m.symbol_samples(8000).unwrap() as usize;
            assert_eq!(a.len(), (blocks * BLOCK + 1) * n, "{m:?}");
            assert!(a.iter().all(|&v| v.unsigned_abs() <= 10_000));
            // the bursts' envelopes add up: well above half the level most
            // of the time
            let loud = a.iter().filter(|v| v.unsigned_abs() > 5000).count();
            assert!(loud > a.len() / 3, "{loud} of {}", a.len());
        }
    }

    #[test]
    fn queue_limits_and_line_ends() {
        let mut t = Modulator::new(Mode::O8_500, 12_000, 1500, 100).unwrap();
        assert_eq!(t.send(b"a\nb"), 3);
        assert_eq!(t.queued(), 4);
        let big = [b'x'; 400];
        assert_eq!(t.send(&big), QUEUE - 4);
        assert_eq!(t.send(b"\n"), 0);
        t.stop();
        assert_eq!(t.queued(), 0);
        assert!(!t.active());
        let mut b = [0i16; 10];
        assert_eq!(t.fill(&mut b), 0);
    }

    #[test]
    fn refusals() {
        assert!(Modulator::new(Mode::O8_500, 11_025, 1500, 100).is_none());
        assert!(Modulator::new(Mode::O32_2000, 8000, 3000, 100).is_none()); // top above 3900 Hz
        assert!(Modulator::new(Mode::O8_500, 8000, 300, 100).is_none());
    }

    #[test]
    fn idles_until_finished() {
        let mut t = Modulator::new(Mode::O8_500, 8000, 1500, 1000).unwrap();
        t.start();
        let mut b = vec![0i16; 8000 * 10];
        assert_eq!(t.fill(&mut b), b.len());
        assert!(t.active());
        t.finish();
        let rest = run(&mut t);
        assert!(rest.len() <= (BLOCK + 1) * 128);
        assert!(!t.active());
    }
}
