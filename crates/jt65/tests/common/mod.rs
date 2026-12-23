//! Test-only JT65 synthesiser and noise, written for these tests from the
//! protocol description (tone numbers from the crate's encoder; the audio
//! made here, not with the crate's modulator).

use jt65::{Submode, SYMBOLS, TONE_HZ};

pub const RATE: f64 = 12_000.0;
pub const MINUTE: usize = 60 * 12_000;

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
}

/// Add a JT65 signal: sync tone at `f0` Hz, starting `start_s` into the
/// buffer, peak `amp`.
pub fn add_signal(buf: &mut [f64], text: &str, mode: Submode, f0: f64, start_s: f64, amp: f64) {
    let tones = jt65::tones_for(text).expect("packs");
    let sym = 4096.0 / 11025.0;
    let mut ph = 0.0f64;
    let n0 = (start_s * RATE).round() as i64;
    let n_tot = (SYMBOLS as f64 * sym * RATE) as i64;
    for n in 0..n_tot {
        let k = ((n as f64 / RATE) / sym) as usize;
        if k >= SYMBOLS {
            break;
        }
        let f = f0 + (tones[k] as u32 * mode.spacing()) as f64 * TONE_HZ as f64;
        let i = n0 + n;
        if i >= 0 && (i as usize) < buf.len() {
            buf[i as usize] += amp * ph.sin();
        }
        ph += 2.0 * std::f64::consts::PI * f / RATE;
    }
}

/// Amplitude of a sine at `snr_db` in 2500 Hz against noise of standard
/// deviation `sigma` at 12 kHz (flat over 0..6000 Hz).
pub fn amp_for(snr_db: f64, sigma: f64) -> f64 {
    let noise_2500 = sigma * sigma * 2500.0 / 6000.0;
    (2.0 * noise_2500 * 10f64.powf(snr_db / 10.0)).sqrt()
}

pub fn add_noise(buf: &mut [f64], sigma: f64, rng: &mut Rng) {
    for v in buf.iter_mut() {
        *v += sigma * rng.gauss();
    }
}

pub fn to_i16(buf: &[f64]) -> Vec<i16> {
    buf.iter()
        .map(|&v| v.round().clamp(-32768.0, 32767.0) as i16)
        .collect()
}

pub fn receiver(mode: Submode) -> Box<jt65::rx::Receiver> {
    // SAFETY: zero bytes are a valid receiver (all numbers and arrays).
    let mut r: Box<jt65::rx::Receiver> = unsafe { Box::new_zeroed().assume_init() };
    r.configure(mode, 300, 2700);
    r.set_trials(jt65::rx::DEFAULT_TRIALS);
    r.start();
    r
}

/// Run a minute of audio through a receiver; the decoded texts.
pub fn decode(rx: &mut jt65::rx::Receiver, audio: &[i16]) -> Vec<jt65::rx::Decode> {
    rx.start();
    for chunk in audio.chunks(240) {
        rx.push(chunk);
    }
    rx.finish();
    rx.decodes().to_vec()
}
