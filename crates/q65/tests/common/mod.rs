//! Test-only Q65 synthesiser and noise, written for these tests from the
//! same published description (tone numbers come from the crate's own
//! encoder; the audio is made here, not by a crate modulator, since the
//! crate is receive only).
#![allow(dead_code)] // each test binary uses only part of this helper

use q65::{tone_hz, Period, Submode, DATA_SYMBOLS, SYMBOLS};

pub const RATE: f64 = 12_000.0;

pub struct Rng(pub u64);
impl Rng {
    pub fn next_u32(&mut self) -> u32 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        (self.0 >> 32) as u32
    }
    pub fn uniform(&mut self) -> f64 {
        (self.next_u32() as f64 + 0.5) / 4294967296.0
    }
    pub fn gauss(&mut self) -> f64 {
        let (u, v) = (self.uniform(), self.uniform());
        (-2.0 * u.ln()).sqrt() * (2.0 * std::f64::consts::PI * v).cos()
    }
    pub fn below(&mut self, n: u32) -> u32 {
        self.next_u32() % n
    }
}

/// The 85 tone numbers (0 = sync, 1..=64 = data) for a text message.
pub fn tone_numbers(text: &str) -> [u8; SYMBOLS] {
    let payload = q65::message::pack(text).expect("packs");
    let data: [u8; DATA_SYMBOLS] = q65::code::encode_payload(&payload);
    q65::tones(&data)
}

/// Add a Q65 signal: tone 0 at `f0` Hz, starting `start_s` into the buffer,
/// peak amplitude `amp`, phase continuous.
pub fn add_signal(
    buf: &mut [f64],
    text: &str,
    period: Period,
    submode: Submode,
    f0: f64,
    start_s: f64,
    amp: f64,
) {
    let tones = tone_numbers(text);
    let spacing = tone_hz(period, submode) as f64;
    let t = period.symbol_s() as f64;
    let n0 = (start_s * RATE).round() as i64;
    let mut ph = 0.0f64;
    let n_tot = (SYMBOLS as f64 * t * RATE) as i64;
    for n in 0..n_tot {
        let k = ((n as f64 / RATE) / t) as usize;
        if k >= SYMBOLS {
            break;
        }
        let f = f0 + tones[k] as f64 * spacing;
        let i = n0 + n;
        if i >= 0 && (i as usize) < buf.len() {
            buf[i as usize] += amp * ph.sin();
        }
        ph += 2.0 * std::f64::consts::PI * f / RATE;
    }
}

/// Amplitude of a sine at `snr_db` in a 2500 Hz band against noise of
/// standard deviation `sigma` at 12 kHz (flat over 0..6000 Hz).
pub fn amp_for(snr_db: f64, sigma: f64) -> f64 {
    let noise_2500 = sigma * sigma * 2500.0 / 6000.0;
    (2.0 * noise_2500 * 10f64.powf(snr_db / 10.0)).sqrt()
}

pub fn add_noise(buf: &mut [f64], sigma: f64, rng: &mut Rng) {
    for v in buf.iter_mut() {
        *v += sigma * rng.gauss();
    }
}

/// A buffer of `secs` seconds at 12 kHz as i16, from an f64 signal buffer.
pub fn to_i16(buf: &[f64]) -> Vec<i16> {
    buf.iter()
        .map(|&x| x.round().clamp(-32768.0, 32767.0) as i16)
        .collect()
}
