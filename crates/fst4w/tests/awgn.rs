//! Round-trip through the message packing, CRC, own LDPC and the
//! Gray-mapped 4-FSK soft demapper over an additive-white-Gaussian-noise
//! channel, at low signal-to-noise ratios. This tests the coding and
//! demodulation without the audio front end (timing is known here); the
//! full 12 kHz chain is in `rx.rs`.
//!
//! The channel is noncoherent 4-FSK: the sent tone's matched filter sees the
//! signal plus complex Gaussian noise, the other three see noise only. The
//! amplitude handed to the demapper is the magnitude of each.

use fst4w::{decode_amps, is_sync, ldpc, tones, DATA_SYMBOLS};

struct Rng(u64);
impl Rng {
    fn next_u64(&mut self) -> u64 {
        // SplitMix64.
        self.0 = self.0.wrapping_add(0x9E37_79B9_7F4A_7C15);
        let mut z = self.0;
        z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
        z ^ (z >> 31)
    }
    fn unit(&mut self) -> f64 {
        (self.next_u64() >> 11) as f64 / (1u64 << 53) as f64
    }
    /// One standard normal (Box-Muller).
    fn normal(&mut self) -> f64 {
        let u1 = self.unit().max(1e-300);
        let u2 = self.unit();
        (-2.0 * u1.ln()).sqrt() * (core::f64::consts::TAU * u2).cos()
    }
}

/// Decode-success rate over `trials` messages at a per-symbol SNR of
/// `es_n0_db` (signal energy over noise energy per tone).
fn success_rate(code: &ldpc::Code, es_n0_db: f64, trials: u32, seed: u64) -> f64 {
    let mut rng = Rng(seed);
    // Signal amplitude 1; set noise so A^2/sigma^2 = Es/N0.
    let a = 1.0f64;
    let n0 = a * a / 10f64.powf(es_n0_db / 10.0);
    let sigma = (n0 / 2.0).sqrt(); // per real/imag component
    let mut ok = 0u32;
    for _ in 0..trials {
        // A fresh message.
        let call = pick_call(&mut rng);
        let grid = pick_grid(&mut rng);
        let dbm = 37;
        let p = match wspr::pack(&call, &grid, dbm) {
            Ok(p) => p,
            Err(_) => continue,
        };
        let t = tones(p);
        // Data symbols only (the code does not use sync here).
        let mut amps = [[0.0f32; 4]; DATA_SYMBOLS];
        let mut d = 0usize;
        for (pos, &tone) in t.iter().enumerate() {
            if is_sync(pos) {
                continue;
            }
            for (tt, slot) in amps[d].iter_mut().enumerate() {
                let (mut re, im) = (sigma * rng.normal(), sigma * rng.normal());
                if tt == tone as usize {
                    re += a;
                }
                *slot = (re * re + im * im).sqrt() as f32;
            }
            d += 1;
        }
        if let Some(m) = decode_amps(code, &amps, 1.0) {
            if m.call() == call && m.grid() == grid && m.dbm == dbm {
                ok += 1;
            }
            // A wrong message that passed the CRC is a (very rare) false
            // decode; it counts as a failure to recover the right one.
        }
        let _ = p;
    }
    ok as f64 / trials as f64
}

fn pick_call(rng: &mut Rng) -> String {
    // A one-by-three call like K1ABC: letter, digit, three letters.
    let l = |r: &mut Rng| (b'A' + (r.next_u64() % 26) as u8) as char;
    let dg = (b'0' + (rng.next_u64() % 10) as u8) as char;
    format!("{}{}{}{}{}", l(rng), dg, l(rng), l(rng), l(rng))
}

fn pick_grid(rng: &mut Rng) -> String {
    let field = |r: &mut Rng| (b'A' + (r.next_u64() % 18) as u8) as char; // A..R
    let dig = |r: &mut Rng| (b'0' + (r.next_u64() % 10) as u8) as char;
    format!("{}{}{}{}", field(rng), field(rng), dig(rng), dig(rng))
}

#[test]
fn clean_channel_always_decodes() {
    let code = ldpc::Code::new();
    assert!(success_rate(&code, 20.0, 100, 1) > 0.99);
}

#[test]
fn works_at_a_low_snr() {
    // A conservative assertion: the chain recovers the message reliably at
    // 5 dB Es/N0. The waterfall itself is printed by `sweep` below.
    let code = ldpc::Code::new();
    let r = success_rate(&code, 5.0, 200, 42);
    assert!(r > 0.9, "decode rate at 5 dB Es/N0 was {r}");
}

#[test]
fn noise_alone_almost_never_passes_the_crc() {
    // Pure noise: the 24-bit CRC should let through about 1 in 16 million.
    let code = ldpc::Code::new();
    let mut rng = Rng(777);
    let sigma = 1.0f64;
    let mut false_decodes = 0u32;
    let trials = 300;
    for _ in 0..trials {
        let mut amps = [[0.0f32; 4]; DATA_SYMBOLS];
        for sym in amps.iter_mut() {
            for slot in sym.iter_mut() {
                let (re, im) = (sigma * rng.normal(), sigma * rng.normal());
                *slot = (re * re + im * im).sqrt() as f32;
            }
        }
        if decode_amps(&code, &amps, 1.0).is_some() {
            false_decodes += 1;
        }
    }
    assert_eq!(false_decodes, 0, "{false_decodes} false decodes from noise");
}

#[test]
#[ignore = "prints the waterfall; run with --ignored --nocapture"]
fn sweep() {
    let code = ldpc::Code::new();
    println!("FST4W (ShackBox) AWGN noncoherent 4-FSK, own LDPC(240,74):");
    let mut db = 10.0;
    while db >= -2.0 {
        let r = success_rate(&code, db, 400, (db * 10.0) as u64 ^ 0x1234);
        println!("  Es/N0 = {db:5.1} dB   decode rate = {:5.1}%", 100.0 * r);
        db -= 1.0;
    }
}
