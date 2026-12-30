//! The WSPR app on the made-up radio, with made-up sound.

use app_wspr::Wspr;
use kit::fake::with;
use kit::sim::{file, mix, noise, Sim};

type S = Sim<Wspr, 32768>;

const RMS: f64 = 1000.0;

/// Opened `sec` seconds into an odd minute.
fn open(sec: u8) -> S {
    with(|r| {
        r.settings.insert(c"band".into(), 4);
        r.settings.insert(c"fast".into(), 0);
        r.settings.insert(c"log".into(), 1);
        (r.clock.hour, r.clock.min, r.clock.sec) = (14, 31, sec);
        r.freq = 14_095_600;
    });
    let mut s = S::new();
    s.open();
    s
}

fn app(s: &mut S) -> &mut Wspr {
    // SAFETY: one thread here.
    unsafe { s.shell.app_for_tests() }
}

/// A slot at 48 kHz: stations (call, grid, dBm, lowest tone Hz, SNR in dB in
/// 2500 Hz) beginning 1 s in, in white noise over 24 kHz.
fn slot(signals: &[(&str, &str, i8, f64, f64)], seed: u64) -> Vec<i16> {
    let mut out = noise(120.0, RMS, seed);
    for &(call, grid, dbm, f0, snr) in signals {
        let tones = wspr::encode(wspr::pack(call, grid, dbm).expect("packs"));
        let amp = (2.0 * RMS * RMS * 2500.0 / 24_000.0 * 10f64.powf(snr / 10.0)).sqrt();
        let mut ph = 0.0f64;
        let mut x = vec![0i16; 48_000];
        for t in tones {
            for _ in 0..8192 * 4 {
                ph += 2.0 * std::f64::consts::PI * (f0 + t as f64 * 12_000.0 / 8192.0) / 48_000.0;
                x.push((amp * ph.sin()) as i16);
            }
        }
        out = mix(&out, &x);
        out.truncate(120 * 48_000);
    }
    out
}

#[test]
fn decodes_a_slot_shows_and_logs_it() {
    let mut s = open(55);
    s.hear(&noise(5.0, RMS, 1));
    s.hear(&slot(
        &[
            ("K1ABC", "FN42", 37, 1450.0, -15.0),
            ("W9XYZ", "EN37", 23, 1550.0, -22.0),
        ],
        2,
    ));
    let got: Vec<_> = app(&mut s).messages().map(String::from).collect();
    assert_eq!(got.len(), 2, "{got:?}");
    assert!(got.iter().any(|m| m.ends_with("K1ABC FN42 37")), "{got:?}");
    let log = String::from_utf8(file("SBXWSPR.TXT").unwrap()).unwrap();
    assert!(log.contains(" WSPR K1ABC FN42 37\r\n"), "{log}");
    s.page("wspr_spots");
    s.help();
    s.page("wspr_help");
}

#[test]
fn noise_gives_nothing_and_the_dial_comes_back() {
    let mut s = open(58);
    let was = with(|r| r.freq);
    s.button(1);
    s.hear(&noise(242.0, RMS, 11));
    assert_eq!(app(&mut s).messages().count(), 0);
    assert!(file("SBXWSPR.TXT").is_none());
    s.exit();
    assert_eq!(with(|r| r.freq), was);
}
