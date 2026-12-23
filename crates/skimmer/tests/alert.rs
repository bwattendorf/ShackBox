//! The alert engine on synthetic spot streams: watch-list hits, new-DXCC
//! detection (direct and through an awards prefix table), ranking order,
//! the "next" walk, the rate-limit window, and an empty stream.
//!
//! All calls are made up (W1BAW is Bruce's own; no real grid is used).

use awards::table::{Entity, Key, PrefixTable};
use skimmer::alert::{Alert, AlertKind, Signal};

/// A signal with a given call, offset, snr, speed and time.
fn sig<'a>(call: &'a str, offset_hz: f32, snr_db: f32, wpm: f32, t_ms: u32) -> Signal<'a> {
    Signal {
        call: call.as_bytes(),
        offset_hz,
        snr_db,
        wpm,
        t_ms,
    }
}

#[test]
fn watch_list_hit() {
    let mut a = Alert::new();
    assert!(a.watch_add(b"W1BAW"));
    assert_eq!(a.watch_len(), 1);
    // A spot not on the list, no entity: nothing.
    assert_eq!(a.feed(&sig("K1ABC", 600.0, 20.0, 22.0, 1000), 0), None);
    // The watched call: a Watch alert, regardless of entity.
    let al = a
        .feed(&sig("W1BAW", 700.0, 15.0, 20.0, 2000), 0)
        .expect("alert");
    assert_eq!(al.kind, AlertKind::Watch);
    assert_eq!(al.call(), "W1BAW");
    assert_eq!(al.offset_hz, 700.0);
    // Lower case is matched too.
    assert!(a.is_watched(b"w1baw"));
}

#[test]
fn watch_add_rejects_bad_and_duplicate() {
    let mut a = Alert::new();
    assert!(!a.watch_add(b"")); // empty
    assert!(!a.watch_add(b"WAYTOOLONGCALL")); // > CALL_MAX
    assert!(a.watch_add(b"W1BAW"));
    assert!(!a.watch_add(b"w1baw")); // duplicate (case-folded)
    assert_eq!(a.watch_len(), 1);
    a.watch_clear();
    assert_eq!(a.watch_len(), 0);
    assert!(!a.is_watched(b"W1BAW"));
}

#[test]
fn new_entity_detection() {
    let mut a = Alert::new();
    a.mark_worked(291); // say the USA is already worked
    assert!(a.is_worked(291));
    assert!(!a.is_worked(1)); // Canada not worked
                              // A worked entity: no alert.
    assert_eq!(a.feed(&sig("K1ABC", 500.0, 18.0, 25.0, 1000), 291), None);
    // A new entity: NewEntity alert.
    let al = a
        .feed(&sig("VE3XYZ", 800.0, 12.0, 24.0, 2000), 1)
        .expect("alert");
    assert_eq!(al.kind, AlertKind::NewEntity);
    assert_eq!(al.dxcc, 1);
    assert_eq!(al.call(), "VE3XYZ");
    // Entity 0 (unknown) never alerts as a new one.
    assert_eq!(a.feed(&sig("QRPGUY", 900.0, 30.0, 20.0, 3000), 0), None);
}

#[test]
fn watch_beats_new_entity() {
    let mut a = Alert::new();
    a.watch_add(b"VE3XYZ");
    // A call that is both watched AND a new entity reports Watch.
    let al = a
        .feed(&sig("VE3XYZ", 800.0, 12.0, 24.0, 1000), 1)
        .expect("alert");
    assert_eq!(al.kind, AlertKind::Watch);
}

