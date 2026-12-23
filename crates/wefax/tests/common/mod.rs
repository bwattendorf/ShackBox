//! Test helpers: charts, noise, a tuning shift, a decode that keeps every
//! event, and error measures.

use wefax::{Decoder, Encoder, Event, Picture, TxConfig};

pub struct Rng(pub u64);
impl Rng {
    pub fn next(&mut self) -> f64 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        (self.0 >> 11) as f64 / (1u64 << 53) as f64
    }
    pub fn gauss(&mut self) -> f64 {
        let u = self.next().max(1e-12);
        let v = self.next();
        (-2.0 * u.ln()).sqrt() * (std::f64::consts::TAU * v).cos()
    }
}

/// A smooth chart: grey rises across the line and down the chart, with a
/// dark vertical bar 40 % of the way across (for slant) and the margin
/// left to the encoder.
pub struct Chart {
    pub w: usize,
    pub h: usize,
}
impl Chart {
    pub fn px(&self, x: usize, y: usize) -> u8 {
        let bar = self.w * 2 / 5;
        if x >= bar && x < bar + self.w / 20 {
            return 20;
        }
        let a = 60.0 + 140.0 * x as f64 / self.w as f64;
        let b = 50.0 * y as f64 / self.h as f64;
        (a + b) as u8
    }
}
impl Picture for Chart {
    fn line(&mut self, y: usize, grey: &mut [u8]) {
        assert_eq!(grey.len(), self.w);
        assert!(y < self.h, "line {y} of {}", self.h);
        for (x, g) in grey.iter_mut().enumerate() {
            *g = self.px(x, y);
        }
    }
}

pub fn encode(cfg: TxConfig) -> Vec<i16> {
    let mut e = Encoder::new();
    assert!(e.start(cfg));
    let mut c = Chart {
        w: cfg.width(),
        h: cfg.lines as usize,
    };
    let mut v = Vec::new();
    while let Some(s) = e.next_sample(&mut c) {
        v.push(s);
    }
    v
}

/// White noise for an SNR in 3 kHz (the encoder's tone has amplitude
/// 16000).
pub fn add_noise(x: &[i16], snr_db: f64, seed: u64) -> Vec<i16> {
    let p_sig = 16000.0f64 * 16000.0 / 2.0;
    // Noise power in 3 kHz of a 12 kHz white noise is half its variance.
    let var = p_sig / 10f64.powf(snr_db / 10.0) * 2.0;
    let sd = var.sqrt();
    let mut r = Rng(seed);
    x.iter()
        .map(|&s| (f64::from(s) + sd * r.gauss()).clamp(-32768.0, 32767.0) as i16)
        .collect()
}

pub fn noise(n: usize, sd: f64, seed: u64) -> Vec<i16> {
    let mut r = Rng(seed);
    (0..n)
        .map(|_| (sd * r.gauss()).clamp(-32768.0, 32767.0) as i16)
        .collect()
}

#[derive(Default, Debug)]
pub struct Got {
    pub starts: Vec<u16>,
    pub lines: Vec<(u32, Vec<u8>)>,
    pub ends: u32,
    pub lost: u32,
    /// Sample count when End or Lost came.
    pub end_at: Option<usize>,
}

pub fn decode_with(dec: &mut Decoder, x: &[i16]) -> Got {
    let mut g = Got::default();
    for (i, chunk) in x.chunks(500).enumerate() {
        dec.push(chunk, |e| match e {
            Event::Start { ioc } => g.starts.push(ioc),
            Event::Line { y, grey } => g.lines.push((y, grey.to_vec())),
            Event::End => {
                g.ends += 1;
                g.end_at.get_or_insert(i * 500);
            }
            Event::Lost => {
                g.lost += 1;
                g.end_at.get_or_insert(i * 500);
            }
        });
    }
    g
}

pub fn decode(x: &[i16]) -> Got {
    let mut d = Decoder::new();
    decode_with(&mut d, x)
}

/// Mean absolute error of the decoded lines against the chart, leaving out
/// the margin and a few pixels around each sharp edge (the bar, the margin
/// edge), at the picture's own width.
pub fn grey_error(g: &Got, w: usize, h: usize) -> f64 {
    let c = Chart { w, h };
    let bar = w * 2 / 5;
    let guard = w / 200 + 3;
    let skip = |x: usize| {
        x < w / 20 + guard
            || (x + guard >= bar && x < bar + guard)
            || (x + guard >= bar + w / 20 && x < bar + w / 20 + guard)
            || x + guard >= w
    };
    let mut sum = 0.0f64;
    let mut n = 0.0f64;
    for (y, line) in &g.lines {
        let y = *y as usize;
        if y >= h {
            continue;
        }
        for (x, &v) in line.iter().enumerate() {
            if skip(x) {
                continue;
            }
            sum += (f64::from(v) - f64::from(c.px(x, y))).abs();
            n += 1.0;
        }
    }
    sum / n.max(1.0)
}

/// Where the dark bar's middle lies in a line (pixels, fractional), from
/// the darkest run near where it should be.
pub fn bar_pos(line: &[u8], w: usize) -> f64 {
    let bar = (w * 2 / 5) as i64;
    let bw = (w / 20) as i64;
    let lo = (bar - 2 * bw).max(0) as usize;
    let hi = ((bar + 3 * bw) as usize).min(line.len());
    let mut s = 0.0;
    let mut sx = 0.0;
    for (x, &v) in line.iter().enumerate().take(hi).skip(lo) {
        let d = (50.0 - f64::from(v)).max(0.0);
        s += d;
        sx += d * x as f64;
    }
    if s == 0.0 {
        return f64::NAN;
    }
    sx / s
}

/// Pixels the bar moves from the first to the last line.
pub fn slant(g: &Got, w: usize) -> f64 {
    let n = g.lines.len();
    let avg = |r: std::ops::Range<usize>| {
        let k = r.len() as f64;
        r.map(|i| bar_pos(&g.lines[i].1, w)).sum::<f64>() / k
    };
    avg(n - 10..n) - avg(0..10)
}

/// Every tone moved by `shift_hz` (an SSB receiver tuned off): Hilbert
/// transform and a complex mix.
pub fn shift(clean: &[i16], shift_hz: f64) -> Vec<i16> {
    let taps: Vec<f64> = (0..127)
        .map(|k| {
            let n = k as i64 - 63;
            if n % 2 == 0 {
                0.0
            } else {
                let w = 0.54 + 0.46 * (std::f64::consts::PI * n as f64 / 64.0).cos();
                2.0 / (std::f64::consts::PI * n as f64) * w
            }
        })
        .collect();
    (0..clean.len())
        .map(|i| {
            let re = if i >= 63 {
                f64::from(clean[i - 63])
            } else {
                0.0
            };
            let mut im = 0.0;
            for (k, t) in taps.iter().enumerate() {
                if *t != 0.0 && i >= k {
                    im += t * f64::from(clean[i - k]);
                }
            }
            let ph = std::f64::consts::TAU * shift_hz * i as f64 / 12_000.0;
            (re * ph.cos() - im * ph.sin()).clamp(-32768.0, 32767.0) as i16
        })
        .collect()
}
