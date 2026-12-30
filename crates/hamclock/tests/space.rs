//! The solar / propagation panel as JSON: the independent test parser at
//! every buffer size, the no-data reasons, the estimate's inputs by age,
//! "heard" next to the estimate, and the fixtures the page's node test
//! reads.

use hamclock::bands::{self, Heard, GROUPS};
use hamclock::solar::{At, Solar, Xray};
use hamclock::space::{
    space_json, NoData, ScaleDay, ScalesNow, Space, GEO_MAX_AGE, MAX_LEN, SFI_MAX_AGE, STALE_AFTER,
};
use hamclock::spots::{Source, Spot, Spots};

mod common;
use common::json::{parse, J};

const UTC: u32 = 1_797_600_000; // 2026-12-18 13:20 UTC

fn doc(sp: &Space, heard: &[Heard; GROUPS.len()], utc: u32, cap: usize) -> String {
    let mut b = vec![0u8; cap];
    let n = space_json(sp, heard, utc, &mut b);
    String::from_utf8(b[..n].to_vec()).unwrap()
}

fn sample() -> (Space, [Heard; GROUPS.len()]) {
    let solar = Solar {
        sfi_x10: Some(At {
            v: 1420,
            t: UTC - 20_000,
        }),
        ssn: Some(At {
            v: 96,
            t: UTC - 43_200,
        }),
        a: Some(At {
            v: 8,
            t: UTC - 43_200,
        }),
        kp_x100: Some(At {
            v: 233,
            t: UTC - 5_400,
        }),
        xray: Some(At {
            v: Xray {
                letter: b'C',
                tenths: 12,
            },
            t: UTC - 600,
        }),
    };
    let day = |i: u32, rm, rj, s, g| {
        Some(ScaleDay {
            t: UTC - 43_200 + i * 86_400,
            r_minor_pct: Some(rm),
            r_major_pct: Some(rj),
            s_pct: Some(s),
            g: Some(g),
        })
    };
    let sp = Space {
        solar,
        scales: Some(ScalesNow {
            t: UTC - 1_800,
            r: Some(0),
            s: Some(0),
            g: Some(0),
        }),
        days: [
            day(0, 35, 5, 5, 0),
            day(1, 30, 5, 5, 1),
            day(2, 25, 1, 1, 0),
        ],
        fetched: Some(UTC - 1_200),
        problem: None,
    };
    // Made-up decodes: three on 20 m / 30 m, one on 10 m, one old on 40 m.
    let mut t: Spots<8> = Spots::new();
    let s = |c: &[u8], khz, at| {
        Spot::at_grid(c, b"FN42", Source::Ft8, at)
            .unwrap()
            .with_signal(khz, Some(-10))
    };
    t.add(s(b"N0AAA", 14_074, 9_900));
    t.add(s(b"N0BBB", 14_075, 9_700));
    t.add(s(b"N0CCC", 10_137, 9_000));
    t.add(s(b"N0DDD", 28_074, 9_950));
    t.add(s(b"N0EEE", 7_074, 5_000));
    (sp, bands::heard(&t, 10_000))
}

fn bless(name: &str, out: &str) {
    let path = format!("{}/../../web/test/{name}", env!("CARGO_MANIFEST_DIR"));
    if std::env::var_os("BLESS").is_some() {
        std::fs::write(&path, format!("{out}\n")).unwrap();
    }
    assert_eq!(
        out,
        std::fs::read_to_string(&path).unwrap().trim_end(),
        "{name}"
    );
}

#[test]
fn the_fixtures_come_out_exactly() {
    let (sp, h) = sample();
    bless("hamclock_space.json", &doc(&sp, &h, UTC, MAX_LEN));
    let none = Space {
        problem: Some(NoData::NoInternet),
        ..Space::default()
    };
    bless(
        "hamclock_space_nodata.json",
        &doc(&none, &[Heard::default(); GROUPS.len()], UTC, MAX_LEN),
    );
}

