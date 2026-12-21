mod common;

use awards::entities::{self, ENTITIES};
use awards::tracker::*;
use awards::{ModeGroup, QSL_LOTW};
use common::*;

type Small = Awards<64, 16, 16, 8>;

#[test]
fn enumeration_shape() {
    // Sorted, unique, in range; the counts the ARRL publishes.
    assert!(ENTITIES.windows(2).all(|w| w[0].code < w[1].code));
    assert!(ENTITIES
        .iter()
        .all(|e| (1..=entities::MAX_CODE).contains(&e.code)));
    assert_eq!(ENTITIES.last().unwrap().code, entities::MAX_CODE);
    assert_eq!(entities::current().count(), entities::CURRENT);
    assert_eq!(entities::deleted().count(), entities::DELETED);
    assert!(ENTITIES
        .iter()
        .all(|e| !e.name.is_empty() && e.name.iter().all(|b| (32..127).contains(b))));
    assert!(ENTITIES
        .iter()
        .all(|e| !e.name.iter().any(u8::is_ascii_lowercase)));
}

#[test]
fn known_codes() {
    // Spot checks against the ADIF 3.1.8 enumeration.
    assert_eq!(entities::name(1), b"CANADA");
    assert_eq!(entities::name(291), b"UNITED STATES OF AMERICA");
    assert_eq!(entities::name(6), b"ALASKA");
    assert_eq!(entities::name(110), b"HAWAII");
    assert!(entities::is_current(223)); // England
    assert!(entities::is_deleted(2)); // Abu Ail Is.
    assert!(entities::is_deleted(8)); // Aldabra
    assert!(entities::is_deleted(19)); // Bajo Nuevo
    assert!(!entities::is_current(2));
    // Code 0 (none) and gaps are not entities.
    assert!(entities::get(0).is_none());
    assert!(!entities::is_current(0) && !entities::is_deleted(0));
    assert!(entities::get(entities::MAX_CODE + 1).is_none());
    assert_eq!(entities::name(900), b"");
    let gaps = (1..=entities::MAX_CODE)
        .filter(|c| entities::get(*c).is_none())
        .count();
    assert_eq!(gaps, entities::MAX_CODE as usize - ENTITIES.len());
}

#[test]
fn current_and_deleted_counted_apart() {
    let mut a = Small::new();
    let mut q = qso("K1ABC", 20261201, 1200, "20M", "CW");
    q.dxcc = 291;
    q.qsl = QSL_LOTW;
    a.add(&q, None);
    // A deleted entity, logged long ago with its code.
    let mut q = qso("VQ9AB", 19900101, 1200, "20M", "CW");
    q.dxcc = 8;
    a.add(&q, None);
    // A code the enumeration does not have (a user table's own).
    let mut q = qso("9Z1AA", 20261201, 1300, "20M", "FT8");
    q.dxcc = 900;
    a.add(&q, None);

    assert_eq!(a.count(Award::Dxcc, Slot::Mixed, false), 3);
    assert_eq!(a.dxcc_current(Slot::Mixed, false), 1);
    assert_eq!(a.dxcc_deleted(Slot::Mixed, false), 1);
    assert_eq!(a.dxcc_current(Slot::Mixed, true), 1);
    assert_eq!(a.dxcc_deleted(Slot::Mixed, true), 0);
    assert_eq!(a.dxcc_current(Slot::Mode(ModeGroup::Data), false), 0);
    assert!(a.dxcc_has(291, Slot::Mixed, true));
    assert!(!a.dxcc_has(0, Slot::Mixed, false));
    assert!(!a.dxcc_has(1, Slot::Mixed, false));

    // Needed: every current entity but the one worked; deleted never listed.
    let needed: Vec<u16> = a
        .dxcc_needed_current(Slot::Mixed, false)
        .map(|e| e.code)
        .collect();
    assert_eq!(needed.len(), entities::CURRENT - 1);
    assert!(!needed.contains(&291));
    assert!(!needed.contains(&8));
    assert!(needed.contains(&1));
    assert!(needed.windows(2).all(|w| w[0] < w[1]));
    // A bad slot gives nothing rather than everything.
    assert_eq!(a.dxcc_needed_current(Slot::Band(99), false).count(), 0);
    assert_eq!(a.dxcc_current(Slot::Band(99), false), 0);
}

#[test]
fn new_one_by_known_code() {
    let t = table();
    let mut a = Small::new();
    let q = qso("K1ABC", 20261201, 1200, "20M", "CW");
    a.add(&q, Some(&t));
    // A spot that names its entity: no table needed.
    let c = Candidate {
        dxcc: 1,
        ..Candidate::default()
    };
    assert_eq!(a.new_one(&c, None) & NEW_DXCC, NEW_DXCC);
    let c = Candidate {
        dxcc: 291,
        ..Candidate::default()
    };
    assert_eq!(a.new_one(&c, None) & NEW_DXCC, 0);
    // The code wins over the call's lookup.
    let c = Candidate {
        call: b"W1XYZ",
        dxcc: 1,
        ..Candidate::default()
    };
    assert_eq!(a.new_one(&c, Some(&t)) & NEW_DXCC, NEW_DXCC);
    let c = Candidate {
        call: b"VE3XYZ",
        dxcc: 291,
        ..Candidate::default()
    };
    assert_eq!(a.new_one(&c, Some(&t)) & NEW_DXCC, 0);
}
