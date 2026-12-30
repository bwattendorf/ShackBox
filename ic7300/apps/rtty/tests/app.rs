//! The rtty app on the made-up radio, with made-up sound.

use app_rtty::Rtty;
use kit::fake::with;
use kit::sim::{file, noise, Sim};

type S = Sim<Rtty, 16384>;

fn open() -> S {
    with(|r| {
        r.settings.insert(c"band".into(), 0);
        r.settings.insert(c"log".into(), 1);
        r.settings.insert(c"rev".into(), 0);
        r.freq = 3580000;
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
    let mut m = rtty::modulator::Modulator::new();
    m.configure(rtty::Baud::B45_45, 2125, 170, false);
    m.send(b"RYRYRY CQ DE W1AW K\n");
    m.start();
    m.stop();
    // The generator gives the tone's frequency at 24 kHz, Hz times 8.192:
    // make the sound of it, and keep every other sample for 12 kHz.
    let mut a = vec![0.0; 12_000];
    let mut phase = 0.0f64;
    let mut odd = false;
    while let Some(v) = m.next_sample() {
        phase += 2.0 * std::f64::consts::PI * (f64::from(v) / 8.192) / 24_000.0;
        odd = !odd;
        if odd {
            a.push(8000.0 * phase.sin());
        }
    }
    a.resize(a.len() + 6_000, 0.0);
    s.hear(&up(a));
    let got = lines(&mut s);
    assert!(got.iter().any(|l| l.contains("CQ DE W1AW K")), "{got:?}");
    assert!(file("SBXRTTY.TXT").is_some());
    s.page("rtty_text");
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
    s.page("rtty_help");
    s.help();
    s.exit();
    assert_eq!(with(|r| r.freq), was);
}
