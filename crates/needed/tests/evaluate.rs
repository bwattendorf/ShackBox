//! Row 38 (a guessed state is "maybe new", never "new"), and the store and
//! evaluate cases: save/load round-trips, a full store, the flag priority,
//! worked turning to confirmed, and 10,000 random candidates never panic.

use needed::evaluate::{Candidate, Flag, On};
use needed::rule::Award::*;
use needed::store::Needed;
use needed::{AwardQso, AwardStatus, Contact, QSL_EQSL, QSL_LOTW};

const USA: u16 = 291;
const GERMANY: u16 = 230;

fn q(call: &[u8], band: &[u8], mode: &[u8]) -> AwardQso {
    let mut a = AwardQso::new();
    a.base.call.set_upper(call);
    a.base.band.set_upper(band);
    a.base.mode.set_upper(mode);
    a.base.date = 20261102;
    a.base.time = 12_00_00;
    a.qsl = QSL_LOTW;
    a
}

// Row 38: state not known, grid FN31 shared by two states.
#[test]
fn row38_maybe_state() {
    let mut a = q(b"K1ABC", b"20M", b"FT8");
    a.dxcc = USA;
    a.base.grid.set_upper(b"FN31"); // no state field
    let store = Needed::new();
    let maybe = [*b"CT", *b"NY"];
    let cand = Candidate {
        c: Contact::new(&a),
        state_sure: false,
        maybe_states: &maybe,
        wanted: false,
    };
    let mut on = On::none();
    on.set(WasMixed, true);
    let out = store.evaluate(&cand, &on);
    assert_eq!(out.flag, Flag::MaybeState);
    assert_eq!(out.maybe_states, 2);
    // never the definite "new state" flag
    assert_ne!(out.flag, Flag::NewState);
}

#[test]
fn store_round_trip() {
    let mut s = Needed::new();
    s.log_id = 42;
    for (call, band, mode, dxcc, st) in [
        (
            b"DL1ABC".as_slice(),
            b"20M".as_slice(),
            b"SSB".as_slice(),
            GERMANY,
            b"".as_slice(),
        ),
        (b"K1ABC", b"40M", b"CW", USA, b"CA"),
        (b"W5ABC", b"6M", b"FT8", USA, b"TX"),
    ] {
        let mut a = q(call, band, mode);
        a.dxcc = dxcc;
        a.state.set_upper(st);
        a.cont.set_upper(b"EU");
        a.base.grid.set_upper(b"EM12");
        s.add(&Contact::new(&a));
    }
    let mut buf = [0u8; 64 * 1024];
    let n = s.save(&mut buf).expect("fits");
    let mut t = Needed::new();
    assert!(t.load(&buf[..n]));
    assert_eq!(t.log_id, 42);
    // saving the loaded copy gives the same bytes
    let mut buf2 = [0u8; 64 * 1024];
    let n2 = t.save(&mut buf2).expect("fits");
    assert_eq!(&buf[..n], &buf2[..n2]);
}

#[test]
fn damaged_or_stale_store_is_refused() {
    let mut s = Needed::new();
    s.log_id = 7;
    let mut a = q(b"K1ABC", b"20M", b"FT8");
    a.dxcc = USA;
    a.state.set_upper(b"CA");
    s.add(&Contact::new(&a));
    let mut buf = [0u8; 64 * 1024];
    let n = s.save(&mut buf).unwrap();

    // a flipped byte fails the CRC; the store is left unchanged
    let mut bad = buf;
    bad[20] ^= 0xFF;
    let mut t = Needed::new();
    t.log_id = 99;
    assert!(!t.load(&bad[..n]));
    assert_eq!(t.log_id, 99); // unchanged
                              // a truncated buffer is refused too
    assert!(!t.load(&buf[..10]));
    // the clean buffer loads
    assert!(t.load(&buf[..n]));
    assert_eq!(t.log_id, 7);
}