#[test]
fn rate_limit_window() {
    let mut a = Alert::new();
    a.set_window_ms(600_000); // ten minutes
    a.watch_add(b"W1BAW");
    // First hit alerts.
    assert!(a.feed(&sig("W1BAW", 600.0, 20.0, 20.0, 0), 0).is_some());
    // Again within the window: suppressed.
    assert!(a
        .feed(&sig("W1BAW", 605.0, 21.0, 20.0, 60_000), 0)
        .is_none());
    // Just before the window closes: still suppressed.
    assert!(a
        .feed(&sig("W1BAW", 605.0, 21.0, 20.0, 599_000), 0)
        .is_none());
    // After the window: alerts again.
    assert!(a
        .feed(&sig("W1BAW", 605.0, 21.0, 20.0, 600_001), 0)
        .is_some());

    // New-entity is rate limited by ENTITY, not call: a second call of
    // the same new entity within the window is suppressed.
    let mut b = Alert::new();
    assert!(b.feed(&sig("VE3AAA", 700.0, 10.0, 20.0, 0), 1).is_some());
    assert!(b
        .feed(&sig("VE3BBB", 710.0, 11.0, 20.0, 5_000), 1)
        .is_none());
    // A different new entity still alerts.
    assert!(b
        .feed(&sig("G0ABC", 720.0, 12.0, 20.0, 6_000), 223)
        .is_some());
}

#[test]
fn window_zero_never_rate_limits() {
    let mut a = Alert::new();
    a.set_window_ms(0);
    a.watch_add(b"W1BAW");
    assert!(a.feed(&sig("W1BAW", 600.0, 20.0, 20.0, 0), 0).is_some());
    assert!(a.feed(&sig("W1BAW", 600.0, 20.0, 20.0, 1), 0).is_some());
    assert!(a.feed(&sig("W1BAW", 600.0, 20.0, 20.0, 2), 0).is_some());
}

#[test]
fn ranking_order_strength_and_freshness() {
    let mut a = Alert::new();
    // Three stations heard at the same time; rank is by strength.
    a.feed(&sig("K1AAA", 500.0, 10.0, 20.0, 1000), 0);
    a.feed(&sig("K2BBB", 600.0, 25.0, 20.0, 1000), 0);
    a.feed(&sig("K3CCC", 700.0, 18.0, 20.0, 1000), 0);
    assert_eq!(a.rank_len(), 3);
    let now = 1000;
    assert_eq!(a.rank_entry(0, now).unwrap().call(), "K2BBB"); // strongest
    assert_eq!(a.rank_entry(1, now).unwrap().call(), "K3CCC");
    assert_eq!(a.rank_entry(2, now).unwrap().call(), "K1AAA");
    assert!(a.rank_entry(3, now).is_none());

    // Freshness: 60 s later K2BBB has aged (0.5 dB/s -> -30 dB), so the
    // weaker-but-fresh ordering flips if we add a fresh weak one.
    a.feed(&sig("K4DDD", 800.0, 12.0, 20.0, 61_000), 0);
    let later = 61_000;
    // K4DDD (12 dB, fresh) should now outrank K2BBB (25 dB, 60 s old =
    // ~ -5 effective).
    assert_eq!(a.rank_entry(0, later).unwrap().call(), "K4DDD");
}

#[test]
fn next_walks_and_does_not_repeat() {
    let mut a = Alert::new();
    a.feed(&sig("K1AAA", 500.0, 10.0, 20.0, 1000), 0);
    a.feed(&sig("K2BBB", 600.0, 25.0, 20.0, 1000), 0);
    a.feed(&sig("K3CCC", 700.0, 18.0, 20.0, 1000), 0);
    let now = 1000;
    assert_eq!(a.next(now).unwrap().call(), "K2BBB");
    assert_eq!(a.next(now).unwrap().call(), "K3CCC");
    assert_eq!(a.next(now).unwrap().call(), "K1AAA");
    assert!(a.next(now).is_none()); // all visited

    // reset_visited lets it walk again.
    a.reset_visited();
    assert_eq!(a.next(now).unwrap().call(), "K2BBB");

    // Hearing a station again un-visits it: it comes back to the top.
    a.feed(&sig("K1AAA", 505.0, 40.0, 20.0, 2000), 0);
    let t = 2000;
    assert_eq!(a.next(t).unwrap().call(), "K1AAA");
}

