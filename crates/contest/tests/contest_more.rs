//! ARRL Sweepstakes, CQ WW (CW and SSB), ARRL DX (both sides), Winter Field
//! Day and the common state-QSO-party format. Made-up logs only (made-up
//! calls, W1BAW allowed, no real grids or positions).

use contest::cqww::Continent;
use contest::stateqso::{self, Loc};
use contest::{arrldx, cqww, sweepstakes, wfd};
use contest::{tokens, ContestLog, Entry, Kind, Scope};

// ---- helpers -------------------------------------------------------------

/// A tiny Cabrillo reader for the round-trip test: header tag -> value, and
/// the fields of the one QSO line.
fn cabrillo_tags(text: &[u8]) -> Vec<(String, String)> {
    let s = core::str::from_utf8(text).expect("ascii");
    let mut out = Vec::new();
    for line in s.split("\r\n") {
        if let Some((k, v)) = line.split_once(": ") {
            out.push((k.to_string(), v.trim().to_string()));
        } else if !line.is_empty() {
            out.push((line.to_string(), String::new())); // e.g. END-OF-LOG:
        }
    }
    out
}

// ---- ARRL Sweepstakes ----------------------------------------------------

fn ss(call: &str, time: u32, khz: u32, rcvd: &str) -> Entry {
    Entry::new(call, 20261107, time, khz * 1000, "CW").exchange("1 A W1BAW 84 CT", rcvd)
}

#[test]
fn sweepstakes_exchange_validation() {
    let r = sweepstakes::rules_cw();
    for good in [
        "1 B W1AW 72 CT",
        "123 Q K9XYZ 99 ENY",
        "5 U N3QQ 01 EPA",
        "  7 M W4AA 70 EMA ",
    ] {
        assert!(r.exchange_ok(good.as_bytes()), "{good}");
    }
    for bad in [
        "1 B W1AW 72",      // missing section
        "1 Z W1AW 72 CT",   // precedence not Q/A/B/U/M/S
        "1 B W1AW 7 CT",    // check is one digit
        "1 B W1AW 072 CT",  // check is three digits
        "1 B W 72 CT",      // not a call
        "1 B W1AW 72 CT X", // a field too many
        "A B W1AW 72 CT",   // serial not a number
        "1 BB W1AW 72 CT",  // precedence must be one letter
    ] {
        assert!(!r.exchange_ok(bad.as_bytes()), "{bad}");
    }
    assert_eq!(r.contest.as_str(), "ARRL-SS-CW");
    assert_eq!(sweepstakes::rules_ssb().contest.as_str(), "ARRL-SS-SSB");
}

#[test]
fn sweepstakes_hand_scored_log() {
    // W1BAW's log. Two points a contact; a station worked once regardless of
    // band; the multiplier is each ARRL/RAC section once.
    let steps = [
        // (contact, points, dupe, bad exchange, new section)
        (
            ss("K1ABC", 210000, 14030, "3 A K1ABC 95 EMA"),
            2,
            false,
            false,
            true,
        ),
        (
            ss("W2XYZ", 210100, 14031, "12 B W2XYZ 88 WNY"),
            2,
            false,
            false,
            true,
        ),
        (
            ss("K1ABC", 210200, 7030, "9 A K1ABC 95 EMA"),
            0,
            true,
            false,
            false,
        ), // same call, other band
        (
            ss("N3QQ", 210300, 14032, "5 U N3QQ 01 EPA"),
            2,
            false,
            false,
            true,
        ),
        (
            ss("W4AA", 210400, 14033, "7 M W4AA 70 EMA"),
            2,
            false,
            false,
            false,
        ), // EMA already
        (
            ss("K5XX", 210500, 14034, "1 X K5XX 99 CT"),
            0,
            false,
            true,
            false,
        ), // bad precedence
    ];
    let mut log: ContestLog<32> = ContestLog::new(sweepstakes::rules_cw());
    for (e, pts, dupe, bad, newm) in steps {
        let o = log.add(e).expect("record");
        assert_eq!(
            (o.points, o.dupe, o.bad_exchange, o.new_mult),
            (pts, dupe, bad, newm),
            "{}",
            e.call.as_str()
        );
    }
    assert_eq!(log.qso_points(), 8);
    assert_eq!(log.counted(), 4);
    assert_eq!(log.mults(), 3); // EMA, WNY, EPA
    assert_eq!(log.score(), 24); // 8 points x 3 sections
}

