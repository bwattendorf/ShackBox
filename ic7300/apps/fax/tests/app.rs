//! The fax app on the made-up radio, with a made-up chart.

#[allow(dead_code)]
#[path = "../../../../crates/wefax/tests/common/mod.rs"]
mod common;

use app_fax::{Fax, WIDE};
use kit::fake::with;
use kit::sim::{file, noise, Sim};

type S = Sim<Fax, 16384>;

fn open() -> S {
    with(|r| {
        r.settings.insert(c"band".into(), 0);
        r.freq = 4_233_100;
    });
    let mut s = S::new();
    s.open();
    s
}

fn app(s: &mut S) -> &mut Fax {
    // SAFETY: one thread here.
    unsafe { s.shell.app_for_tests() }
}

/// 12 kHz said four times over for the radio's 48 kHz.
fn up(x: &[i16]) -> Vec<i16> {
    let mut out = Vec::new();
    let mut last = 0;
    for &v in x {
        for k in 1..=4 {
            out.push((last as i32 + (v as i32 - last as i32) * k / 4) as i16);
        }
        last = v;
    }
    out
}

#[test]
fn draws_a_chart_and_saves_it() {
    let mut s = open();
    let cfg = wefax::TxConfig::new(576, 120, 200);
    s.hear(&up(&common::encode(cfg)));
    let fax = app(&mut s);
    // 200 lines, four to a row.
    assert!((45..=52).contains(&fax.rows()), "{}", fax.rows());
    let row = *fax.row(20).unwrap();
    // The chart's dark bar is 40 % of the way across, and grey rises.
    assert!(row[WIDE * 41 / 100] < 70, "{}", row[WIDE * 41 / 100]);
    assert!(row[WIDE * 8 / 10] > row[WIDE * 2 / 10]);
    assert_eq!(fax.saved(), 1);
    let bmp = file("SBXFX001.BMP").unwrap();
    assert_eq!(&bmp[..2], b"BM");
    assert_eq!(bmp.len(), 1078 + WIDE * app(&mut s).rows());
    s.page("fax_chart");
    s.help();
    s.page("fax_help");
}

#[test]
fn noise_draws_nothing_and_the_dial_comes_back() {
    let mut s = open();
    let was = with(|r| r.freq);
    s.button(1);
    s.hear(&noise(30.0, 1000.0, 5));
    s.button(2);
    assert_eq!(app(&mut s).rows(), 0);
    assert!(file("SBXFX001.BMP").is_none());
    s.exit();
    assert_eq!(with(|r| r.freq), was);
}
