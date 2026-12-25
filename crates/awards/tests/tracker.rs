mod common;

use awards::band;
use awards::tracker::*;
use awards::{AwardQso, ModeGroup, QSL_CARD, QSL_EQSL, QSL_LOTW};
use common::*;

type Small = Awards<64, 16, 16, 8>;

fn b(name: &str) -> usize {
    band::index(name.as_bytes()).unwrap()
}

#[test]
fn dxcc_worked_and_confirmed_by_band_and_mode() {
    let t = table();
    let mut a = Small::new();
    let mut q = qso("K1ABC", 20261201, 1200, "20M", "CW");
    assert_eq!(
        a.add(&q, Some(&t)) & (NEW_DXCC | NEW_DXCC_BAND | NEW_DXCC_MODE),
        NEW_DXCC | NEW_DXCC_BAND | NEW_DXCC_MODE
    );
    // Same entity, other band, same mode: new on the band only.
    q = qso("W2DEF", 20261201, 1300, "40M", "CW");
    assert_eq!(
        a.add(&q, Some(&t)) & (NEW_DXCC | NEW_DXCC_BAND | NEW_DXCC_MODE),
        NEW_DXCC_BAND
    );
    // Confirmed by LoTW: Canada on phone.
    q = qso("VE3ABC", 20261202, 1300, "20M", "SSB");
    q.qsl = QSL_LOTW;
    a.add(&q, Some(&t));
    // eQSL only: not accepted for DXCC by default.
    q = qso("G4ABC", 20261202, 1400, "20M", "FT8");
    q.qsl = QSL_EQSL;
    a.add(&q, Some(&t));
    // The DXCC field wins over the table.
    q = qso("K1XYZ", 20261202, 1500, "15M", "FT8");
    q.dxcc = 230;
    q.qsl = QSL_CARD;
    a.add(&q, Some(&t));

    assert_eq!(a.count(Award::Dxcc, Slot::Mixed, false), 4); // 291, 1, 223, 230
    assert_eq!(a.count(Award::Dxcc, Slot::Mixed, true), 2); // 1, 230
    assert_eq!(a.count(Award::Dxcc, Slot::Mode(ModeGroup::Cw), false), 1);
    assert_eq!(a.count(Award::Dxcc, Slot::Mode(ModeGroup::Data), false), 2);
    assert_eq!(a.count(Award::Dxcc, Slot::Mode(ModeGroup::Data), true), 1);
    assert_eq!(a.count(Award::Dxcc, Slot::Band(b("20M")), false), 3);
    assert_eq!(a.count(Award::Dxcc, Slot::Band(b("20M")), true), 1);
    assert_eq!(a.count(Award::Dxcc, Slot::Band(b("80M")), false), 0);

    // Accepting eQSL as well (a re-count from the log).
    let log = [qso("K1ABC", 20261201, 1200, "20M", "CW"), {
        let mut q = qso("G4ABC", 20261202, 1400, "20M", "FT8");
        q.qsl = QSL_EQSL;
        q
    }];
    let mut a = Small::new();
    a.set_accept(Award::Dxcc, QSL_CARD | QSL_LOTW | QSL_EQSL);
    for q in &log {
        a.add(q, Some(&t));
    }
    assert_eq!(a.count(Award::Dxcc, Slot::Mixed, true), 1);
    a.clear();
    assert_eq!(a.count(Award::Dxcc, Slot::Mixed, false), 0);
    assert_eq!(
        a.accept(Award::Dxcc),
        QSL_CARD | QSL_LOTW | QSL_EQSL,
        "clear keeps settings"
    );
    assert_eq!(a.accept(Award::Was), QSL_CARD | QSL_LOTW);
}

#[test]
fn needed_lists_are_the_table_less_what_is_worked() {
    let t = table();
    let mut a = Small::new();
    a.add(&qso("K1ABC", 20261201, 1200, "20M", "CW"), Some(&t));
    let mut q = qso("DL1ABC", 20261201, 1200, "20M", "CW");
    q.qsl = QSL_CARD;
    a.add(&q, Some(&t));
    let names = |confirmed: bool| -> Vec<String> {
        let mut v = vec![];
        let mut n = 0;
        while let Some(i) = a.dxcc_needed(&t, Slot::Mixed, confirmed, n) {
            v.push(String::from_utf8_lossy(t.name(i)).into_owned());
            n += 1;
        }
        v
    };
    // 7 real entities in the table (0 is not one); 2 worked, 1 confirmed.
    assert_eq!(
        names(false),
        ["Alaska", "Hawaii", "Canada", "England", "Testland"]
    );
    assert_eq!(names(true).len(), 6);
    assert!(names(true).contains(&"United States".to_string()));
}

