//! SSTV Scottie S1/S2/DX, Robot 36/72 and PD90/120/180: each mode's encoder
//! audio read back by the decoder, clean, under noise, tuning error and a
//! wrong sample clock; every VIS code; a wrong parity refused; the mode mask.
//! Encoder and decoder are both ours, built from the Dayton Paper's figures:
//! these tests show they agree with each other and with those figures, not
//! that a real SSTV program would read the pictures.
use sstv::{
    rgb_to_ycc, ycc_to_rgb, Decoder, Encoder, Event, Image, Mode, ALL_MODES, ALL_MODES_MASK,
};

const NEW: [Mode; 8] = [
    Mode::S1,
    Mode::S2,
    Mode::SDX,
    Mode::R36,
    Mode::R72,
    Mode::PD90,
    Mode::PD120,
    Mode::PD180,
];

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

/// Red grows to the right, green down the picture, blue is 8 wide bars.
struct Picture {
    w: usize,
    h: usize,
}
impl Picture {
    fn of(m: Mode) -> Picture {
        Picture {
            w: m.width(),
            h: m.height(),
        }
    }
    fn px(&self, x: usize, y: usize) -> [u8; 3] {
        let bars = if (x / (self.w / 8)).is_multiple_of(2) {
            40
        } else {
            215
        };
        [
            (x * 255 / (self.w - 1)) as u8,
            (y * 255 / (self.h - 1)) as u8,
            bars,
        ]
    }
}
impl Image for Picture {
    fn line(&mut self, y: usize, rgb: &mut [u8]) {
        assert_eq!(rgb.len(), self.w * 3);
        assert!(y < self.h);
        for x in 0..self.w {
            rgb[x * 3..x * 3 + 3].copy_from_slice(&self.px(x, y));
        }
    }
}

fn encode(mode: Mode, rate: u32) -> Vec<i16> {
    let mut e = Encoder::new();
    assert!(e.start(mode, rate));
    let mut p = Picture::of(mode);
    let mut v = Vec::new();
    while let Some(s) = e.next_sample(&mut p) {
        v.push(s);
    }
    v
}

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

/// Every tone moved by `shift_hz` (an SSB receiver tuned off).
fn shift(clean: &[i16], shift_hz: f64) -> Vec<i16> {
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
    (0..clean.len())
        .map(|i| {
            let mut h = 0.0;
            for (k, t) in taps.iter().enumerate() {
                if i >= k {
                    h += t * clean[i - k] as f64;
                }
            }
            let c = if i >= 31 { clean[i - 31] as f64 } else { 0.0 };
            let ph = 2.0 * std::f64::consts::PI * shift_hz * i as f64 / 12_000.0;
            (c * ph.cos() - h * ph.sin()) as i16
        })
        .collect()
}

fn noisy(clean: &[i16], snr_db: f64, seed: u64) -> Vec<i16> {
    let p: f64 = clean.iter().map(|&v| (v as f64).powi(2)).sum::<f64>() / clean.len() as f64;
    // SNR in 3 kHz of the 6 kHz audio band.
    let sigma = (p / 10f64.powf(snr_db / 10.0) * 2.0).sqrt() as f32;
    let mut rng = Rng(seed);
    clean
        .iter()
        .map(|&v| (v as f32 + sigma * rng.gauss()) as i16)
        .collect()
}

struct Got {
    mode: Option<Mode>,
    lines: Vec<Option<Vec<u8>>>,
    order_ok: bool,
    ended: bool,
    lost: bool,
}

fn decode_with(audio: &[i16], mask: u32) -> Got {
    let mut g = Got {
        mode: None,
        lines: vec![None; 496],
        order_ok: true,
        ended: false,
        lost: false,
    };
    let mut d = Decoder::new();
    d.set_modes(mask);
    let mut audio = audio.to_vec();
    audio.extend(std::iter::repeat_n(0i16, 600));
    let mut next = 0usize;
    for c in audio.chunks(997) {
        d.push(c, |e| match e {
            Event::Start(m) => g.mode = Some(m),
            Event::Line { y, rgb } => {
                g.order_ok &= y as usize == next;
                next = y as usize + 1;
                g.lines[y as usize] = Some(rgb.to_vec());
            }
            Event::End => g.ended = true,
            Event::Lost => g.lost = true,
        });
    }
    g
}

