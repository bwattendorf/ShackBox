//! The dsc app on the made-up radio, with made-up sound.

#[path = "../../../../crates/dsc/tests/common/mod.rs"]
mod common;
use app_dsc::Dsc;
use kit::fake::with;
use kit::sim::{file, noise, Sim};

type S = Sim<Dsc, 16384>;

fn open() -> S {
    with(|r| {
        r.settings.insert(c"band".into(), 0);
        r.settings.insert(c"log".into(), 1);
        r.freq = 2185800;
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
fn lists_and_logs_a_distress_call() {
    let mut s = open();
    let els = common::elements(&common::distress(), 64);
    let a = common::Fsk::mf(12_000).audio(&els, 0.5);
    s.hear(&up(a));
    let got = lines(&mut s);
    assert!(
        got.iter()
            .any(|l| l.contains("DISTRESS") && l.contains("338654321")),
        "{got:?}"
    );
    assert!(file("SBXDSC.TXT").is_some());
    s.page("dsc_calls");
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
    s.page("dsc_help");
    s.help();
    s.exit();
    assert_eq!(with(|r| r.freq), was);
}
