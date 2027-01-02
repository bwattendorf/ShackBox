//! SSTV Martin M1 and M2: the encoder's audio read back by the decoder,
//! under noise, tuning error and a wrong sample clock. The encoder and the
//! decoder are both ours and the format is from memory of the published
//! descriptions: these tests show they agree with each other and with the
//! timing in the module comment, not that a real SSTV program would read
//! the pictures.
use sstv::{Decoder, Encoder, Event, Image, Mode, HEIGHT, LINE_BYTES, WIDTH};

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> f32 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        (self.0 >> 40) as f32 / (1u64 << 24) as f32
    }
    fn gauss(&mut self) -> f32 {
        (0..12).map(|_| self.next()).sum::<f32>() - 6.0
    }
}

/// A test picture: red grows to the right, green down the picture, blue is
/// wide bars (sharp edges), with a smooth ramp added.
struct Picture;
impl Picture {
    fn px(x: usize, y: usize) -> [u8; 3] {
        let bars = if (x / 40).is_multiple_of(2) { 40 } else { 215 };
        [
            (x * 255 / (WIDTH - 1)) as u8,
            (y * 255 / (HEIGHT - 1)) as u8,
            bars,
        ]
    }
}
impl Image for Picture {
    fn line(&mut self, y: usize, rgb: &mut [u8]) {
        assert_eq!(rgb.len(), LINE_BYTES);
        for x in 0..WIDTH {
            rgb[x * 3..x * 3 + 3].copy_from_slice(&Picture::px(x, y));
        }
    }
}

fn encode(mode: Mode, rate: u32) -> Vec<i16> {
    let mut e = Encoder::new();
    assert!(e.start(mode, rate));
    let mut v = Vec::new();
    while let Some(s) = e.next_sample(&mut Picture) {
        v.push(s);
    }
    v
}

/// Resample by linear interpolation with a ratio (a clock that is off).
fn warp(x: &[i16], ratio: f64) -> Vec<i16> {
    let n = (x.len() as f64 / ratio) as usize - 2;
    (0..n)
        .map(|i| {
            let t = i as f64 * ratio;
            let k = t as usize;
            let f = t - k as f64;
            (x[k] as f64 * (1.0 - f) + x[k + 1] as f64 * f) as i16
        })
        .collect()
}

/// Shift every tone by `shift_hz`, as an SSB receiver tuned off would: build
/// the analytic signal with a 63-tap Hilbert filter, rotate it, take the real
/// part.
fn encode_shifted(mode: Mode, shift_hz: f64) -> Vec<i16> {
    let clean = encode(mode, 12_000);
    let taps: Vec<f64> = (0..63)
        .map(|k| {
            let n = k - 31;
            if n % 2 == 0 {
                0.0
            } else {
                let w = 0.54 + 0.46 * (std::f64::consts::PI * n as f64 / 32.0).cos();
                2.0 / (std::f64::consts::PI * n as f64) * w
            }
        })
        .collect();
    let mut out = Vec::with_capacity(clean.len());
    for i in 0..clean.len() {
        // Both parts are delayed by the filter's 31 samples.
        let mut h = 0.0;
        for (k, t) in taps.iter().enumerate() {
            if i >= k {
                h += t * clean[i - k] as f64;
            }
        }
        let c = if i >= 31 { clean[i - 31] as f64 } else { 0.0 };
        let ph = 2.0 * std::f64::consts::PI * shift_hz * i as f64 / 12_000.0;
        out.push((c * ph.cos() - h * ph.sin()) as i16);
    }
    out
}

/// Band-limited (windowed sinc) resampling from `from` Hz to 12 kHz.
fn to_12k(x: &[i16], from: u32) -> Vec<i16> {
    let ratio = from as f64 / 12_000.0;
    let cut = (1.0 / ratio).min(1.0) * 0.9;
    let n = (x.len() as f64 / ratio) as usize - 40;
    (0..n)
        .map(|i| {
            let t = i as f64 * ratio + 20.0;
            let k = t.floor() as i64;
            let mut s = 0.0;
            for j in (k - 16)..=(k + 16) {
                let d = t - j as f64;
                let w = 0.5 + 0.5 * (std::f64::consts::PI * d / 17.0).cos();
                let sinc = if d == 0.0 {
                    1.0
                } else {
                    (std::f64::consts::PI * cut * d).sin() / (std::f64::consts::PI * cut * d)
                };
                if j >= 0 && (j as usize) < x.len() {
                    s += x[j as usize] as f64 * w * sinc * cut;
                }
            }
            s as i16
        })
        .collect()
}

struct Got {
    mode: Option<Mode>,
    lines: Vec<Option<Vec<u8>>>,
    ended: bool,
    lost: bool,
}

fn decode(audio: &[i16]) -> Got {
    let mut g = Got {
        mode: None,
        lines: vec![None; HEIGHT],
        ended: false,
        lost: false,
    };
    let mut d = Decoder::new();
    // A real transmission does not stop dead: the receive filters lag by a few
    // milliseconds, so the last pixels come out only if the audio goes on.
    let mut audio = audio.to_vec();
    audio.extend(std::iter::repeat_n(0i16, 600));
    for c in audio.chunks(997) {
        d.push(c, |e| match e {
            Event::Start(m) => g.mode = Some(m),
            Event::Line { y, rgb } => g.lines[y as usize] = Some(rgb.to_vec()),
            Event::End => g.ended = true,
            Event::Lost => g.lost = true,
        });
    }
    g
}