#[test]
fn full_store_never_says_a_false_new() {
    let mut s = Needed::new();
    // fill the VUCC grid list past capacity with distinct grids on 2 m
    let mut added_grid = None;
    for i in 0..(needed::store::VUCC_CAP + 50) {
        let mut a = q(b"K1ABC", b"2M", b"SSB");
        a.dxcc = USA;
        let g = awards::tracker::grid_text((i % 32400) as u16);
        a.base.grid.set_upper(&g);
        if i == 0 {
            added_grid = Some(g);
        }
        s.add(&Contact::new(&a));
    }
    assert!(s.full != 0, "store should mark itself full");
    let mut on = On::none();
    on.set(Vucc, true);
    // a grid that overflowed (was never stored) must not read as New
    let mut unknown = q(b"K1ABC", b"2M", b"SSB");
    unknown.dxcc = USA;
    unknown.base.grid.set_upper(b"RR99");
    assert_ne!(s.status(&Contact::new(&unknown), Vucc), AwardStatus::New);
    // a grid that was stored still reads as present (not New)
    let g = added_grid.unwrap();
    let mut known = q(b"K1ABC", b"2M", b"SSB");
    known.dxcc = USA;
    known.base.grid.set_upper(&g);
    assert_ne!(s.status(&Contact::new(&known), Vucc), AwardStatus::New);
}

#[test]
fn flag_priority_and_more_count() {
    let store = Needed::new(); // everything empty -> everything new
    let mut a = q(b"K1ABC", b"20M", b"FT8");
    a.dxcc = USA;
    a.state.set_upper(b"CA");
    let on = On::all();
    let out = store.evaluate(&Candidate::new(Contact::new(&a)), &on);
    // the highest-priority new flag is a new entity
    assert_eq!(out.flag, Flag::NewEntity);
    // a new state also applies, so there is at least one more
    assert!(out.more >= 1);
}

#[test]
fn worked_turns_to_confirmed_only_by_an_accepted_confirmation() {
    let mut s = Needed::new();
    let mut eqsl = q(b"DL1ABC", b"20M", b"SSB");
    eqsl.dxcc = GERMANY;
    eqsl.cont.set_upper(b"EU");
    eqsl.qsl = QSL_EQSL; // DXCC does not accept eQSL
    s.add(&Contact::new(&eqsl));
    // worked on this band and mode, but not confirmed
    assert_eq!(
        s.status(&Contact::new(&eqsl), DxccMixed),
        AwardStatus::WorkedNotConfirmed
    );
    // now an LoTW contact for the same entity/band/mode confirms it
    let mut lotw = eqsl;
    lotw.qsl = QSL_LOTW;
    s.add(&Contact::new(&lotw));
    assert_eq!(
        s.status(&Contact::new(&lotw), DxccMixed),
        AwardStatus::Confirmed
    );
}

#[test]
fn ten_thousand_random_candidates_never_panic() {
    let mut s = Box::new(Needed::new());
    let on = On::all();
    let mut seed: u64 = 0x1234_5678_9abc_def0;
    let mut next = || {
        seed = seed
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        (seed >> 33) as u32
    };
    for _ in 0..10_000 {
        let mut a = AwardQso::new();
        let r = next();
        let call = [
            b'A' + (r % 26) as u8,
            b'0' + (next() % 10) as u8,
            b'A' + (next() % 26) as u8,
            b'B' + (next() % 26) as u8,
        ];
        a.base.call.set_upper(&call);
        a.base.date = 19400000 + (next() % 1_000_000);
        a.base.time = next() % 300_000;
        a.base.band.set_upper(
            awards::band::NAMES[(next() as usize) % awards::band::NAMES.len()].as_bytes(),
        );
        let modes: [&[u8]; 6] = [b"CW", b"SSB", b"FT8", b"DMR", b"SSTV", b"RTTY"];
        a.base
            .mode
            .set_upper(modes[(next() as usize) % modes.len()]);
        a.dxcc = (next() % 530) as u16;
        a.cqz = (next() % 45) as u8;
        a.state
            .set_upper(&[b'A' + (next() % 30) as u8, b'A' + (next() % 30) as u8]);
        a.cont
            .set_upper(&[b'A' + (next() % 26) as u8, b'A' + (next() % 26) as u8]);
        let g = awards::tracker::grid_text((next() % 40000) as u16);
        a.base.grid.set_upper(&g);
        let props: [&[u8]; 4] = [b"", b"RPT", b"SAT", b"INTERNET"];
        a.prop.set_upper(props[(next() as usize) % props.len()]);
        a.qsl = (next() % 8) as u8;
        if next() % 3 == 0 {
            a.pota.set_upper(b"US-1234");
        }
        if next() % 5 == 0 {
            a.iota.set_upper(b"NA-001");
        }
        let c = Contact::new(&a);
        // classify every rule, record, and evaluate: none may panic
        for rule in needed::RULES.iter() {
            let _ = needed::classify(&c, rule, needed::Credit::Worked);
        }
        s.add(&c);
        let _ = s.evaluate(&Candidate::new(c), &on);
    }
    // a final save must stay within the stated bound
    let mut buf = vec![0u8; Needed::max_bytes()];
    assert!(s.save(&mut buf).is_some());
}

