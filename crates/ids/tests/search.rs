//! Round-trip tests: build an `IDS.BIN` with a made-up 1000-entry database
//! (invented IDs, callsigns, names and places) and check the picker's ID,
//! callsign and name searches, paging and sort order against an oracle; then
//! malformed-file safety.

mod common;
use common::{Builder, Call, Country, Expect, Name, Place, Rec};
use ids::{Info, OpenError, Page, Query, Reader, MAX_IDS, PAGE};

// ---- building the made-up database ----

fn countries() -> Vec<Country> {
    vec![
        Country {
            name: "USA".into(),
            prefixes: vec!["W1".into(), "K1".into(), "N1".into(), "AA".into()],
            states: vec!["RI".into(), "MA".into(), "CT".into(), "NH".into()],
            places: vec![
                (0, "Providence".into()),
                (1, "Boston".into()),
                (2, "Hartford".into()),
                (3, "Concord".into()),
                (0xFFFF, "Nowhere".into()),
            ],
        },
        Country {
            name: "Canada".into(),
            prefixes: vec!["VE1".into(), "VA3".into()],
            states: vec!["ON".into(), "QC".into()],
            places: vec![(0, "Toronto".into()), (1, "Montreal".into())],
        },
    ]
}

fn names() -> Vec<String> {
    vec![
        "JOHN SMITH".into(),
        "JANE DOE".into(),
        "BOB JONES".into(),
        "MARY SMITH".into(),
        "AL WREN".into(),
        "SUE PERKINS".into(),
        "TOM CLARK".into(),
        "EVE STONE".into(),
    ]
}

fn other_table() -> Vec<(u8, u32)> {
    // Places in Canada (country 1) and one in USA, reached only via FIELD_PLACE==1.
    vec![(1, 0), (1, 1), (0, 2)]
}

fn builder() -> Builder {
    Builder {
        records_per_block: 32,
        countries: countries(),
        names: names(),
        other: other_table(),
        prefix_map: vec![0u8; 1000], // every ID maps to country 0 (USA)
    }
}

fn gen_ids() -> Vec<u32> {
    // A few small IDs so an ID-prefix search exercises several decimal-length
    // ranges, then many 7-digit IDs.
    let mut ids: Vec<u32> = vec![
        31, 312, 3120, 31234, 5, 59, 590, 3100000, 3159999, 3101234, 9999999,
    ];
    let mut s: u64 = 0x1234_5678_9abc_def0;
    while ids.len() < 1000 {
        s = s
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        let v = 1_000_000 + (s >> 20) as u32 % 8_900_000; // 1_000_000 .. 9_899_999
        ids.push(v);
    }
    ids.sort_unstable();
    ids.dedup();
    ids.truncate(1000);
    ids
}

fn suffix(i: usize) -> String {
    let len = i % 5; // 0..=4
    let mut s = String::new();
    let mut v = i;
    for _ in 0..len {
        s.push((b'A' + (v % 26) as u8) as char);
        v /= 7;
    }
    s
}

fn records() -> Vec<Rec> {
    let inline_calls = ["W1AW", "W1BAW", "K1XYZ", "N1QRS", "AB1CD", "W2EF"];
    gen_ids()
        .into_iter()
        .enumerate()
        .map(|(i, id)| {
            let call = match i % 3 {
                0 => Call::Prefix {
                    country: 0,
                    prefix_idx: (i % 4) as u32,
                    suffix: suffix(i),
                },
                1 => Call::Inline(inline_calls[i % inline_calls.len()].into()),
                _ => Call::Inline(format!("KC1{}", (b'A' + (i % 26) as u8) as char)),
            };
            let name = if i % 2 == 0 {
                Name::Listed((i % 8) as u32)
            } else {
                Name::Inline(format!("OP NUMBER {i}"))
            };
            let place = match i % 4 {
                0 => Place::None,
                1 | 2 => Place::Country {
                    place_no: (i % 5) as u32,
                },
                _ => Place::Other {
                    idx: (i % 3) as u32,
                },
            };
            Rec {
                id,
                call,
                name,
                place,
            }
        })
        .collect()
}

// ---- oracle ----

fn ci_contains(hay: &str, needle: &str) -> bool {
    if needle.is_empty() {
        return false;
    }
    hay.to_ascii_uppercase()
        .contains(&needle.to_ascii_uppercase())
}

fn ci_starts(hay: &str, needle: &str) -> bool {
    hay.to_ascii_uppercase()
        .starts_with(&needle.to_ascii_uppercase())
}

