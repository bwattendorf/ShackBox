//! The ALE app on the made-up radio, with made-up ALE sound.

#[path = "../../../../crates/ale/tests/common/mod.rs"]
#[allow(dead_code)]
mod common;

use ale::word::WordType;
use app_ale::Ale;
use kit::fake::with;
use kit::sim::{file, noise, Sim};

type S = Sim<Ale, 16384>;

fn open() -> S {
    with(|r| {
        r.settings.insert(c"band".into(), 4);
        r.settings.insert(c"log".into(), 1);
    });
    let mut s = S::new();
    s.open();
    s
}

fn app(s: &mut S) -> &mut Ale {
    // SAFETY: one thread here.
    unsafe { s.shell.app_for_tests() }
}

#[test]
fn lists_and_logs_a_sounding() {
    let mut s = open();
    let words = [(WordType::Twas, *b"N0C"), (WordType::Twas, *b"N0C")];
    s.hear(&common::ale_audio(&words, 48_000, 9000.0, 20, 300.0, 3));
    let rows: Vec<String> = app(&mut s).heard().map(String::from).collect();
    assert!(rows.iter().any(|r| r.contains("N0C")), "{rows:?}");
    let log = String::from_utf8(file("SBXALE.TXT").unwrap()).unwrap();
    assert!(log.contains(" ALE N0C "), "{log}");
    s.page("ale_heard");
    s.help();
    s.page("ale_help");
}

#[test]
fn noise_lists_nobody() {
    let mut s = open();
    s.hear(&noise(60.0, 3000.0, 5));
    assert_eq!(app(&mut s).heard().count(), 0);
    assert!(file("SBXALE.TXT").is_none());
}
