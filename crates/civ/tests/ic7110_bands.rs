#![allow(clippy::unwrap_used, clippy::expect_used, clippy::indexing_slicing)]
//! The IC-7110's band and power tables: their edges to the Hz, and against
//! the firmware's own tables (read as text, not changed).

use civ::ic7110::bands::{check, coverage, legal, receives, No, Power, Region, UkClass, Yes};

const UK: [Region; 4] = [
    Region::Uk(UkClass::Unknown),
    Region::Uk(UkClass::Foundation),
    Region::Uk(UkClass::Intermediate),
    Region::Uk(UkClass::Full),
];
const WITH_RADIO: [Region; 6] = [Region::Us, UK[0], UK[1], UK[2], UK[3], Region::Eu];

fn one(r: Region, hz: u32) -> Result<Yes, No> {
    check(r, hz, hz)
}

fn merge(mut v: Vec<(u32, u32)>) -> Vec<(u32, u32)> {
    v.sort_unstable();
    let mut out: Vec<(u32, u32)> = vec![];
    for (lo, hi) in v {
        match out.last_mut() {
            Some(l) if lo <= l.1 + 1 => l.1 = l.1.max(hi),
            _ => out.push((lo, hi)),
        }
    }
    out
}
fn law(r: Region) -> Vec<(u32, u32)> {
    merge(legal(r).iter().map(|s| (s.lo, s.hi)).collect())
}
fn both(a: &[(u32, u32)], b: &[(u32, u32)]) -> Vec<(u32, u32)> {
    let mut v = vec![];
    for x in a {
        for y in b {
            let (lo, hi) = (x.0.max(y.0), x.1.min(y.1));
            if lo <= hi {
                v.push((lo, hi));
            }
        }
    }
    merge(v)
}

/// `{ 1800000, 2000000, "160 m" }` rows of a C table; of an `#if/#else` the
/// narrower half (after the `#else`).
fn c_rows(text: &str) -> Vec<(u32, u32)> {
    let mut out = vec![];
    let mut skip = false;
    for l in text.lines() {
        let l = l.trim();
        if l.starts_with("#if") {
            skip = true;
        } else if l.starts_with("#else") || l.starts_with("#endif") {
            skip = false;
        } else if !skip && l.starts_with('{') {
            let mut n = l
                .trim_start_matches('{')
                .split(',')
                .map(|x| x.trim().parse::<u32>());
            if let (Some(Ok(a)), Some(Ok(b))) = (n.next(), n.next()) {
                out.push((a, b));
            }
        }
    }
    assert!(out.len() >= 10, "table not found");
    merge(out)
}
fn firmware(path: &str) -> String {
    let p = format!("{}/../../firmware/src/{path}", env!("CARGO_MANIFEST_DIR"));
    std::fs::read_to_string(&p).unwrap_or_else(|e| panic!("{p}: {e}"))
}
fn guard_table(name: &str) -> Vec<(u32, u32)> {
    let t = firmware("drivers/tx_guard.c");
    let from = t.find(&format!("{name}[] = {{")).expect(name);
    let rest = &t[from..];
    c_rows(&rest[..rest.find("};").unwrap()])
}

#[test]
fn the_law_is_the_firmwares_law() {
    assert_eq!(
        law(Region::Us),
        c_rows(&firmware("board/ic705/board_tx_bands_us.h"))
    );
    assert_eq!(
        law(Region::Japan),
        c_rows(&firmware("board/ic705/board_tx_bands_jp.h"))
    );
    for r in UK {
        assert_eq!(law(r), guard_table("tx_guard_bands_uk"));
    }
    // the firmware's EU plan is also held to the IC-705's own band plans,
    // so it is narrower: never wider
    let eu = guard_table("tx_guard_bands_eu");
    assert_eq!(both(&eu, &law(Region::Eu)), eu);
}

/// Every edge of law and radio, and 1 Hz to each side, against a second way
/// of working it out.
#[test]
fn every_edge_to_the_hz() {
    let mut n = 0;
    for r in WITH_RADIO {
        let ok = both(&law(r), coverage(r).unwrap());
        let mut edges: Vec<u32> = ok.iter().flat_map(|x| [x.0, x.1]).collect();
        edges.extend(legal(r).iter().flat_map(|s| [s.lo, s.hi]));
        edges.extend(coverage(r).unwrap().iter().flat_map(|x| [x.0, x.1]));
        for e in edges {
            for hz in [e - 1, e, e + 1] {
                let inside = ok.iter().any(|x| (x.0..=x.1).contains(&hz));
                assert_eq!(one(r, hz).is_ok(), inside, "{r:?} {hz}");
                n += 1;
            }
        }
        for (lo, hi) in ok {
            assert!(check(r, lo, hi).is_ok(), "the whole of {lo}..{hi}");
            assert!(check(r, lo - 1, hi).is_err() && check(r, lo, hi + 1).is_err());
        }
    }
    assert!(n > 500, "{n}");
}

