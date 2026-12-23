//! The hotspot document as JSON, checked by the independent test parser at
//! every buffer size, and the fixture the page's node test reads.

use hamclock::fade;
use hamclock::hotspot::{hotspot_json, Caller, Callers, Dir, Head, Place, Target};
use hamclock::spots::Fix;

mod common;
use common::json::{parse, J};

fn doc<const N: usize>(h: &Head, t: &Callers<N>, cap: usize) -> String {
    let mut b = vec![0u8; cap];
    let n = hotspot_json(h, t, &mut b);
    String::from_utf8(b[..n].to_vec()).unwrap()
}

/// Made-up stations (W1BAW only beside the made-up grid FN42).
fn sample() -> (Head<'static>, Callers<16>) {
    let mut t: Callers<16> = Callers::new();
    let c = |call: &[u8], mode: &[u8], dir, tgt, place, at| {
        Caller::new(call, mode, dir, tgt, place, at).unwrap()
    };
    t.add(c(
        b"K1ABC",
        b"DMR",
        Dir::Net,
        Target::Tg(3100),
        Place::grid(b"FN42"),
        4988,
    ));
    t.add(c(
        b"W1BAW",
        b"DMR",
        Dir::Rf,
        Target::Tg(3100),
        Place::grid(b"FN42"),
        4995,
    ));
    t.add(c(b"N0CALL", b"DMR", Dir::Net, Target::Tg(91), None, 4900));
    t.add(c(
        b"VE3/K1ABC/P",
        b"DMR",
        Dir::Net,
        Target::Tg(3100),
        Place::at(45_000_000, -79_000_000, Fix::Prefix),
        4700,
    ));
    t.add(c(
        b"N0CALL-7",
        b"YSF",
        Dir::Net,
        Target::room(b"America-Link").unwrap(),
        Place::at(39_250_000, -104_500_000, Fix::Pos),
        3000,
    ));
    t.add(c(b"N0GONE", b"DMR", Dir::Net, Target::Tg(91), None, 1000)); // 4000 s: not sent
    (
        Head {
            now: 5000,
            on: true,
            mode: b"DMR",
            target: Target::Tg(3100),
        },
        t,
    )
}

#[test]
fn the_fixture_comes_out_exactly() {
    let (h, t) = sample();
    let out = doc(&h, &t, 4096);
    let path = concat!(
        env!("CARGO_MANIFEST_DIR"),
        "/../../web/test/hamclock_hotspot.json"
    );
    if std::env::var_os("BLESS").is_some() {
        std::fs::write(path, format!("{out}\n")).unwrap();
    }
    assert_eq!(out, std::fs::read_to_string(path).unwrap().trim_end());
}

#[test]
fn fields_order_fade_and_places() {
    let (h, t) = sample();
    let j = parse(&doc(&h, &t, 4096)).expect("valid JSON");
    assert_eq!(
        (j.n("v"), j.n("now"), j.s("mode"), j.n("tg")),
        ("1", "5000", "DMR", "3100")
    );
    assert_eq!(j.get("on"), Some(&J::Bool(true)));
    let c = j.arr("callers");
    let calls: Vec<&str> = c.iter().map(|x| x.s("call")).collect();
    assert_eq!(
        calls,
        ["W1BAW", "K1ABC", "N0CALL", "VE3/K1ABC/P", "N0CALL-7"],
        "newest first, the gone one left out"
    );
    for x in c {
        let age: u32 = x.n("age").parse().unwrap();
        assert_eq!(x.n("fade"), fade::percent(age).unwrap().to_string());
    }
    assert_eq!(
        (c[0].s("dir"), c[0].s("fix"), c[0].s("grid")),
        ("rf", "grid", "FN42")
    );
    assert_eq!(c[0].get("approx"), Some(&J::Bool(true)));
    assert_eq!(
        (c[2].get("lat"), c[2].get("fix"), c[2].get("approx")),
        (None, None, None),
        "no place: listed, not drawn"
    );
    assert_eq!((c[3].s("fix"), c[3].get("grid")), ("prefix", None));
    assert_eq!(c[3].get("approx"), Some(&J::Bool(true)));
    assert_eq!(
        (
            c[4].s("fix"),
            c[4].s("grid"),
            c[4].s("room"),
            c[4].get("tg")
        ),
        ("pos", "DM79sg", "America-Link", None)
    );
    assert_eq!(c[4].get("approx"), Some(&J::Bool(false)));
    assert_eq!(c[4].n("fade"), "70");
}

