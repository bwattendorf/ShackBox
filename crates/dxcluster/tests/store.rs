//! Spot store: dedup, age-out, eviction, ordering.

use dxcluster::line::Spot;
use dxcluster::mode::ModeClass;
use dxcluster::store::{AddResult, SpotStore};
use dxcluster::{band, Buf};

fn mkspot(spotter: &str, dx: &str, freq: u32) -> Spot {
    Spot {
        dx: Buf::from_bytes(dx.as_bytes()),
        spotter: Buf::from_bytes(spotter.as_bytes()),
        freq_hz: freq,
        comment: Buf::new(),
        mode: ModeClass::Unknown,
        band: band::index(freq),
        utc_min: -1,
    }
}

#[test]
fn dedup_within_window_refreshes() {
    let mut s: SpotStore<8> = SpotStore::new(600, 0);
    assert!(matches!(
        s.add(mkspot("K1ABC", "W1XYZ", 14_074_000), 1000),
        AddResult::Added(_)
    ));
    // Same spotter+call+freq, 5 min later: within the 10 min window.
    assert!(matches!(
        s.add(mkspot("K1ABC", "W1XYZ", 14_074_000), 1300),
        AddResult::Refreshed(_)
    ));
    assert_eq!(s.len(), 1);
    assert_eq!(s.iter().next().unwrap().count, 2);
    assert_eq!(s.iter().next().unwrap().last, 1300);
    assert_eq!(s.iter().next().unwrap().first, 1000);
}

#[test]
fn same_spot_after_window_is_new() {
    let mut s: SpotStore<8> = SpotStore::new(600, 0);
    s.add(mkspot("K1ABC", "W1XYZ", 14_074_000), 1000);
    // 20 min later, past the 10 min window: a fresh spot.
    assert!(matches!(
        s.add(mkspot("K1ABC", "W1XYZ", 14_074_000), 2200),
        AddResult::Added(_)
    ));
    assert_eq!(s.len(), 2);
}

#[test]
fn different_spotter_call_or_freq_are_separate() {
    let mut s: SpotStore<8> = SpotStore::new(600, 0);
    s.add(mkspot("K1ABC", "W1XYZ", 14_074_000), 1000);
    s.add(mkspot("K2DEF", "W1XYZ", 14_074_000), 1000); // other spotter
    s.add(mkspot("K1ABC", "DL1XYZ", 14_074_000), 1000); // other call
    s.add(mkspot("K1ABC", "W1XYZ", 14_075_000), 1000); // other freq
    assert_eq!(s.len(), 4);
}

#[test]
fn freq_tolerance_merges_near_frequencies() {
    let mut s: SpotStore<8> = SpotStore::new(600, 0);
    s.set_freq_tol(200);
    s.add(mkspot("K1ABC", "W1XYZ", 14_074_000), 1000);
    // 100 Hz away, within the 200 Hz tolerance.
    assert!(matches!(
        s.add(mkspot("K1ABC", "W1XYZ", 14_074_100), 1100),
        AddResult::Refreshed(_)
    ));
    assert_eq!(s.len(), 1);
}

#[test]
fn age_out_drops_old_spots() {
    let mut s: SpotStore<8> = SpotStore::new(600, 1800); // 30 min max age
    s.add(mkspot("K1ABC", "W1XYZ", 14_074_000), 1000);
    s.add(mkspot("K2DEF", "DL1XYZ", 7_030_000), 1500);
    // At t=3400, the first (last seen 1000) is older than 1800 s; the
    // second (1500) is 1900 s old too -> both pruned on the next touch.
    s.prune(3400);
    assert_eq!(s.len(), 0);
}

#[test]
fn age_out_keeps_recent() {
    let mut s: SpotStore<8> = SpotStore::new(600, 1800);
    s.add(mkspot("K1ABC", "W1XYZ", 14_074_000), 1000);
    s.add(mkspot("K2DEF", "DL1XYZ", 7_030_000), 3000);
    s.prune(3100); // first is 2100 s old (out), second is 100 s old (kept)
    assert_eq!(s.len(), 1);
    assert_eq!(s.iter().next().unwrap().spot.dx.as_bytes(), b"DL1XYZ");
}

#[test]
fn full_store_replaces_oldest() {
    let mut s: SpotStore<3> = SpotStore::new(0, 0);
    s.add(mkspot("K1ABC", "AA1A", 14_000_000), 100);
    s.add(mkspot("K1ABC", "BB2B", 14_001_000), 200);
    s.add(mkspot("K1ABC", "CC3C", 14_002_000), 300);
    assert_eq!(s.len(), 3);
    // Full: the oldest (AA1A, last=100) is replaced.
    assert!(matches!(
        s.add(mkspot("K1ABC", "DD4D", 14_003_000), 400),
        AddResult::Replaced(_)
    ));
    assert_eq!(s.len(), 3);
    assert!(s.iter().all(|e| e.spot.dx.as_bytes() != b"AA1A"));
    assert!(s.iter().any(|e| e.spot.dx.as_bytes() == b"DD4D"));
}

#[test]
fn newest_first_ordering() {
    let mut s: SpotStore<8> = SpotStore::new(0, 0);
    s.add(mkspot("K1ABC", "AA1A", 14_000_000), 100);
    s.add(mkspot("K1ABC", "BB2B", 14_001_000), 300);
    s.add(mkspot("K1ABC", "CC3C", 14_002_000), 200);
    assert_eq!(s.get_newest(0).unwrap().spot.dx.as_bytes(), b"BB2B"); // 300
    assert_eq!(s.get_newest(1).unwrap().spot.dx.as_bytes(), b"CC3C"); // 200
    assert_eq!(s.get_newest(2).unwrap().spot.dx.as_bytes(), b"AA1A"); // 100
    assert!(s.get_newest(3).is_none());
}

#[test]
fn clear_empties() {
    let mut s: SpotStore<8> = SpotStore::new(0, 0);
    s.add(mkspot("K1ABC", "W1XYZ", 14_074_000), 100);
    assert!(!s.is_empty());
    s.clear();
    assert!(s.is_empty());
    assert_eq!(s.len(), 0);
}
