//! Test-only POCSAG transmitter model: messages to batches (addresses in
//! their frames, idle fill, sync every 16 codewords), a preamble, and FSK
//! as discriminator samples with a frequency error, a bit clock error and
//! white noise. Written for the tests from the published description,
//! separately from the decoder.
#![allow(dead_code)]

use pocsag::bch::encode;
use pocsag::proto::{IDLE, SYNC};
use std::f64::consts::PI;

pub struct Rng(u64);
impl Rng {
    pub fn new(seed: u64) -> Self {
        Rng(seed.wrapping_mul(0x9E37_79B9_7F4A_7C15) | 1)
    }
    pub fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }
    pub fn unit(&mut self) -> f64 {
        (self.next() >> 11) as f64 / (1u64 << 53) as f64
    }
    pub fn gauss(&mut self) -> f64 {
        let u = self.unit().max(1e-12);
        let v = self.unit();
        (-2.0 * u.ln()).sqrt() * (2.0 * PI * v).cos()
    }
}

pub enum Text<'a> {
    Tone,
    Numeric(&'a str),
    Alpha(&'a str),
}

fn numeric_value(c: u8) -> u32 {
    match c {
        b'0'..=b'9' => (c - b'0') as u32,
        b'*' => 0xA,
        b'U' => 0xB,
        b' ' => 0xC,
        b'-' => 0xD,
        b')' => 0xE,
        b'(' => 0xF,
        _ => 0xC,
    }
}

/// The 20-bit message chunks for a text.
pub fn chunks(t: &Text) -> Vec<u32> {
    let mut bits: Vec<u32> = Vec::new();
    match t {
        Text::Tone => {}
        Text::Numeric(s) => {
            for c in s.bytes() {
                let v = numeric_value(c);
                for k in 0..4 {
                    bits.push((v >> k) & 1);
                }
            }
            while !bits.len().is_multiple_of(20) {
                let v = 0xC;
                for k in 0..4 {
                    bits.push((v >> k) & 1);
                }
            }
        }
        Text::Alpha(s) => {
            for c in s.bytes().chain([0x04]) {
                for k in 0..7 {
                    bits.push(((c >> k) & 1) as u32);
                }
            }
            while !bits.len().is_multiple_of(20) {
                bits.push(0);
            }
        }
    }
    bits.chunks(20)
        .map(|c| c.iter().fold(0, |a, &b| (a << 1) | b))
        .collect()
}

/// Codewords (batches with their sync words) for these pages.
pub fn batches(pages: &[(u32, u8, Text)]) -> Vec<u32> {
    let mut slots: Vec<u32> = Vec::new();
    for (ric, func, text) in pages {
        let frame = (ric & 7) as usize;
        // Idle up to the address's frame (the next batch if passed).
        while slots.len() % 16 != 2 * frame && slots.len() % 16 != 2 * frame + 1 {
            slots.push(IDLE);
        }
        slots.push(encode(((ric >> 3) << 2) | *func as u32));
        for c in chunks(text) {
            slots.push(encode((1 << 20) | c));
        }
    }
    slots.push(IDLE);
    while !slots.len().is_multiple_of(16) {
        slots.push(IDLE);
    }
    let mut out = Vec::new();
    for b in slots.chunks(16) {
        out.push(SYNC);
        out.extend_from_slice(b);
    }
    out
}

pub fn bits(cws: &[u32], preamble: usize) -> Vec<u8> {
    let mut b: Vec<u8> = (0..preamble).map(|k| ((k + 1) % 2) as u8).collect();
    for cw in cws {
        for k in (0..32).rev() {
            b.push(((cw >> k) & 1) as u8);
        }
    }
    b
}

#[derive(Clone, Copy)]
pub struct Fsk {
    pub rate: u32,
    pub baud: f64,
    pub ppm: f64,
    pub dev: f64,
    pub dc_hz: f64,
    pub invert: bool,
    /// SNR at the discriminator in a bandwidth of the bit rate, dB.
    pub snr: Option<f64>,
    pub seed: u64,
}

impl Fsk {
    pub fn new(rate: u32, baud: f64) -> Self {
        Fsk {
            rate,
            baud,
            ppm: 0.0,
            dev: 4500.0,
            dc_hz: 0.0,
            invert: false,
            snr: None,
            seed: 1,
        }
    }

    /// Discriminator samples (5 units a Hz), smoothed over a quarter bit,
    /// with 20 ms of quiet before and after.
    pub fn signal(&self, bits: &[u8]) -> Vec<i16> {
        let fs = self.rate as f64;
        let baud = self.baud * (1.0 + self.ppm * 1e-6);
        let n = (bits.len() as f64 * fs / baud) as usize;
        let lead = (0.02 * fs) as usize;
        let raw: Vec<f64> = (0..n)
            .map(|i| {
                let b = bits[((i as f64) * baud / fs) as usize];
                let s = if b == 1 { 1.0 } else { -1.0 };
                if self.invert {
                    -s
                } else {
                    s
                }
            })
            .collect();
        let m = ((fs / self.baud / 4.0) as usize).max(1);
        let mut sig = vec![0.0; lead];
        for i in 0..n {
            let a: f64 = (0..m).map(|k| raw[i.saturating_sub(k)]).sum::<f64>() / m as f64;
            sig.push(self.dev * a + self.dc_hz);
        }
        sig.extend(vec![0.0; lead]);
        let sigma = match self.snr {
            Some(db) => {
                (self.dev * self.dev / 10f64.powf(db / 10.0) * fs / (2.0 * self.baud)).sqrt()
            }
            None => 0.0,
        };
        let mut rng = Rng::new(self.seed);
        sig.iter()
            .map(|f| {
                ((f + sigma * rng.gauss()) * 5.0)
                    .round()
                    .clamp(-32768.0, 32767.0) as i16
            })
            .collect()
    }
}

pub fn decode(rx: &mut pocsag::Receiver, x: &[i16]) -> Vec<pocsag::Message> {
    let mut got = Vec::new();
    for c in x.chunks(480) {
        rx.push(c);
        while let Some(m) = rx.read() {
            got.push(m);
        }
    }
    rx.flush();
    while let Some(m) = rx.read() {
        got.push(m);
    }
    got
}
