//! Test-only AIS makers: message bits from field values (written from the
//! M.1371 field tables, separately from the decoder), and air signals:
//! message bytes sent least significant bit first (M.1371 Annex 2
//! A2-3.3.7), CRC-16, stuffing, training sequence
//! and flags, NRZI, GMSK (BT 0.4, 2.4 kHz deviation) as discriminator
//! samples with a frequency error, clock error and white noise.
#![allow(dead_code)]

use aprs::crc::crc16_x25;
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

/// Bits most significant first.
#[derive(Default)]
pub struct W(pub Vec<u8>);
impl W {
    pub fn u(&mut self, v: u64, n: usize) -> &mut Self {
        // MSB first. `n` may exceed 64 (e.g. the 130 spare bits of a
        // type-21 message); bits above bit 63 of a `u64` are zero, so emit
        // 0 there rather than shifting by 64 or more (which panics).
        for k in (0..n).rev() {
            let bit = if k < 64 { ((v >> k) & 1) as u8 } else { 0 };
            self.0.push(bit);
        }
        self
    }
    pub fn i(&mut self, v: i64, n: usize) -> &mut Self {
        self.u((v as u64) & ((1u64 << n) - 1), n)
    }
    pub fn t(&mut self, s: &str, chars: usize) -> &mut Self {
        let b = s.as_bytes();
        for k in 0..chars {
            let c = *b.get(k).unwrap_or(&b'@');
            let v = if c >= 64 { c - 64 } else { c };
            self.u(v as u64, 6);
        }
        self
    }
    pub fn bytes(&self) -> Vec<u8> {
        assert_eq!(self.0.len() % 8, 0, "{} bits", self.0.len());
        self.0
            .chunks(8)
            .map(|c| c.iter().fold(0u8, |a, &b| (a << 1) | b))
            .collect()
    }
}

/// A type 1 position report.
pub fn type1(mmsi: u32, lon: i32, lat: i32, sog: u16, cog: u16, hdg: u16, sec: u8) -> Vec<u8> {
    let mut w = W::default();
    w.u(1, 6)
        .u(0, 2)
        .u(mmsi as u64, 30)
        .u(0, 4)
        .i(-128, 8)
        .u(sog as u64, 10)
        .u(1, 1);
    w.i(lon as i64, 28)
        .i(lat as i64, 27)
        .u(cog as u64, 12)
        .u(hdg as u64, 9)
        .u(sec as u64, 6);
    w.u(0, 2).u(0, 3).u(0, 1).u(0x1234, 19);
    w.bytes()
}

/// A type 18 class B position report.
pub fn type18(mmsi: u32, lon: i32, lat: i32, sog: u16, cog: u16) -> Vec<u8> {
    let mut w = W::default();
    w.u(18, 6)
        .u(0, 2)
        .u(mmsi as u64, 30)
        .u(0, 8)
        .u(sog as u64, 10)
        .u(0, 1);
    w.i(lon as i64, 28)
        .i(lat as i64, 27)
        .u(cog as u64, 12)
        .u(511, 9)
        .u(42, 6);
    w.u(0, 2)
        .u(1, 1)
        .u(0, 1)
        .u(1, 1)
        .u(1, 1)
        .u(1, 1)
        .u(0, 1)
        .u(0, 1)
        .u(0b1100000000000000110, 20);
    w.bytes()
}

/// Type 24 part A (name) and part B (type, callsign, dimensions).
pub fn type24a(mmsi: u32, name: &str) -> Vec<u8> {
    let mut w = W::default();
    w.u(24, 6).u(0, 2).u(mmsi as u64, 30).u(0, 2).t(name, 20);
    w.bytes()
}

pub fn type24b(mmsi: u32, ship_type: u8, call: &str, dims: (u16, u16, u8, u8)) -> Vec<u8> {
    let mut w = W::default();
    w.u(24, 6)
        .u(0, 2)
        .u(mmsi as u64, 30)
        .u(1, 2)
        .u(ship_type as u64, 8);
    w.t("ABC", 3).u(5, 4).u(12345, 20).t(call, 7);
    w.u(dims.0 as u64, 9)
        .u(dims.1 as u64, 9)
        .u(dims.2 as u64, 6)
        .u(dims.3 as u64, 6);
    w.u(0, 6);
    w.bytes()
}

/// Type 5 static and voyage data.
pub fn type5(mmsi: u32, imo: u32, call: &str, name: &str, dest: &str) -> Vec<u8> {
    let mut w = W::default();
    w.u(5, 6)
        .u(0, 2)
        .u(mmsi as u64, 30)
        .u(0, 2)
        .u(imo as u64, 30)
        .t(call, 7)
        .t(name, 20);
    w.u(37, 8).u(10, 9).u(5, 9).u(2, 6).u(3, 6).u(1, 4);
    w.u(7, 4)
        .u(4, 5)
        .u(18, 5)
        .u(30, 6)
        .u(25, 8)
        .t(dest, 20)
        .u(0, 1)
        .u(0, 1);
    w.bytes()
}

