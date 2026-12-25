//! Test-only SAME transmitter, written from 47 CFR 11.31 (the same
//! regulation as the receiver): 520.83 bit/s AFSK, mark 2083.3 Hz (binary
//! one), space 1562.5 Hz (binary zero), each byte sent least-significant
//! bit first, each header or EOM preceded by sixteen `0xAB` preamble bytes
//! and sent three times. Phase-continuous audio. Nothing here is used by
//! the receiver.
#![allow(dead_code)]

pub const MARK: f64 = 2083.3;
pub const SPACE: f64 = 1562.5;
pub const BAUD: f64 = 520.833_333;
pub const PREAMBLE: u8 = 0xAB;
pub const PREAMBLE_BYTES: usize = 16;

/// An AFSK sender: the preamble and bytes of one or more bursts to one
/// audio buffer, with optional silence padding.
pub struct Fsk {
    pub rate: u32,
    pub amp: f64,
    /// Bit length times this (1.001 = the sender's clock 0.1% slow).
    pub clock: f64,
    phase: f64,
    t: f64,
    buf: Vec<f64>,
}

impl Fsk {
    pub fn new(rate: u32) -> Fsk {
        Fsk {
            rate,
            amp: 8000.0,
            clock: 1.0,
            phase: 0.0,
            t: 0.0,
            buf: Vec::new(),
        }
    }

    /// `secs` of silence.
    pub fn silence(&mut self, secs: f64) {
        let n = (secs * self.rate as f64) as usize;
        self.buf.extend(core::iter::repeat_n(0.0, n));
    }

    fn bit(&mut self, one: bool) {
        let f = if one { MARK } else { SPACE };
        let per = self.rate as f64 / BAUD * self.clock;
        let end = self.t + per;
        while self.t < end {
            self.phase += 2.0 * std::f64::consts::PI * f / self.rate as f64;
            self.buf.push(self.amp * self.phase.sin());
            self.t += 1.0;
        }
    }

    /// One byte, least-significant bit first.
    fn byte(&mut self, v: u8) {
        for k in 0..8 {
            self.bit((v >> k) & 1 == 1);
        }
    }

    /// A preamble then the given message bytes (one burst).
    pub fn burst(&mut self, msg: &[u8]) -> &mut Self {
        for _ in 0..PREAMBLE_BYTES {
            self.byte(PREAMBLE);
        }
        for &b in msg {
            self.byte(b);
        }
        self
    }

    /// The whole transmission: `msg` sent three times, each with its
    /// preamble, then a little trailing silence so the last burst ends.
    pub fn transmission(&mut self, msg: &[u8]) -> &mut Self {
        for _ in 0..3 {
            self.burst(msg);
        }
        self.silence(0.1);
        self
    }

    /// Three bursts with possibly different bytes each (to test voting over
    /// corrupted copies), then trailing silence.
    pub fn three(&mut self, a: &[u8], b: &[u8], c: &[u8]) -> &mut Self {
        self.burst(a);
        self.burst(b);
        self.burst(c);
        self.silence(0.1);
        self
    }

    /// A 1050 Hz tone for `secs`.
    pub fn tone1050(&mut self, secs: f64) -> &mut Self {
        let n = (secs * self.rate as f64) as usize;
        for _ in 0..n {
            self.phase += 2.0 * std::f64::consts::PI * 1050.0 / self.rate as f64;
            self.buf.push(self.amp * self.phase.sin());
        }
        self
    }

    pub fn samples(&self) -> &[f64] {
        &self.buf
    }

    pub fn to_i16(&self) -> Vec<i16> {
        to_i16(&self.buf)
    }
}

pub fn to_i16(a: &[f64]) -> Vec<i16> {
    a.iter()
        .map(|&v| v.round().clamp(-32768.0, 32767.0) as i16)
        .collect()
}

/// Small repeatable random numbers (xorshift64*).
pub struct Rng(u64);

impl Rng {
    pub fn new(seed: u64) -> Rng {
        Rng(seed.wrapping_mul(0x9E37_79B9_7F4A_7C15) | 1)
    }

    pub fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }

    pub fn uniform(&mut self) -> f64 {
        (self.next() >> 11) as f64 / (1u64 << 53) as f64
    }

    pub fn gauss(&mut self) -> f64 {
        let u = self.uniform().max(1e-300);
        let v = self.uniform();
        (-2.0 * u.ln()).sqrt() * (2.0 * std::f64::consts::PI * v).cos()
    }
}

/// Add white Gaussian noise for `snr_db` measured in a 1 kHz bandwidth
/// (signal power = a sine of amplitude `amp`).
pub fn add_noise(a: &mut [f64], amp: f64, snr_db: f64, rate: u32, seed: u64) {
    let ps = amp * amp / 2.0;
    let var = ps / 10f64.powf(snr_db / 10.0) / (1000.0 / (rate as f64 / 2.0));
    let sd = var.sqrt();
    let mut r = Rng::new(seed);
    for v in a.iter_mut() {
        *v += sd * r.gauss();
    }
}
