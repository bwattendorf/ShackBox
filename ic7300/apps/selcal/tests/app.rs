//! The selcal app on the made-up radio, with made-up sound.

#[path = "../../../../crates/selcal/tests/common/mod.rs"]
mod common;
use app_selcal::Selcal;
use kit::fake::with;
use kit::sim::{file, noise, Sim};

type S = Sim<Selcal, 16384>;

fn open() -> S {
    with(|r| {
        r.settings.insert(c"band".into(), 0);
        r.settings.insert(c"log".into(), 1);
        r.freq = 2899000;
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
fn lists_and_logs_a_call() {
    let mut s = open();
    let a = common::tx(
        selcal::Alphabet::Tones16,
        b"ABCD",
        8000.0,
        common::Timing::default(),
        12_000,
    );
    s.hear(&up(a.into_iter().map(f64::from)));
    s.hear(&noise(1.0, 10.0, 3));
    let got = lines(&mut s);
    assert!(got.iter().any(|l| l.ends_with("SELCAL AB-CD")), "{got:?}");
    assert!(file("SBXSELCA.TXT").is_some());
    s.page("selcal_calls");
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
    s.page("selcal_help");
    s.help();
    s.exit();
    assert_eq!(with(|r| r.freq), was);
}