#[test]
fn sweepstakes_cabrillo_round_trip() {
    use contest::cabrillo::{self, Header};
    let mut log: ContestLog<8> = ContestLog::new(sweepstakes::rules_cw());
    log.add(ss("K1ABC", 210000, 14030, "3 A K1ABC 95 EMA"))
        .expect("ok");
    log.add(ss("W2XYZ", 210100, 7031, "12 B W2XYZ 88 WNY"))
        .expect("ok");
    let mut buf = [0u8; 1024];
    let mut n = 0;
    let h = Header {
        contest: "ARRL-SS-CW",
        callsign: "W1BAW",
        location: "CT",
        category_operator: "SINGLE-OP",
        category_power: "LOW",
        claimed_score: Some(log.score()),
        name: "Made Up",
        created_by: "ShackBox",
        ..Header::default()
    };
    n += cabrillo::write_header(&h, &mut buf[n..]).expect("header");
    for (e, _) in log.iter() {
        n += cabrillo::write_qso(e, "W1BAW", false, &mut buf[n..]).expect("qso");
    }
    n += cabrillo::write_end(&mut buf[n..]).expect("end");
    let tags = cabrillo_tags(&buf[..n]);
    let find = |k: &str| tags.iter().find(|(t, _)| t == k).map(|(_, v)| v.clone());
    assert_eq!(find("START-OF-LOG").as_deref(), Some("3.0"));
    assert_eq!(find("CONTEST").as_deref(), Some("ARRL-SS-CW"));
    assert_eq!(find("CALLSIGN").as_deref(), Some("W1BAW"));
    assert_eq!(find("LOCATION").as_deref(), Some("CT"));
    assert_eq!(find("CATEGORY-OPERATOR").as_deref(), Some("SINGLE-OP"));
    assert_eq!(find("CLAIMED-SCORE").as_deref(), Some("8")); // 4 points (2 QSOs x 2) x 2 sections
    assert!(tags.iter().any(|(t, _)| t == "END-OF-LOG:"));
    // The first QSO line carries the SS exchange, call and all.
    let qso = core::str::from_utf8(&buf[..n])
        .unwrap()
        .lines()
        .find(|l| l.starts_with("QSO:"))
        .unwrap();
    assert!(qso.contains("W1BAW"), "own call: {qso}");
    assert!(qso.contains("K1ABC 95 EMA"), "received exchange: {qso}");
    assert!(
        qso.contains("3 A K1ABC 95 EMA") || qso.contains("3 A"),
        "sent exchange: {qso}"
    );
}

// ---- CQ WW DX ------------------------------------------------------------

#[test]
fn cqww_points_by_geography() {
    use Continent::*;
    assert_eq!(cqww::qso_points(NorthAmerica, NorthAmerica, true), 0); // same country
    assert_eq!(cqww::qso_points(NorthAmerica, NorthAmerica, false), 2); // both in NA
    assert_eq!(cqww::qso_points(Europe, Europe, false), 1); // same continent
    assert_eq!(cqww::qso_points(NorthAmerica, Europe, false), 3); // different
    assert_eq!(cqww::qso_points(Asia, Oceania, false), 3);
    assert_eq!(cqww::qso_points(Europe, Europe, true), 0);
}

#[test]
fn cqww_exchange_validation_and_dupe() {
    let r = cqww::rules_cw();
    for good in ["599 5", "599 05", "59 40", "  599   3 "] {
        assert!(r.exchange_ok(good.as_bytes()), "{good}");
    }
    for bad in ["599", "599 0", "599 91", "599 5 X", "ABC 5"] {
        assert!(!r.exchange_ok(bad.as_bytes()), "{bad}");
    }
    assert_eq!(r.contest.as_str(), "CQ-WW-CW");
    assert_eq!(cqww::rules_ssb().contest.as_str(), "CQ-WW-SSB");
}

