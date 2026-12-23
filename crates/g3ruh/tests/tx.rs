//! G3RUH transmit, checked against this crate's own receiver and against
//! the shape a 9600 baud signal must have.
#![allow(
    clippy::unwrap_used,
    clippy::expect_used,
    clippy::indexing_slicing,
    clippy::panic
)]

use g3ruh::rx::Receiver;
use g3ruh::tx::{Modulator, ROLLOFF};

struct Rng(u64);
impl Rng {
    fn next_u32(&mut self) -> u32 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        (self.0 >> 32) as u32
    }
    fn gauss(&mut self) -> f64 {
        let u = (self.next_u32() as f64 + 1.0) / 4_294_967_297.0;
        let v = self.next_u32() as f64 / 4_294_967_296.0;
        (-2.0 * u.ln()).sqrt() * (2.0 * std::f64::consts::PI * v).cos()
    }
}

/// A UI frame W1BAW > APRS with `info`.
fn ui(info: &[u8]) -> Vec<u8> {
    let mut f = Vec::new();
    for (call, ssid, last) in [("APRS", 0u8, false), ("W1BAW", 9, true)] {
        let mut c = [b' '; 6];
        c[..call.len()].copy_from_slice(call.as_bytes());
        f.extend(c.iter().map(|b| b << 1));
        f.push(0x60 | (ssid << 1) | u8::from(last));
    }
    f.extend([0x03, 0xF0]);
    f.extend_from_slice(info);
    f
}

fn text(n: usize, seed: u64) -> Vec<u8> {
    let mut r = Rng(seed | 1);
    (0..n).map(|_| b' ' + (r.next_u32() % 94) as u8).collect()
}

fn modulate(m: &mut Modulator, frame: &[u8]) -> Vec<i16> {
    m.send(frame).unwrap();
    let mut out = Vec::new();
    let mut buf = [0i16; 3];
    loop {
        let n = m.fill(&mut buf);
        out.extend_from_slice(&buf[..n]);
        if n < buf.len() {
            break;
        }
    }
    out
}

fn receive(rate: u32, x: &[i16]) -> Vec<Vec<u8>> {
    // read as it goes: the receiver queues only a few frames
    let mut rx = Receiver::new(rate).unwrap();
    let mut got = Vec::new();
    let mut buf = [0u8; 400];
    for chunk in x.chunks(480) {
        rx.push(chunk);
        while let Some(n) = rx.read_frame(&mut buf) {
            got.push(buf[..n].to_vec());
        }
    }
    assert_eq!(rx.counts().dropped, 0);
    got
}

/// Discriminator samples from the frequency samples (Q15 of 4000 Hz, so
/// 8.192 a Hz) with white noise of `noise_hz` rms.
fn channel(x: &[i16], noise_hz: f64, r: &mut Rng) -> Vec<i16> {
    x.iter()
        .map(|&v| {
            let hz = f64::from(v) / 8.192 + noise_hz * r.gauss();
            (hz * 5.0).clamp(-32767.0, 32767.0) as i16
        })
        .collect()
}

#[test]
fn round_trip_clean_at_24k() {
    let mut m = Modulator::new(24_000).unwrap();
    let mut all = Vec::new();
    let frames: Vec<Vec<u8>> = (0..10).map(|i| ui(&text(20 + i * 25, i as u64))).collect();
    for f in &frames {
        all.extend(modulate(&mut m, f));
    }
    let got = receive(24_000, &all);
    assert_eq!(got, frames);
}

#[test]
fn round_trip_at_other_rates_and_inverted() {
    for rate in [24_000u32, 48_000, 96_000] {
        let mut m = Modulator::new(rate).unwrap();
        let f = ui(b"inverted and not");
        let x = modulate(&mut m, &f);
        assert_eq!(receive(rate, &x), vec![f.clone()], "rate {rate}");
        let inv: Vec<i16> = x.iter().map(|v| -v).collect();
        assert_eq!(receive(rate, &inv), vec![f], "rate {rate} inverted");
    }
}

