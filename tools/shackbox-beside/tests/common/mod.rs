//! Made-up sound for the tests and for `examples/made_up_sound.rs`. Nothing
//! here was recorded from the air.

use std::f64::consts::PI;

pub const RATE: u32 = 12_000;

pub struct Rng(pub u64);
impl Rng {
    fn uniform(&mut self) -> f64 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        ((self.0 >> 32) as f64 + 0.5) / 4294967296.0
    }
    fn gauss(&mut self) -> f64 {
        let (u, v) = (self.uniform(), self.uniform());
        (-2.0 * u.ln()).sqrt() * (2.0 * PI * v).cos()
    }
}

pub fn noise(seconds: f64, rate: u32, level: f64, seed: u64) -> Vec<f64> {
    let mut r = Rng(seed);
    (0..(seconds * f64::from(rate)) as usize)
        .map(|_| level * r.gauss())
        .collect()
}

pub fn to_i16(x: &[f64]) -> Vec<i16> {
    x.iter()
        .map(|v| v.round().clamp(-32768.0, 32767.0) as i16)
        .collect()
}

/// Minutes of WWV's 100 Hz code from 2026 day 359 20:08 on, typed from NIST
/// SP 432's table: seconds with a 1, with a marker, and the empty one.
pub fn wwv(minutes: u32, rate: u32, amp: f64, sd: f64) -> Vec<f64> {
    let mut out = noise(f64::from(minutes) * 60.0, rate, sd, 11);
    let mut ones: Vec<usize> = Vec::new();
    // year 26, day 359, hour 20, summer time, UT1 +0.2 s
    ones.extend([5, 6, 52]);
    ones.extend([30, 33, 35, 37, 40, 41]);
    ones.extend([26, 55, 50, 57]);
    for m in 0..minutes as usize {
        let minute = 8 + m;
        let mut now = ones.clone();
        now.extend(
            (0..4)
                .filter(|b| (minute % 10) >> b & 1 == 1)
                .map(|b| 10 + b),
        );
        now.extend(
            (0..3)
                .filter(|b| (minute / 10) >> b & 1 == 1)
                .map(|b| 15 + b),
        );
        for s in 0..60 {
            let ms = match s {
                0 => 0,
                9 | 19 | 29 | 39 | 49 | 59 => 770,
                s if now.contains(&s) => 470,
                _ => 170,
            };
            let at = (m * 60 + s) * rate as usize;
            let on = at + rate as usize * 30 / 1000;
            let len = rate as usize * ms / 1000;
            for (i, v) in out.iter_mut().enumerate().skip(on).take(len) {
                *v += amp * (2.0 * PI * 100.0 * i as f64 / f64::from(rate)).sin();
            }
        }
    }
    out
}

/// Feld Hell of `text` on `hz`, after a second of noise.
pub fn hell(text: &str, rate: u32, hz: f32, amp: f64, sd: f64) -> Vec<f64> {
    let mut m = hell::modulator::Modulator::new();
    m.set_tone(hz);
    assert_eq!(m.send(text.as_bytes()), text.len());
    m.start();
    m.stop();
    let step = hell::modulator::RATE / rate;
    let keyed: Vec<i16> = std::iter::from_fn(|| m.next_sample())
        .step_by(step as usize)
        .collect();
    let peak = f64::from(keyed.iter().map(|v| v.unsigned_abs()).max().unwrap_or(1));
    let mut out = noise(keyed.len() as f64 / f64::from(rate) + 2.0, rate, sd, 5);
    for (o, k) in out[rate as usize..].iter_mut().zip(&keyed) {
        *o += amp * f64::from(*k) / peak;
    }
    out
}

/// Add a JT signal starting `start_s` in: its tones, seconds a tone, Hz a tone.
pub fn add_tones(
    buf: &mut [f64],
    tones: &[u8],
    sym_s: f64,
    step: f64,
    f0: f64,
    start: f64,
    a: f64,
) {
    let mut ph = 0.0;
    let n = (tones.len() as f64 * sym_s * f64::from(RATE)) as usize;
    let at = (start * f64::from(RATE)) as usize;
    for i in 0..n {
        let k = (i as f64 / f64::from(RATE) / sym_s) as usize;
        let Some(t) = tones.get(k) else { break };
        if let Some(v) = buf.get_mut(at + i) {
            *v += a * f64::sin(ph);
        }
        ph += 2.0 * PI * (f0 + f64::from(*t) * step) / f64::from(RATE);
    }
}

pub fn add_jt65(buf: &mut [f64], text: &str, hz: f64, start: f64, a: f64) {
    let t = jt65::tones_for(text).expect("packs");
    add_tones(buf, &t, 4096.0 / 11025.0, 11025.0 / 4096.0, hz, start, a);
}

pub fn add_jt9(buf: &mut [f64], text: &str, hz: f64, start: f64, a: f64) {
    let t = jt9::tones_for(text).expect("packs");
    add_tones(buf, &t, 6912.0 / 12000.0, 12000.0 / 6912.0, hz, start, a);
}

/// A 16-bit WAV file.
pub fn wav(x: &[i16], rate: u32, channels: u16) -> Vec<u8> {
    let data = x.len() as u32 * 2;
    let mut b = b"RIFF".to_vec();
    b.extend((36 + data).to_le_bytes());
    b.extend(b"WAVEfmt ");
    b.extend(16u32.to_le_bytes());
    b.extend(1u16.to_le_bytes());
    b.extend(channels.to_le_bytes());
    b.extend(rate.to_le_bytes());
    b.extend((rate * u32::from(channels) * 2).to_le_bytes());
    b.extend((channels * 2).to_le_bytes());
    b.extend(16u16.to_le_bytes());
    b.extend(b"data");
    b.extend(data.to_le_bytes());
    b.extend(x.iter().flat_map(|v| v.to_le_bytes()));
    b
}