/// Every expected match for a query, in ID order.
fn oracle(expects: &[Expect], q: Query) -> Vec<Expect> {
    expects
        .iter()
        .filter(|e| match q {
            Query::Id(s) => !s.is_empty() && e.id < MAX_IDS && e.id.to_string().starts_with(s),
            Query::Call(s) => !s.is_empty() && ci_starts(&e.callsign, s),
            Query::Name(s) => ci_contains(&e.name, s),
        })
        .cloned()
        .collect()
}

fn same(info: &Info, e: &Expect) {
    assert_eq!(info.id, e.id, "id");
    assert_eq!(
        info.callsign.as_str(),
        e.callsign,
        "callsign of id {}",
        e.id
    );
    assert_eq!(info.name.as_str(), e.name, "name of id {}", e.id);
    assert_eq!(info.city.as_str(), e.city, "city of id {}", e.id);
    assert_eq!(info.state.as_str(), e.state, "state of id {}", e.id);
    assert_eq!(info.country.as_str(), e.country, "country of id {}", e.id);
}

/// Walk every page of a query and check it reproduces the oracle exactly.
fn check_all_pages(reader: &mut Reader<&[u8]>, expects: &[Expect], q: Query) {
    let want = oracle(expects, q);
    let mut page = Page::default();
    let mut got: Vec<Info> = Vec::new();
    let mut p = 0u32;
    loop {
        reader.search(q, p, &mut page);
        assert_eq!(
            page.skipped as usize,
            (p as usize * PAGE).min(want.len()),
            "skipped, page {p}"
        );
        for info in page.results() {
            got.push(*info);
        }
        let more = page.more;
        if !more {
            break;
        }
        p += 1;
        assert!(p < 10_000, "runaway paging");
    }
    assert_eq!(got.len(), want.len(), "match count for {q:?}");
    for (info, e) in got.iter().zip(&want) {
        same(info, e);
    }
    // sorted by ID ascending (stable, the file's order)
    for w in got.windows(2) {
        assert!(
            w[0].id <= w[1].id,
            "not ascending: {} then {}",
            w[0].id,
            w[1].id
        );
    }
}

// ---- tests ----

#[test]
fn id_prefix_search_matches_the_oracle_across_pages() {
    let (file, expects) = builder().build(&records());
    let mut r = Reader::open(&file[..]).expect("open");
    for q in ["3", "31", "310", "9", "1", "312", "99999999"] {
        check_all_pages(&mut r, &expects, Query::Id(q));
    }
    // A prefix that matches several decimal lengths must come out ascending.
    let want = oracle(&expects, Query::Id("31"));
    assert!(
        want.len() >= 4,
        "expected several '31' matches, got {}",
        want.len()
    );
}

#[test]
fn callsign_prefix_search_matches_the_oracle() {
    let (file, expects) = builder().build(&records());
    let mut r = Reader::open(&file[..]).expect("open");
    for q in ["W", "W1", "K1", "N1", "KC1", "AA", "W1BAW", "ZZ"] {
        check_all_pages(&mut r, &expects, Query::Call(q));
    }
    assert!(
        !oracle(&expects, Query::Call("W1")).is_empty(),
        "need some W1 calls"
    );
}

#[test]
fn name_search_matches_the_oracle() {
    let (file, expects) = builder().build(&records());
    let mut r = Reader::open(&file[..]).expect("open");
    for q in ["SMITH", "smith", "OP NUMBER", "DOE", "jones", "zzz"] {
        check_all_pages(&mut r, &expects, Query::Name(q));
    }
    assert!(
        oracle(&expects, Query::Name("smith")).len() >= 2,
        "need several SMITH names"
    );
}

#[test]
fn paging_boundaries() {
    let (file, expects) = builder().build(&records());
    let mut r = Reader::open(&file[..]).expect("open");
    let q = Query::Call("W"); // a sizeable result set
    let want = oracle(&expects, q);
    assert!(
        want.len() > PAGE * 2,
        "need several pages, got {}",
        want.len()
    );
    let last_page = (want.len() - 1) / PAGE;

    let mut page = Page::default();

    // page 0
    r.search(q, 0, &mut page);
    assert_eq!(page.count, PAGE.min(want.len()));
    assert_eq!(page.skipped, 0);
    assert!(page.more);

    // last (possibly partial) page
    r.search(q, last_page as u32, &mut page);
    let on_last = want.len() - last_page * PAGE;
    assert_eq!(page.count, on_last);
    assert_eq!(page.skipped as usize, last_page * PAGE);
    assert!(!page.more, "no page after the last");
    same(&page.items[page.count - 1], want.last().unwrap());

    // one past the end
    r.search(q, last_page as u32 + 1, &mut page);
    assert_eq!(page.count, 0);
    assert!(!page.more);
    assert_eq!(page.skipped as usize, want.len());

    // far past the end
    r.search(q, 9999, &mut page);
    assert_eq!(page.count, 0);
    assert!(!page.more);
}