#[test]
fn a_load_replaces_everything_and_a_count_past_capacity_changes_nothing() {
    use needed::store::crc32;
    let mut buf = [0u8; 64 * 1024];
    let n = Needed::new().save(&mut buf).unwrap();
    let mut t = Needed::new();
    t.log_id = 5;
    let mut a = q(b"K1ABC", b"20M", b"FT8");
    a.dxcc = USA;
    a.state.set_upper(b"CA");
    t.add(&Contact::new(&a));
    let mut before = [0u8; 64 * 1024];
    let b = t.save(&mut before).unwrap();
    // each list's count (the last ten bytes before the CRC), one at a time
    // past its capacity, with a good CRC: refused, and nothing changed
    for i in 0..5 {
        let mut bad = buf;
        bad[n - 14 + 2 * i..n - 12 + 2 * i].copy_from_slice(&5000u16.to_le_bytes());
        let crc = crc32(&bad[..n - 4]);
        bad[n - 4..n].copy_from_slice(&crc.to_le_bytes());
        assert!(!t.load(&bad[..n]), "list {i}");
        let mut after = [0u8; 64 * 1024];
        assert_eq!(t.save(&mut after), Some(b));
        assert_eq!(before[..b], after[..b]);
    }
    // an empty store loaded over it leaves nothing of the old one
    assert!(t.load(&buf[..n]));
    let mut after = [0u8; 64 * 1024];
    assert_eq!(t.save(&mut after), Some(n));
    assert_eq!(buf[..n], after[..n]);
}

/// 128 prefixes used to be the end of every list's marks: one overflow bit
/// for all of them, set by the first few hundred contacts.
#[test]
fn a_full_list_silences_itself_and_no_other() {
    let mut s = Box::new(Needed::new());
    s.log_sum = 0x1234_5678;
    for i in 0..needed::store::PFX_CAP + 40 {
        let (x, y, d) = (i / 260 % 26, i / 10 % 26, i % 10);
        let call = [b'A' + x as u8, b'A' + y as u8, b'0' + d as u8, b'A', b'B'];
        s.add(&Contact::new(&q(&call, b"20M", b"FT8")));
        if i == 500 {
            assert_eq!(s.full, 0, "500 prefixes fit");
        }
    }
    assert_eq!(s.full, needed::store::FULL_PFX);
    let mut a = q(b"N0AAA", b"2M", b"SSB");
    a.base.grid.set_upper(b"EM12");
    a.pota.set_upper(b"US-1234");
    let mut buf = vec![0u8; Needed::max_bytes()];
    let n = s.save(&mut buf).expect("fits");
    let mut t = Box::new(Needed::new());
    assert!(t.load(&buf[..n]));
    assert_eq!((t.full, t.log_sum), (s.full, 0x1234_5678));
    for s in [&s, &t] {
        assert_ne!(s.status(&Contact::new(&a), Wpx), AwardStatus::New);
        assert_eq!(s.status(&Contact::new(&a), Vucc), AwardStatus::New);
        assert_eq!(s.status(&Contact::new(&a), PotaHunter), AwardStatus::New);
    }
}