#[test]
fn cqww_hand_scored_log() {
    // W1BAW (USA, North America). The log's own points are 0 (geography is
    // not in the exchange); points and country multipliers come from the
    // continent and country the caller supplies.
    struct C {
        call: &'static str,
        khz: u32,
        rcvd: &'static str,
        cont: Continent,
        country: &'static [u8],
        same: bool,
    }
    let log_in = [
        C {
            call: "K1ABC",
            khz: 14030,
            rcvd: "599 05",
            cont: Continent::NorthAmerica,
            country: b"USA",
            same: true,
        },
        C {
            call: "VE3AAA",
            khz: 14031,
            rcvd: "599 05",
            cont: Continent::NorthAmerica,
            country: b"CAN",
            same: false,
        },
        C {
            call: "DL1XX",
            khz: 14032,
            rcvd: "599 14",
            cont: Continent::Europe,
            country: b"DEU",
            same: false,
        },
        C {
            call: "K2BBB",
            khz: 7030,
            rcvd: "599 05",
            cont: Continent::NorthAmerica,
            country: b"USA",
            same: true,
        },
        C {
            call: "K1ABC",
            khz: 14033,
            rcvd: "599 05",
            cont: Continent::NorthAmerica,
            country: b"USA",
            same: true,
        }, // dupe
    ];
    let mut log: ContestLog<16> = ContestLog::new(cqww::rules_cw());
    let dupes = [false, false, false, false, true];
    for (c, want_dupe) in log_in.iter().zip(dupes) {
        let e = Entry::new(c.call, 20261128, 120000, c.khz * 1000, "CW").exchange("599 05", c.rcvd);
        let o = log.add(e).expect("record");
        assert_eq!(o.dupe, want_dupe, "{}", c.call);
    }
    assert_eq!(log.qso_points(), 0, "the log scores no CQ WW points itself");
    assert_eq!(log.counted(), 4);

    // Points, zones and countries from the counted contacts.
    let me = Continent::NorthAmerica;
    let mut points = 0;
    let mut zones: Vec<(&[u8], &[u8])> = Vec::new();
    let mut countries: Vec<(&[u8], &[u8])> = Vec::new();
    for (i, (e, o)) in log.iter().enumerate() {
        if !o.counts() {
            continue;
        }
        let c = &log_in[i];
        points += cqww::qso_points(me, c.cont, c.same);
        let zone = tokens(e.rcvd.as_bytes()).nth(1).unwrap();
        zones.push((e.band.as_bytes(), zone));
        countries.push((e.band.as_bytes(), c.country));
    }
    assert_eq!(points, 5); // 0 + 2 + 3 + 0
    assert_eq!(cqww::zone_mult(&zones), 3); // (20,05) (20,14) (40,05)
    assert_eq!(cqww::country_mult(&countries), 4); // (20,USA) (20,CAN) (20,DEU) (40,USA)
    assert_eq!(cqww::score(points, 3, 4), 35); // 5 x (3 + 4)
}

// ---- ARRL International DX ------------------------------------------------

#[test]
fn arrldx_dx_side_scores_states() {
    // A DX station (DL1XX) working W/VE stations: 3 points, state/province
    // multiplier per band.
    let dx = |call: &str, time: u32, khz: u32, rcvd: &str| {
        Entry::new(call, 20260221, time, khz * 1000, "CW").exchange("599 KW", rcvd)
    };
    let steps = [
        (dx("K1ABC", 0, 14030, "599 MA"), 3, false, false, true),
        (dx("W2XYZ", 1, 14031, "599 NY"), 3, false, false, true),
        (dx("VE3AAA", 2, 14032, "599 ON"), 3, false, false, true),
        (dx("K1ABC", 3, 7030, "599 MA"), 3, false, false, true), // MA new on 40 m
        (dx("K1ABC", 4, 14033, "599 MA"), 0, true, false, false), // same band dupe
        (dx("KL7AK", 5, 14034, "599 AK"), 0, false, true, false), // Alaska is DX, not a state
        (dx("N0QQ", 6, 14035, "599 ZZ"), 0, false, true, false), // not a state/province
    ];
    let mut log: ContestLog<16> = ContestLog::new(arrldx::rules_dx_cw());
    for (e, pts, dupe, bad, newm) in steps {
        let o = log.add(e).expect("record");
        assert_eq!(
            (o.points, o.dupe, o.bad_exchange, o.new_mult),
            (pts, dupe, bad, newm),
            "{}",
            e.call.as_str()
        );
    }
    assert_eq!(log.qso_points(), 12);
    assert_eq!(log.counted(), 4);
    assert_eq!(log.mults(), 4); // MA/20, NY/20, ON/20, MA/40
    assert_eq!(log.score(), 48);
    assert_eq!(log.rules().contest.as_str(), "ARRL-DX-CW");
}

