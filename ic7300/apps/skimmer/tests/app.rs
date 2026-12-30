//! The skimmer app on the made-up radio, with made-up CW stations.

#[path = "../../../../crates/skimmer/tests/common.rs"]
#[allow(dead_code)]
mod common;

use app_skimmer::Skim;
use common::{band, Station};
use kit::fake::with;
use kit::sim::{file, noise, Sim};

type S = Sim<Skim, 32768>;

fn open() -> S {
    with(|r| {
        r.settings.insert(c"band".into(), 4);
        r.settings.insert(c"usb".into(), 0);
        r.settings.insert(c"log".into(), 1);
    });
    let mut s = S::new();
    s.open();
    s
}

fn app(s: &mut S) -> &mut Skim {
    // SAFETY: one thread here.
    unsafe { s.shell.app_for_tests() }
}

#[test]
fn spots_two_stations_at_once() {
    let mut s = open();
    let x = band(
        &[
            Station::cq("W1AW", 600.0, 20.0, 6000.0, 0.5),
            Station::cq("K3LR", 1100.0, 26.0, 4000.0, 1.0),
        ],
        40.0,
        200.0,
        7,
    );
    // 12 kHz to the radio's 48 kHz.
    let fast: Vec<i16> = x.iter().flat_map(|&v| [v; 4]).collect();
    s.hear(&fast);
    let rows: Vec<String> = app(&mut s).spots().map(String::from).collect();
    for call in ["W1AW", "K3LR"] {
        assert!(rows.iter().any(|r| r.contains(call)), "{call}: {rows:?}");
    }
    let log = String::from_utf8(file("SBXSKIM.TXT").unwrap()).unwrap();
    assert!(log.contains(" CW W1AW "), "{log}");
    s.page("skimmer_two");
    s.help();
    s.page("skimmer_help");
}

#[test]
fn noise_gives_no_spot_and_the_dial_comes_back() {
    let mut s = open();
    let was = with(|r| r.freq);
    s.button(1);
    s.hear(&noise(30.0, 3000.0, 5));
    assert_eq!(app(&mut s).spots().count(), 0);
    s.exit();
    assert_eq!(with(|r| r.freq), was);
}