#[test]
fn was_needs_a_us_entity_and_a_state() {
    let t = table();
    let mut a = Small::new();
    let with_state = |call: &str, st: &str, conf: u8| {
        let mut q = qso(call, 20261201, 1200, "20M", "SSB");
        q.state.set_upper(st.as_bytes());
        q.qsl = conf;
        q
    };
    assert_ne!(
        a.add(&with_state("K1ABC", "MA", QSL_LOTW), Some(&t)) & NEW_STATE,
        0
    );
    assert_eq!(
        a.add(&with_state("W1DEF", "MA", 0), Some(&t)) & NEW_STATE,
        0
    );
    a.add(&with_state("KL7AB", "AK", 0), Some(&t));
    a.add(&with_state("KH6XY", "hi", QSL_CARD), Some(&t));
    // Canada's ON is a province, not a state; a bad code does not count. The
    // District of Columbia counts for WAS as Maryland (ARRL WAS rules: "The
    // District of Columbia may be counted as Maryland.").
    a.add(&with_state("VE3ABC", "ON", QSL_CARD), Some(&t));
    a.add(&with_state("K3ABC", "DC", QSL_CARD), Some(&t)); // credits MD
    a.add(&with_state("K3ABD", "XX", QSL_CARD), Some(&t));
    // Without a table or a DXCC field, the entity is unknown: not counted.
    a.add(&with_state("K4ABC", "GA", QSL_CARD), None);
    assert_eq!(a.count(Award::Was, Slot::Mixed, false), 4); // MA, AK, HI, MD
    assert_eq!(a.count(Award::Was, Slot::Mixed, true), 3); // MA, HI, MD
    assert_eq!(a.count(Award::Was, Slot::Mode(ModeGroup::Phone), false), 4);
    let need: Vec<_> = a.was_needed(Slot::Mixed, false).collect();
    assert_eq!(need.len(), 46);
    assert!(!need.contains(&"MA") && !need.contains(&"MD") && need.contains(&"GA"));
    // With the DXCC field instead of a table it counts.
    let mut q = with_state("K4ABC", "GA", QSL_CARD);
    q.dxcc = 291;
    a.add(&q, None);
    assert_eq!(a.count(Award::Was, Slot::Mixed, false), 5);
}

#[test]
fn waz_from_the_field_or_the_table() {
    let t = table();
    let mut a = Small::new();
    a.add(&qso("K1ABC", 20261201, 1200, "20M", "CW"), Some(&t)); // 5
    a.add(&qso("W6ABC", 20261201, 1200, "20M", "CW"), Some(&t)); // 3 (override)
    let mut q = qso("DL1ABC", 20261201, 1200, "20M", "CW");
    q.cqz = 15; // the field wins over the table's 14
    q.qsl = QSL_LOTW;
    a.add(&q, Some(&t));
    let mut q = qso("ZZ9ZZ", 20261201, 1200, "20M", "CW"); // not in the table
    q.cqz = 41; // out of range: ignored when read from ADIF, ignored here too
    a.add(&q, Some(&t));
    assert_eq!(a.count(Award::Waz, Slot::Mixed, false), 3);
    assert_eq!(a.count(Award::Waz, Slot::Mixed, true), 1);
    let need: Vec<u8> = a.waz_needed(Slot::Mixed, false).collect();
    assert_eq!(need.len(), 37);
    assert!(!need.contains(&3) && !need.contains(&5) && !need.contains(&15));
}

