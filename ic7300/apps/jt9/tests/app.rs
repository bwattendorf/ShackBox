//! The JT9 app on the made-up radio.

use app_jt9::Jt9;
use kit::fake::{with, Card};
use kit::sim::{file, mix, noise, Sim};

type S = Sim<Jt9, 65536>;

fn open(sec: u8) -> S {
    with(|r| {
        r.settings.insert(c"band".into(), 4);
        r.settings.insert(c"fast".into(), 0);
        r.settings.insert(c"log".into(), 1);
        (r.clock.hour, r.clock.min, r.clock.sec) = (14, 31, sec);
        r.freq = 14_078_000;
    });
    let mut s = S::new();
    s.open();
    s
}

fn app(s: &mut S) -> &mut Jt9 {
    // SAFETY: one thread here.
    unsafe { s.shell.app_for_tests() }
}

const RMS: f64 = 1000.0;

/// A minute at 48 kHz: messages (text, sync tone Hz, start s, SNR in dB in
/// 2500 Hz) in white noise over 24 kHz. The tone numbers are the crate's,
/// the sound is made here.
fn minute(signals: &[(&str, f64, f64, f64)], seed: u64) -> Vec<i16> {
    let mut out = noise(60.0, RMS, seed);
    for &(text, f0, start, snr) in signals {
        let tones = jt9::tones_for(text).expect("packs");
        let amp = (2.0 * RMS * RMS * 2500.0 / 24_000.0 * 10f64.powf(snr / 10.0)).sqrt();
        let mut ph = 0.0f64;
        let mut x = vec![0i16; (start * 48_000.0) as usize];
        for t in tones {
            for _ in 0..6912 * 4 {
                ph += 2.0 * std::f64::consts::PI * (f0 + t as f64 * 12_000.0 / 6912.0) / 48_000.0;
                x.push((amp * ph.sin()) as i16);
            }
        }
        out = mix(&out, &x);
        out.truncate(60 * 48_000);
    }
    out
}

const THREE: [(&str, f64, f64, f64); 3] = [
    ("CQ K1ABC FN42", 1234.0, 1.0, -18.0),
    ("W9XYZ K1ABC -12", 1500.0, 1.3, -10.0),
    ("K1ABC W1BAW RR73", 1820.0, 1.6, -22.0),
];

#[test]
fn decodes_a_minute_shows_and_logs_it() {
    // Opened 5 s before the minute.
    let mut s = open(55);
    s.hear(&noise(5.0, RMS, 1));
    assert_eq!(
        s.shell.status_for_tests(),
        "CLOCK +0.0 S  WAITING FOR A MINUTE"
    );
    let sent = minute(&THREE[..2], 2);
    s.hear(&sent[..30 * 48_000]);
    s.page("jt9_taking");
    s.hear(&sent[30 * 48_000..]);
    let mut got: Vec<_> = app(&mut s).messages().map(String::from).collect();
    got.sort();
    assert_eq!(got.len(), 2, "{got:?}");
    assert!(
        got.iter()
            .any(|m| m.starts_with("1432 -1") && m.ends_with("1234  CQ K1ABC FN42")),
        "{got:?}"
    );
    assert!(
        got.iter().any(|m| m.ends_with("1500  W9XYZ K1ABC -12")),
        "{got:?}"
    );
    let log = String::from_utf8(file("SBXJT9.TXT").unwrap()).unwrap();
    assert_eq!(log.lines().count(), 2, "{log}");
    assert!(log.contains("2026-12-26 1432 14.078.00 -"), "{log}");
    assert!(log.contains(" JT9 CQ K1ABC FN42\r\n"), "{log}");
    // The next minutes too; ten messages scroll.
    for seed in 3..6 {
        s.hear(&minute(&THREE, seed));
    }
    s.page("jt9_messages");
    assert_eq!(app(&mut s).messages().count(), 8);
    assert!(app(&mut s).messages().next().unwrap().starts_with("1435"));
    s.help();
    s.page("jt9_help");
}

#[test]
fn a_clock_that_is_off_can_be_put_right() {
    // The radio is 3 s slow: at the true minute it shows 57. Its minute
    // begins after the signal has: nothing.
    let mut s = open(57);
    s.phase = 47_000;
    s.hear(&minute(&THREE[..1], 7));
    s.hear(&minute(&THREE[..1], 8));
    assert_eq!(app(&mut s).messages().count(), 0);
    for _ in 0..6 {
        s.button(2);
    }
    s.hear(&minute(&THREE[..1], 9));
    s.hear(&minute(&THREE[..1], 10));
    assert!(app(&mut s).messages().count() >= 1);
    assert!(app(&mut s).late().abs() <= 11, "{}", app(&mut s).late());
    assert!(
        s.shell
            .status_for_tests()
            .starts_with("CLOCK -3.0 S  GOT 1, TIME"),
        "{}",
        s.shell.status_for_tests()
    );
    s.exit();
    assert_eq!(with(|r| r.settings[c"fast"]), -30);
}

#[test]
fn a_fast_clock_shows_in_the_time() {
    // The radio is 2 s fast: signals look 2 s late, and still decode.
    let mut s = open(2);
    s.phase = 47_000;
    s.hear(&minute(&THREE[..1], 7));
    s.hear(&minute(&THREE[..1], 8));
    s.hear(&noise(3.0, RMS, 9));
    assert_eq!(app(&mut s).messages().count(), 1);
    let late = app(&mut s).late();
    assert!((15..=25).contains(&late), "{late}");
}

