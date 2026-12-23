use audio::{Fanout, Resampler};
use std::sync::Mutex;

fn tone(f: f64, fs: f64, n: usize, amp: f64) -> Vec<i16> {
    (0..n)
        .map(|i| (amp * (2.0 * std::f64::consts::PI * f * i as f64 / fs).sin()) as i16)
        .collect()
}

fn convert(x: &[i16], in_hz: u32, out_hz: u32) -> Vec<i16> {
    let mut r = Resampler::new();
    assert!(r.configure(in_hz, out_hz));
    let mut o = Vec::new();
    for &v in x {
        r.push(v, |y| o.push(y));
    }
    o
}

fn rms(x: &[i16]) -> f64 {
    (x.iter().map(|&v| (v as f64).powi(2)).sum::<f64>() / x.len() as f64).sqrt()
}

#[test]
fn output_count_follows_the_ratio() {
    for (a, b) in [
        (16_000u32, 12_000u32),
        (48_000, 12_000),
        (8_000, 12_000),
        (9_600, 12_000),
        (24_000, 12_000),
        (12_000, 12_000),
    ] {
        let o = convert(&vec![0i16; a as usize], a, b);
        assert!(
            (o.len() as i64 - b as i64).abs() <= 2,
            "{a}->{b}: {}",
            o.len()
        );
    }
}

#[test]
fn a_tone_keeps_its_level_and_its_phase_up_to_the_filter_delay() {
    // Output k stands for input time k*M/L - 32 (half the filter), so it must
    // match the same sine evaluated there.
    for (a, b, m_over_l) in [
        (16_000u32, 12_000u32, 4.0 / 3.0),
        (48_000, 12_000, 4.0),
        (8_000, 12_000, 2.0 / 3.0),
        (9_600, 12_000, 0.8),
    ] {
        let f = 1000.0;
        let x = tone(f, a as f64, a as usize, 8000.0);
        let y = convert(&x, a, b);
        let mut worst = 0.0f64;
        for (k, &v) in y.iter().enumerate().skip(100).take(2000) {
            let t = k as f64 * m_over_l - 32.0;
            let want = 8000.0 * (2.0 * std::f64::consts::PI * f * t / a as f64).sin();
            worst = worst.max((v as f64 - want).abs());
        }
        assert!(worst < 80.0, "{a}->{b}: worst error {worst} of 8000");
    }
}

#[test]
fn what_would_alias_is_removed() {
    // 7 kHz at 16 kHz would land at 5 kHz after a plain decimation to 12 kHz.
    let y = convert(&tone(7000.0, 16_000.0, 16_000, 8000.0), 16_000, 12_000);
    let wanted = convert(&tone(1000.0, 16_000.0, 16_000, 8000.0), 16_000, 12_000);
    let att = 20.0 * (rms(&y[200..]) / rms(&wanted[200..])).log10();
    assert!(att < -40.0, "alias only {att} dB down");
    // And 20 kHz at 48 kHz.
    let y = convert(&tone(7000.0, 48_000.0, 48_000, 8000.0), 48_000, 12_000);
    let att = 20.0 * (rms(&y[200..]) / 5656.0).log10();
    assert!(att < -40.0, "alias only {att} dB down");
}

#[test]
fn a_ratio_needing_too_many_phases_is_refused() {
    let mut r = Resampler::new();
    assert!(!r.configure(44_100, 12_000));
    assert!(!r.configure(0, 12_000));
    let mut n = 0;
    r.push(100, |_| n += 1);
    assert_eq!(n, 0, "no output when not configured");
}

static GOT: Mutex<[Vec<i16>; 2]> = Mutex::new([Vec::new(), Vec::new()]);
extern "C" fn a(p: *const i16, n: i32) {
    GOT.lock().unwrap()[0].extend_from_slice(unsafe { std::slice::from_raw_parts(p, n as usize) });
}
extern "C" fn b(p: *const i16, n: i32) {
    GOT.lock().unwrap()[1].extend_from_slice(unsafe { std::slice::from_raw_parts(p, n as usize) });
}

#[test]
fn every_consumer_gets_the_feed_at_its_own_rate_and_removal_stops_it() {
    let mut f: Fanout<2> = Fanout::new();
    f.set_input_rate(16_000);
    let ia = f.add(16_000, a).unwrap();
    let ib = f.add(12_000, b).unwrap();
    assert!(f.add(12_000, b).is_none(), "full");
    let x = tone(1000.0, 16_000.0, 16_000, 8000.0);
    for &v in &x {
        f.feed(v);
    }
    {
        let g = GOT.lock().unwrap();
        // Unconverted: the same samples, in whole blocks.
        assert_eq!(g[0][..], x[..g[0].len()]);
        assert!(g[0].len() >= 16_000 - 64);
        // Converted: three quarters as many.
        assert!(
            (g[1].len() as i64 - 12_000).abs() <= 64 + 2,
            "{}",
            g[1].len()
        );
    }
    f.remove(ia);
    f.remove(ib);
    let (la, lb) = {
        let g = GOT.lock().unwrap();
        (g[0].len(), g[1].len())
    };
    for &v in &x {
        f.feed(v);
    }
    let g = GOT.lock().unwrap();
    assert_eq!((g[0].len(), g[1].len()), (la, lb));
}
