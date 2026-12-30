//! The JT65 app on the made-up radio, with made-up sound.

use app_jt65::Jt65;
use kit::fake::with;
use kit::sim::{file, mix, noise, Sim};

type S = Sim<Jt65, 32768>;

const RMS: f64 = 1000.0;

fn open(sec: u8) -> S {
    with(|r| {
        r.settings.insert(c"band".into(), 4);
        r.settings.insert(c"fast".into(), 0);
        r.settings.insert(c"log".into(), 1);
        (r.clock.hour, r.clock.min, r.clock.sec) = (14, 31, sec);
        r.freq = 14_076_000;
    });
    let mut s = S::new();
    s.open();
    s
}

fn app(s: &mut S) -> &mut Jt65 {
    // SAFETY: one thread here.
    unsafe { s.shell.app_for_tests() }
}

/// A minute at 48 kHz: messages (text, sync tone Hz, SNR in dB in 2500 Hz)
/// beginning 1 s in, in white noise over 24 kHz.
fn minute(signals: &[(&str, f64, f64)], seed: u64) -> Vec<i16> {
    let mut out = noise(60.0, RMS, seed);
    let symbol = 4096.0 / 11025.0;
    for &(text, f0, snr) in signals {
        let tones = jt65::tones_for(text).expect("packs");
        let amp = (2.0 * RMS * RMS * 2500.0 / 24_000.0 * 10f64.powf(snr / 10.0)).sqrt();
        let mut ph = 0.0f64;
        let mut x = vec![0i16; 48_000];
        for n in 0..(tones.len() as f64 * symbol * 48_000.0) as usize {
            let t = tones[(n as f64 / 48_000.0 / symbol) as usize];
            ph += 2.0 * std::f64::consts::PI * (f0 + t as f64 * 11025.0 / 4096.0) / 48_000.0;
            x.push((amp * ph.sin()) as i16);
        }
        out = mix(&out, &x);
        out.truncate(60 * 48_000);
    }
    out
}

#[test]
fn decodes_a_minute_shows_and_logs_it() {
    let mut s = open(55);
    s.hear(&noise(5.0, RMS, 1));
    s.hear(&minute(
        &[
            ("CQ K1ABC FN42", 1270.0, -15.0),
            ("W9XYZ K1ABC -12", 1800.0, -10.0),
        ],
        2,
    ));
    let got: Vec<_> = app(&mut s).messages().map(String::from).collect();
    assert_eq!(got.len(), 2, "{got:?}");
    assert!(got.iter().any(|m| m.ends_with("CQ K1ABC FN42")), "{got:?}");
    let log = String::from_utf8(file("SBXJT65.TXT").unwrap()).unwrap();
    assert!(log.contains(" JT65 CQ K1ABC FN42\r\n"), "{log}");
    s.page("jt65_messages");
    s.help();
    s.page("jt65_help");
}

#[test]
fn noise_gives_nothing_and_the_dial_comes_back() {
    let mut s = open(58);
    let was = with(|r| r.freq);
    s.button(1);
    s.hear(&noise(122.0, RMS, 11));
    assert_eq!(app(&mut s).messages().count(), 0);
    assert!(file("SBXJT65.TXT").is_none());
    s.exit();
    assert_eq!(with(|r| r.freq), was);
}
