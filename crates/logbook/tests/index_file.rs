//! The search index: an entry per record, a builder, and a checker that
//! refuses a stale or short file.

use logbook::index::{check, entry, Bad, Builder, IndexEntry, ENTRY_LEN, HEADER_LEN};
use logbook::journal::{write_record, MAX_RECORD};
use logbook::record::{Record, CONF_CARD, CONF_LOTW};

fn make(i: u32) -> Record {
    let mut r = Record::new();
    r.id = i + 1;
    r.rev = 0;
    r.deleted = i.is_multiple_of(50);
    let call = [
        b'K',
        b'A' + (i % 26) as u8,
        b'0' + (i % 10) as u8,
        b'X',
        b'Y',
    ];
    r.call.set_upper(&call);
    r.date = 20260101 + (i % 300);
    r.time = 10000 * (i % 24) + 100 * (i % 60) + (i % 60);
    r.set_freq(14_000_000 + 1_000 * (i % 300));
    r.mode.set_upper(match i % 4 {
        0 => b"CW",
        1 => b"FT8",
        2 => b"SSB",
        _ => b"FM",
    });
    if i.is_multiple_of(2) {
        r.conf |= CONF_CARD;
    }
    if i.is_multiple_of(3) {
        r.conf |= CONF_LOTW;
    }
    r
}

// Build the journal and the index entry-by-entry as records are "logged".
fn journal_and_index(n: u32) -> (Vec<u8>, Vec<u8>, Vec<IndexEntry>) {
    let mut journal = Vec::new();
    let mut idx = vec![0u8; HEADER_LEN + n as usize * ENTRY_LEN];
    let mut b = Builder::new(&mut idx);
    let mut entries = Vec::new();
    let mut line = [0u8; MAX_RECORD];
    for i in 0..n {
        let r = make(i);
        let offset = journal.len() as u32;
        let len = write_record(&r, &mut line).unwrap();
        journal.extend_from_slice(&line[..len]);
        let e = IndexEntry::of(&r, offset);
        entries.push(e);
        assert!(b.push(e));
    }
    let total = b.finish().unwrap();
    idx.truncate(total);
    (journal, idx, entries)
}

#[test]
fn an_entry_round_trips_through_its_bytes() {
    let mut r = Record::new();
    r.call.set_upper(b"K1ABC");
    r.date = 20261225;
    r.time = 183042;
    r.set_freq(14_074_000);
    r.mode.set_upper(b"FT8");
    r.deleted = true;
    r.conf = CONF_CARD | CONF_LOTW;
    let e = IndexEntry::of(&r, 12_345);
    assert_eq!(IndexEntry::from_bytes(&e.to_bytes()), e);
    assert_eq!(e.offset, 12_345);
    assert_eq!(e.date, 20261225);
    assert_eq!(e.minute, 18 * 60 + 30);
    assert!(e.deleted && e.conf_card && e.conf_lotw && !e.conf_eqsl);
    assert_eq!(e.band, logbook::band::id(b"20M"));
}

#[test]
fn a_bad_clock_has_no_minute() {
    let mut r = Record::new();
    r.call.set_upper(b"K1ABC");
    r.time = 995959; // not a real time
    let e = IndexEntry::of(&r, 0);
    assert_eq!(e.minute, 0xFFFF);
}

#[test]
fn step_by_step_equals_a_rebuild() {
    let (_journal, idx_step, entries) = journal_and_index(500);

    // Rebuild from the same entries all at once.
    let mut idx_rebuild = vec![0u8; HEADER_LEN + entries.len() * ENTRY_LEN];
    let mut b = Builder::new(&mut idx_rebuild);
    for e in &entries {
        assert!(b.push(*e));
    }
    let total = b.finish().unwrap();
    idx_rebuild.truncate(total);

    assert_eq!(idx_step, idx_rebuild, "the two builds differ");

    // The checker accepts it against the right count and hands back entries.
    let got = check(&idx_step, 500).expect("fresh index is good");
    assert_eq!(got.len(), 500 * ENTRY_LEN);
    for (i, want) in entries.iter().enumerate() {
        assert_eq!(entry(got, i), Some(*want), "entry {i}");
    }
}

#[test]
fn a_stale_or_broken_index_is_refused() {
    let (_j, idx, _e) = journal_and_index(100);
    assert!(check(&idx, 100).is_ok());

    // The log grew (or shrank): the count no longer matches -> stale.
    assert_eq!(check(&idx, 101), Err(Bad::Stale));
    assert_eq!(check(&idx, 99), Err(Bad::Stale));

    // A byte of an entry flipped: the CRC no longer matches.
    let mut bad = idx.clone();
    bad[HEADER_LEN + 3] ^= 1;
    assert_eq!(check(&bad, 100), Err(Bad::Crc));

    // Truncated: shorter than the header says.
    let mut short = idx.clone();
    short.truncate(idx.len() - 1);
    assert_eq!(check(&short, 100), Err(Bad::Short));

    // Not an index file.
    assert_eq!(check(b"not an index at all!!", 0), Err(Bad::NotIndex));
    assert_eq!(check(b"SB", 0), Err(Bad::NotIndex));

    // An empty index (0 records) is fine against 0.
    let mut empty = vec![0u8; HEADER_LEN];
    let total = Builder::new(&mut empty).finish().unwrap();
    assert_eq!(total, HEADER_LEN);
    assert_eq!(check(&empty, 0).map(<[u8]>::len), Ok(0));
}
