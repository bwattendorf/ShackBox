//! The log for download (`fdnet::export`): the paged log JSON checked by
//! an independent strict parser at every buffer size, the date conversion
//! against a day-by-day count, and the Cabrillo and ADIF files against the
//! golden files the web page's test also reads (web/test/fieldday.cbr,
//! fieldday.adi, fieldday_log_pages.txt; rewritten with FD_FEED_WRITE=1).

mod common;

use common::{parse, J};
use contest::fieldday::{Class, Source};
use fdnet::export::{date_time, log_json, write_adif, write_cabrillo, LOG_HEAD_MAX, QSO_MAX};
use fdnet::feed::{Claim, Header, Setup};
use fdnet::{Contact, Entry, Log, Mode, Text, What};

fn c(time: u32, khz: u32, mode: Mode, call: &str, class: &str, section: &str) -> Contact {
    Contact {
        time,
        khz,
        mode,
        call: Text::new(call.as_bytes()).unwrap(),
        class: Text::new(class.as_bytes()).unwrap(),
        section: Text::new(section.as_bytes()).unwrap(),
    }
}

const CLAIMS: [Claim; 2] = [Claim { kind: 1, count: 0 }, Claim { kind: 5, count: 12 }];

fn header() -> Header<'static> {
    Header {
        utc: 1_797_600_000,
        setup: Setup {
            call: b"n0call",
            transmitters: 3,
            class: Class::A,
            section: b"ct",
            max_mw: 100_000,
            source: Source::Commercial,
        },
        bonus: &CLAIMS,
        heard: &[],
    }
}

/// Two stations, every mode group, HF and VHF/UHF, a dupe, a struck-out
/// contact, a contact just before midnight UTC and one after (made-up
/// calls and sections).
fn example() -> Box<Log<64>> {
    let mut log = Box::new(Log::<64>::new(1));
    log.log(c(1_797_596_000, 14_030, Mode::Cw, "K1ABC", "2A", "CT"))
        .unwrap();
    log.log(c(1_797_597_000, 7_200, Mode::Phone, "K1ABC", "2A", "CT"))
        .unwrap();
    log.log(c(1_797_598_000, 14_031, Mode::Cw, "K1ABC", "2A", "CT"))
        .unwrap(); // dupe
    log.log(c(1_797_598_500, 14_250, Mode::Phone, "N0CALL", "1D", "ENY"))
        .unwrap();
    log.void(1, 4).unwrap();
    log.log(c(
        1_797_599_100,
        146_520,
        Mode::Phone,
        "W1BAW/M",
        "1C",
        "WMA",
    ))
    .unwrap();
    let theirs = [
        c(1_797_598_800, 7_040, Mode::Cw, "K3ABC", "12F", "EPA"),
        c(1_797_599_100, 50_313, Mode::Digital, "K2XYZ", "4A", "NNJ"),
        c(1_797_599_400, 1_815, Mode::Cw, "K2XYZ", "4A", "NNJ"),
        c(1_797_638_399, 432_100, Mode::Phone, "N0CALL/7", "1B", "DX"),
        c(1_797_638_400, 28_074, Mode::Digital, "K1ABC", "2A", "CT"),
    ];
    for (k, ct) in theirs.into_iter().enumerate() {
        assert!(log
            .take(Entry {
                node: 2,
                seq: k as u32 + 1,
                what: What::Contact(ct)
            })
            .unwrap());
    }
    log
}

fn page<const N: usize>(log: &Log<N>, h: &Header, from: usize, cap: usize) -> String {
    let mut b = vec![0xAAu8; cap];
    let n = log_json(log, h, from, &mut b);
    String::from_utf8(b[..n].to_vec()).unwrap()
}

/// One contact item as (node, seq, time, khz, mode, call, class, section, counts).
type Q = (u64, u64, u64, u64, String, String, String, String, u64);