#[test]
fn vucc_counts_four_character_grids_on_6m_and_up() {
    let mut a = Small::new();
    let g = |call: &str, band: &str, grid: &str, conf: u8| {
        let mut q = qso(call, 20261201, 1200, band, "FT8");
        q.base.grid.set_upper(grid.as_bytes());
        q.qsl = conf;
        q
    };
    assert_ne!(a.add(&g("K1ABC", "6M", "FN42ab", 0), None) & NEW_GRID, 0);
    // Same grid, 6-character form differs: same 4-character grid.
    assert_eq!(
        a.add(&g("K1DEF", "6M", "FN42xx", QSL_LOTW), None) & NEW_GRID,
        0
    );
    a.add(&g("K1GHI", "2M", "FN42", 0), None);
    a.add(&g("K2ABC", "6M", "FN31", 0), None);
    // HF does not count; a 2-character grid does not count.
    a.add(&g("K3ABC", "20M", "FM19", QSL_CARD), None);
    a.add(&g("K4ABC", "6M", "EM", QSL_CARD), None);
    // A station on a corner: every grid of VUCC_GRIDS.
    let mut q = g("K5ABC", "6M", "EN98", QSL_CARD);
    q.vucc.set_upper(b"EN98,EN99,FN08,FN09");
    a.add(&q, None);
    // Satellite: its own slot.
    let mut q = g("K6ABC", "2M", "DM79", 0);
    q.prop.set(b"SAT");
    a.add(&q, None);
    assert_eq!(a.count(Award::Vucc, Slot::Band(b("6M")), false), 6);
    assert_eq!(a.count(Award::Vucc, Slot::Band(b("6M")), true), 5);
    assert_eq!(a.count(Award::Vucc, Slot::Band(b("2M")), false), 1);
    assert_eq!(a.count(Award::Vucc, Slot::Band(band::SAT), false), 1);
    assert_eq!(a.count(Award::Vucc, Slot::Band(b("20M")), false), 0);
    assert_eq!(a.count(Award::Vucc, Slot::Mixed, false), 0);
    let mut grids: Vec<[u8; 4]> = a.vucc_grids(b("6M"), true).collect();
    grids.sort();
    assert_eq!(grids, [*b"EN98", *b"EN99", *b"FN08", *b"FN09", *b"FN42"]);
    assert_eq!(band::vucc_goal(b("6M")), 100);
    assert_eq!(band::vucc_goal(b("70CM")), 50);
    assert_eq!(band::vucc_goal(b("23CM")), 25);
    assert_eq!(band::vucc_goal(band::SAT), 100);
    assert_eq!(band::vucc_goal(b("20M")), 0);
}

#[test]
fn grid_numbers_round_trip() {
    for i in [0u16, 1, 99, 100, 1799, 1800, 32399] {
        let t = grid_text(i);
        assert_eq!(grid_index(&t), Some(i));
    }
    assert_eq!(grid_index(b"AA00"), Some(0));
    assert_eq!(grid_index(b"RR99"), Some(32399));
    assert_eq!(grid_index(b"SA00"), None);
    assert_eq!(grid_index(b"FNA2"), None);
    assert_eq!(grid_index(b"FN4"), None);
}

#[test]
fn relayed_contacts_and_bad_calls_count_for_nothing() {
    let t = table();
    let mut a = Small::new();
    for prop in ["RPT", "INTERNET", "ECH", "IRL"] {
        let mut q = qso("K1ABC", 20261201, 1200, "2M", "FM");
        q.prop.set(prop.as_bytes());
        q.base.grid.set(b"FN42");
        q.pota.set(b"K-0001");
        assert_eq!(a.add(&q, Some(&t)), NOT_COUNTED, "{prop}");
    }
    assert_eq!(
        a.add(&qso("NOTACALL", 20261201, 1200, "2M", "FM"), Some(&t)),
        NOT_COUNTED
    );
    assert_eq!(a.totals(), (0, 5));
    assert_eq!(a.count(Award::Dxcc, Slot::Mixed, false), 0);
    assert_eq!(a.count(Award::PotaHunter, Slot::Mixed, false), 0);
    // A maritime-mobile station is in no entity, whatever its home call.
    a.add(&qso("K1ABC/MM", 20261201, 1200, "20M", "CW"), Some(&t));
    assert_eq!(a.count(Award::Dxcc, Slot::Mixed, false), 0);
    assert_eq!(a.totals(), (1, 5));
}

#[test]
fn iota_groups() {
    let mut a = Small::new();
    let i = |call: &str, g: &str, conf: u8| {
        let mut q = qso(call, 20261201, 1200, "20M", "SSB");
        q.iota.set_upper(g.as_bytes());
        q.qsl = conf;
        q
    };
    a.add(&i("K1ABC", "NA-046", QSL_CARD), None);
    a.add(&i("K1DEF", "na-046", 0), None);
    a.add(&i("G4ABC", "EU-005", 0), None);
    a.add(&i("G4DEF", "EU-000", 0), None); // 0 is not a group
    a.add(&i("G4GHI", "XX-001", 0), None);
    a.add(&i("G4JKL", "EU-1000", 0), None);
    assert_eq!(a.count(Award::Iota, Slot::Mixed, false), 2);
    assert_eq!(a.count(Award::Iota, Slot::Mixed, true), 1);
    assert_eq!(a.count(Award::Iota, Slot::Band(b("20M")), false), 0);
    assert_eq!(iota_index(b"AN-999"), Some(6999));
}

