//! IL2P sent by `aprs::afsk_line` (the library-only modulator) and read
//! back by this crate's receiver through the APRS AFSK demodulator.
#![allow(
    clippy::unwrap_used,
    clippy::expect_used,
    clippy::indexing_slicing,
    clippy::panic
)]

use aprs::afsk::Demod;
use aprs::afsk_line::{Framing, LineModulator};
use aprs::ax25::{encode_ui, Addr};
use il2p::rx::{Event, Levels, Receiver};
use il2p::tx::encode;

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
    let mut out = vec![0u8; 1200];
    let n = encode_ui(&dst, &src, &[], info, &mut out).unwrap();
    out.truncate(n);
    out
}

fn bytes(n: usize, seed: u64) -> Vec<u8> {
    let mut r = Rng(seed | 1);
    (0..n).map(|_| r.next_u32() as u8).collect()
}

fn send(m: &mut LineModulator, frame: &[u8], crc: bool, noise_hz: f64, r: &mut Rng) -> Vec<i16> {
    m.load_with(|buf| encode(frame, crc, buf).ok().map(|e| e.len))
        .unwrap();
    let mut out = Vec::new();
    while let Some(v) = m.next_q15() {
        let hz = f64::from(v) / 8.192 + noise_hz * r.gauss();
        out.push((hz * 5.0).clamp(-32767.0, 32767.0) as i16);
    }
    out
}

fn receive(x: &[i16], crc: bool) -> Vec<Vec<u8>> {
    let mut d = Demod::new();
    d.init();
    let mut lv = Levels::new();
    let mut rx = Receiver::new();
    rx.set_trailing_crc(crc);
    let mut got = Vec::new();
    for &s in x {
        if let Some(b) = d.push(s) {
            if let Some(Event::Frame { len, .. }) = rx.push(lv.push(b)) {
                got.push(rx.frame()[..len].to_vec());
            }
        }
    }
    got
}

#[test]
fn sizes_round_trip_with_and_without_crc() {
    let mut m = LineModulator::new(Framing::Il2p);
    let mut r = Rng(3);
    for crc in [false, true] {
        let frames: Vec<Vec<u8>> = [0usize, 1, 100, 239, 240, 700, 1023]
            .iter()
            .map(|&n| ui(&bytes(n, n as u64 + 1)))
            .collect();
        let mut x = Vec::new();
        for f in &frames {
            x.extend(send(&mut m, f, crc, 0.0, &mut r));
        }
        assert_eq!(receive(&x, crc), frames, "crc {crc}");
    }
}

#[test]
fn noisy_channel_gives_no_wrong_frame() {
    let frames: Vec<Vec<u8>> = (0..20).map(|i| ui(&bytes(80, 70 + i))).collect();
    let mut m = LineModulator::new(Framing::Il2p);
    for (noise, need) in [(1200.0, 20usize), (1600.0, 10)] {
        let mut r = Rng(5);
        let mut x = Vec::new();
        for f in &frames {
            x.extend(send(&mut m, f, true, noise, &mut r));
        }
        let got = receive(&x, true);
        for g in &got {
            assert!(frames.contains(g), "a wrong frame");
        }
        println!("noise {noise}: {} of {}", got.len(), frames.len());
        assert!(got.len() >= need, "noise {noise}: {}", got.len());
    }
}
