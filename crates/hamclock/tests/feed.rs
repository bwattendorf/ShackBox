//! The feed as JSON: checked by a small independent parser written for this
//! test (strict JSON grammar for numbers and strings), at every buffer size.

use hamclock::feed::{feed_json, Header, Own, Radio};
use hamclock::solar::{At, Solar, Xray};
use hamclock::spots::{Fix, Source, Spot, Spots};

mod common;
use common::json::parse;

fn feed<const N: usize>(h: &Header, t: &Spots<N>, cap: usize) -> String {
    let mut b = vec![0u8; cap];
    let n = feed_json(h, t, &mut b);
    String::from_utf8(b[..n].to_vec()).unwrap()
}

fn sample() -> (Spots<16>, Solar) {
    let mut t: Spots<16> = Spots::new();
    t.add(
        Spot::at_grid(b"K1ABC", b"FN42", Source::Ft8, 970)
            .unwrap()
            .with_signal(14_075, Some(-12)),
    );
    t.add(
        Spot::at_grid(b"N0CALL", b"DM79", Source::Wspr, 900)
            .unwrap()
            .with_signal(14_097, Some(-24)),
    );
    t.add(
        Spot::at_pos(
            b"N0CALL-9",
            41_250_000,
            -72_750_000,
            Fix::Pos,
            Source::Aprs,
            990,
        )
        .unwrap()
        .with_signal(144_390, None),
    );
    t.add(
        Spot::at_pos(
            b"K1ABC",
            39_000_000,
            -98_000_000,
            Fix::Prefix,
            Source::Dv,
            950,
        )
        .unwrap()
        .with_mode(b"DMR"),
    );
    t.add(
        Spot::at_grid(b"N0CALL", b"JO22", Source::Ft4, 800)
            .unwrap()
            .with_signal(7_047, Some(3)),
    );
    let s = Solar {
        sfi_x10: Some(At {
            v: 860,
            t: 1_797_544_800,
        }),
        ssn: Some(At {
            v: 30,
            t: 1_797_465_600,
        }),
        a: Some(At {
            v: 5,
            t: 1_797_465_600,
        }),
        kp_x100: Some(At {
            v: 133,
            t: 1_797_589_600,
        }),
        xray: Some(At {
            v: Xray {
                letter: b'B',
                tenths: 16,
            },
            t: 1_797_593_340,
        }),
    };
    (t, s)
}

fn header(s: &Solar) -> Header<'_> {
    Header {
        now: 1000,
        utc: Some(1_797_600_000),
        own: Some(Own {
            lat_e6: 41_500_000,
            lon_e6: -73_000_000,
            grid: b"",
        }),
        radio: Some(Radio {
            hz: 14_074_000,
            mode: b"USB",
        }),
        solar: Some(s),
    }
}

#[test]
fn the_documented_example_comes_out_exactly() {
    // web/test/hamclock_feed.json is this output; the page's node test reads
    // the same file, so both sides agree on one set of bytes.
    let (t, s) = sample();
    let out = feed(&header(&s), &t, 4096);
    let golden = include_str!("../../../web/test/hamclock_feed.json").trim_end();
    assert_eq!(out, golden);
}

#[test]
fn fields_and_order() {
    let (t, s) = sample();
    let j = parse(&feed(&header(&s), &t, 4096)).expect("valid JSON");
    assert_eq!(j.n("v"), "1");
    assert_eq!(j.n("utc"), "1797600000");
    let own = j.get("own").unwrap();
    assert_eq!(
        (own.n("lat"), own.n("lon"), own.s("grid")),
        ("41.500000", "-73.000000", "FN31mm")
    );
    let r = j.get("radio").unwrap();
    assert_eq!(
        (r.n("hz"), r.s("band"), r.s("mode")),
        ("14074000", "20m", "USB")
    );
    let sol = j.get("solar").unwrap();
    assert_eq!(
        (
            sol.n("sfi"),
            sol.n("ssn"),
            sol.n("a"),
            sol.n("kp"),
            sol.s("xray")
        ),
        ("86.0", "30", "5", "1.33", "B1.6")
    );
    let st = j.arr("stations");
    let calls: Vec<(&str, &str)> = st.iter().map(|s| (s.s("call"), s.s("src"))).collect();
    assert_eq!(
        calls,
        [
            ("N0CALL-9", "APRS"),
            ("K1ABC", "FT8"),
            ("K1ABC", "DV"),
            ("N0CALL", "WSPR"),
            ("N0CALL", "FT4")
        ]
    );
    let ages: Vec<&str> = st.iter().map(|s| s.n("age")).collect();
    assert_eq!(ages, ["10", "30", "50", "100", "200"]);
    let aprs = &st[0];
    assert_eq!(
        (
            aprs.s("fix"),
            aprs.s("grid"),
            aprs.s("band"),
            aprs.get("snr")
        ),
        ("pos", "FN31pg", "2m", None)
    );
    let dv = &st[2];
    assert_eq!(
        (dv.s("fix"), dv.s("mode"), dv.get("grid"), dv.get("khz")),
        ("prefix", "DMR", None, None)
    );
    let ft8 = &st[1];
    assert_eq!(
        (ft8.n("lat"), ft8.n("lon"), ft8.n("snr"), ft8.n("khz")),
        ("42.500000", "-71.000000", "-12", "14075")
    );
}