fn qsos(j: &J) -> Vec<Q> {
    j.arr("qsos")
        .iter()
        .map(|q| {
            let J::Arr(a) = q else { panic!("{q:?}") };
            assert_eq!(a.len(), 9);
            let n = |i: usize| match &a[i] {
                J::Num(s) => s.parse::<u64>().unwrap(),
                o => panic!("{o:?}"),
            };
            let s = |i: usize| match &a[i] {
                J::Str(s) => s.clone(),
                o => panic!("{o:?}"),
            };
            (n(0), n(1), n(2), n(3), s(4), s(5), s(6), s(7), n(8))
        })
        .collect()
}

/// All pages from a buffer of `cap` bytes: the page texts, or None if a
/// page came out empty (0) or made no progress.
fn all_pages<const N: usize>(log: &Log<N>, h: &Header, cap: usize) -> Option<Vec<String>> {
    let mut out = Vec::new();
    let mut from = 0usize;
    loop {
        let s = page(log, h, from, cap);
        if s.is_empty() {
            return None;
        }
        let j = parse(&s).expect("strict JSON");
        assert_eq!(j.u("from") as usize, from);
        out.push(s.clone());
        match j.get("next") {
            None => return Some(out),
            Some(J::Num(n)) => {
                let n: usize = n.parse().unwrap();
                assert!(n > from, "no progress");
                assert!(!qsos(&j).is_empty());
                from = n;
            }
            o => panic!("{o:?}"),
        }
    }
}

/// The live contacts worked out straight from the entries: struck-out ones
/// left out, a dupe when an earlier live one (time, node, seq) has the same
/// call, band and mode.
fn expected<const N: usize>(log: &Log<N>) -> Vec<Q> {
    let voids: Vec<(u8, u32)> = log
        .entries()
        .filter_map(|e| match e.what {
            What::Void { node, seq } => Some((node, seq)),
            _ => None,
        })
        .collect();
    let live: Vec<(&Entry, Contact)> = log
        .entries()
        .filter_map(|e| match e.what {
            What::Contact(c) if !voids.contains(&(e.node, e.seq)) => Some((e, c)),
            _ => None,
        })
        .collect();
    live.iter()
        .map(|(e, c)| {
            let dupe = live.iter().any(|(o, oc)| {
                (oc.time, o.node, o.seq) < (c.time, e.node, e.seq)
                    && oc.call == c.call
                    && oc.mode == c.mode
                    && oc.band() == c.band()
            });
            let m = ["CW", "PH", "DG"][c.mode.code() as usize];
            let t = |b: &[u8]| String::from_utf8(b.to_vec()).unwrap();
            (
                e.node as u64,
                e.seq as u64,
                c.time as u64,
                c.khz as u64,
                m.to_string(),
                t(c.call.as_bytes()),
                t(c.class.as_bytes()),
                t(c.section.as_bytes()),
                u64::from(!dupe),
            )
        })
        .collect()
}

const WEB: &str = concat!(env!("CARGO_MANIFEST_DIR"), "/../../web/test/");

fn golden(name: &str, got: &[u8]) {
    let path = format!("{WEB}{name}");
    if std::env::var_os("FD_FEED_WRITE").is_some() {
        std::fs::write(&path, got).unwrap();
    }
    let want = std::fs::read(&path).unwrap();
    assert!(
        want == got,
        "{name} differs from the golden file:\n{}",
        String::from_utf8_lossy(got)
    );
}

