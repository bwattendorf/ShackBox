//! "Worked before?": the Bloom filter never says a false "no", and the
//! sorted call table's answer equals a plain scan.

use logbook::record::ModeClass;
use logbook::worked::{CallFilter, CallTable, Entry, Worked, ENTRY, PER_SECTOR, SECTOR};

// A unique call string per seed (shape does not matter here; the filter
// and the table only hash the bytes). Injective, so "added" and
// "not added" call sets never overlap.
fn call(i: u32) -> Vec<u8> {
    format!("K{i}").into_bytes()
}

fn xorshift(state: &mut u64) -> u64 {
    *state ^= *state << 13;
    *state ^= *state >> 7;
    *state ^= *state << 17;
    *state
}

#[test]
fn the_filter_never_says_a_false_no() {
    // 25,000 calls into 32 kB: every one must read back as "maybe".
    let mut bits = vec![0u8; 32 * 1024];
    let mut f = CallFilter::new(&mut bits);
    let n = 25_000u32;
    for i in 0..n {
        f.add(&call(i));
    }
    for i in 0..n {
        assert!(f.maybe(&call(i)), "false no for a worked call");
    }
    // False-positive rate on calls that were not added: target under 1 %.
    let mut false_pos = 0u32;
    let tries = 20_000u32;
    for i in n..n + tries {
        if f.maybe(&call(i)) {
            false_pos += 1;
        }
    }
    let pct = false_pos as f64 / tries as f64 * 100.0;
    assert!(pct < 1.0, "false-positive rate {pct:.2}% is over 1%");
}

#[test]
fn an_empty_filter_says_no_to_everything() {
    let mut bits = vec![0u8; 4096];
    let f = CallFilter::new(&mut bits);
    for i in 0..1000 {
        assert!(!f.maybe(&call(i)));
    }
}

#[test]
fn the_table_equals_a_plain_scan() {
    // Build a worked set: call -> which (band, class) it was worked on.
    let mut state = 0xDEAD_BEEF_1234_5678u64;
    let worked_count = 5_000u32;
    let mut truth: Vec<(Vec<u8>, Worked)> = Vec::new();
    let mut seen = std::collections::HashMap::new();
    let mut i = 0u32;
    while truth.len() < worked_count as usize {
        let c = call(i);
        i += 1;
        if seen.contains_key(&c) {
            continue;
        }
        let mut w = Worked::new();
        // One to three band/class marks per call.
        let marks = 1 + (xorshift(&mut state) % 3);
        for _ in 0..marks {
            let band = (xorshift(&mut state) % logbook::band::COUNT as u64) as u8;
            let class = match xorshift(&mut state) % 4 {
                0 => ModeClass::Cw,
                1 => ModeClass::Phone,
                2 => ModeClass::Image,
                _ => ModeClass::Data,
            };
            w.set(band, class);
        }
        seen.insert(c.clone(), w);
        truth.push((c, w));
    }

    // Sort entries by hash (the table is sorted); the deterministic set must
    // have no hash clash, or "equals a plain scan" could not hold exactly.
    let mut entries: Vec<Entry> = truth.iter().map(|(c, w)| Entry::of(c, *w)).collect();
    entries.sort_by_key(|e| e.hash);
    for w in entries.windows(2) {
        assert_ne!(w[0].hash, w[1].hash, "hash clash in the test set");
    }

    // The table bytes on the "card".
    let mut card: Vec<u8> = Vec::new();
    for e in &entries {
        card.extend_from_slice(&e.to_bytes());
    }
    // Pad to a whole number of sectors (a real file would be sector-sized).
    while !card.len().is_multiple_of(SECTOR) {
        card.push(0);
    }
    let table = CallTable::new(entries.len());
    assert_eq!(table.len(), entries.len());
    assert_eq!(PER_SECTOR, SECTOR / ENTRY);

    let read = |s: usize, out: &mut [u8; SECTOR]| -> bool {
        match card.get(s * SECTOR..s * SECTOR + SECTOR) {
            Some(src) => {
                out.copy_from_slice(src);
                true
            }
            None => false,
        }
    };

    // Query 5,000 calls, a mix of worked and not-worked, and compare the
    // table's answer to a plain scan of the truth.
    let mut sector = [0u8; SECTOR];
    for q in 0..5_000u32 {
        // Half from the worked set, half very likely not worked.
        let c = if q.is_multiple_of(2) {
            truth[(q as usize / 2) % truth.len()].0.clone()
        } else {
            call(1_000_000 + q)
        };
        let scan = seen.get(&c).copied();
        let got = table.find(&c, &mut sector, read);
        assert_eq!(got, scan, "table disagrees with the scan for {c:?}");
    }

    // A read error gives None, never a panic.
    let fail = |_s: usize, _o: &mut [u8; SECTOR]| false;
    assert_eq!(table.find(&truth[0].0, &mut sector, fail), None);
}

#[test]
fn an_entry_round_trips_and_the_bitmap_works() {
    let mut w = Worked::new();
    assert!(!w.any());
    let b20 = logbook::band::id(b"20M");
    let b40 = logbook::band::id(b"40M");
    w.set(b20, ModeClass::Cw);
    w.set(b40, ModeClass::Phone);
    assert!(w.has(b20, ModeClass::Cw));
    assert!(w.has(b40, ModeClass::Phone));
    assert!(!w.has(b20, ModeClass::Phone));
    assert!(!w.has(b40, ModeClass::Cw));
    assert!(w.any());
    let e = Entry::of(b"K1ABC", w);
    assert_eq!(Entry::from_bytes(&e.to_bytes()), e);
}
