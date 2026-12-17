//! Synthetic band audio for the skimmer tests: keyed CW stations made by
//! the keyer, plus white noise.
use cw::keyer::Keyer;
use skimmer::{Skimmer, Spot, FS};

pub struct Rng(pub u64);
impl Rng {
    pub fn u(&mut self) -> f64 {
        let mut x = self.0;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        self.0 = x;
        ((x >> 11) as f64 + 0.5) / (1u64 << 53) as f64
    }
    pub fn gauss(&mut self) -> f64 {
        let (a, b) = (self.u(), self.u());
        (-2.0 * a.ln()).sqrt() * (2.0 * std::f64::consts::PI * b).cos()
    }
}

pub struct Station {
    pub call: &'static str,
    pub hz: f64,
    pub wpm: f32,
    /// Peak amplitude of the tone.
    pub amp: f64,
    /// Start, seconds.
    pub start: f64,
    /// Frequency drift, Hz per second.
    pub drift: f64,
    /// What it sends (repeated with a pause of `pause` seconds).
    pub text: String,
    pub pause: f64,
}

impl Station {
    pub fn cq(call: &'static str, hz: f64, wpm: f32, amp: f64, start: f64) -> Station {
        Station {
            call,
            hz,
            wpm,
            amp,
            start,
            drift: 0.0,
            text: format!("CQ CQ DE {call} {call} K"),
            pause: 2.0,
        }
    }
}

/// Key states at FS for `text`, repeated to fill `len` samples after
/// `start` seconds, with `pause` seconds between.
fn keying(st: &Station, len: usize) -> Vec<bool> {
    let mut v = vec![false; (st.start * FS as f64) as usize];
    while v.len() < len {
        let mut k = Keyer::new(FS);
        k.set_speed(st.wpm, st.wpm, 50);
        k.send(&st.text);
        while k.busy() && v.len() < len {
            v.push(k.tick());
        }
        let p = (st.pause * FS as f64) as usize;
        v.extend(std::iter::repeat_n(false, p));
    }
    v.truncate(len);
    v
}

/// `secs` of audio: the stations, plus noise of standard deviation `sigma`.
pub fn band(stations: &[Station], secs: f64, sigma: f64, seed: u64) -> Vec<i16> {
    let len = (secs * FS as f64) as usize;
    let mut acc = vec![0.0f64; len];
    let ramp = (0.005 * FS as f64) as i32;
    for st in stations {
        let key = keying(st, len);
        let mut env = 0i32;
        let mut ph = 0.0f64;
        for (i, &k) in key.iter().enumerate() {
            env = if k {
                (env + 1).min(ramp)
            } else {
                (env - 1).max(0)
            };
            let e = 0.5 - 0.5 * (std::f64::consts::PI * env as f64 / ramp as f64).cos();
            let t = i as f64 / FS as f64;
            let f = st.hz + st.drift * t;
            ph += 2.0 * std::f64::consts::PI * f / FS as f64;
            acc[i] += st.amp * e * ph.sin();
        }
    }
    let mut r = Rng(seed);
    acc.iter()
        .map(|&v| (v + sigma * r.gauss()).clamp(-32767.0, 32767.0) as i16)
        .collect()
}

/// Noise sigma for a tone of peak amplitude `amp` at `snr_db` in 500 Hz.
pub fn sigma_for(amp: f64, snr_db: f64) -> f64 {
    let tone = amp * amp / 2.0;
    let noise_500 = tone / 10f64.powf(snr_db / 10.0);
    (noise_500 * (FS as f64 / 2.0) / 500.0).sqrt()
}

/// Run the skimmer over `audio` in 10 ms pieces; all its spots.
pub fn skim(audio: &[i16]) -> Vec<Spot> {
    let mut s = Box::new(Skimmer::new());
    s.reset();
    let mut spots = Vec::new();
    for c in audio.chunks(120) {
        s.push(c);
        while let Some(sp) = s.spot() {
            spots.push(sp);
        }
    }
    spots
}
