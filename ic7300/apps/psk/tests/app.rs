//! The psk app on the made-up radio, with made-up sound.

use app_psk::Psk;
use kit::fake::with;
use kit::sim::{file, noise, Sim};

type S = Sim<Psk, 16384>;

fn open() -> S {
    with(|r| {
        r.settings.insert(c"band".into(), 0);
        r.settings.insert(c"log".into(), 1);
        r.settings.insert(c"tone".into(), 1000);
        r.settings.insert(c"fast".into(), 0);
        r.freq = 1838000;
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
fn shows_and_logs_text() {
    let mut s = open();
    let mut m = psk::modulator::Modulator::new(psk::Mode::Psk31, 12_000, 1000, 8000).unwrap();
    m.send(b"CQ de W1AW pse k\n");
    m.start();
    m.finish();
    let mut a = vec![0.0; 6_000];
    while let Some(v) = m.next_sample() {
        a.push(f64::from(v));
    }
    a.resize(a.len() + 12_000, 0.0);
    s.hear(&up(a));
    let got = lines(&mut s);
    assert!(got.iter().any(|l| l.contains("de W1AW pse k")), "{got:?}");
    assert!(file("SBXPSK.TXT").is_some());
    s.page("psk_text");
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
    s.page("psk_help");
    s.help();
    s.exit();
    assert_eq!(with(|r| r.freq), was);
}