#[test]
fn pota_hunter_and_activator() {
    let mut a = Small::new();
    // Hunter: each park of a list, location dropped.
    let mut q = qso("K1ABC", 20261201, 1200, "20M", "SSB");
    q.pota.set(b"K-0817,K-4566@US-WY");
    assert_eq!(a.add(&q, None) & NEW_PARK, NEW_PARK);
    let mut q = qso("K1DEF", 20261201, 1300, "40M", "CW");
    q.pota.set(b"k-4566");
    assert_eq!(a.add(&q, None) & NEW_PARK, 0);
    assert_eq!(a.count(Award::PotaHunter, Slot::Mixed, false), 2);

    // Activator at K-1234 on one UTC day: 9 different contacts, one dupe,
    // then the 10th makes it valid.
    let date = 20261205;
    for i in 0..9 {
        let mut q = qso(&format!("K{i}ABC"), date, 1000 + i, "20M", "SSB");
        q.my_pota.set(b"K-1234");
        assert_eq!(a.add(&q, None) & NEW_ACTIVATION, 0);
    }
    let mut dupe = qso("K0ABC", date, 1100, "20M", "USB"); // USB = SSB: same kind
    dupe.my_pota.set(b"K-1234");
    a.add(&dupe, None);
    assert_eq!(a.activation_progress(false, b"K-1234", date), 9);
    assert_eq!(a.count(Award::PotaActivator, Slot::Mixed, false), 0);
    // Same station on another band counts.
    let mut q = qso("K0ABC", date, 1200, "40M", "SSB");
    q.my_pota.set(b"K-1234");
    assert_eq!(a.add(&q, None) & NEW_ACTIVATION, NEW_ACTIVATION);
    assert_eq!(a.count(Award::PotaActivator, Slot::Mixed, false), 1);
    // More contacts change nothing; the next UTC day starts again.
    let mut q = qso("K9XYZ", date, 1300, "40M", "SSB");
    q.my_pota.set(b"K-1234");
    assert_eq!(a.add(&q, None) & NEW_ACTIVATION, 0);
    let mut q = qso("K9XYZ", date + 1, 10, "40M", "SSB");
    q.my_pota.set(b"K-1234");
    a.add(&q, None);
    assert_eq!(a.activation_progress(false, b"K-1234", date + 1), 1);
    // A two-fer: one contact counts for both parks.
    for i in 0..10 {
        let mut q = qso(&format!("W{i}TWO"), date + 2, 1000 + i, "20M", "FT8");
        q.my_pota.set(b"K-0001,K-0002");
        a.add(&q, None);
    }
    assert_eq!(a.count(Award::PotaActivator, Slot::Mixed, false), 3);
    assert_eq!(
        a.count(Award::PotaActivator, Slot::Mixed, true),
        3,
        "parks: K-1234, K-0001, K-0002"
    );
    let acts: Vec<_> = a.activations(false).map(|(r, d)| (r.to_vec(), d)).collect();
    assert_eq!(acts[0], (b"K-1234".to_vec(), date));
    assert_eq!(acts.len(), 3);
}

#[test]
fn sota_chaser_and_activator() {
    let mut a = Small::new();
    let mut q = qso("K1ABC", 20261201, 1200, "2M", "FM");
    q.sota.set(b"W1/HA-001");
    a.add(&q, None);
    let mut q = qso("K1ABD", 20261201, 1300, "2M", "FM");
    q.sota.set(b"w1/ha-001");
    a.add(&q, None);
    assert_eq!(a.count(Award::SotaChaser, Slot::Mixed, false), 1);
    // Four different stations; a portable form of the same call is the same station.
    let date = 20261210;
    for (i, c) in ["K1AAA", "K1AAA/P", "K1BBB", "K1CCC", "K1DDD"]
        .iter()
        .enumerate()
    {
        let mut q = qso(c, date, 1000 + i as u32, "2M", "FM");
        q.my_sota.set(b"W1/HA-002");
        let f = a.add(&q, None);
        assert_eq!(f & NEW_ACTIVATION != 0, i == 4, "{c}");
    }
    assert_eq!(a.count(Award::SotaActivator, Slot::Mixed, false), 1);
    assert_eq!(a.activations(true).count(), 1);
}