#[test]
fn noise_and_silence_give_nothing() {
    let mut s = open(58);
    s.hear(&noise(122.0, RMS, 11));
    assert_eq!(app(&mut s).messages().count(), 0);
    assert!(s.shell.status_for_tests().ends_with("NOTHING LAST MINUTE"));
    s.page("jt9_nothing");
    s.hear(&vec![0; 48_000 * 60]);
    assert_eq!(app(&mut s).messages().count(), 0);
    assert!(file("SBXJT9.TXT").is_none());
}

#[test]
fn the_wrong_sample_rate_gives_a_message() {
    let mut s = open(58);
    s.speed = 44_100;
    s.hear(&noise(2.0, RMS, 1));
    for seed in 0..2 {
        s.hear(&minute(&THREE, seed));
    }
    assert!(s.shell.status_for_tests().starts_with("WRONG SOUND SPEED"));
    assert_eq!(app(&mut s).messages().count(), 0);
}

#[test]
fn a_full_card_is_said_and_the_messages_stay() {
    let mut s = open(59);
    with(|r| r.card = Card::Room(20));
    s.hear(&noise(1.0, RMS, 1));
    s.hear(&minute(&THREE[..2], 2));
    assert!(s.shell.status_for_tests().contains("CARD FULL"));
    s.page("jt9_card_full");
    assert_eq!(app(&mut s).messages().count(), 2);
    // Without the log the card is left alone.
    with(|r| (r.card = Card::Good, r.files.clear()));
    s.button(4);
    s.hear(&minute(&THREE[..2], 3));
    assert!(file("SBXJT9.TXT").is_none());
    assert_eq!(app(&mut s).messages().count(), 4);
}

#[test]
fn a_slow_decoding_does_not_cost_the_next_minute() {
    let mut s = open(59);
    s.hear(&noise(1.0, RMS, 1));
    let a = minute(&THREE[..1], 2);
    let b = minute(&THREE[1..2], 3);
    // The work after the first minute lasts until 3 s into the second.
    s.hear(&a[..55 * 48_000]);
    assert_eq!(app(&mut s).messages().count(), 0);
    s.hear(&a[55 * 48_000..58 * 48_000 + 24_000]);
    s.thread = false;
    s.hear(&a[58 * 48_000 + 24_000..]);
    s.hear(&b[..3 * 48_000]);
    s.thread = true;
    s.hear(&b[3 * 48_000..]);
    let got: Vec<_> = app(&mut s).messages().map(String::from).collect();
    assert_eq!(got.len(), 2, "{got:?}");
}

#[test]
fn bands_step_and_the_frequency_comes_back() {
    let mut s = open(10);
    s.button(1);
    s.hear(&noise(0.1, RMS, 1));
    assert_eq!(with(|r| r.freq), 18_104_000);
    s.button(0);
    s.button(0);
    s.hear(&noise(0.1, RMS, 1));
    assert_eq!(with(|r| r.freq), 10_140_000);
    s.exit();
    assert_eq!(with(|r| r.freq), 14_078_000);
    assert_eq!(with(|r| r.settings[c"band"]), 3);
}

/// A real recording through the whole app (ignored: third-party audio, used
/// in place, not in the repository): the WSJT project's sample
/// `JT9+JT65/130610_2343.wav`, one HF minute at 12 kHz. Set JT9_SAMPLE to
/// the file. Its JT9 signals sit 2 kHz higher in the sound than at our
/// dials, so it is first moved down by 2 kHz, as tuning up would.
#[test]
#[ignore]
fn real_recording() {
    let b = std::fs::read(std::env::var("JT9_SAMPLE").expect("JT9_SAMPLE")).expect("the recording");
    let x: Vec<f64> = b[44..]
        .chunks_exact(2)
        .map(|c| i16::from_le_bytes([c[0], c[1]]) as f64)
        .collect();
    // To 48 kHz and 2 kHz down: the upper part only (one sideband, a
    // windowed sinc for 2 to 5.6 kHz), then mixed.
    const HALF: isize = 240;
    let w = |hz: f64| 2.0 * std::f64::consts::PI * hz / 48_000.0;
    let h: Vec<(f64, f64)> = (-HALF..=HALF)
        .map(|k| {
            let k = k as f64;
            let win = 0.5 + 0.5 * (std::f64::consts::PI * k / HALF as f64).cos();
            let low = if k == 0.0 {
                w(1800.0) / std::f64::consts::PI
            } else {
                (w(1800.0) * k).sin() / (std::f64::consts::PI * k)
            };
            (
                win * low * (w(3800.0) * k).cos(),
                win * low * (w(3800.0) * k).sin(),
            )
        })
        .collect();
    let y: Vec<i16> = (0..x.len() * 4)
        .map(|n| {
            let (mut re, mut im) = (0.0, 0.0);
            // Only every fourth sample is not zero.
            let first = (n as isize - HALF).max(0) as usize;
            for i in first.div_ceil(4)..x.len().min((n + HALF as usize) / 4 + 1) {
                let (a, b) = h[(n as isize - 4 * i as isize + HALF) as usize];
                re += x[i] * a;
                im += x[i] * b;
            }
            let p = w(2000.0) * n as f64;
            (8.0 * (re * p.cos() + im * p.sin())).clamp(-32_000.0, 32_000.0) as i16
        })
        .collect();
    let mut s = open(59);
    s.hear(&vec![0; 48_000]);
    s.hear(&y);
    s.hear(&vec![0; 48_000]);
    for m in app(&mut s).messages() {
        println!("{m}");
    }
    println!("{}", s.shell.status_for_tests());
    s.page("jt9_real");
    assert!(app(&mut s).messages().count() >= 3);
}
