//! End-to-end: encode a message, modulate a ping of N frames, place it in a
//! slot with added noise, and decode it with the receiver. Our own encoder
//! is the only signal source (no real MSK144 recording exists here).

use msk144::rx::{Decode, Decoder, MAX_DECODES};
use msk144::{encode, modulator, SPB};

/// A tiny deterministic Gaussian noise source (Box-Muller).
struct Noise {
    s: u64,
}
impl Noise {
    fn new(seed: u64) -> Noise {
        Noise { s: seed | 1 }
    }
    fn u(&mut self) -> f64 {
        // xorshift64
        self.s ^= self.s << 13;
        self.s ^= self.s >> 7;
        self.s ^= self.s << 17;
        (self.s >> 11) as f64 / (1u64 << 53) as f64
    }
    fn gauss(&mut self) -> f64 {
        let u1 = self.u().max(1e-12);
        let u2 = self.u();
        (-2.0 * u1.ln()).sqrt() * (2.0 * std::f64::consts::PI * u2).cos()
    }
}

/// Build a `slot_samples`-long slot (12 kHz) with a ping of `n_frames`
/// frames at `start`, signal peak `amp`, plus Gaussian noise of std `sigma`.
fn slot(
    text: &str,
    n_frames: usize,
    start: usize,
    slot_samples: usize,
    amp: f32,
    sigma: f32,
    seed: u64,
) -> (Vec<i16>, f32) {
    let code = encode(text).expect("packable");
    let need = modulator::sample_len(n_frames, SPB);
    let mut sig = vec![0i16; need];
    let n = modulator::modulate(&code, n_frames, SPB, amp, &mut sig);
    assert_eq!(n, need);
    let mut buf = vec![0i16; slot_samples];
    let mut noise = Noise::new(seed);
    // signal power over the ping (for the reported SNR)
    let mut sp = 0.0f64;
    for (i, out) in buf.iter_mut().enumerate() {
        let s = if i >= start && i - start < n {
            sig[i - start] as f64
        } else {
            0.0
        };
        if i >= start && i - start < n {
            sp += s * s;
        }
        let v = s + sigma as f64 * noise.gauss();
        *out = v.round().clamp(-32768.0, 32767.0) as i16;
    }
    let sp = (sp / n as f64) as f32;
    let snr_db = 10.0 * (sp / (sigma * sigma).max(1e-6)).log10();
    (buf, snr_db)
}

fn decode_one(buf: &[i16]) -> Option<String> {
    let mut dec = Decoder::new();
    let mut out = [Decode::default(); MAX_DECODES];
    let n = dec.decode(buf, &mut out);
    (0..n).map(|i| out[i].text().to_string()).next()
}

/// Noise std for a target wideband SNR (dB) at signal peak `amp`.
fn sigma_for(amp: f32, snr_db: f32) -> f32 {
    let sp = amp * amp / 2.0; // constant-envelope passband power
    (sp / 10f32.powf(snr_db / 10.0)).sqrt()
}

/// Fraction of `trials` decoded correctly at `n_frames` and `snr_db`.
fn success_rate(text: &str, n_frames: usize, snr_db: f32, trials: u64) -> f32 {
    let amp = 10000.0;
    let sigma = sigma_for(amp, snr_db);
    let mut ok = 0u64;
    for seed in 0..trials {
        let start = 2000 + (seed as usize % 7) * 777;
        let (buf, _) = slot(text, n_frames, start, 40_000, amp, sigma, seed * 2 + 1);
        if decode_one(&buf).as_deref() == Some(text) {
            ok += 1;
        }
    }
    ok as f32 / trials as f32
}

#[test]
fn clean_single_frame_decodes() {
    // 3 s slot, one frame, strong signal, no noise.
    let (buf, _snr) = slot("CQ K1ABC FN42", 1, 5000, 36_000, 12000.0, 0.0, 1);
    assert_eq!(decode_one(&buf).as_deref(), Some("CQ K1ABC FN42"));
}

/// Characterisation sweep (not asserted); run with `--ignored --nocapture`.
#[test]
#[ignore]
fn snr_pinglen_sweep() {
    let text = "CQ K1ABC FN42";
    let snrs = [18.0f32, 14.0, 12.0, 10.0, 8.0, 6.0, 4.0, 2.0, 0.0, -2.0];
    let lens = [1usize, 2, 3, 7, 15];
    eprint!("frames\\SNR(dB)");
    for s in snrs {
        eprint!("  {s:>5.0}");
    }
    eprintln!();
    for &n in lens.iter() {
        eprint!("{n:>6}       ");
        for &s in snrs.iter() {
            let r = success_rate(text, n, s, 40);
            eprint!("  {:>4.0}%", r * 100.0);
        }
        eprintln!();
    }
}

#[test]
fn several_ping_lengths_decode_at_good_snr() {
    // Comfortable SNR: every ping length should decode.
    for &n in &[1usize, 2, 3, 7, 15] {
        let (buf, snr) = slot(
            "CQ K1ABC FN42",
            n,
            3000,
            40_000,
            10000.0,
            sigma_for(10000.0, 16.0),
            7 + n as u64,
        );
        assert!(snr > 14.0 && snr < 18.0, "snr {snr}");
        assert_eq!(
            decode_one(&buf).as_deref(),
            Some("CQ K1ABC FN42"),
            "{n} frames at {snr:.1} dB"
        );
    }
}

#[test]
fn longer_pings_decode_at_lower_snr() {
    // A 7-frame ping (coherent averaging) decodes most of the time at a
    // moderate SNR where a single frame often cannot.
    let r7 = success_rate("CQ K1ABC FN42", 7, 6.0, 40);
    assert!(r7 > 0.8, "7-frame success at 6 dB was {:.0}%", r7 * 100.0);
}