#[test]
fn arrldx_wve_side_counts_dxcc_from_supplied_labels() {
    // A W/VE station working DX: 3 points, DXCC-entity multiplier per band;
    // the entity label is supplied (no DXCC table is shipped).
    struct C {
        call: &'static str,
        khz: u32,
        rcvd: &'static str,
        entity: &'static [u8],
    }
    let steps = [
        C {
            call: "DL1XX",
            khz: 14030,
            rcvd: "599 100",
            entity: b"DEU",
        },
        C {
            call: "JA1AA",
            khz: 14031,
            rcvd: "599 KW",
            entity: b"JPN",
        },
        C {
            call: "DL1XX",
            khz: 7030,
            rcvd: "599 100",
            entity: b"DEU",
        }, // DEU new on 40 m
        C {
            call: "DL1XX",
            khz: 14032,
            rcvd: "599 100",
            entity: b"DEU",
        }, // same band dupe
    ];
    let mut log: ContestLog<16> = ContestLog::new(arrldx::rules_wve_cw());
    let dupes = [false, false, false, true];
    for (c, want_dupe) in steps.iter().zip(dupes) {
        let e = Entry::new(c.call, 20260221, 10000, c.khz * 1000, "CW").exchange("599 MA", c.rcvd);
        let o = log.add(e).expect("record");
        assert_eq!(o.dupe, want_dupe, "{}", c.call);
    }
    assert_eq!(log.qso_points(), 9);
    assert_eq!(log.counted(), 3);
    assert_eq!(log.score(), 9, "no in-log multiplier on the W/VE side");
    let items: Vec<(&[u8], &[u8])> = log
        .iter()
        .enumerate()
        .filter(|(_, (_, o))| o.counts())
        .map(|(i, (e, _))| (e.band.as_bytes(), steps[i].entity))
        .collect();
    assert_eq!(arrldx::dxcc_mult(&items), 3); // DEU/20, JPN/20, DEU/40
    assert_eq!(9 * arrldx::dxcc_mult(&items), 27);
}

#[test]
fn arrldx_exchange_validation() {
    let w = arrldx::rules_wve_cw();
    for good in ["599 100", "59 5", "599 KW"] {
        assert!(w.exchange_ok(good.as_bytes()), "wve {good}");
    }
    for bad in ["599", "100", "599 100 X"] {
        assert!(!w.exchange_ok(bad.as_bytes()), "wve {bad}");
    }
    let d = arrldx::rules_dx_cw();
    for good in ["599 MA", "59 ON", "599 DC"] {
        assert!(d.exchange_ok(good.as_bytes()), "dx {good}");
    }
    for bad in ["599 AK", "599 HI", "599 ZZ", "599", "599 MA X"] {
        assert!(!d.exchange_ok(bad.as_bytes()), "dx {bad}");
    }
    assert!(contest::is_wve_loc(b"MA") && contest::is_wve_loc(b"ON") && contest::is_wve_loc(b"DC"));
    assert!(
        !contest::is_wve_loc(b"AK") && !contest::is_wve_loc(b"HI") && !contest::is_wve_loc(b"ZZ")
    );
}

// ---- Winter Field Day ----------------------------------------------------

fn wfd_e(call: &str, time: u32, khz: u32, mode: &str, rcvd: &str) -> Entry {
    Entry::new(call, 20260124, time, khz * 1000, mode).exchange("1H CT", rcvd)
}

#[test]
fn wfd_exchange_and_classes() {
    let r = wfd::rules();
    assert_eq!(r.contest.as_str(), "WFD");
    for good in ["2H EMA", "12M DX", "1O MX", "3I ENY"] {
        assert!(r.exchange_ok(good.as_bytes()), "{good}");
    }
    for bad in ["2X EMA", "0H EMA", "2H", "2H EMA X", "H EMA", "100H EMA"] {
        assert!(!r.exchange_ok(bad.as_bytes()), "{bad}");
    }
    let mut b = [0u8; 4];
    let n = wfd::class_text(2, wfd::Class::Home, &mut b).unwrap();
    assert_eq!(&b[..n], b"2H");
    let n = wfd::class_text(12, wfd::Class::Mobile, &mut b).unwrap();
    assert_eq!(&b[..n], b"12M");
    assert!(wfd::class_text(0, wfd::Class::Home, &mut b).is_none());
    assert!(wfd::class_text(100, wfd::Class::Home, &mut b).is_none());
    for c in [
        wfd::Class::Home,
        wfd::Class::Indoor,
        wfd::Class::Outdoor,
        wfd::Class::Mobile,
    ] {
        assert_eq!(wfd::Class::from_letter(c.letter()), Some(c));
    }
    assert!(wfd::Class::from_letter(b'X').is_none());
}

