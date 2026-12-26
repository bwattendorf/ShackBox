//! The on-radio DVRef refresh planner (dvdir::refresh): which enabled list
//! is due to fetch, and DVRef's one-per-six-hours limit. Offline logic.

use dvdir::refresh::{List, Planner, API_BASE, LISTS, MIN_REFETCH_S, USER_AGENT};
use dvdir::Kind;

#[test]
fn lists_map_to_paths_kinds_names() {
    // Every index round-trips, and each list's path, kind and name match
    // DVRef's v2 API and the directory's own kinds.
    let want = [
        (List::Ysf, "ysf/reflectors/", Kind::YsfReflector, "YSF"),
        (List::Dmr, "dmr/networks/", Kind::DmrMaster, "DMR"),
        (List::M17, "mrefd/reflectors/", Kind::M17Reflector, "M17"),
        (List::P25, "p25/reflectors/", Kind::P25Reflector, "P25"),
        (List::Nxdn, "nxdn/reflectors/", Kind::NxdnReflector, "NXDN"),
    ];
    assert_eq!(want.len(), LISTS);
    for (i, (list, path, kind, name)) in want.iter().enumerate() {
        assert_eq!(List::from_index(i), Some(*list));
        assert_eq!(list.index(), i);
        assert_eq!(list.path(), *path);
        assert_eq!(list.kind(), *kind);
        assert_eq!(list.name(), *name);
    }
    assert_eq!(List::from_index(LISTS), None);
    // The firmware builds the request as the base plus the path.
    assert!(API_BASE.starts_with("https://dvref.com/"));
    assert!(!USER_AGENT.is_empty());
}

#[test]
fn disabled_lists_are_never_due() {
    let mut p = Planner::new();
    // Nothing enabled: nothing due, nothing to rebuild.
    assert_eq!(p.next_due(0), None);
    assert!(!p.all_enabled_tried());
    for i in 0..LISTS {
        let list = List::from_index(i).unwrap();
        assert_eq!(p.due_in(list, 0), None);
        assert!(!p.is_enabled(list));
    }
    // Enable one; only it can be due.
    p.enable(List::Dmr, true);
    assert!(p.is_enabled(List::Dmr));
    assert_eq!(p.next_due(0), Some(List::Dmr));
    assert_eq!(p.due_in(List::Ysf, 0), None);
}

#[test]
fn due_now_until_tried_then_waits_six_hours() {
    let mut p = Planner::new();
    p.set_enabled((1 << LISTS) - 1); // all five
                                     // Never tried: every enabled list is due at once; next_due gives the
                                     // lowest index (YSF).
    assert_eq!(p.due_in(List::Ysf, 1000), Some(0));
    assert_eq!(p.next_due(1000), Some(List::Ysf));

    p.record_try(List::Ysf, 1000);
    // YSF now waits the full window; the next due is the next index (DMR).
    assert_eq!(p.due_in(List::Ysf, 1000), Some(MIN_REFETCH_S));
    assert_eq!(p.due_in(List::Ysf, 1000 + 100), Some(MIN_REFETCH_S - 100));
    assert_eq!(p.next_due(1000), Some(List::Dmr));
    // Just before six hours: still not due.
    assert_eq!(p.due_in(List::Ysf, 1000 + MIN_REFETCH_S - 1), Some(1));
    // At six hours: due again.
    assert_eq!(p.due_in(List::Ysf, 1000 + MIN_REFETCH_S), Some(0));
    assert_eq!(p.due_in(List::Ysf, 1000 + MIN_REFETCH_S + 10), Some(0));
}

#[test]
fn a_failed_try_still_waits() {
    // record_try is called whether the fetch worked or not, so a failure
    // does not let the radio hammer DVRef.
    let mut p = Planner::new();
    p.enable(List::P25, true);
    p.record_try(List::P25, 5_000); // the fetch failed, but we tried
    assert_eq!(p.due_in(List::P25, 5_000), Some(MIN_REFETCH_S));
    assert_eq!(p.next_due(5_000 + 60), None); // nothing else enabled, P25 waiting
    assert_eq!(p.next_due(5_000 + MIN_REFETCH_S), Some(List::P25));
}

#[test]
fn clock_going_backwards_makes_it_due() {
    // A power-off resets the steady clock to a small value; a list tried
    // at a large time must not be stuck forever.
    let mut p = Planner::new();
    p.enable(List::M17, true);
    p.record_try(List::M17, 1_000_000);
    assert_eq!(p.due_in(List::M17, 5), Some(0));
    assert_eq!(p.next_due(5), Some(List::M17));
}

#[test]
fn rotates_through_enabled_lists() {
    // With all enabled, fetching each in turn walks YSF, DMR, M17, P25,
    // NXDN; once all are tried the set is ready to rebuild from.
    let mut p = Planner::new();
    p.set_enabled((1 << LISTS) - 1);
    let mut now = 10u32;
    let mut order = Vec::new();
    for _ in 0..LISTS {
        let list = p.next_due(now).expect("a list should be due");
        order.push(list);
        p.record_try(list, now);
        now += 60; // a minute between fetches
    }
    assert_eq!(
        order,
        vec![List::Ysf, List::Dmr, List::M17, List::P25, List::Nxdn]
    );
    assert!(p.all_enabled_tried());
    // Nothing due again until the first one's six hours are up.
    assert_eq!(p.next_due(now), None);
    assert_eq!(p.next_due(10 + MIN_REFETCH_S), Some(List::Ysf));
}

#[test]
fn set_enabled_ignores_high_bits_and_can_disable() {
    let mut p = Planner::new();
    p.set_enabled(0xFF); // bits above LISTS ignored
    for i in 0..LISTS {
        assert!(p.is_enabled(List::from_index(i).unwrap()));
    }
    p.enable(List::Ysf, false);
    assert!(!p.is_enabled(List::Ysf));
    assert_eq!(p.next_due(0), Some(List::Dmr)); // YSF off, DMR next
}