/// Mean absolute error over the picture, not counting pixels within `skip` of
/// a vertical bar edge in blue (the sharp edges are bound to blur), and the
/// number of lines missing.
fn error(g: &Got, skip: usize) -> (f64, usize) {
    let (mut sum, mut n, mut missing) = (0.0, 0usize, 0);
    for y in 0..HEIGHT {
        let Some(l) = &g.lines[y] else {
            missing += 1;
            continue;
        };
        for x in 0..WIDTH {
            let edge = (x % 40 < skip || x % 40 >= 40 - skip) && x > 0;
            let want = Picture::px(x, y);
            for c in 0..3 {
                if c == 2 && edge {
                    continue;
                }
                sum += (l[x * 3 + c] as f64 - want[c] as f64).abs();
                n += 1;
            }
        }
    }
    (sum / n.max(1) as f64, missing)
}

#[test]
fn the_timing_matches_the_published_line_lengths() {
    // 446.446 ms for M1 and 226.798 ms for M2 are the figures usually quoted.
    assert_eq!(Mode::M1.line_ns(), 446_446_000);
    assert_eq!(Mode::M2.line_ns(), 226_798_000);
    // The audio length: leaders and break 610 ms, VIS 300 ms, 256 lines.
    let a = encode(Mode::M2, 12_000);
    let want = (610_000_000u64 + 300_000_000 + 256 * 226_798_000) as f64 / 1e9 * 12_000.0;
    assert!(
        (a.len() as f64 - want).abs() < 12.0,
        "{} samples, want {want}",
        a.len()
    );
}

#[test]
fn martin_m1_reads_back_clean() {
    let g = decode(&encode(Mode::M1, 12_000));
    assert_eq!(g.mode, Some(Mode::M1));
    assert!(g.ended && !g.lost);
    let (e, missing) = error(&g, 4);
    assert_eq!(missing, 0);
    assert!(e < 3.0, "mean error {e} of 255");
}

#[test]
fn martin_m2_reads_back_clean() {
    let g = decode(&encode(Mode::M2, 12_000));
    assert_eq!(g.mode, Some(Mode::M2));
    assert!(g.ended && !g.lost);
    let (e, missing) = error(&g, 6);
    assert_eq!(missing, 0);
    assert!(e < 6.0, "mean error {e} of 255");
}

#[test]
fn the_transmitter_rate_does_not_matter() {
    for rate in [8_000u32, 24_000, 48_000] {
        let a = encode(Mode::M2, rate);
        let at12 = to_12k(&a, rate);
        let g = decode(&at12);
        assert_eq!(g.mode, Some(Mode::M2), "rate {rate}");
        let (e, missing) = error(&g, 6);
        assert!(
            missing <= 2 && e < 9.0,
            "rate {rate}: error {e}, {missing} missing"
        );
    }
}

#[test]
fn a_noisy_picture_still_comes_through() {
    let clean = encode(Mode::M1, 12_000);
    let p: f64 = clean.iter().map(|&v| (v as f64).powi(2)).sum::<f64>() / clean.len() as f64;
    let mut last = 0.0;
    for (snr, limit) in [(30.0, 7.0), (25.0, 10.0), (20.0, 18.0)] {
        // SNR in 3 kHz of audio.
        let sigma = (p / 10f64.powf(snr / 10.0) * 6000.0 / 3000.0).sqrt() as f32;
        let mut rng = Rng(7);
        let noisy: Vec<i16> = clean
            .iter()
            .map(|&v| (v as f32 + sigma * rng.gauss()) as i16)
            .collect();
        let g = decode(&noisy);
        assert_eq!(g.mode, Some(Mode::M1), "{snr} dB");
        let (e, missing) = error(&g, 4);
        assert!(
            missing <= 4 && e < limit,
            "{snr} dB: error {e}, {missing} missing"
        );
        assert!(e >= last - 0.5, "more noise, not less error");
        last = e;
    }
}

#[test]
fn a_wrong_sample_clock_is_followed_line_by_line() {
    for ratio in [0.998, 1.002, 1.004] {
        let g = decode(&warp(&encode(Mode::M1, 12_000), ratio));
        assert_eq!(g.mode, Some(Mode::M1), "ratio {ratio}");
        let (e, missing) = error(&g, 5);
        assert!(
            missing == 0 && e < 6.0,
            "ratio {ratio}: error {e}, {missing} missing, ended {}",
            g.ended
        );
    }
}