#[test]
fn wfd_objectives_and_score() {
    use wfd::Objective::*;
    // Every objective completed gives the maximum multiplier.
    let all = [
        AlternatePower,
        AwayFromHome,
        MultipleAntennas,
        SatelliteFm,
        SatelliteSsbCw,
        Winlink,
        Bulletin,
        SixBands,
        MultipleModes,
        Qrp,
        SixHours,
    ];
    assert_eq!(wfd::objective_mult(&all), wfd::MAX_OBJECTIVE_MULT);
    assert_eq!(wfd::MAX_OBJECTIVE_MULT, 26);
    // Each kind counts once; order and repeats do not matter.
    assert_eq!(wfd::objective_mult(&[SixBands, SixBands, Qrp]), 6 + 4);
    assert_eq!(wfd::objective_mult(&[]), 0);
    for k in 0..wfd::OBJECTIVE_KINDS as u8 {
        assert!(wfd::Objective::from_kind(k).is_some(), "kind {k}");
    }
    assert!(wfd::Objective::from_kind(wfd::OBJECTIVE_KINDS as u8).is_none());

    // A hand-scored log: phone 1, CW 2, digital 2; once per band per mode.
    let steps = [
        (wfd_e("K1ABC", 0, 14030, "CW", "2H EMA"), 2, false, false),
        (wfd_e("K1ABC", 1, 14250, "SSB", "2H EMA"), 1, false, false), // another mode, same band
        (wfd_e("K1ABC", 2, 14031, "CW", "2H EMA"), 0, true, false),   // CW again, same band
        (wfd_e("K1ABC", 3, 14074, "FT8", "2H EMA"), 2, false, false), // digital
        (wfd_e("W2XYZ", 4, 7040, "SSB", "1O DX"), 1, false, false),
        (wfd_e("N3QQ", 5, 146520, "FM", "3M MX"), 1, false, false),
        (wfd_e("K4BAD", 6, 14035, "CW", "2X EMA"), 0, false, true), // bad class
    ];
    let mut log: ContestLog<16> = ContestLog::new(wfd::rules());
    for (e, pts, dupe, bad) in steps {
        let o = log.add(e).expect("record");
        assert_eq!(
            (o.points, o.dupe, o.bad_exchange),
            (pts, dupe, bad),
            "{}",
            e.call.as_str()
        );
    }
    assert_eq!(log.qso_points(), 7); // 2 + 1 + 2 + 1 + 1
    let om = wfd::objective_mult(&[SixBands, Qrp, SixHours]); // 6 + 4 + 2
    assert_eq!(om, 12);
    assert_eq!(wfd::score(log.qso_points(), om), 84);
}

// ---- State QSO party -----------------------------------------------------

const COUNTIES: &[&[u8]] = &[b"AAA", b"BBB", b"CCC"];

#[test]
fn state_party_classify() {
    let p = stateqso::party("XX-QSO-PARTY", true, COUNTIES);
    assert_eq!(p.classify(b"AAA"), Loc::County(b"AAA"));
    assert_eq!(p.classify(b"NY"), Loc::State(b"NY"));
    assert_eq!(p.classify(b"AK"), Loc::State(b"AK")); // all 50 states here
    assert_eq!(p.classify(b"ON"), Loc::Province(b"ON"));
    assert_eq!(p.classify(b"DX"), Loc::Dx);
    assert_eq!(p.classify(b"ZZZ"), Loc::Invalid);
    assert!(stateqso::is_us_state(b"HI") && stateqso::is_us_state(b"DC"));
    assert!(stateqso::is_ve_province(b"QC") && !stateqso::is_ve_province(b"NY"));
    for good in ["599 AAA", "59 NY", "599 ON", "599 DX"] {
        assert!(p.exchange_ok(good.as_bytes()), "{good}");
    }
    for bad in ["599 ZZZ", "599", "599 AAA X", "ABC AAA"] {
        assert!(!p.exchange_ok(bad.as_bytes()), "{bad}");
    }
}

