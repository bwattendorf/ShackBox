//! Test-only JT9 synthesiser and noise (tone numbers from the crate's
//! encoder; the audio made here, not with the crate's modulator).

pub const RATE: f64 = 12_000.0;
pub const MINUTE: usize = 60 * 12_000;
const SIGMA: f64 = 1000.0;

pub struct Rng(pub u64);
impl Rng {
    fn uniform(&mut self) -> f64 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        ((self.0 >> 32) as f64 + 0.5) / 4294967296.0
    }
    pub fn gauss(&mut self) -> f64 {
        let (u, v) = (self.uniform(), self.uniform());
        (-2.0 * u.ln()).sqrt() * (2.0 * std::f64::consts::PI * v).cos()
    }
}

/// A minute of audio: signals (text, sync tone Hz, start s, SNR dB in
/// 2500 Hz) in white noise of standard deviation 1000.
pub fn minute(signals: &[(&str, f64, f64, f64)], seed: u64) -> Vec<i16> {
    let mut buf = vec![0.0f64; MINUTE];
    for &(text, f0, start, snr) in signals {
        let tones = jt9::tones_for(text).expect("packs");
        let amp = (2.0 * SIGMA * SIGMA * 2500.0 / 6000.0 * 10f64.powf(snr / 10.0)).sqrt();
        let n0 = (start * RATE).round() as i64;
        let mut ph = 0.0f64;
        for n in 0..(85 * 6912) as i64 {
            let k = (n / 6912) as usize;
            let f = f0 + tones[k] as f64 * 12000.0 / 6912.0;
            let i = n0 + n;
            if i >= 0 && (i as usize) < buf.len() {
                buf[i as usize] += amp * ph.sin();
            }
            ph += 2.0 * std::f64::consts::PI * f / RATE;
        }
    }
    let mut rng = Rng(seed);
    buf.iter()
        .map(|&v| (v + SIGMA * rng.gauss()).round().clamp(-32768.0, 32767.0) as i16)
        .collect()
}

pub fn receiver() -> Box<jt9::rx::Receiver> {
    // SAFETY: zero bytes are a valid receiver (all numbers and arrays).
    unsafe { Box::new_zeroed().assume_init() }
}

pub fn decode(rx: &mut jt9::rx::Receiver, audio: &[i16]) -> Vec<String> {
    rx.start();
    for c in audio.chunks(240) {
        rx.push(c);
    }
    rx.finish();
    rx.decodes()
        .iter()
        .map(|d| d.text.as_str().to_string())
        .collect()
}
