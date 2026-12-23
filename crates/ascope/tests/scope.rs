use ascope::{Config, Scope};
use std::f64::consts::PI;

fn cfg(rate: u32, span: u32, width: usize) -> Config {
    Config {
        rate,
        span_hz: span,
        width,
        top_db: 0,
        range_db: 80,
        avg: 1,
    }
}

struct Rng(u64);
impl Rng {
    fn gauss(&mut self) -> f64 {
        let mut u = || {
            self.0 ^= self.0 << 13;
            self.0 ^= self.0 >> 7;
            self.0 ^= self.0 << 17;
            (self.0 >> 11) as f64 / (1u64 << 53) as f64
        };
        let a = u().max(1e-12);
        let b = u();
        (-2.0 * a.ln()).sqrt() * (2.0 * PI * b).cos()
    }
}

/// Tones (Hz, amplitude of full scale) plus noise (rms) for `secs`.
fn audio(rate: u32, tones: &[(f64, f64)], noise: f64, secs: f64) -> Vec<i16> {
    let mut r = Rng(5);
    (0..(rate as f64 * secs) as usize)
        .map(|n| {
            let t = n as f64 / rate as f64;
            let v: f64 = tones
                .iter()
                .map(|&(f, a)| a * (2.0 * PI * f * t).sin())
                .sum::<f64>()
                + noise * r.gauss();
            (v * 32767.0).round().clamp(-32768.0, 32767.0) as i16
        })
        .collect()
}

fn last_line(s: &mut Scope, x: &[i16]) -> Vec<u8> {
    let mut line = vec![0u8; s.config().width];
    let mut got = None;
    for c in x.chunks(256) {
        s.push(c);
        if let Some(n) = s.read_line(&mut line) {
            got = Some(line[..n].to_vec());
        }
    }
    got.unwrap()
}

fn peak(line: &[u8]) -> (usize, u8) {
    let (i, &v) = line.iter().enumerate().max_by_key(|(_, &v)| v).unwrap();
    (i, v)
}

#[test]
fn a_tone_lands_in_its_column_at_every_rate() {
    for rate in [8000u32, 12000, 16000, 24000, 48000] {
        for (span, width) in [(3000u32, 256usize), (4000, 480), (1000, 100)] {
            if span > rate / 2 {
                continue;
            }
            for f in [300.0, 777.0, (span as f64) * 0.9] {
                let mut s = Scope::new(cfg(rate, span, width)).unwrap();
                let line = last_line(&mut s, &audio(rate, &[(f, 0.5)], 0.0, 0.5));
                let (col, v) = peak(&line);
                let want = (f / span as f64 * width as f64) as i64;
                assert!(
                    (col as i64 - want).abs() <= 1,
                    "rate {rate} span {span} f {f}: column {col}, want {want}"
                );
                // -6 dB of full scale with 80 dB range: about 236.
                assert!(
                    (v as i32 - 236).abs() <= 6,
                    "rate {rate} span {span} f {f}: level {v}"
                );
                assert!(s.column_hz(col).abs_diff(f as u32) <= 2 * span / width as u32 + 1);
            }
        }
    }
}

#[test]
fn levels_follow_the_amplitude_in_db() {
    let mut prev = None;
    for db in [-6.0f64, -20.0, -40.0, -60.0] {
        let a = 10f64.powf(db / 20.0);
        let mut s = Scope::new(cfg(12000, 3000, 256)).unwrap();
        let (_, v) = peak(&last_line(&mut s, &audio(12000, &[(1000.0, a)], 0.0, 0.5)));
        let want = (80.0 + db) / 80.0 * 255.0;
        assert!(
            (v as f64 - want).abs() <= 4.0,
            "{db} dB: {v}, want {want:.0}"
        );
        if let Some(p) = prev {
            assert!(v < p);
        }
        prev = Some(v);
    }
}

#[test]
fn two_tones_close_together_are_two_peaks() {
    // 100 Hz apart, 3000 Hz over 256 columns (11.7 Hz a column).
    let mut s = Scope::new(cfg(12000, 3000, 256)).unwrap();
    let line = last_line(
        &mut s,
        &audio(12000, &[(1000.0, 0.3), (1100.0, 0.3)], 0.0, 0.5),
    );
    let c1 = (1000.0 / 3000.0 * 256.0) as usize;
    let c2 = (1100.0 / 3000.0 * 256.0) as usize;
    let mid = (c1 + c2) / 2;
    assert!(line[c1] > 200 && line[c2] > 200);
    assert!(
        line[mid] + 60 < line[c1],
        "{} {} {}",
        line[c1],
        line[mid],
        line[c2]
    );
}