#[test]
fn new_one_checks_without_counting() {
    let t = table();
    let mut a = Small::new();
    let mut q = qso("K1ABC", 20261201, 1200, "6M", "FT8");
    q.base.grid.set(b"FN42");
    q.state.set(b"MA");
    q.pota.set(b"K-0001");
    a.add(&q, Some(&t));
    let before = a.totals();
    let c = Candidate {
        call: b"K2XYZ",
        band: Some(b("6M")),
        mode: Some(ModeGroup::Data),
        grid: b"FN42",
        ..Candidate::default()
    };
    assert_eq!(a.new_one(&c, Some(&t)), 0, "nothing new");
    let c = Candidate {
        call: b"VE3XYZ",
        dxcc: 0,
        band: Some(b("6M")),
        mode: Some(ModeGroup::Cw),
        grid: b"FN03",
        state: b"NH",
        park: b"K-0001,K-0002",
        summit: b"W1/HA-001",
        iota: b"NA-001",
    };
    let f = a.new_one(&c, Some(&t));
    for bit in [
        NEW_DXCC,
        NEW_DXCC_BAND,
        NEW_DXCC_MODE,
        NEW_GRID,
        NEW_STATE,
        NEW_PARK,
        NEW_SUMMIT,
        NEW_IOTA,
    ] {
        assert_ne!(f & bit, 0, "bit {bit}");
    }
    assert_eq!(f & NEW_ZONE, 0, "zone 5 already worked");
    // Same entity on a new band only.
    let c = Candidate {
        call: b"K2XYZ",
        band: Some(b("2M")),
        mode: Some(ModeGroup::Data),
        grid: b"FN42",
        ..Candidate::default()
    };
    assert_eq!(a.new_one(&c, Some(&t)), NEW_DXCC_BAND | NEW_GRID);
    assert_eq!(a.totals(), before, "new_one counts nothing");
}

#[test]
fn full_lists_report_overflow_instead_of_failing() {
    let mut a = Awards::<2, 2, 2, 1>::new();
    for (i, g) in ["FN42", "FN43", "FN44"].iter().enumerate() {
        let mut q = qso(&format!("K{i}ABC"), 20261201, 1200, "6M", "FT8");
        q.base.grid.set(g.as_bytes());
        q.pota.set(format!("K-000{i}").as_bytes());
        a.add(&q, None);
    }
    assert_eq!(a.count(Award::Vucc, Slot::Band(b("6M")), false), 2);
    assert_eq!(a.count(Award::PotaHunter, Slot::Mixed, false), 2);
    assert_eq!(a.overflow(), 2);
}

#[test]
fn a_zeroed_tracker_is_an_empty_one() {
    // The C side builds the tracker by zeroing caller memory: that must be
    // a valid, empty tracker with the default settings.
    let mut m = Box::new(core::mem::MaybeUninit::<RadioAwards>::uninit());
    let a = unsafe {
        core::ptr::write_bytes(m.as_mut_ptr(), 0, 1);
        m.assume_init_mut()
    };
    for aw in 0..9 {
        let aw = Award::from_u32(aw).unwrap();
        assert_eq!(a.count(aw, Slot::Mixed, false), 0);
        assert_eq!(a.accept(aw), QSL_CARD | QSL_LOTW);
    }
    assert_eq!(a.totals(), (0, 0));
    let mut q = qso("K1ABC", 20261201, 1200, "6M", "FT8");
    q.base.grid.set(b"FN42");
    q.dxcc = 291;
    a.add(&q, None);
    assert_eq!(a.count(Award::Dxcc, Slot::Mixed, false), 1);
    assert_eq!(a.count(Award::Vucc, Slot::Band(b("6M")), false), 1);
    assert!(
        core::mem::size_of::<RadioAwards>() < 40_000,
        "{}",
        core::mem::size_of::<RadioAwards>()
    );
}

#[test]
fn from_a_plain_log_record() {
    let mut q = awards::Qso::new();
    q.call.set(b"K1ABC");
    q.their_park.set(b"K-0001");
    q.my_park.set(b"K-1234");
    let a = AwardQso::from_qso(&q);
    assert_eq!(a.pota.as_bytes(), b"K-0001");
    assert_eq!(a.my_pota.as_bytes(), b"K-1234");
}