#[test]
fn the_example_log_pages_cabrillo_and_adif_match_the_golden_files() {
    let log = example();
    let h = header();
    // Small pages, so the page's test joins several.
    let pages = all_pages(&log, &h, 260).unwrap();
    assert!(pages.len() >= 3, "{}", pages.len());
    let mut joined = Vec::new();
    for p in &pages {
        joined.extend(qsos(&parse(p).unwrap()));
    }
    assert_eq!(joined, expected(&*log));
    assert_eq!(joined.len(), 9, "10 contacts, one struck out");
    assert_eq!(joined.iter().filter(|q| q.8 == 0).count(), 1, "one dupe");
    golden(
        "fieldday_log_pages.txt",
        (pages.join("\n") + "\n").as_bytes(),
    );

    let first = parse(&pages[0]).unwrap();
    assert_eq!(first.u("v"), 1);
    assert_eq!(first.u("me"), 1);
    let club = first.get("club").unwrap();
    assert_eq!(
        (club.s("call"), club.s("class"), club.s("section")),
        ("N0CALL", "3A", "CT")
    );
    assert_eq!(club.get("natural"), Some(&J::Bool(false)));
    // Live and counting: K1ABC 20 CW, 40 PH; W1BAW/M 2m PH; K3ABC 40 CW;
    // K2XYZ 6 DG, 160 CW; N0CALL/7 70cm PH; K1ABC 10 DG = 2+1+1+2+2+2+1+2.
    let points = 13;
    assert_eq!(log.tally().points, points);
    assert_eq!(first.u("total"), points as u64 * 2 + 200);
    assert_eq!(first.u("entries"), 11);
    for p in &pages[1..] {
        assert_eq!(
            parse(p).unwrap().get("total"),
            None,
            "total on the first page only"
        );
    }

    let mut buf = vec![0u8; 1 << 16];
    let n = write_cabrillo(&*log, &h, &mut buf).unwrap();
    let cbr = &buf[..n];
    golden("fieldday.cbr", cbr);
    let text = std::str::from_utf8(cbr).unwrap();
    assert!(
        text.starts_with(
            "START-OF-LOG: 3.0\r\nCONTEST: ARRL-FD\r\nCALLSIGN: N0CALL\r\nLOCATION: CT\r\n"
        ),
        "{text}"
    );
    assert!(text.contains("CATEGORY-POWER: LOW\r\n"));
    assert!(text.contains(&format!("CLAIMED-SCORE: {}\r\n", points * 2 + 200)));
    assert!(text.ends_with("END-OF-LOG:\r\n"));
    let lines: Vec<&str> = text
        .split("\r\n")
        .filter(|l| l.starts_with("QSO:"))
        .collect();
    assert_eq!(
        lines.len(),
        joined.len(),
        "every live contact, dupes included"
    );
    assert_eq!(
        lines[0],
        "QSO: 14030 CW 2026-12-18 1213 N0CALL        3A CT K1ABC         2A CT"
    );
    assert!(
        lines
            .iter()
            .any(|l| l.starts_with("QSO:   144 PH ") && l.contains("W1BAW/M       1C WMA")),
        "{lines:?}"
    );
    assert!(lines.iter().any(|l| l.starts_with("QSO:    50 DG ")));
    // Just before and just after midnight UTC.
    assert!(lines
        .iter()
        .any(|l| l.contains(" 2026-12-18 2359 ") && l.contains("N0CALL/7")));
    assert!(lines
        .iter()
        .any(|l| l.starts_with("QSO: 28074 DG 2026-12-19 0000 ")));
    for l in &lines {
        assert_eq!(l.split_whitespace().count(), 11, "{l}");
    }

    let n = write_adif(&*log, &h, &mut buf).unwrap();
    let adi = &buf[..n];
    golden("fieldday.adi", adi);
    // Read back with the logbook's own reader: the same contacts.
    let mut r = logbook::adif::Reader::new(adi);
    let mut back = Vec::new();
    while let Some(q) = r.next_record() {
        back.push(q);
    }
    assert_eq!(back.len(), joined.len());
    for (q, want) in back.iter().zip(&joined) {
        assert_eq!(q.call.as_str(), want.5);
        assert_eq!(q.freq_hz as u64, want.3 * 1000);
        let (d, t) = date_time(want.2 as u32);
        assert_eq!((q.date, q.time), (d, t));
        assert_eq!(
            q.mode.as_str(),
            ["CW", "SSB", "DATA"][["CW", "PH", "DG"]
                .iter()
                .position(|m| *m == want.4)
                .unwrap()]
        );
    }
    assert_eq!(
        std::str::from_utf8(adi)
            .unwrap()
            .matches("<STATION_CALLSIGN:6>N0CALL")
            .count(),
        joined.len()
    );
}