/// Air bits for one message: training sequence, flag, data (the message
/// bytes, most significant bit first from the top of the field table,
/// each byte sent least significant bit first: M.1371 Annex 2 A2-3.3.7)
/// and CRC with stuffing, flag.
pub fn air_bits(msg: &[u8]) -> Vec<u8> {
    let mut bits = Vec::new();
    for k in 0..24 {
        bits.push((k % 2) as u8);
    }
    let flag = |bits: &mut Vec<u8>| {
        for k in 0..8 {
            bits.push((0x7Eu8 >> k) & 1);
        }
    };
    flag(&mut bits);
    let mut air: Vec<u8> = msg.to_vec();
    let fcs = crc16_x25(&air);
    air.extend_from_slice(&fcs.to_le_bytes());
    let mut ones = 0;
    for byte in air {
        for k in 0..8 {
            let bit = (byte >> k) & 1;
            bits.push(bit);
            if bit == 1 {
                ones += 1;
                if ones == 5 {
                    bits.push(0);
                    ones = 0;
                }
            } else {
                ones = 0;
            }
        }
    }
    flag(&mut bits);
    bits
}

#[derive(Clone, Copy)]
pub struct Air {
    pub rate: u32,
    pub ppm: f64,
    pub dc_hz: f64,
    pub dev: f64,
    pub bt: f64,
    /// SNR at the discriminator in half the bit rate, dB.
    pub snr: Option<f64>,
    pub seed: u64,
    /// Gap between bursts, seconds (noise only, if any).
    pub gap: f64,
}

impl Air {
    pub fn new(rate: u32) -> Self {
        Air {
            rate,
            ppm: 0.0,
            dc_hz: 0.0,
            dev: 2400.0,
            bt: 0.4,
            snr: None,
            seed: 1,
            gap: 0.02,
        }
    }

    /// Discriminator samples (5 units a Hz) for these bursts in turn.
    pub fn signal(&self, msgs: &[Vec<u8>]) -> Vec<i16> {
        let fs = self.rate as f64;
        let baud = 9600.0 * (1.0 + self.ppm * 1e-6);
        let spb = fs / baud;
        // Gaussian pulse, +-2 bits.
        let sigma = (2f64.ln()).sqrt() / (2.0 * PI * self.bt) * fs / 9600.0;
        let half = (2.0 * fs / 9600.0) as isize;
        let g: Vec<f64> = (-half..=half)
            .map(|k| (-(k as f64).powi(2) / (2.0 * sigma * sigma)).exp())
            .collect();
        let gs: f64 = g.iter().sum();
        let mut freq: Vec<f64> = vec![0.0; (self.gap * fs) as usize];
        let mut sig_power = 0.0;
        let mut sig_n = 0usize;
        for m in msgs {
            let bits = air_bits(m);
            // NRZI: a 0 bit changes the level.
            let mut level = 1.0;
            let lv: Vec<f64> = bits
                .iter()
                .map(|&b| {
                    if b == 0 {
                        level = -level;
                    }
                    level
                })
                .collect();
            let n = (lv.len() as f64 * spb) as usize;
            let nrz: Vec<f64> = (0..n).map(|i| lv[(i as f64 / spb) as usize]).collect();
            for i in 0..n {
                let mut a = 0.0;
                for (k, gk) in g.iter().enumerate() {
                    let j = i as isize + k as isize - half;
                    let v = if j < 0 {
                        0.0
                    } else {
                        nrz.get(j as usize).copied().unwrap_or(0.0)
                    };
                    a += gk * v;
                }
                let f = self.dev * a / gs;
                sig_power += f * f;
                sig_n += 1;
                freq.push(f + self.dc_hz);
            }
            freq.extend(std::iter::repeat_n(0.0, (self.gap * fs) as usize));
        }
        let p = sig_power / sig_n.max(1) as f64;
        let sigma_n = match self.snr {
            Some(db) => (p / 10f64.powf(db / 10.0) * fs / 9600.0).sqrt(),
            None => 0.0,
        };
        let mut rng = Rng::new(self.seed);
        freq.iter()
            .map(|f| {
                ((f + sigma_n * rng.gauss()) * 5.0)
                    .round()
                    .clamp(-32768.0, 32767.0) as i16
            })
            .collect()
    }
}

/// Run samples through a receiver and return the messages read.
pub fn decode(rx: &mut ais::rx::Receiver, x: &[i16]) -> Vec<ais::rx::Received> {
    let mut got = Vec::new();
    for c in x.chunks(480) {
        rx.push(c);
        while let Some(r) = rx.read() {
            got.push(r);
        }
    }
    got
}