#[test]
fn the_whole_emission_counts() {
    // USB 3 kHz wide: fine at 14.347, over the edge at 14.348
    assert!(check(Region::Us, 14_347_000, 14_350_000).is_ok());
    assert_eq!(check(Region::Us, 14_348_000, 14_351_000), Err(No::Law));
    // both ends legal, the middle not
    assert_eq!(check(Region::Us, 7_290_000, 10_110_000), Err(No::Law));
    assert_eq!(check(UK[3], 430_999_000, 432_001_000), Err(No::Law));
    assert_eq!(
        check(Region::Us, 14_100_000, 14_000_000),
        Err(No::Backwards)
    );
    // legal, but this radio stops 1 Hz short
    assert_eq!(one(Region::Us, 4_000_000), Err(No::Radio));
    // the radio could, the rules here say no
    for r in WITH_RADIO {
        assert_eq!(one(r, 5_357_000), Err(No::Law), "60 m, {r:?}");
        assert_eq!(one(r, 27_185_000), Err(No::Law));
        assert_eq!(one(r, 0), Err(No::Law));
        assert_eq!(one(r, u32::MAX), Err(No::Law));
    }
    assert_eq!(one(Region::Us, 70_200_000), Err(No::Law));
}

#[test]
fn japan_waits_for_a_published_coverage() {
    for s in legal(Region::Japan) {
        assert_eq!(check(Region::Japan, s.lo, s.hi), Err(No::CoverageUnknown));
    }
    assert_eq!(one(Region::Japan, 7_250_000), Err(No::Law));
}

#[test]
fn power_is_never_more_than_law_or_radio() {
    for r in WITH_RADIO {
        for s in legal(r) {
            let Ok(y) = one(r, s.lo) else { continue };
            assert_eq!(
                y.radio_w,
                if s.lo < 70_000_000 { 100 } else { 50 },
                "{}",
                s.lo
            );
            match (s.legal, y.cap_w()) {
                (Power::Pep(w), Some(c)) => assert!(c > 0 && c <= w && c <= y.radio_w),
                (Power::Erp(_) | Power::National, None) => {}
                other => panic!("{r:?} {}: {other:?}", s.lo),
            }
        }
    }
}

#[test]
fn the_places_where_a_hundred_watts_is_too_much() {
    let cap = |r, hz| one(r, hz).unwrap().cap_w();
    let full = Region::Uk(UkClass::Full);
    let mid = Region::Uk(UkClass::Intermediate);
    let low = Region::Uk(UkClass::Foundation);
    assert_eq!(cap(full, 1_849_999), Some(100));
    assert_eq!(cap(full, 1_850_000), Some(32));
    assert_eq!(cap(mid, 1_900_000), Some(32));
    // an emission over the step gets the lower side's limit
    let y = check(full, 1_848_500, 1_851_500).unwrap();
    assert_eq!(y.cap_w(), Some(32));
    for hz in [
        1_830_000,
        1_900_000,
        14_100_000,
        50_100_000,
        70_200_000,
        145_000_000,
    ] {
        assert_eq!(cap(low, hz), Some(25), "{hz}");
        assert_eq!(cap(Region::Uk(UkClass::Unknown), hz), Some(25), "{hz}");
    }
    // ERP: no number without knowing the antenna
    assert_eq!(cap(full, 430_500_000), None);
    // 50 W and 50 W
    assert_eq!(cap(Region::Us, 446_000_000), Some(50));
    // Europe: the country says
    assert_eq!(cap(Region::Eu, 14_100_000), None);
}

#[test]
fn a_higher_class_is_never_held_lower() {
    let w = |r: Region| legal(r).iter().map(|s| s.legal).collect::<Vec<_>>();
    let n = |p: &Power| match p {
        Power::Pep(w) | Power::Erp(w) => *w,
        Power::National => panic!("the UK's are numbers"),
    };
    assert_eq!(w(UK[0]), w(UK[1]), "unknown is the lowest");
    for (a, b) in w(UK[1])
        .iter()
        .zip(&w(UK[2]))
        .chain(w(UK[2]).iter().zip(&w(UK[3])))
    {
        assert!(n(a) <= n(b), "{a:?} {b:?}");
    }
}

#[test]
fn where_it_receives() {
    for hz in [30_000u64, 199_999_999, 400_000_000, 470_000_000] {
        assert!(receives(hz));
    }
    for hz in [29_999u64, 200_000_000, 399_999_999, 470_000_001, u64::MAX] {
        assert!(!receives(hz));
    }
    for r in WITH_RADIO {
        for (lo, hi) in coverage(r).unwrap() {
            assert!(receives(u64::from(*lo)) && receives(u64::from(*hi)));
        }
    }
}