#[test]
fn empty_and_rejected_queries_return_nothing() {
    let (file, _) = builder().build(&records());
    let mut r = Reader::open(&file[..]).expect("open");
    let mut page = Page::default();
    for q in [
        Query::Id(""),
        Query::Call(""),
        Query::Name(""),
        Query::Id("0"),
        Query::Id("abc"),
    ] {
        r.search(q, 0, &mut page);
        assert_eq!(page.count, 0, "{q:?} should match nothing");
        assert!(!page.more);
        assert_eq!(page.skipped, 0);
    }
    // A query that genuinely has no match.
    r.search(Query::Call("QQQ"), 0, &mut page);
    assert_eq!(page.count, 0);
    assert!(!page.more);
}

#[test]
fn stable_sort_is_by_ascending_id() {
    let (file, expects) = builder().build(&records());
    let mut r = Reader::open(&file[..]).expect("open");
    // All three kinds come out in ascending-ID order (the file order).
    for q in [Query::Id("3"), Query::Call("W"), Query::Name("SMITH")] {
        let want = oracle(&expects, q);
        let mut all: Vec<u32> = Vec::new();
        let mut page = Page::default();
        let mut p = 0;
        loop {
            r.search(q, p, &mut page);
            all.extend(page.results().iter().map(|i| i.id));
            if !page.more {
                break;
            }
            p += 1;
        }
        let mut sorted = all.clone();
        sorted.sort_unstable();
        assert_eq!(all, sorted, "{q:?} not ascending");
        assert_eq!(all, want.iter().map(|e| e.id).collect::<Vec<_>>());
    }
}

#[test]
fn carried_call_and_place_within_a_block() {
    // One block; record 1 repeats record 0's callsign, record 2 carries
    // record 1's place (a None after a Country place).
    let recs = vec![
        Rec {
            id: 3_100_001,
            call: Call::Inline("W1BAW".into()),
            name: Name::Listed(0),
            place: Place::Country { place_no: 1 }, // Boston / MA
        },
        Rec {
            id: 3_100_002,
            call: Call::Carry, // same as W1BAW
            name: Name::Inline("SECOND OP".into()),
            place: Place::None, // carries Boston / MA
        },
        Rec {
            id: 3_100_003,
            call: Call::Prefix {
                country: 0,
                prefix_idx: 0,
                suffix: "XYZ".into(),
            }, // W1XYZ
            name: Name::Listed(2),
            place: Place::Other { idx: 0 }, // Canada / Toronto
        },
    ];
    let b = Builder {
        records_per_block: 100,
        ..builder()
    };
    let (file, expects) = b.build(&recs);
    let mut r = Reader::open(&file[..]).expect("open");

    // The carried call: search W1BAW finds both of the first two.
    let want = oracle(&expects, Query::Call("W1BAW"));
    assert_eq!(want.len(), 2);
    let mut page = Page::default();
    r.search(Query::Call("W1BAW"), 0, &mut page);
    assert_eq!(page.count, 2);
    same(&page.items[0], &expects[0]);
    same(&page.items[1], &expects[1]);
    // The carried place landed on record 1.
    assert_eq!(page.items[1].city.as_str(), "Boston");
    assert_eq!(page.items[1].state.as_str(), "MA");
    assert_eq!(page.items[1].country.as_str(), "USA");

    // The other-table place (a second country) on record 2.
    r.search(Query::Id("3100003"), 0, &mut page);
    assert_eq!(page.count, 1);
    assert_eq!(page.items[0].callsign.as_str(), "W1XYZ");
    assert_eq!(page.items[0].city.as_str(), "Toronto");
    assert_eq!(page.items[0].country.as_str(), "Canada");
}

// ---- the ID search uses the block index, not a full scan ----

use std::cell::Cell;

/// A source that counts how many times the reader reads from the file.
struct Counting<'a> {
    data: &'a [u8],
    reads: &'a Cell<usize>,
}

impl ids::Source for Counting<'_> {
    fn len(&self) -> u32 {
        self.data.len() as u32
    }
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> usize {
        self.reads.set(self.reads.get() + 1);
        let mut s: &[u8] = self.data;
        ids::Source::read(&mut s, offset, buf)
    }
}