#[test]
fn a_tone_above_the_span_stays_out_after_decimation() {
    // 48 kHz audio, 3 kHz span (decimated by 6): a strong 9 kHz tone must
    // not fold into the span.
    let mut s = Scope::new(cfg(48000, 3000, 256)).unwrap();
    let line = last_line(
        &mut s,
        &audio(48000, &[(9000.0, 0.5), (1500.0, 0.001)], 0.0, 0.5),
    );
    let (col, v) = peak(&line);
    assert!((col as i64 - 128).abs() <= 1, "peak at {col} ({v})");
    // The weak tone at -60 dB is the strongest thing shown.
    assert!(line
        .iter()
        .enumerate()
        .all(|(i, &x)| (i as i64 - 128).abs() <= 2 || x + 40 < v));
}

#[test]
fn averaging_steadies_the_noise() {
    let spread = |avg: u32| {
        let mut s = Scope::new(Config {
            avg,
            ..cfg(12000, 3000, 256)
        })
        .unwrap();
        let line = last_line(&mut s, &audio(12000, &[], 0.05, 3.0));
        let mean = line.iter().map(|&v| v as f64).sum::<f64>() / line.len() as f64;
        let var = line.iter().map(|&v| (v as f64 - mean).powi(2)).sum::<f64>() / line.len() as f64;
        (mean, var.sqrt())
    };
    let (m1, s1) = spread(1);
    let (m8, s8) = spread(8);
    assert!(s8 < s1 / 2.0, "spread {s1:.1} -> {s8:.1}");
    assert!(m1 > 20.0 && m8 > 20.0 && m1 < 200.0);
}

#[test]
fn silence_is_zero_and_lines_come_at_the_hop_rate() {
    let mut s = Scope::new(cfg(12000, 3000, 128)).unwrap();
    let line = last_line(&mut s, &vec![0i16; 12000]);
    assert!(line.iter().all(|&v| v == 0));
    // 12 kHz decimated by 1 (12000 / 7500): a line every 512 samples.
    let before = s.lines();
    s.push(&vec![0i16; 5120]);
    assert_eq!(s.lines() - before, 10);
    let mut buf = [0u8; 128];
    assert!(s.read_line(&mut buf).is_some());
    assert!(s.read_line(&mut buf).is_none(), "a line is read once");
}

#[test]
fn refuses_bad_settings_and_size() {
    assert!(Scope::new(cfg(7000, 3000, 256)).is_none());
    assert!(Scope::new(cfg(8000, 4500, 256)).is_none());
    assert!(Scope::new(cfg(8000, 3000, 8)).is_none());
    assert!(Scope::new(cfg(8000, 3000, 600)).is_none());
    assert!(Scope::new(Config {
        avg: 0,
        ..cfg(8000, 3000, 256)
    })
    .is_none());
    assert!(Scope::new(Config {
        range_db: 10,
        ..cfg(8000, 3000, 256)
    })
    .is_none());
    let n = std::mem::size_of::<Scope>();
    println!("Scope {n} bytes");
    assert!(n < 20_000);
}

#[test]
fn flat_across_the_span() {
    // A -10 dB tone reads the same (within about 1 dB) anywhere in the
    // span, whatever the decimation.
    for (rate, span) in [
        (48000u32, 3000u32),
        (48000, 1000),
        (24000, 3000),
        (16000, 1000),
        (8000, 3500),
    ] {
        let mut lv = Vec::new();
        for k in 1..=19 {
            let f = span as f64 * k as f64 / 20.0;
            let mut s = Scope::new(cfg(rate, span, 200)).unwrap();
            lv.push(peak(&last_line(&mut s, &audio(rate, &[(f, 0.316)], 0.0, 0.4))).1 as i32);
        }
        let (lo, hi) = (lv.iter().min().unwrap(), lv.iter().max().unwrap());
        assert!(hi - lo <= 4, "rate {rate} span {span}: {lv:?}");
    }
}
