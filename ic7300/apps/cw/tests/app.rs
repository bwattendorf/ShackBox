//! The CW app on the made-up radio, with made-up sound.

use app_cw::Cw;
use kit::fake::with;
use kit::sim::{file, noise, Sim};

type S = Sim<Cw, 16384>;

fn open() -> S {
    with(|r| {
        r.settings.insert(c"band".into(), 0);
        r.settings.insert(c"log".into(), 1);
        r.settings.insert(c"pitch".into(), 600);
        r.freq = 3550000;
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

/// Morse at 48 kHz: a 600 Hz tone, 20 words a minute.
fn morse(text: &str) -> Vec<i16> {
    const DIT: usize = 2880;
    let mut out = vec![0i16; 48_000];
    let mut phase = 0.0f64;
    for c in text.chars() {
        if c == ' ' {
            out.resize(out.len() + 4 * DIT, 0);
            continue;
        }
        let code = cw::morse::code_of(c).expect("a letter");
        for i in 0..code.len {
            let n = if code.dah(i) { 3 * DIT } else { DIT };
            for k in 0..n {
                // 5 ms edges, so the tone does not click.
                let edge = (k.min(n - 1 - k) as f64 / 240.0).min(1.0);
                phase += 2.0 * std::f64::consts::PI * 600.0 / 48_000.0;
                out.push((8000.0 * edge * phase.sin()) as i16);
            }
            out.resize(out.len() + DIT, 0);
        }
        out.resize(out.len() + 2 * DIT, 0);
    }
    out.resize(out.len() + 96_000, 0);
    out
}

#[test]
fn shows_and_logs_text() {
    let mut s = open();
    s.hear(&morse("VVV VVV CQ CQ DE W1AW W1AW K\n".trim()));
    let got = lines(&mut s);
    assert!(got.iter().any(|l| l.contains("DE W1AW W1AW K")), "{got:?}");
    s.page("cw_text");
    // A line is logged when it is full.
    s.hear(&morse("CQ CQ CQ DE W1AW W1AW W1AW PSE K"));
    assert!(file("SBXCW.TXT").is_some(), "{:?}", lines(&mut s));
}

#[test]
fn noise_writes_little_and_the_dial_comes_back() {
    let mut s = open();
    let was = with(|r| r.freq);
    s.button(1);
    s.button(3);
    s.hear(&noise(20.0, 1000.0, 7));
    let got = lines(&mut s);
    assert!(got.iter().map(String::len).sum::<usize>() < 8, "{got:?}");
    s.help();
    s.page("cw_help");
    s.help();
    s.exit();
    assert_eq!(with(|r| r.freq), was);
}