fn many_records(n: usize) -> Vec<Rec> {
    let base = records();
    // Repeat the pattern up to n, with fresh ascending IDs.
    let mut s: u64 = 0xabcd_ef01_2345_6789;
    let mut ids: Vec<u32> = Vec::new();
    while ids.len() < n {
        s = s
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        ids.push(1_000_000 + (s >> 20) as u32 % 8_900_000);
    }
    ids.sort_unstable();
    ids.dedup();
    ids.truncate(n);
    ids.into_iter()
        .enumerate()
        .map(|(i, id)| {
            let b = &base[i % base.len()];
            Rec {
                id,
                call: b.call.clone(),
                name: b.name.clone(),
                place: b.place.clone(),
            }
        })
        .collect()
}

#[test]
fn id_search_reads_far_fewer_sectors_than_a_full_scan() {
    let (file, _) = builder().build(&many_records(16000));
    let reads = Cell::new(0);

    // An ID-prefix search touches only the blocks a narrow range covers.
    let mut r = Reader::open(Counting {
        data: &file,
        reads: &reads,
    })
    .expect("open");
    let mut page = Page::default();
    reads.set(0);
    r.search(Query::Id("312"), 0, &mut page);
    let id_reads = reads.get();

    // A callsign search has no index, so a query that matches nothing reads
    // the whole database (it cannot stop early).
    let mut r = Reader::open(Counting {
        data: &file,
        reads: &reads,
    })
    .expect("open");
    reads.set(0);
    r.search(Query::Call("ZZZZ"), 0, &mut page);
    let scan_reads = reads.get();

    assert!(
        id_reads * 5 < scan_reads,
        "ID search should use the block index: {id_reads} reads vs full scan {scan_reads}"
    );
    assert!(id_reads < 300, "ID search read too much: {id_reads}");
}

// ---- open-time validation and malformed files ----

#[test]
fn open_rejects_bad_headers() {
    let (good, _) = builder().build(&records());

    assert_eq!(Reader::open(&[][..]).err(), Some(OpenError::Short));
    assert_eq!(Reader::open(&[0u8; 100][..]).err(), Some(OpenError::Short));

    let mut bad = good.clone();
    bad[0] = b'X';
    assert_eq!(Reader::open(&bad[..]).err(), Some(OpenError::Magic));

    let mut bad = good.clone();
    bad[4] = 2;
    assert_eq!(Reader::open(&bad[..]).err(), Some(OpenError::Version));

    let mut bad = good.clone();
    bad[8..12].copy_from_slice(&0u32.to_le_bytes()); // records = 0
    assert_eq!(Reader::open(&bad[..]).err(), Some(OpenError::Header));

    let mut bad = good.clone();
    bad[56] = 25; // a class width over 24
    assert_eq!(Reader::open(&bad[..]).err(), Some(OpenError::Header));

    let mut bad = good.clone();
    bad[24..28].copy_from_slice(&u32::MAX.to_le_bytes()); // size past the file
    assert_eq!(Reader::open(&bad[..]).err(), Some(OpenError::Header));

    // A good file still opens.
    assert!(Reader::open(&good[..]).is_ok());
}

#[test]
fn truncated_file_never_panics_and_degrades() {
    let (good, _) = builder().build(&records());
    // Cut the file at many points; opening may fail, but searching whatever
    // opened must never panic and must terminate.
    for cut in (0..good.len()).step_by(97) {
        if let Ok(mut r) = Reader::open(&good[..cut]) {
            let mut page = Page::default();
            for q in [
                Query::Id("3"),
                Query::Call("W"),
                Query::Name("A"),
                Query::Id("31"),
            ] {
                let mut p = 0;
                loop {
                    r.search(q, p, &mut page);
                    if !page.more || p > 2000 {
                        break;
                    }
                    p += 1;
                }
            }
        }
    }
}

#[test]
fn corrupt_bytes_never_panic() {
    let (good, _) = builder().build(&records());
    let mut s: u64 = 0xdead_beef_0000_0001;
    for _ in 0..400 {
        let mut f = good.clone();
        // flip a handful of random bytes
        for _ in 0..8 {
            s = s
                .wrapping_mul(6364136223846793005)
                .wrapping_add(1442695040888963407);
            let pos = (s >> 11) as usize % f.len();
            s = s
                .wrapping_mul(6364136223846793005)
                .wrapping_add(1442695040888963407);
            f[pos] ^= (s >> 33) as u8;
        }
        if let Ok(mut r) = Reader::open(&f[..]) {
            let mut page = Page::default();
            for q in [Query::Id("31"), Query::Call("K1"), Query::Name("SMITH")] {
                let mut p = 0;
                loop {
                    r.search(q, p, &mut page);
                    if !page.more || p > 2000 {
                        break;
                    }
                    p += 1;
                }
            }
        }
    }
}