#[test]
fn every_buffer_size_gives_whole_json_or_nothing() {
    let (h, t) = sample();
    let full = doc(&h, &t, 4096);
    let all = parse(&full).unwrap();
    let mut last = 0;
    for cap in 0..=full.len() + 3 {
        let out = doc(&h, &t, cap);
        if out.is_empty() {
            assert_eq!(last, 0);
            continue;
        }
        let j = parse(&out).unwrap_or_else(|| panic!("cap {cap}: {out}"));
        let c = j.arr("callers");
        assert!(c.len() >= last && out.len() <= cap);
        assert_eq!(c, &all.arr("callers")[..c.len()]);
        last = c.len();
    }
    assert_eq!(last, 5);
}

#[test]
fn same_call_replaces_and_keeps_a_known_place() {
    let mut t: Callers<4> = Callers::new();
    t.add(
        Caller::new(
            b"K1ABC",
            b"DMR",
            Dir::Rf,
            Target::Tg(1),
            Place::grid(b"FN42"),
            10,
        )
        .unwrap(),
    );
    t.add(Caller::new(b"k1abc", b"YSF", Dir::Net, Target::None, None, 20).unwrap());
    assert_eq!(t.len(), 1);
    let h = Head {
        now: 30,
        on: false,
        mode: b"",
        target: Target::None,
    };
    let j = parse(&doc(&h, &t, 1000)).unwrap();
    let c = &j.arr("callers")[0];
    assert_eq!(
        (
            c.s("call"),
            c.s("mode"),
            c.s("dir"),
            c.s("grid"),
            c.n("age")
        ),
        ("K1ABC", "YSF", "net", "FN42", "10")
    );
    assert_eq!(c.get("tg"), None);
    // An older over does not replace a newer one.
    t.add(Caller::new(b"K1ABC", b"P25", Dir::Rf, Target::None, None, 5).unwrap());
    assert!(doc(&h, &t, 1000).contains("\"YSF\""));
    // Full: the oldest gives way; one older than all is not let in.
    for (i, at) in [11u32, 12, 13].iter().enumerate() {
        t.add(
            Caller::new(
                format!("N{i}AAA").as_bytes(),
                b"DMR",
                Dir::Net,
                Target::None,
                None,
                *at,
            )
            .unwrap(),
        );
    }
    t.add(Caller::new(b"N9NEW", b"DMR", Dir::Net, Target::None, None, 25).unwrap());
    let s = doc(&h, &t, 2000);
    assert!(s.contains("N9NEW") && !s.contains("N0AAA"), "{s}");
    t.add(Caller::new(b"N8OLD", b"DMR", Dir::Net, Target::None, None, 1).unwrap());
    assert!(!doc(&h, &t, 2000).contains("N8OLD"));
    t.expire(30, 15);
    assert_eq!(t.len(), 2);
    t.clear();
    assert!(t.is_empty());
    assert_eq!(
        doc(&h, &t, 100),
        r#"{"v":1,"now":30,"on":false,"callers":[]}"#
    );
}

#[test]
fn a_full_table_of_long_records_fits_record_by_record() {
    let mut t: Callers<16> = Callers::new();
    for i in 0..16u32 {
        let call = format!("VE3/K{i:02}ABC/P");
        let p = Place::at(-89_999_999, -179_999_999, Fix::Pos);
        t.add(
            Caller::new(
                call.as_bytes(),
                b"ABCDEFGH",
                Dir::Net,
                Target::room(b"################").unwrap(),
                p,
                100 + i,
            )
            .unwrap(),
        );
    }
    let h = Head {
        now: 200,
        on: true,
        mode: b"ABCDEFGH",
        target: Target::room(b"################").unwrap(),
    };
    for cap in [10, 120, 400, 1000, 8000] {
        let out = doc(&h, &t, cap);
        if !out.is_empty() {
            let j = parse(&out).unwrap();
            if let Some(f) = j.arr("callers").first() {
                assert_eq!(f.s("call"), "VE3/K15ABC/P");
                assert_eq!(f.s("room"), "################");
            }
        }
    }
    assert_eq!(parse(&doc(&h, &t, 8000)).unwrap().arr("callers").len(), 16);
}