#[test]
fn every_buffer_size_gives_whole_json_or_nothing_and_the_same_log() {
    let log = example();
    let h = header();
    let full = all_pages(&log, &h, 1 << 16).unwrap();
    assert_eq!(full.len(), 1);
    let want = expected(&*log);
    let full_len = full[0].len();
    let mut last_count = 0;
    for cap in 0..=full_len + 8 {
        let s = page(&log, &h, 0, cap);
        if s.is_empty() {
            assert!(cap < LOG_HEAD_MAX + QSO_MAX + 20, "{cap}");
            continue;
        }
        let j = parse(&s).unwrap_or_else(|| panic!("{cap}: {s}"));
        let n = qsos(&j).len();
        assert!(n >= 1 && n >= last_count, "{cap}");
        last_count = n;
        let mut joined = Vec::new();
        for p in all_pages(&log, &h, cap).unwrap() {
            joined.extend(qsos(&parse(&p).unwrap()));
        }
        assert_eq!(joined, want, "{cap}");
    }
    // A head and one contact always fit in LOG_HEAD_MAX + QSO_MAX + the end.
    assert!(!page(&log, &h, 0, LOG_HEAD_MAX + QSO_MAX + 20).is_empty());
    // From past the end: an empty, last page.
    let j = parse(&page(&log, &h, 999, 4096)).unwrap();
    assert!(qsos(&j).is_empty() && j.get("next").is_none());
    assert_eq!(j.u("from"), 11);
}

#[test]
fn the_widest_head_and_contact_fit_their_limits() {
    let mut log = Box::new(Log::<8>::new(255));
    // u32::MAX - 1 seconds, a huge kHz on no band is refused, so the widest
    // real kHz (23 cm), the longest texts.
    let ct = c(
        u32::MAX,
        1_300_000,
        Mode::Digital,
        "N0CALL/MM123",
        "99F",
        "WWWW",
    );
    log.take(Entry {
        node: 254,
        seq: u32::MAX,
        what: What::Contact(ct),
    })
    .ok();
    log.take(Entry {
        node: 254,
        seq: 1,
        what: What::Contact(ct),
    })
    .unwrap();
    let h = Header {
        utc: u32::MAX,
        setup: Setup {
            call: b"N0CALL/MM123",
            transmitters: 99,
            class: Class::F,
            section: b"WWWWWWWWWWWW",
            max_mw: u32::MAX,
            source: Source::Natural,
        },
        bonus: &[],
        heard: &[],
    };
    let s = page(&log, &h, 0, 1 << 12);
    let j = parse(&s).unwrap();
    let items = qsos(&j);
    assert_eq!(items.len(), 1);
    let item = s.find("[[").map(|k| s.len() - k - 1).unwrap();
    // The head: everything up to the first item, with every number at its
    // widest (utc, power, total, entries and from 10 digits each).
    let head_len = s.find("[[").unwrap() + 1;
    let slack =
        (10 - j.u("total").to_string().len()) + (10 - j.u("entries").to_string().len()) + (10 - 1);
    assert!(
        head_len + slack <= LOG_HEAD_MAX,
        "head {head_len} + {slack}"
    );
    // The item: node 254 -> 255, seq 1 -> 4294967295, khz 1300000 -> 10 digits.
    let item_widest = item - 2 /* "]}" */ + 1 /* leading comma */ + 9 + 3;
    assert!(item_widest <= QSO_MAX, "item {item_widest}");
}

#[test]
fn dates_match_a_day_by_day_count() {
    assert_eq!(date_time(0), (19700101, 0));
    assert_eq!(date_time(951_782_400), (20000229, 0));
    assert_eq!(date_time(1_797_638_399), (20261218, 235959));
    assert_eq!(date_time(u32::MAX), (21060207, 62815));
    // Every 1st of March and New Year from 1970 to 2105, counted day by day.
    let leap = |y: u32| y.is_multiple_of(4) && (!y.is_multiple_of(100) || y.is_multiple_of(400));
    let mut days = 0u32;
    for y in 1970..2106 {
        assert_eq!(date_time(days * 86_400).0, y * 10_000 + 101);
        let mar1 = days + 31 + if leap(y) { 29 } else { 28 };
        assert_eq!(
            date_time(mar1 * 86_400 - 1).0 % 100,
            if leap(y) { 29 } else { 28 }
        );
        assert_eq!(date_time(mar1 * 86_400 + 3661), (y * 10_000 + 301, 10101));
        days += if leap(y) { 366 } else { 365 };
    }
}