#[test]
fn ranking_full_keeps_the_best() {
    let mut a = Alert::new();
    // Fill past RANK_MAX (16) with weak signals, then a strong one.
    for i in 0..skimmer::alert::RANK_MAX {
        let c = format!("K{i:02}AA");
        a.feed(&sig(&c, 500.0 + i as f32, 5.0, 20.0, 1000), 0);
    }
    assert_eq!(a.rank_len(), skimmer::alert::RANK_MAX);
    // A strong newcomer replaces the weakest.
    a.feed(&sig("W1BAW", 2000.0, 40.0, 20.0, 1000), 0);
    assert_eq!(a.rank_len(), skimmer::alert::RANK_MAX);
    assert_eq!(a.rank_entry(0, 1000).unwrap().call(), "W1BAW");
    // A weak newcomer when full is dropped (list unchanged at the top).
    a.feed(&sig("N0WEAK", 2100.0, 1.0, 20.0, 1000), 0);
    assert_eq!(a.rank_entry(0, 1000).unwrap().call(), "W1BAW");
}

#[test]
fn empty_and_sparse_stream() {
    let mut a = Alert::new();
    // Nothing fed: nothing to offer.
    assert_eq!(a.rank_len(), 0);
    assert!(a.next(0).is_none());
    assert!(a.rank_entry(0, 0).is_none());
    // An empty call is ignored.
    assert_eq!(a.feed(&sig("", 500.0, 10.0, 20.0, 0), 1), None);
    assert_eq!(a.rank_len(), 0);
    // One sparse spot.
    a.feed(&sig("K1AAA", 500.0, 10.0, 20.0, 0), 0);
    assert_eq!(a.rank_len(), 1);
}

#[test]
fn reset_keeps_config_clears_session() {
    let mut a = Alert::new();
    a.watch_add(b"W1BAW");
    a.mark_worked(291);
    a.feed(&sig("K1AAA", 500.0, 10.0, 20.0, 0), 0);
    assert_eq!(a.rank_len(), 1);
    a.reset();
    // Session gone...
    assert_eq!(a.rank_len(), 0);
    assert!(a.next(0).is_none());
    // ...but the watch list and worked set stay.
    assert!(a.is_watched(b"W1BAW"));
    assert!(a.is_worked(291));
}

/// A tiny made-up prefix table: VE* -> Canada (dxcc 1), W* -> USA (291).
fn load_table<'a>(text: &'a [u8], ent: &'a mut [Entity], keys: &'a mut [Key]) -> PrefixTable<'a> {
    PrefixTable::load(text, ent, keys).expect("table loads")
}

#[test]
fn feed_lookup_uses_awards_table() {
    // Made-up two-entity table in the documented text format.
    let text = b"\
E 1 NA 5 4 Canada
P VE VA VO
E 291 NA 5 7 United States
P W K N AA AK
";
    let (ne, nk) = PrefixTable::count(text);
    let mut ents = vec![Entity::default(); ne];
    let mut keys = vec![Key::default(); nk];
    let table = load_table(text, &mut ents, &mut keys);
    assert_eq!(table.lookup(b"VE3XYZ").unwrap().dxcc, 1);
    assert_eq!(table.lookup(b"W1BAW").unwrap().dxcc, 291);

    let mut a = Alert::new();
    a.mark_worked(291); // USA already worked
                        // A US call: resolved to 291, worked -> no alert.
    assert!(a
        .feed_lookup(&sig("K1ABC", 500.0, 20.0, 25.0, 1000), &table)
        .is_none());
    // A Canadian call: resolved to 1, new -> NewEntity alert.
    let al = a
        .feed_lookup(&sig("VE3XYZ", 800.0, 12.0, 24.0, 2000), &table)
        .expect("alert");
    assert_eq!(al.kind, AlertKind::NewEntity);
    assert_eq!(al.dxcc, 1);
    // A call the table cannot place: entity 0, no new-one alert, but it
    // still ranks and a watch would still fire.
    assert!(a
        .feed_lookup(&sig("5Z4XX", 900.0, 15.0, 20.0, 3000), &table)
        .is_none());
    assert_eq!(a.rank_len(), 3);
}