fn decode(audio: &[i16]) -> Got {
    decode_with(audio, ALL_MODES_MASK)
}

/// Mean absolute error over the picture (blue skips `skip` pixels each side
/// of a bar edge, which is bound to blur; in the Y, R-Y, B-Y modes the
/// colour difference spreads the blur to red and green too), and lines missing.
fn error(mode: Mode, g: &Got, skip: usize) -> (f64, usize) {
    let pic = Picture::of(mode);
    let bar = pic.w / 8;
    let ycc = matches!(
        mode,
        Mode::R36 | Mode::R72 | Mode::PD90 | Mode::PD120 | Mode::PD180
    );
    let (mut sum, mut n, mut missing) = (0.0, 0usize, 0);
    for y in 0..pic.h {
        let Some(l) = &g.lines[y] else {
            missing += 1;
            continue;
        };
        assert_eq!(l.len(), pic.w * 3);
        for x in 0..pic.w {
            let edge = (x % bar < skip || x % bar >= bar - skip) && x > skip;
            let want = pic.px(x, y);
            for c in 0..3 {
                if edge && (c == 2 || ycc) {
                    continue;
                }
                sum += (l[x * 3 + c] as f64 - want[c] as f64).abs();
                n += 1;
            }
        }
    }
    (sum / n.max(1) as f64, missing)
}

/// Edge pixels skipped per mode: about 10 audio samples of blur.
fn skip(mode: Mode) -> usize {
    match mode {
        Mode::R36 => 10,
        Mode::PD120 => 12,
        Mode::S2 | Mode::R72 | Mode::PD180 => 6,
        _ => 4,
    }
}

#[test]
fn the_timing_matches_the_published_line_lengths() {
    // Sums of the parts in the Dayton Paper's tables.
    let want = [
        (Mode::M1, 446_446_000u64),
        (Mode::M2, 226_798_000),
        (Mode::S1, 428_220_000),
        (Mode::S2, 277_692_000),
        (Mode::SDX, 1_050_300_000),
        (Mode::R36, 150_000_000),
        (Mode::R72, 300_000_000),
        (Mode::PD90, 703_040_000),
        (Mode::PD120, 508_480_000),
        (Mode::PD180, 754_240_000),
    ];
    for (m, ns) in want {
        assert_eq!(m.line_ns(), ns, "{}", m.name());
    }
    // The names say how long a picture takes (PD120 "just over 2 minutes").
    let secs = [
        (Mode::R36, 36),
        (Mode::R72, 72),
        (Mode::PD90, 90),
        (Mode::PD120, 126),
        (Mode::PD180, 187),
        (Mode::S1, 110),
        (Mode::S2, 71),
        (Mode::SDX, 269),
    ];
    for (m, s) in secs {
        assert_eq!(
            (m.picture_ns() as f64 / 1e9).round() as u32,
            s,
            "{}",
            m.name()
        );
        // The progress bar's figure rounds up.
        assert_eq!(
            m.picture_seconds(),
            (m.picture_ns() / 1_000_000_000) as u32 + 1
        );
    }
    // The audio is the preamble (610 ms leaders, 300 ms VIS) plus the picture.
    for m in [Mode::S2, Mode::R36, Mode::PD90] {
        let a = encode(m, 12_000);
        let want = (910_000_000 + m.picture_ns()) as f64 / 1e9 * 12_000.0;
        assert!(
            (a.len() as f64 - want).abs() < 2.0,
            "{}: {} samples, want {want}",
            m.name(),
            a.len()
        );
    }
}

#[test]
fn every_vis_code_and_mode_number_is_distinct() {
    for (i, a) in ALL_MODES.iter().enumerate() {
        assert_eq!(Mode::from_vis(a.vis()), Some(*a));
        assert_eq!(Mode::from_code(a.code()), Some(*a));
        assert!(a.vis() < 128);
        for b in &ALL_MODES[i + 1..] {
            assert_ne!(a.vis(), b.vis());
        }
    }
    assert_eq!(Mode::from_code(0), None);
    assert_eq!(Mode::from_code(19), None);
}

