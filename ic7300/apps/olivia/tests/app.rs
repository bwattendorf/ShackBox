//! The Olivia app on the made-up radio, with made-up sound.

use app_olivia::Olivia;
use kit::fake::with;
use kit::sim::{file, noise, Sim};

type S = Sim<Olivia, 16384>;

fn open() -> S {
    with(|r| {
        r.settings.insert(c"band".into(), 0);
        r.settings.insert(c"log".into(), 1);
        r.settings.insert(c"mode".into(), 0);
        r.freq = 3581500;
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
fn up(x: &[i16]) -> Vec<i16> {
    let mut out = Vec::new();
    let mut last = 0i32;
    for &v in x {
        for k in 1..=4 {
            out.push((last + (i32::from(v) - last) * k / 4) as i16);
        }
        last = i32::from(v);
    }
    out
}

#[test]
fn shows_and_logs_text() {
    let mut s = open();
    let mut m = olivia::modulator::Modulator::new(olivia::Mode::O8_250, 12_000, 1500, 8000)
        .expect("modulator");
    m.send(b"CQ DE W1AW K\n");
    m.start();
    m.finish();
    let mut a = vec![0i16; 12_000];
    let mut buf = [0i16; 512];
    loop {
        let n = m.fill(&mut buf);
        a.extend_from_slice(&buf[..n]);
        if n < buf.len() {
            break;
        }
    }
    a.resize(a.len() + 48_000, 0);
    s.hear(&up(&a));
    let got = lines(&mut s);
    assert!(got.iter().any(|l| l.contains("CQ DE W1AW K")), "{got:?}");
    assert!(file("SBXOLIV.TXT").is_some());
    s.page("olivia_text");
}

#[test]
fn noise_writes_nothing_and_the_dial_comes_back() {
    let mut s = open();
    let was = with(|r| r.freq);
    s.button(1);
    s.button(2);
    s.hear(&noise(30.0, 1000.0, 7));
    let got = lines(&mut s);
    assert!(got.is_empty(), "{got:?}");
    s.help();
    s.page("olivia_help");
    s.help();
    s.exit();
    assert_eq!(with(|r| r.freq), was);
}
