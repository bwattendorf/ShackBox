//! The SSTV app on the made-up radio, with made-up sound.

use app_sstv::Sstv;
use kit::fake::with;
use kit::sim::{file, noise, Sim};

type S = Sim<Sstv, 16384>;

fn open() -> S {
    with(|r| {
        r.settings.insert(c"band".into(), 2);
        r.freq = 14230000;
    });
    let mut s = S::new();
    s.open();
    s
}

/// Red on the left, green in the middle, blue on the right.
struct Bars;

impl sstv::Image for Bars {
    fn line(&mut self, _: usize, rgb: &mut [u8]) {
        let w = rgb.len() / 3;
        for (x, p) in rgb.chunks_exact_mut(3).enumerate() {
            p.fill(0);
            p[x * 3 / w] = 230;
        }
    }
}

/// A whole picture's sound at 48 kHz.
fn sound(mode: sstv::Mode) -> Vec<i16> {
    let mut e = sstv::Encoder::new();
    assert!(e.start(mode, 48_000));
    let mut out = vec![0i16; 48_000];
    while let Some(v) = e.next_sample(&mut Bars) {
        out.push(v);
    }
    out.resize(out.len() + 96_000, 0);
    out
}

#[test]
fn shows_and_saves_a_picture() {
    let mut s = open();
    s.hear(&sound(sstv::Mode::R36));
    // SAFETY: one thread here.
    let app = unsafe { s.shell.app_for_tests() };
    assert_eq!(app.rows(), 240);
    for (x, want) in [(50, 0), (160, 1), (270, 2)] {
        let p = app.pixel(x, 120).expect("a pixel");
        for (c, v) in p.iter().enumerate() {
            assert_eq!(*v > 150, c == want, "at {x}: {p:?}");
        }
    }
    assert_eq!(app.saved(), 1);
    let f = file("SBXTV001.BMP").expect("the file");
    assert_eq!(f.len(), 54 + 320 * 3 * 240);
    s.page("sstv_picture");
}

#[test]
fn noise_draws_nothing_and_the_dial_comes_back() {
    let mut s = open();
    let was = with(|r| r.freq);
    s.button(1);
    s.hear(&noise(30.0, 1000.0, 7));
    // SAFETY: one thread here.
    let app = unsafe { s.shell.app_for_tests() };
    assert_eq!(app.rows(), 0);
    s.help();
    s.page("sstv_help");
    s.help();
    s.exit();
    assert_eq!(with(|r| r.freq), was);
}