#[test]
fn round_trip_with_noise_and_clock_error() {
    let frames: Vec<Vec<u8>> = (0..20).map(|i| ui(&text(60, 100 + i))).collect();
    // the sender's clock 0.1 % fast: it runs at 24024 Hz, we listen at 24000
    let mut m = Modulator::new(24_024).unwrap();
    m.configure(40, 4, 3000).unwrap();
    let mut x = Vec::new();
    for f in &frames {
        x.extend(modulate(&mut m, f));
    }
    for (noise, need) in [(0.0, 20usize), (300.0, 20), (600.0, 18)] {
        let mut r = Rng(7);
        let got = receive(24_000, &channel(&x, noise, &mut r));
        for g in &got {
            assert!(frames.contains(g), "a wrong frame");
        }
        println!("noise {noise} Hz rms: {} of {}", got.len(), frames.len());
        assert!(
            got.len() >= need,
            "noise {noise}: {} of {}",
            got.len(),
            frames.len()
        );
    }
}

#[test]
fn frames_with_many_ones_are_stuffed() {
    let mut m = Modulator::new(24_000).unwrap();
    let mut f = ui(&[0xFF; 40]);
    f.extend([0x7E, 0x7E, 0xFE]);
    let x = modulate(&mut m, &f);
    assert_eq!(receive(24_000, &x), vec![f]);
}

/// Power of x at `hz` by a Hann-windowed DFT (one bin).
fn power_at(x: &[f64], rate: f64, hz: f64) -> f64 {
    let n = x.len() as f64;
    let (mut re, mut im) = (0.0, 0.0);
    for (i, v) in x.iter().enumerate() {
        let w = 0.5 - 0.5 * (2.0 * std::f64::consts::PI * i as f64 / n).cos();
        let a = 2.0 * std::f64::consts::PI * hz * i as f64 / rate;
        re += v * w * a.cos();
        im += v * w * a.sin();
    }
    re * re + im * im
}

#[test]
fn baseband_ends_at_the_raised_cosine_edge() {
    // A long run of scrambled data at 96 kHz, so the spectrum has room
    // above the edge, (1 + roll-off) x 4800 Hz = 7200 Hz.
    let mut m = Modulator::new(96_000).unwrap();
    let mut x = Vec::new();
    for i in 0..6 {
        x.extend(modulate(&mut m, &ui(&text(300, 50 + i))));
    }
    let x: Vec<f64> = x.iter().take(8192 * 4).map(|&v| f64::from(v)).collect();
    let edge = (1.0 + f64::from(ROLLOFF)) * 4800.0;
    let mut inside = 0.0;
    let mut outside_peak = 0.0f64;
    let mut inside_peak = 0.0f64;
    let mut hz = 100.0;
    while hz < 30_000.0 {
        let p = power_at(&x, 96_000.0, hz);
        if hz < edge {
            inside += p;
            inside_peak = inside_peak.max(p);
        } else if hz > edge + 1200.0 {
            outside_peak = outside_peak.max(p);
        }
        hz += 100.0;
    }
    assert!(inside > 0.0);
    let db = 10.0 * (outside_peak / inside_peak).log10();
    println!(
        "highest bin above {:.0} Hz: {db:.1} dB below the highest inside",
        edge + 1200.0
    );
    assert!(db < -40.0, "{db:.1} dB");
}

#[test]
fn deviation_is_the_set_one() {
    let mut m = Modulator::new(24_000).unwrap();
    m.configure(24, 4, 2000).unwrap();
    let x = modulate(&mut m, &ui(&text(200, 3)));
    let full = 2000.0 * 8.192;
    let peak = x.iter().map(|v| f64::from(*v).abs()).fold(0.0, f64::max);
    let rms = (x.iter().map(|v| f64::from(*v).powi(2)).sum::<f64>() / x.len() as f64).sqrt();
    println!("peak {:.0} rms {:.0} for {full:.0}", peak, rms);
    // overshoot between symbols, but never far past the steady level
    assert!(peak > full && peak < full * 1.5);
    assert!(rms > full * 0.6 && rms < full * 1.05);
    let mean = x.iter().map(|v| f64::from(*v)).sum::<f64>() / x.len() as f64;
    assert!(
        mean.abs() < full * 0.05,
        "scrambled data has little DC: {mean}"
    );
}