#[test]
fn ycc_round_trips_within_a_level_or_two() {
    let mut worst = 0;
    for r in (0..=255).step_by(15) {
        for g in (0..=255).step_by(15) {
            for b in (0..=255).step_by(15) {
                let [y, cr, cb] = rgb_to_ycc([r as u8, g as u8, b as u8]);
                assert!(
                    (16..=235).contains(&y) && (16..=240).contains(&cr) && (16..=240).contains(&cb)
                );
                let back = ycc_to_rgb(y, cr, cb);
                for (a, w) in back.iter().zip([r, g, b]) {
                    worst = worst.max((i32::from(*a) - w).abs());
                }
            }
        }
    }
    assert!(worst <= 2, "worst {worst}");
    // Grey has no colour difference.
    assert_eq!(rgb_to_ycc([128, 128, 128])[1..], [128, 128]);
}

#[test]
fn every_new_mode_reads_back_clean() {
    for m in NEW {
        let g = decode(&encode(m, 12_000));
        assert_eq!(g.mode, Some(m), "{}", m.name());
        assert!(g.ended && !g.lost && g.order_ok, "{}", m.name());
        let (e, missing) = error(m, &g, skip(m));
        println!("{}: clean error {e:.2}", m.name());
        assert_eq!(missing, 0, "{}", m.name());
        assert!(e < 4.0, "{}: mean error {e} of 255", m.name());
    }
}

#[test]
fn a_noisy_picture_still_comes_through() {
    for m in NEW {
        let clean = encode(m, 12_000);
        let mut last = 0.0;
        for (snr, limit) in [(30.0, 8.0), (20.0, 20.0)] {
            // In the Y, R-Y, B-Y modes the colour-difference noise lands in
            // R, G and B, multiplied up to 2.0 times (BT.601); Robot 36's
            // colour scans are also half the length (1.65 samples a pixel).
            let limit = match m {
                Mode::R36 => limit * 2.0,
                Mode::R72 | Mode::PD90 | Mode::PD120 | Mode::PD180 => limit * 1.5,
                _ => limit,
            };
            let g = decode(&noisy(&clean, snr, 11));
            assert_eq!(g.mode, Some(m), "{} {snr} dB", m.name());
            let (e, missing) = error(m, &g, skip(m));
            println!("{} {snr} dB: error {e:.2}, {missing} missing", m.name());
            assert!(
                missing <= 4 && e < limit,
                "{} {snr} dB: error {e}, {missing} missing",
                m.name()
            );
            assert!(e >= last - 0.5, "more noise, not less error");
            last = e;
        }
    }
}

#[test]
fn a_wrong_sample_clock_is_followed_line_by_line() {
    for m in NEW {
        let clean = encode(m, 12_000);
        for ratio in [0.997, 1.003] {
            let g = decode(&warp(&clean, ratio));
            assert_eq!(g.mode, Some(m), "{} ratio {ratio}", m.name());
            let (e, missing) = error(m, &g, skip(m) + 1);
            println!("{} ratio {ratio}: error {e:.2}", m.name());
            assert!(
                missing == 0 && g.ended && e < 7.0,
                "{} ratio {ratio}: error {e}, {missing} missing",
                m.name()
            );
        }
    }
}

#[test]
fn a_receiver_tuned_off_is_corrected() {
    for m in NEW {
        let clean = encode(m, 12_000);
        for hz in [-40.0, 50.0] {
            let g = decode(&shift(&clean, hz));
            assert_eq!(g.mode, Some(m), "{} {hz} Hz", m.name());
            let (e, missing) = error(m, &g, skip(m));
            println!("{} shift {hz}: error {e:.2}", m.name());
            // 50 Hz uncorrected is 16 levels on every pixel.
            assert!(
                missing == 0 && e < 6.0,
                "{} shift {hz} Hz: error {e}, {missing} missing",
                m.name()
            );
        }
    }
}