#[test]
fn every_buffer_size_gives_whole_json_or_nothing() {
    let (t, s) = sample();
    let h = header(&s);
    let full = feed(&h, &t, 4096);
    let all = parse(&full).unwrap();
    let all_st = all.arr("stations");
    let mut last = 0;
    for cap in 0..=full.len() + 5 {
        let out = feed(&h, &t, cap);
        if out.is_empty() {
            assert!(
                last == 0,
                "once something fits, a larger buffer never gives nothing"
            );
            continue;
        }
        let j = parse(&out).unwrap_or_else(|| panic!("cap {cap}: {out}"));
        let st = j.arr("stations");
        assert!(st.len() >= last, "a larger buffer never holds fewer");
        assert_eq!(st, &all_st[..st.len()], "the newest first, each whole");
        assert!(out.len() <= cap);
        last = st.len();
    }
    assert_eq!(last, all_st.len());
}

#[test]
fn unknown_parts_are_left_out() {
    let t: Spots<4> = Spots::new();
    assert_eq!(
        feed(
            &Header {
                now: 7,
                ..Header::default()
            },
            &t,
            100
        ),
        r#"{"v":1,"now":7,"stations":[]}"#
    );
    let empty = Solar::new();
    let h = Header {
        now: 7,
        own: Some(Own {
            lat_e6: 91_000_000,
            lon_e6: 0,
            grid: b"",
        }),
        radio: Some(Radio {
            hz: 10_000_000,
            mode: b"bad\"mode",
        }),
        solar: Some(&empty),
        ..Header::default()
    };
    assert_eq!(
        feed(&h, &t, 200),
        r#"{"v":1,"now":7,"radio":{"hz":10000000},"stations":[]}"#
    );
    let h = Header {
        now: 7,
        own: Some(Own {
            lat_e6: 0,
            lon_e6: 0,
            grid: b"FN31pr",
        }),
        ..Header::default()
    };
    assert!(
        feed(&h, &t, 200).contains(r#""grid":"FN31pr""#),
        "a given grid is used as is"
    );
    let h = Header {
        now: 7,
        own: Some(Own {
            lat_e6: 0,
            lon_e6: 0,
            grid: b"XX",
        }),
        ..Header::default()
    };
    assert!(
        feed(&h, &t, 200).contains(r#""grid":"JJ00aa""#),
        "a bad grid is replaced by the position's"
    );
}

#[test]
fn a_full_station_table_of_long_records_still_fits_record_by_record() {
    let mut t: Spots<64> = Spots::new();
    for i in 0..64u32 {
        let call = format!("VE3/K{i:02}ABC/P");
        t.add(
            Spot::at_pos(
                call.as_bytes(),
                -89_999_999,
                -179_999_999,
                Fix::Pos,
                Source::Wspr,
                i,
            )
            .unwrap()
            .with_mode(b"ABCDEFGH")
            .with_signal(449_999, Some(-128)),
        );
    }
    let h = Header {
        now: 100,
        ..Header::default()
    };
    for cap in [50, 300, 1000, 5000, 20_000] {
        let out = feed(&h, &t, cap);
        let j = parse(&out).unwrap();
        let st = j.arr("stations");
        if let Some(first) = st.first() {
            assert_eq!(first.s("call"), "VE3/K63ABC/P");
        }
    }
    assert_eq!(
        parse(&feed(&h, &t, 20_000)).unwrap().arr("stations").len(),
        64
    );
}

#[test]
fn stations_carry_their_fade_and_are_left_out_when_gone() {
    let mut t: Spots<8> = Spots::new();
    for (i, age) in [0u32, 900, 901, 2250, 3599, 3600, 9000].iter().enumerate() {
        let call = format!("N{i}ABC");
        t.add(Spot::at_grid(call.as_bytes(), b"FN42", Source::Ft8, 10_000 - age).unwrap());
    }
    let h = Header {
        now: 10_000,
        ..Header::default()
    };
    let j = parse(&feed(&h, &t, 4096)).unwrap();
    let got: Vec<(&str, &str)> = j
        .arr("stations")
        .iter()
        .map(|s| (s.n("age"), s.n("fade")))
        .collect();
    assert_eq!(
        got,
        [
            ("0", "100"),
            ("900", "100"),
            ("901", "100"),
            ("2250", "63"),
            ("3599", "26")
        ],
        "3600 s and older are not sent"
    );
    // The fade never rises with age, and matches the shared rule.
    for s in j.arr("stations") {
        let age: u32 = s.n("age").parse().unwrap();
        assert_eq!(
            s.n("fade"),
            hamclock::fade::percent(age).unwrap().to_string()
        );
    }
    // A table of nothing but gone stations gives an empty list.
    let mut old: Spots<2> = Spots::new();
    old.add(Spot::at_grid(b"N0OLD", b"FN42", Source::Ft8, 0).unwrap());
    assert_eq!(
        feed(
            &Header {
                now: 3600,
                ..Header::default()
            },
            &old,
            100
        ),
        r#"{"v":1,"now":3600,"stations":[]}"#
    );
}
