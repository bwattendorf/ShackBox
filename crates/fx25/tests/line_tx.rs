//! FX.25 sent by `aprs::afsk_line` (the library-only modulator) and read
//! back by this crate's receiver through the APRS AFSK demodulator, and by
//! a plain AX.25 receiver (FX.25 must stay readable to one).
#![allow(
    clippy::unwrap_used,
    clippy::expect_used,
    clippy::indexing_slicing,
    clippy::panic
)]

use aprs::afsk::Demod;
use aprs::afsk_line::{Framing, LineModulator};
use aprs::ax25::{encode_ui, Addr};
use fx25::rx::{Combined, CombinedEvent};
use fx25::tx::encode;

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

fn ui(info: &[u8]) -> Vec<u8> {
    let dst = Addr::parse("APZ705").unwrap();
    let src = Addr::parse("W1BAW-9").unwrap();
    let mut out = vec![0u8; 400];
    let n = encode_ui(
        &dst,
        &src,
        &[Addr::parse("WIDE1-1").unwrap()],
        info,
        &mut out,
    )
    .unwrap();
    out.truncate(n);
    out
}

fn text(n: usize, seed: u64) -> Vec<u8> {
    let mut r = Rng(seed | 1);
    (0..n).map(|_| b' ' + (r.next_u32() % 94) as u8).collect()
}

/// The modulator's frequency samples (Q15 of 4000 Hz) as a discriminator
/// sees them (5 units a Hz), with noise of `noise_hz` rms; and `bad`
/// line bits flipped by sending the wrong tone for one bit.
fn send(m: &mut LineModulator, frame: &[u8], check: usize, noise_hz: f64, r: &mut Rng) -> Vec<i16> {
    m.load_with(|buf| encode(frame, check, buf).ok().map(|e| e.len))
        .unwrap();
    let mut out = Vec::new();
    while let Some(v) = m.next_q15() {
        let hz = f64::from(v) / 8.192 + noise_hz * r.gauss();
        out.push((hz * 5.0).clamp(-32767.0, 32767.0) as i16);
    }
    out
}

fn receive(x: &[i16]) -> (Vec<Vec<u8>>, Vec<Vec<u8>>) {
    let mut d = Demod::new();
    d.init();
    let mut rx = Combined::new();
    let (mut plain, mut fx) = (Vec::new(), Vec::new());
    for &s in x {
        if let Some(b) = d.push(s) {
            match rx.push(b) {
                Some(CombinedEvent::Plain { len }) => plain.push(rx.frame()[..len].to_vec()),
                Some(CombinedEvent::Fx25 { len, .. }) => fx.push(rx.frame()[..len].to_vec()),
                _ => {}
            }
        }
    }
    (plain, fx)
}

#[test]
fn every_check_size_round_trips() {
    let mut m = LineModulator::new(Framing::Fx25);
    m.configure(30, 3, 3000).unwrap();
    let mut r = Rng(1);
    for check in [16usize, 32, 64] {
        let frames: Vec<Vec<u8>> = (0..6)
            .map(|i| ui(&text(10 + i * 30, check as u64 + i as u64)))
            .collect();
        let mut x = Vec::new();
        for f in &frames {
            x.extend(send(&mut m, f, check, 0.0, &mut r));
        }
        let (plain, fx) = receive(&x);
        // clean: the plain receiver reads each, and the frame is given once
        assert_eq!(plain, frames, "check {check}");
        assert!(fx.is_empty());
    }
}

#[test]
fn fx25_repairs_what_plain_loses() {
    let frames: Vec<Vec<u8>> = (0..30).map(|i| ui(&text(60, 300 + i))).collect();
    let mut m = LineModulator::new(Framing::Fx25);
    let (mut plain_n, mut fx_n) = (0, 0);
    for noise in [1500.0, 1600.0, 1700.0, 1800.0] {
        let mut r = Rng(9);
        let mut x = Vec::new();
        for f in &frames {
            x.extend(send(&mut m, f, 64, noise, &mut r));
        }
        let (plain, fx) = receive(&x);
        for f in plain.iter().chain(fx.iter()) {
            assert!(frames.contains(f), "a wrong frame");
        }
        println!(
            "noise {noise}: plain {} + FX.25 {} of {}",
            plain.len(),
            fx.len(),
            frames.len()
        );
        plain_n += plain.len();
        fx_n += fx.len();
    }
    // FX.25 must win back a real share of what the plain receiver lost
    let lost = 4 * frames.len() - plain_n;
    println!("plain {plain_n}, lost {lost}, FX.25 gave back {fx_n}");
    assert!(fx_n * 10 >= lost, "FX.25 gave back {fx_n} of {lost}");
}