#[test]
fn the_transmitter_rate_does_not_matter() {
    for (m, rate) in [
        (Mode::R36, 8_000u32),
        (Mode::S2, 48_000),
        (Mode::PD90, 24_000),
    ] {
        // Resample to 12 kHz by windowed sinc.
        let x = encode(m, rate);
        let ratio = rate as f64 / 12_000.0;
        let cut = (1.0 / ratio).min(1.0) * 0.9;
        let n = (x.len() as f64 / ratio) as usize - 40;
        let at12: Vec<i16> = (0..n)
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
            .collect();
        let g = decode(&at12);
        assert_eq!(g.mode, Some(m), "{} at {rate}", m.name());
        let (e, missing) = error(m, &g, skip(m) + 1);
        assert!(
            missing <= 2 && e < 8.0,
            "{} at {rate}: error {e}, {missing} missing",
            m.name()
        );
    }
}

/// Overwrite VIS slot `slot` (0 = start bit) of an encoded picture with `hz`.
fn set_vis_slot(a: &mut [i16], slot: usize, hz: f64) {
    let t0 = 12_000 * 610 / 1000 + slot * 360;
    for i in 0..360 {
        a[t0 + i] = (8000.0 * (2.0 * std::f64::consts::PI * hz * i as f64 / 12_000.0).sin()) as i16;
    }
}

#[test]
fn a_wrong_parity_bit_starts_no_picture() {
    for m in NEW {
        let mut a = encode(m, 12_000);
        // Parity is slot 8: send the other tone there.
        let ones = m.vis().count_ones();
        let parity_one = ones % 2 == 1;
        set_vis_slot(&mut a, 8, if parity_one { 1300.0 } else { 1100.0 });
        // The header and 0.7 s: too few lines to join the picture late by
        // its syncs (tests/fade.rs).
        let g = decode(&a[..12_000 * 8 / 5]);
        assert!(g.mode.is_none(), "{}: wrong parity accepted", m.name());
        // The same slot rewritten with its right tone does start (so the test
        // would notice the slots moving).
        set_vis_slot(&mut a, 8, if parity_one { 1100.0 } else { 1300.0 });
        assert_eq!(decode(&a[..12_000 * 3]).mode, Some(m), "{}", m.name());
    }
}

#[test]
fn a_mode_left_out_of_the_mask_starts_nothing() {
    for m in ALL_MODES {
        let a = encode(m, 12_000);
        // (Too few lines to join a picture late: that is tests/fade.rs.)
        let head = &a[..12_000 * 8 / 5];
        let bit = 1u32 << (m.code() - 1);
        assert!(
            decode_with(head, ALL_MODES_MASK & !bit).mode.is_none(),
            "{}",
            m.name()
        );
        assert_eq!(decode_with(head, bit).mode, Some(m), "{}", m.name());
    }
}

#[test]
fn different_modes_in_a_row_all_come_out() {
    let mut a = Vec::new();
    for m in [Mode::R36, Mode::S2, Mode::M2, Mode::R72] {
        a.extend(encode(m, 12_000));
        a.extend(vec![0i16; 6_000]);
    }
    let mut d = Decoder::new();
    let mut starts = Vec::new();
    let mut ends = 0;
    for c in a.chunks(1000) {
        d.push(c, |e| match e {
            Event::Start(m) => starts.push(m),
            Event::End => ends += 1,
            _ => {}
        });
    }
    assert_eq!(starts, vec![Mode::R36, Mode::S2, Mode::M2, Mode::R72]);
    assert_eq!(ends, 4);
}

#[test]
fn a_cut_pd_transmission_ends_with_lost() {
    let a = encode(Mode::PD90, 12_000);
    let mut d = Decoder::new();
    let mut lost = false;
    d.push(&a[..a.len() / 3], |_| {});
    assert!(d.busy());
    // Its line clock runs on for the 60 s that are left, in case the signal
    // comes back.
    for _ in 0..65 {
        d.push(&[0i16; 12_000], |e| lost |= e == Event::Lost);
    }
    assert!(lost && !d.busy());
}

#[test]
fn the_tuning_error_is_reported() {
    for hz in [-40.0, 50.0] {
        let a = shift(&encode(Mode::R36, 12_000), hz);
        let mut d = Decoder::new();
        // Half way through the picture.
        d.push(&a[..a.len() / 2], |_| {});
        assert!(d.busy());
        let got = d.tuning_dhz() as f64 / 10.0;
        assert!((got - hz).abs() < 5.0, "shift {hz} Hz read as {got}");
    }
}
