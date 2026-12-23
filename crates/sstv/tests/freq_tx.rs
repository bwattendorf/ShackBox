//! The encoder's frequency output for Open705's transmit path: the picture
//! read back by our decoder after FM-modulating it as the radio would, the
//! same tones as the audio output, and the range the path can take. Both
//! ends are ours: this shows they agree, not that another SSTV program or
//! a real radio would.
use sstv::{Decoder, Encoder, Event, Image, Mode};

/// Red grows to the right, green down the picture, blue in 8 wide bars.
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
        for x in 0..self.w {
            rgb[x * 3..x * 3 + 3].copy_from_slice(&self.px(x, y));
        }
    }
}

const UNITS_PER_HZ: f64 = 32768.0 / 4000.0;

fn freq(mode: Mode) -> Vec<i16> {
    let mut e = Encoder::new();
    assert!(e.start(mode, 24_000));
    let mut p = Picture::of(mode);
    std::iter::from_fn(|| e.next_freq_q15(&mut p)).collect()
}

/// FM-modulate 24 kHz frequency samples (the carrier at the dial, so the
/// tone is the frequency itself, as in USB) and keep every other sample:
/// 12 kHz audio for the decoder.
fn to_audio(f: &[i16]) -> Vec<i16> {
    let mut phase = 0.0f64;
    let mut out = Vec::with_capacity(f.len() / 2 + 600);
    for (n, &q) in f.iter().enumerate() {
        phase += 2.0 * std::f64::consts::PI * (q as f64 / UNITS_PER_HZ) / 24_000.0;
        if n % 2 == 0 {
            out.push((8000.0 * phase.sin()) as i16);
        }
    }
    out.extend(std::iter::repeat_n(0i16, 600));
    out
}

/// Mean absolute error of the picture read back (blue skips the pixels
/// next to a bar edge; in the luminance/colour-difference modes every
/// colour does), and lines missing.
fn read_back(mode: Mode, audio: &[i16]) -> (f64, usize) {
    let pic = Picture::of(mode);
    let mut lines: Vec<Option<Vec<u8>>> = vec![None; pic.h];
    let (mut started, mut ended) = (None, false);
    let mut d = Decoder::new();
    for c in audio.chunks(997) {
        d.push(c, |e| match e {
            Event::Start(m) => started = Some(m),
            Event::Line { y, rgb } => lines[y as usize] = Some(rgb.to_vec()),
            Event::End => ended = true,
            Event::Lost => panic!("{}: lost", mode.name()),
        });
    }
    assert_eq!(started, Some(mode), "{}", mode.name());
    assert!(ended, "{}", mode.name());
    let skip = 10;
    let bar = pic.w / 8;
    let ycc = matches!(
        mode,
        Mode::R36 | Mode::R72 | Mode::PD90 | Mode::PD120 | Mode::PD180
    );
    let (mut sum, mut n, mut missing) = (0.0, 0usize, 0);
    for (y, l) in lines.iter().enumerate() {
        let Some(l) = l else {
            missing += 1;
            continue;
        };
        for x in 0..pic.w {
            let edge = x % bar < skip || x % bar >= bar - skip;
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

#[test]
fn every_kind_of_mode_reads_back_through_the_frequency_path() {
    // One of each family: Martin, Scottie, Robot (Y, R-Y, B-Y) and PD.
    for mode in [Mode::M1, Mode::S1, Mode::R36, Mode::PD90] {
        let (e, missing) = read_back(mode, &to_audio(&freq(mode)));
        println!("{}: error {e:.2}", mode.name());
        assert_eq!(missing, 0, "{}", mode.name());
        assert!(e < 4.0, "{}: mean error {e} of 255", mode.name());
    }
}

#[test]
fn the_frequency_is_the_audio_outputs_tone_sample_by_sample() {
    // The audio's phase steps by 2 pi f / rate each sample; the frequency
    // output must be that f. Measured from the audio by the angle between
    // the analytic signal's neighbours would need a filter, so instead:
    // rebuild the audio from the frequency output with the encoder's own
    // amplitude and compare over the first 0.1 s (the rounding to Q15,
    // at most 0.062 Hz, moves the phase under 0.04 rad in that time, at
    // most 8000 x 0.04 = 320 in the sample).
    let mode = Mode::M1;
    let mut a = Encoder::new();
    let mut b = Encoder::new();
    assert!(a.start(mode, 24_000) && b.start(mode, 24_000));
    let (mut pa, mut pb) = (Picture::of(mode), Picture::of(mode));
    let mut phase = 0.0f64;
    let mut worst = 0i32;
    for _ in 0..2_400 {
        let s = a.next_sample(&mut pa).unwrap();
        let q = b.next_freq_q15(&mut pb).unwrap();
        phase += 2.0 * std::f64::consts::PI * (q as f64 / UNITS_PER_HZ) / 24_000.0;
        let r = (8000.0 * phase.sin()) as i32;
        worst = worst.max((r - s as i32).abs());
    }
    assert!(worst <= 330, "worst sample difference {worst}");
}

#[test]
fn every_sample_is_an_sstv_tone_the_path_can_carry() {
    for mode in [Mode::M2, Mode::S2, Mode::R72] {
        let f = freq(mode);
        let (lo, hi) = (
            *f.iter().min().unwrap() as f64,
            *f.iter().max().unwrap() as f64,
        );
        // VIS bits 1100/1300, sync 1200, black 1500 .. white 2300.
        assert!(
            lo / UNITS_PER_HZ > 1099.9 && hi / UNITS_PER_HZ < 2300.1,
            "{}: {lo}..{hi}",
            mode.name()
        );
        // Under the path's 4000 Hz full scale.
        assert!(hi < 32767.0);
        // As long as the audio of the same picture.
        let mut e = Encoder::new();
        assert!(e.start(mode, 24_000));
        let mut p = Picture::of(mode);
        assert_eq!(
            std::iter::from_fn(|| e.next_sample(&mut p)).count(),
            f.len(),
            "{}",
            mode.name()
        );
    }
}