#[test]
fn fields() {
    let (sp, h) = sample();
    let j = parse(&doc(&sp, &h, UTC, MAX_LEN)).expect("valid JSON");
    assert_eq!(
        (j.n("v"), j.s("src"), j.n("age")),
        ("1", "NOAA SWPC", "1200")
    );
    assert_eq!(j.get("ok"), Some(&J::Bool(true)));
    assert_eq!(
        (j.get("why"), j.get("why_text")),
        (None, None),
        "fresh: no reason"
    );
    assert_eq!(
        (j.n("sfi"), j.n("kp"), j.n("a"), j.n("ssn"), j.s("xray")),
        ("142.0", "2.33", "8", "96", "C1.2")
    );
    let sc = j.get("scales").unwrap();
    assert_eq!((sc.n("r"), sc.n("s"), sc.n("g")), ("0", "0", "0"));
    assert_eq!(sc.arr("days").len(), 3);
    assert_eq!(sc.arr("days")[1].n("g"), "1");
    let b = j.get("bands").unwrap();
    assert_eq!(
        (b.s("kind"), b.s("basis"), b.n("window")),
        ("estimate", "sfi kp a r g", "1800")
    );
    let g = b.arr("groups");
    let rows: Vec<(&str, &str, &str, &str)> = g
        .iter()
        .map(|r| (r.s("band"), r.s("day"), r.s("night"), r.n("heard")))
        .collect();
    assert_eq!(
        rows,
        [
            ("160-80m", "poor", "good", "0"),
            ("60-40m", "fair", "good", "0"),
            ("30-20m", "good", "fair", "3"),
            ("17-15m", "good", "poor", "0"),
            ("12-10m", "fair", "poor", "1"),
        ]
    );
    assert_eq!((g[2].n("heard_age"), g[4].n("heard_age")), ("100", "50"));
    assert_eq!(
        g[1].get("heard_age"),
        None,
        "an old 40 m decode is not 'heard'"
    );
}

#[test]
fn every_buffer_size_gives_whole_json_or_nothing() {
    let (sp, h) = sample();
    let full = doc(&sp, &h, UTC, MAX_LEN);
    assert!(full.len() < 1024, "{} bytes", full.len());
    for cap in 0..full.len() {
        assert_eq!(doc(&sp, &h, UTC, cap), "", "cap {cap}");
    }
    assert!(parse(&doc(&sp, &h, UTC, full.len())).is_some());
}

#[test]
fn the_widest_document_fits_max_len() {
    let m = |t| Some(At { v: u16::MAX, t });
    let solar = Solar {
        sfi_x10: m(u32::MAX),
        ssn: m(u32::MAX),
        a: m(u32::MAX),
        kp_x100: m(u32::MAX),
        xray: Some(At {
            v: Xray {
                letter: b'X',
                tenths: u16::MAX,
            },
            t: u32::MAX,
        }),
    };
    let d = Some(ScaleDay {
        t: u32::MAX,
        r_minor_pct: Some(255),
        r_major_pct: Some(255),
        s_pct: Some(255),
        g: Some(255),
    });
    let sp = Space {
        solar,
        scales: Some(ScalesNow {
            t: u32::MAX,
            r: Some(255),
            s: Some(255),
            g: Some(255),
        }),
        days: [d; 3],
        fetched: Some(0),
        problem: Some(NoData::Stale),
    };
    let h = [Heard {
        count: u16::MAX,
        newest_age: Some(u32::MAX),
    }; GROUPS.len()];
    let out = doc(&sp, &h, u32::MAX, MAX_LEN);
    assert!(!out.is_empty() && parse(&out).is_some(), "{}", out.len());
}