#[test]
fn a_receiver_tuned_off_is_corrected_from_the_sync_tone() {
    for shift in [-40.0, 25.0, 60.0] {
        let g = decode(&encode_shifted(Mode::M1, shift));
        assert_eq!(g.mode, Some(Mode::M1), "shift {shift}");
        let (e, missing) = error(&g, 5);
        // 60 Hz uncorrected would be 19 levels on every pixel.
        assert!(
            missing == 0 && e < 6.0,
            "shift {shift} Hz: error {e}, {missing} missing"
        );
        // The first line is read before any sync pulse can correct the tuning:
        // the VIS bits must have supplied it.
        let l0 = g.lines[0].as_ref().expect("line 0");
        let e0: f64 = (0..WIDTH)
            .map(|x| (f64::from(l0[x * 3]) - f64::from(Picture::px(x, 0)[0])).abs())
            .sum::<f64>()
            / WIDTH as f64;
        assert!(e0 < 9.0, "shift {shift} Hz: first line error {e0}");
    }
}

#[test]
fn noise_and_other_signals_start_no_picture() {
    let mut rng = Rng(3);
    let noise: Vec<i16> = (0..12_000 * 40)
        .map(|_| (2000.0 * rng.gauss()) as i16)
        .collect();
    let g = decode(&noise);
    assert!(g.mode.is_none() && g.lines.iter().all(|l| l.is_none()));
    // A steady 1900 Hz tone (a leader with nothing after it).
    let tone: Vec<i16> = (0..12_000 * 20)
        .map(|i| {
            (6000.0 * (2.0 * std::f64::consts::PI * 1900.0 * i as f64 / 12_000.0).sin()) as i16
        })
        .collect();
    let g = decode(&tone);
    assert!(g.mode.is_none());
    // A different VIS code (here 0x10) is ignored: flip a data bit of the
    // M2 code in the encoder's output is awkward, so check by parity instead:
    // M1 with a bit of its VIS destroyed is not accepted.
    let mut a = encode(Mode::M1, 12_000);
    // The start bit begins at 610 ms; bit 3 of the code is slot 4 (30 ms
    // each) from there. Replace it with the opposite tone.
    let t0 = 12_000 * 610 / 1000 + 4 * 360;
    let flipped: Vec<i16> = (0..360)
        .map(|i| {
            (8000.0 * (2.0 * std::f64::consts::PI * 1100.0 * i as f64 / 12_000.0).sin()) as i16
        })
        .collect();
    // The bit was 1100 Hz for M1 (44 = 0b0101100: bit 2 and 3 are 1): force 1300 instead.
    let zero: Vec<i16> = (0..360)
        .map(|i| {
            (8000.0 * (2.0 * std::f64::consts::PI * 1300.0 * i as f64 / 12_000.0).sin()) as i16
        })
        .collect();
    let _ = flipped;
    a[t0..t0 + 360].copy_from_slice(&zero);
    // (The header and two lines: too few to join the picture late.)
    let g = decode(&a[..12_000 * 2]);
    assert!(
        g.mode.is_none(),
        "a damaged VIS (parity) must not start a picture"
    );
}

#[test]
fn a_wrong_parity_bit_alone_starts_no_picture() {
    // The code itself stays a valid M1; only the parity slot (the ninth,
    // 30 ms each from the start bit at 610 ms) is turned to the other tone.
    let mut a = encode(Mode::M1, 12_000);
    let t0 = 12_000 * 610 / 1000 + 8 * 360;
    let tone = |hz: f64| -> Vec<i16> {
        (0..360)
            .map(|i| {
                (8000.0 * (2.0 * std::f64::consts::PI * hz * i as f64 / 12_000.0).sin()) as i16
            })
            .collect()
    };
    // 44 = 0b0101100 has three ones: the parity bit is 1 (1100 Hz) to make
    // the count even. Send 1300 instead.
    a[t0..t0 + 360].copy_from_slice(&tone(1300.0));
    assert!(decode(&a[..12_000 * 2]).mode.is_none());
    // And the untouched file does start (so the test would notice a shift in
    // where the slots are).
    assert_eq!(decode(&encode(Mode::M1, 12_000)).mode, Some(Mode::M1));
}

#[test]
fn two_pictures_in_a_row_both_come_out() {
    let mut a = encode(Mode::M2, 12_000);
    let b = a.clone();
    a.extend(vec![0i16; 12_000]);
    a.extend(b);
    a.extend(vec![0i16; 600]);
    let mut d = Decoder::new();
    let (mut starts, mut ends) = (0, 0);
    for c in a.chunks(1000) {
        d.push(c, |e| match e {
            Event::Start(_) => starts += 1,
            Event::End => ends += 1,
            _ => {}
        });
    }
    assert_eq!((starts, ends), (2, 2));
}

#[test]
fn a_cut_transmission_ends_with_lost_not_a_hang() {
    let a = encode(Mode::M2, 12_000);
    let g = decode(&a[..a.len() / 2]);
    assert!(g.mode.is_some() && !g.ended);
    // The decoder is still busy: feeding silence ends it.
    let mut d = Decoder::new();
    let mut lost = false;
    d.push(&a[..a.len() / 2], |_| {});
    // After the rest of its length, in case the signal comes back.
    for _ in 0..35 {
        d.push(&vec![0i16; 12_000], |e| lost |= e == Event::Lost);
    }
    assert!(lost && !d.busy());
}
