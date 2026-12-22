//! The whole 12 kHz chain for FST4W-120: build a slot of audio with the
//! 4-GFSK modulator, add white Gaussian noise, push it to the receiver and
//! read the spot back. The receiver is about 0.9 MB, so this runs on a
//! thread with a large stack.

use fst4w::modulator::AudioModulator;
use fst4w::rx::{Receiver, MAX_SPOTS};
use fst4w::Submode;

struct Rng(u64);
impl Rng {
    fn next_u64(&mut self) -> u64 {
        self.0 = self.0.wrapping_add(0x9E37_79B9_7F4A_7C15);
        let mut z = self.0;
        z = (z ^ (z >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
        z ^ (z >> 31)
    }
    fn unit(&mut self) -> f64 {
        (self.next_u64() >> 11) as f64 / (1u64 << 53) as f64
    }
    fn normal(&mut self) -> f64 {
        let u1 = self.unit().max(1e-300);
        let u2 = self.unit();
        (-2.0 * u1.ln()).sqrt() * (core::f64::consts::TAU * u2).cos()
    }
}

const RATE: usize = 12_000;
const SLOT_S: usize = 120;

/// A signal to build into a slot.
struct Sig {
    call: &'static str,
    grid: &'static str,
    dbm: i8,
    base_hz: f32,
    start_s: f32,
    amp: i16,
}

/// A slot of audio: the message modulated, starting `start_s` into the slot,
/// plus Gaussian noise of standard deviation `noise`.
fn make_slot(sig: &Sig, noise: f64, seed: u64) -> Vec<i16> {
    let tones = fst4w::tones_for(sig.call, sig.grid, sig.dbm).unwrap();
    let mut m = AudioModulator::new();
    m.start(&tones, Submode::S120, RATE as u32, sig.base_hz, sig.amp);
    let mut audio = vec![0.0f64; SLOT_S * RATE];
    let off = (sig.start_s * RATE as f32) as usize;
    let mut i = off;
    while let Some(v) = m.next_sample() {
        if i < audio.len() {
            audio[i] += v as f64;
        }
        i += 1;
    }
    let mut rng = Rng(seed);
    audio
        .iter()
        .map(|&s| {
            let v = s + noise * rng.normal();
            v.clamp(-32768.0, 32767.0) as i16
        })
        .collect()
}

fn decode_slot(audio: Vec<i16>) -> (usize, [Option<wspr::rx::Spot>; MAX_SPOTS]) {
    std::thread::Builder::new()
        .stack_size(64 << 20)
        .spawn(move || {
            let mut rx = Box::new(Receiver::new());
            rx.start();
            for chunk in audio.chunks(4096) {
                rx.push(chunk);
            }
            let mut out = [None; MAX_SPOTS];
            let n = rx.finish(&mut out);
            (n, out)
        })
        .unwrap()
        .join()
        .unwrap()
}

fn sig(
    call: &'static str,
    grid: &'static str,
    dbm: i8,
    base_hz: f32,
    start_s: f32,
    amp: i16,
) -> Sig {
    Sig {
        call,
        grid,
        dbm,
        base_hz,
        start_s,
        amp,
    }
}

#[test]
fn a_clean_slot_decodes() {
    let audio = make_slot(&sig("W1BAW", "FN42", 37, 1500.0, 1.0, 1000), 0.0, 1);
    let (n, out) = decode_slot(audio);
    assert_eq!(n, 1, "expected one spot");
    let s = out[0].unwrap();
    assert_eq!(s.message.call(), "W1BAW");
    assert_eq!(s.message.grid(), "FN42");
    assert_eq!(s.message.dbm, 37);
    assert!((s.freq_hz - 1500.0).abs() < 1.0, "freq {}", s.freq_hz);
    assert!(s.dt_s.abs() < 0.3, "dt {}", s.dt_s);
}

#[test]
fn an_offset_signal_decodes() {
    let audio = make_slot(&sig("K1ABC", "FN20", 30, 1600.0, 1.7, 1000), 0.0, 2);
    let (n, out) = decode_slot(audio);
    assert_eq!(n, 1);
    let s = out[0].unwrap();
    assert_eq!(s.message.call(), "K1ABC");
    assert!((s.freq_hz - 1600.0).abs() < 1.0, "freq {}", s.freq_hz);
    assert!((s.dt_s - 0.7).abs() < 0.3, "dt {}", s.dt_s);
}

#[test]
fn decodes_in_noise() {
    // Signal peak 300, noise sigma 1500: the signal is well under the noise
    // in the wideband audio, but the 256-point FFT recovers it.
    let audio = make_slot(&sig("W1BAW", "FN42", 37, 1500.0, 1.0, 300), 1500.0, 3);
    let (n, out) = decode_slot(audio);
    assert_eq!(n, 1, "expected one spot in noise");
    let s = out[0].unwrap();
    assert_eq!(s.message.call(), "W1BAW");
    assert_eq!(s.message.grid(), "FN42");
    println!(
        "decoded in noise at estimated SNR {:.1} dB (2500 Hz)",
        s.snr_db
    );
}

#[test]
fn two_signals_in_one_slot() {
    // Both within the receiver's +-110 Hz window around 1500 Hz.
    let mut a = make_slot(&sig("W1BAW", "FN42", 37, 1430.0, 1.0, 1000), 0.0, 4);
    let b = make_slot(&sig("K1ABC", "FN20", 30, 1570.0, 1.0, 1000), 0.0, 5);
    for (x, &y) in a.iter_mut().zip(&b) {
        *x = (*x as i32 + y as i32).clamp(-32768, 32767) as i16;
    }
    let (n, out) = decode_slot(a);
    assert_eq!(n, 2, "expected two spots");
    let calls: Vec<&str> = out.iter().flatten().map(|s| s.message.call()).collect();
    assert!(calls.contains(&"W1BAW"));
    assert!(calls.contains(&"K1ABC"));
}

#[test]
fn noise_alone_gives_no_spots() {
    let audio = make_slot(&sig("W1BAW", "FN42", 37, 1500.0, 1.0, 0), 2000.0, 6);
    let (n, _out) = decode_slot(audio);
    assert_eq!(n, 0, "noise should not decode");
}

#[test]
#[ignore = "prints the noise sweep; run with --ignored --nocapture"]
fn noise_sweep() {
    println!("FST4W-120 full-chain decode vs noise (signal peak 300):");
    for &noise in &[2000.0, 4000.0, 6000.0, 8000.0, 10000.0, 12000.0] {
        let mut ok = 0;
        let mut snr = 0.0f32;
        let trials = 10;
        for seed in 0..trials {
            let audio = make_slot(
                &sig("W1BAW", "FN42", 37, 1500.0, 1.0, 300),
                noise,
                100 + seed,
            );
            let (n, out) = decode_slot(audio);
            if n == 1 {
                if let Some(s) = out[0] {
                    if s.message.call() == "W1BAW" {
                        ok += 1;
                        snr = s.snr_db;
                    }
                }
            }
        }
        println!(
            "  noise sigma {noise:6.0}  decoded {ok}/{trials}  (est. SNR ~{snr:.0} dB in 2500 Hz)"
        );
    }
}
