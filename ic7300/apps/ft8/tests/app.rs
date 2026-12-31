//! The FT8 app on the made-up radio, with made-up sound.

use app_ft8::Ft8;
use kit::fake::with;
use kit::sim::{file, mix, noise, Sim};

type S = Sim<Ft8, 65536>;

fn open(sec: u8) -> S {
    with(|r| {
        r.settings.insert(c"band".into(), 4);
        r.settings.insert(c"fast".into(), 0);
        r.settings.insert(c"log".into(), 1);
        (r.clock.hour, r.clock.min, r.clock.sec) = (14, 31, sec);
        r.freq = 14_074_000;
    });
    let mut s = S::new();
    s.open();
    s
}

fn app(s: &mut S) -> &mut Ft8 {
    // SAFETY: one thread here.
    unsafe { s.shell.app_for_tests() }
}

const RMS: f64 = 1000.0;

/// Fifteen seconds at 48 kHz: messages (text, lowest tone Hz, SNR in dB in
/// 2500 Hz) half a second in, in white noise over 24 kHz.
fn slot(signals: &[(&str, f64, f64)], seed: u64) -> Vec<i16> {
    let mut out = noise(15.0, RMS, seed);
    for &(text, f0, snr) in signals {
        let p = ft8::message::pack(text).expect("packs");
        let amp = (2.0 * RMS * RMS * 2500.0 / 24_000.0 * 10f64.powf(snr / 10.0)).sqrt();
        let mut ph = 0.0f64;
        let mut x = vec![0i16; 24_000];
        for t in ft8::symbols(&p) {
            for _ in 0..1920 * 4 {
                ph += 2.0 * std::f64::consts::PI * (f0 + f64::from(t) * 6.25) / 48_000.0;
                x.push((amp * ph.sin()) as i16);
            }
        }
        out = mix(&out, &x);
        out.truncate(15 * 48_000);
    }
    out
}

const THREE: [(&str, f64, f64); 3] = [
    ("CQ K1ABC FN42", 800.0, -14.0),
    ("W9XYZ K1ABC -12", 1500.0, -6.0),
    ("K1ABC W1BAW RR73", 2200.0, -17.0),
];

#[test]
fn decodes_each_slot_shows_and_logs_it() {
    // Opened 5 s before a slot.
    let mut s = open(10);
    s.hear(&noise(5.0, RMS, 1));
    s.hear(&slot(&THREE, 2));
    let got: Vec<_> = app(&mut s).messages().map(String::from).collect();
    assert_eq!(got.len(), 3, "{got:?}");
    assert!(
        got.iter()
            .any(|m| m.starts_with("143115 ") && m.ends_with(" 800 CQ K1ABC FN42")),
        "{got:?}"
    );
    let log = String::from_utf8(file("SBXFT8.TXT").unwrap()).unwrap();
    assert_eq!(log.lines().count(), 3, "{log}");
    assert!(log.contains(" FT8 CQ K1ABC FN42\r\n"), "{log}");
    // The next slot too, showing only the CQ.
    s.button(4);
    s.hear(&slot(&THREE, 3));
    assert_eq!(app(&mut s).messages().count(), 4);
    let log = String::from_utf8(file("SBXFT8.TXT").unwrap()).unwrap();
    assert_eq!(log.lines().count(), 6, "{log}");
    s.page("ft8_messages");
    // The map: one locator was heard (FN42, twice), and RR73 is not one.
    assert_eq!(app(&mut s).places(), 1);
    s.button(4);
    s.hear(&noise(0.1, RMS, 4));
    s.page("ft8_map");
    s.button(5);
    assert_eq!(app(&mut s).places(), 0);
    s.button(4);
    s.hear(&noise(0.1, RMS, 5));
    s.help();
    s.page("ft8_help");
}

#[test]
fn noise_gives_nothing_and_the_dial_comes_back() {
    let mut s = open(10);
    let was = with(|r| r.freq);
    s.hear(&noise(35.0, RMS, 11));
    assert_eq!(app(&mut s).messages().count(), 0);
    assert!(file("SBXFT8.TXT").is_none());
    s.button(1);
    s.hear(&noise(0.1, RMS, 1));
    assert_eq!(with(|r| r.freq), 18_100_000);
    s.exit();
    assert_eq!(with(|r| r.freq), was);
}
