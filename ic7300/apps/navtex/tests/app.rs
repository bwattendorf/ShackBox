//! The navtex app on the made-up radio, with made-up sound.

#[path = "../../../../crates/navtex/tests/common/mod.rs"]
mod common;
use app_navtex::Navtex;
use kit::fake::with;
use kit::sim::{file, noise, Sim};

type S = Sim<Navtex, 16384>;

fn open() -> S {
    with(|r| {
        r.settings.insert(c"band".into(), 0);
        r.settings.insert(c"log".into(), 1);
        r.freq = 517000;
    });
    let mut s = S::new();
    s.open();
    s
}

fn lines(s: &mut S) -> Vec<String> {
    // SAFETY: one thread here.
    let app = unsafe { s.shell.app_for_tests() };
    app.lines().map(String::from).collect()
}

/// Sound at 12 kHz, said four times over for the radio's 48 kHz.
fn up(x: impl IntoIterator<Item = f64>) -> Vec<i16> {
    let mut out = Vec::new();
    let mut last = 0.0;
    for v in x {
        for k in 1..=4 {
            out.push((last + (v - last) * k as f64 / 4.0) as i16);
        }
        last = v;
    }
    out
}

#[test]
fn shows_and_logs_a_message() {
    let mut s = open();
    let pairs = common::transmission(&[("EA01", "GALE WARNING")], 30);
    let f = common::Fsk {
        rate: 12_000,
        ..Default::default()
    };
    let a = f.audio(&common::bits(&common::slots(&pairs)), 1.0);
    s.hear(&up(a));
    let got = lines(&mut s);
    assert!(got.iter().any(|l| l.contains("GALE WARNING")), "{got:?}");
    let log = String::from_utf8(file("SBXNAVTE.TXT").unwrap()).unwrap();
    assert!(log.contains("GALE WARNING\r\n"), "{log}");
    s.page("navtex_text");
}

#[test]
fn noise_writes_nothing_and_the_dial_comes_back() {
    let mut s = open();
    let was = with(|r| r.freq);
    s.button(1);
    s.hear(&noise(20.0, 1000.0, 7));
    let got = lines(&mut s);
    assert!(got.iter().all(|l| l.len() < 4), "{got:?}");
    s.help();
    s.page("navtex_help");
    s.help();
    s.exit();
    assert_eq!(with(|r| r.freq), was);
}