#[test]
fn no_data_says_why() {
    let h = [Heard::default(); GROUPS.len()];
    let j = |sp: &Space| parse(&doc(sp, &h, UTC, MAX_LEN)).unwrap();
    // Nothing ever fetched.
    let n = j(&Space::default());
    assert_eq!(n.get("ok"), Some(&J::Bool(false)));
    assert_eq!(
        (n.n("why"), n.s("why_text")),
        ("1", NoData::NoRecord.text())
    );
    assert!(n
        .get("bands")
        .unwrap()
        .arr("groups")
        .iter()
        .all(|g| g.s("day") == "unknown" && g.s("night") == "unknown"));
    assert_eq!(n.get("bands").unwrap().s("basis"), "");
    // The network's reason wins over "no record".
    let w = j(&Space {
        problem: Some(NoData::WifiOff),
        ..Space::default()
    });
    assert_eq!(w.n("why"), "2");
    // Fetched but nothing usable came back.
    assert_eq!(
        j(&Space {
            fetched: Some(UTC - 10),
            ..Space::default()
        })
        .n("why"),
        "7"
    );
    // Old data: still shown, with "stale" (or the network's reason).
    let (mut sp, _) = sample();
    sp.fetched = Some(UTC - STALE_AFTER - 1);
    // Not while SWPC files handed over since bring fresh values.
    sp.solar.kp_x100 = Some(At {
        v: 200,
        t: UTC - 3600,
    });
    assert_eq!(j(&sp).get("why"), None);
    let old = UTC - STALE_AFTER - 1;
    sp.solar.kp_x100 = sp.solar.kp_x100.map(|v| At { t: old, ..v });
    sp.solar.xray = sp.solar.xray.map(|v| At { t: old, ..v });
    let s = j(&sp);
    assert_eq!((s.get("ok"), s.n("why")), (Some(&J::Bool(true)), "8"));
    assert_eq!(s.n("sfi"), "142.0");
    sp.problem = Some(NoData::NotJoined);
    assert_eq!(j(&sp).n("why"), "3");
    // Fresh data hides a passing network problem.
    sp.fetched = Some(UTC - 60);
    assert_eq!(j(&sp).get("why"), None);
}

#[test]
fn old_values_are_shown_but_not_used_for_the_estimate() {
    let (mut sp, _) = sample();
    let inp = sp.inputs(UTC);
    assert!(
        inp.sfi_x10.is_some()
            && inp.kp_x100.is_some()
            && inp.a.is_some()
            && inp.r.is_some()
            && inp.g.is_some()
    );
    sp.solar.kp_x100 = Some(At {
        v: 900,
        t: UTC - GEO_MAX_AGE - 1,
    });
    sp.scales = Some(ScalesNow {
        t: UTC - GEO_MAX_AGE - 1,
        r: Some(5),
        s: Some(5),
        g: Some(5),
    });
    let inp = sp.inputs(UTC);
    assert_eq!(
        (inp.kp_x100, inp.r, inp.g),
        (None, None, None),
        "an old storm does not darken today's table"
    );
    let out = doc(&sp, &[Heard::default(); GROUPS.len()], UTC, MAX_LEN);
    let j = parse(&out).unwrap();
    assert_eq!(j.n("kp"), "9.00", "but it is still shown, with its time");
    assert_eq!(j.get("bands").unwrap().s("basis"), "sfi a");
    sp.solar.sfi_x10 = Some(At {
        v: 1420,
        t: UTC - SFI_MAX_AGE - 1,
    });
    let j = parse(&doc(&sp, &[Heard::default(); GROUPS.len()], UTC, MAX_LEN)).unwrap();
    assert!(
        j.get("bands")
            .unwrap()
            .arr("groups")
            .iter()
            .all(|g| g.s("day") == "unknown"),
        "no flux, no estimate"
    );
    // No UTC: ages cannot be judged, everything is used.
    assert!(sp.inputs(0).sfi_x10.is_some());
    assert_eq!(j.get("ok"), Some(&J::Bool(true)));
}

#[test]
fn a_storm_now_lowers_the_table() {
    let (mut sp, h) = sample();
    let rows = |sp: &Space| -> Vec<(String, String)> {
        let j = parse(&doc(sp, &h, UTC, MAX_LEN)).unwrap();
        j.get("bands")
            .unwrap()
            .arr("groups")
            .iter()
            .map(|g| (g.s("day").to_string(), g.s("night").to_string()))
            .collect()
    };
    let calm = rows(&sp);
    sp.scales = Some(ScalesNow {
        t: UTC - 60,
        r: Some(3),
        s: Some(0),
        g: Some(3),
    });
    let storm = rows(&sp);
    let lvl = |s: &str| {
        ["poor", "fair", "good"]
            .iter()
            .position(|x| *x == s)
            .unwrap()
    };
    for (c, s) in calm.iter().zip(&storm) {
        assert!(lvl(&s.0) <= lvl(&c.0) && lvl(&s.1) <= lvl(&c.1));
    }
    assert!(storm.iter().all(|r| r.0 == "poor"));
}