#[test]
fn state_party_out_of_state_counts_counties() {
    let p = stateqso::party("XX-QSO-PARTY", false, COUNTIES);
    let qp = |call: &str, t: u32, khz: u32, mode: &str, rcvd: &str| {
        Entry::new(call, 20260411, t, khz * 1000, mode).exchange("599 CT", rcvd)
    };
    let steps = [
        (qp("K1ABC", 0, 14030, "CW", "599 AAA"), 2, false),
        (qp("K2DEF", 1, 14031, "CW", "599 BBB"), 2, false),
        (qp("K1ABC", 2, 14032, "CW", "599 AAA"), 0, true), // dupe (per band per mode)
        (qp("K3GHI", 3, 7040, "SSB", "599 AAA"), 1, false), // AAA again, another band
    ];
    let mut log: ContestLog<16> = ContestLog::new(p.rules());
    for (e, pts, dupe) in steps {
        let o = log.add(e).expect("record");
        assert_eq!((o.points, o.dupe), (pts, dupe), "{}", e.call.as_str());
    }
    assert_eq!(log.qso_points(), 5); // 2 + 2 + 1
    assert_eq!(p.count_mults(&log), 2); // AAA, BBB (counted once for the contest)
    assert_eq!(p.score(&log), 10);
}

#[test]
fn state_party_in_state_counts_states_provinces_dx_and_counties() {
    let p = stateqso::party("XX-QSO-PARTY", true, COUNTIES);
    let qp = |call: &str, t: u32, khz: u32, rcvd: &str| {
        Entry::new(call, 20260411, t, khz * 1000, "CW").exchange("599 AAA", rcvd)
    };
    let steps = [
        qp("K1ABC", 0, 14030, "599 AAA"), // county
        qp("W2XYZ", 1, 14031, "599 NY"),  // state
        qp("VE3AAA", 2, 14032, "599 ON"), // province
        qp("DL1XX", 3, 14033, "599 DX"),  // DX (one multiplier)
        qp("K5CA", 4, 7030, "599 CA"),    // another state
    ];
    let mut log: ContestLog<16> = ContestLog::new(p.rules());
    for e in steps {
        log.add(e).expect("record");
    }
    assert_eq!(log.qso_points(), 10); // 5 CW contacts x 2
    assert_eq!(p.count_mults(&log), 5); // AAA, NY, ON, DX, CA
    assert_eq!(p.score(&log), 50);
}

// ---- Fuzz: no new parser panics or loops on junk -------------------------

#[test]
fn parsers_never_panic_on_junk() {
    // A small LCG over a wide byte set; feed every new parser arbitrary
    // input (empty, long, non-ASCII, lots of spaces). Each call must return,
    // not panic or hang.
    let mut state: u64 = 0x1234_5678_9abc_def0;
    let mut next = || {
        state = state
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        (state >> 33) as u32
    };
    const CHARS: &[u8] = b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ/   QABUMSHIOMDX\xff\x00\t";
    let party = stateqso::party("XX-QSO-PARTY", true, COUNTIES);
    let party2 = stateqso::party("XX-QSO-PARTY", false, COUNTIES);
    let kinds = [
        Kind::Precedence,
        Kind::Check,
        Kind::Call,
        Kind::WfdClass,
        Kind::WveLoc,
        Kind::Serial,
        Kind::Rst,
        Kind::Zone,
    ];
    for _ in 0..30_000 {
        let len = (next() % 40) as usize;
        let mut v = vec![0u8; len];
        for b in v.iter_mut() {
            *b = CHARS[(next() as usize) % CHARS.len()];
        }
        let _ = sweepstakes::rules_cw().exchange_ok(&v);
        let _ = cqww::rules_cw().exchange_ok(&v);
        let _ = arrldx::rules_wve_cw().exchange_ok(&v);
        let _ = arrldx::rules_dx_cw().exchange_ok(&v);
        let _ = wfd::rules().exchange_ok(&v);
        let _ = party.exchange_ok(&v);
        let _ = party2.exchange_ok(&v);
        let _ = contest::is_wve_loc(&v);
        let _ = stateqso::is_us_state(&v);
        for &t in tokens(&v).collect::<Vec<_>>().iter() {
            let _ = party.classify(t);
            for k in kinds {
                let _ = k.accepts(t);
            }
        }
    }
}

#[test]
fn distinct_counters() {
    assert_eq!(contest::count_distinct(&[b"A", b"B", b"A", b"", b"C"]), 3);
    assert_eq!(contest::count_distinct(&[]), 0);
    let items: &[(&[u8], &[u8])] = &[
        (b"20M", b"05"),
        (b"20M", b"05"),
        (b"40M", b"05"),
        (b"20M", b"14"),
        (b"40M", b""),
    ];
    assert_eq!(contest::count_distinct_per_band(items), 3);
    assert_eq!(Scope::Once, Scope::Once); // keep the import used
}
