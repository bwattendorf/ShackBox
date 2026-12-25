//! Import matching and confirmation merge (point 6), and the revision
//! resolver and stream tidy (point 9).

use logbook::journal::{write_record, JournalReader, MAX_RECORD};
use logbook::merge::{file_is_lotw, keep, merge_confirmations, Resolver, Slot, Trust};
use logbook::record::{Record, CONF_CARD, CONF_EQSL, CONF_LOTW};

fn contact(id: u32, call: &[u8], date: u32, time: u32, hz: u32, mode: &[u8]) -> Record {
    let mut r = Record::new();
    r.id = id;
    r.call.set_upper(call);
    r.date = date;
    r.time = time;
    r.set_freq(hz);
    r.mode.set_upper(mode);
    r
}

// ---- import matching + confirmation merge (point 6) ----

#[test]
fn a_match_needs_call_band_class_and_time() {
    let base = contact(1, b"K1ABC", 20261225, 120000, 14_074_000, b"FT8");
    // Same contact within 30 minutes: matches.
    let near = contact(0, b"K1ABC", 20261225, 122000, 14_076_000, b"FT8");
    assert!(base.same_import(&near));
    // Over 30 minutes: no.
    let far = contact(0, b"K1ABC", 20261225, 123500, 14_074_000, b"FT8");
    assert!(!base.same_import(&far));
    // Different call, band, or mode class: no.
    assert!(!base.same_import(&contact(0, b"K2XYZ", 20261225, 120000, 14_074_000, b"FT8")));
    assert!(!base.same_import(&contact(0, b"K1ABC", 20261225, 120000, 7_074_000, b"FT8")));
    assert!(!base.same_import(&contact(0, b"K1ABC", 20261225, 120000, 14_074_000, b"CW")));
    // SSB and FM are the same class (PHONE): matches.
    let ph1 = contact(0, b"K1ABC", 20261225, 120000, 14_200_000, b"SSB");
    let ph2 = contact(0, b"K1ABC", 20261225, 121000, 14_250_000, b"FM");
    assert!(ph1.same_import(&ph2));
}

#[test]
fn confirmations_only_add_and_respect_trust() {
    let mut mine = contact(1, b"K1ABC", 20261225, 120000, 14_074_000, b"FT8");
    assert_eq!(mine.conf, 0);

    // A generic file carrying a card confirmation: trusted (card from any).
    let mut card = mine;
    card.conf = CONF_CARD;
    assert!(merge_confirmations(
        &mut mine,
        &card,
        Trust::default_for(false)
    ));
    assert_eq!(mine.conf, CONF_CARD);
    // Importing the same again adds nothing.
    assert!(!merge_confirmations(
        &mut mine,
        &card,
        Trust::default_for(false)
    ));

    // A generic file claiming a LoTW confirmation: NOT trusted.
    let mut lotw_claim = mine;
    lotw_claim.conf = CONF_LOTW;
    assert!(!merge_confirmations(
        &mut mine,
        &lotw_claim,
        Trust::default_for(false)
    ));
    assert_eq!(
        mine.conf & CONF_LOTW,
        0,
        "a third-party file set a LoTW mark"
    );

    // The same claim from a LoTW file: trusted.
    assert!(merge_confirmations(
        &mut mine,
        &lotw_claim,
        Trust::default_for(true)
    ));
    assert_eq!(mine.conf & CONF_LOTW, CONF_LOTW);

    // eQSL from a generic file: trusted by default.
    let mut eqsl = mine;
    eqsl.conf = CONF_EQSL;
    assert!(merge_confirmations(
        &mut mine,
        &eqsl,
        Trust::default_for(false)
    ));
    assert!(mine.conf & CONF_EQSL != 0);
}

#[test]
fn a_lotw_file_is_told_from_a_third_party_file_by_its_header() {
    let lotw = b"ARRL Logbook of the World status report\n\
                 <PROGRAMID:4>LoTW <APP_LoTW_LASTQSL:19>2026-12-25 00:00:00 <EOH>\n";
    let other = b"<ADIF_VER:5>3.1.8 <PROGRAMID:14>shackbox-modes <EOH>\n";
    let logger = b"<ADIF_VER:5>3.1.8 <PROGRAMID:3>N1MM <EOH>\n";
    assert!(file_is_lotw(lotw));
    assert!(!file_is_lotw(other));
    assert!(!file_is_lotw(logger));
    assert!(!file_is_lotw(b"no header here <EOR>"));
    // Case does not matter.
    assert!(file_is_lotw(b"<programid:4>lotw <eoh>"));
}

#[test]
fn importing_the_same_file_twice_adds_nothing() {
    // The log, as records; an import file carrying one card confirmation for
    // the first contact. Two passes must leave the log the same after the
    // first (confirmations are idempotent).
    let mut log = vec![
        contact(1, b"K1ABC", 20261225, 120000, 14_074_000, b"FT8"),
        contact(2, b"K2XYZ", 20261225, 130000, 7_074_000, b"CW"),
    ];
    // The imported record: matches contact 1, carries a card QSL.
    let mut imp = contact(0, b"K1ABC", 20261225, 121500, 14_075_000, b"FT8");
    imp.conf = CONF_CARD;

    let import_once = |log: &mut Vec<Record>| -> (usize, bool) {
        let mut added = 0;
        let mut changed = false;
        // find a match; merge, else it would be a new record.
        if let Some(m) = log.iter_mut().find(|r| r.same_import(&imp)) {
            changed |= merge_confirmations(m, &imp, Trust::default_for(false));
        } else {
            added += 1;
        }
        (added, changed)
    };

    let (added1, changed1) = import_once(&mut log);
    assert_eq!(added1, 0);
    assert!(changed1);
    assert_eq!(log[0].conf, CONF_CARD);
    let (added2, changed2) = import_once(&mut log);
    assert_eq!(added2, 0, "a second import added a record");
    assert!(!changed2, "a second import changed confirmations");
    assert_eq!(log.len(), 2);
}

// ---- resolver + tidy (point 9) ----

#[test]
fn edits_and_deletes_resolve_in_any_order() {
    // Records for three ids arriving out of order:
    //  id 1: rev 0, rev 1 (edit)                 -> winner rev 1, kept
    //  id 2: rev 0, rev 1, rev 2 (delete)        -> gone
    //  id 3: rev 0                               -> winner rev 0, kept
    let obs: &[(u32, u16, bool)] = &[
        (2, 1, false),
        (1, 0, false),
        (3, 0, false),
        (2, 2, true),
        (1, 1, false),
        (2, 0, false),
    ];
    let mut slots = vec![Slot::EMPTY; 16];
    let mut r = Resolver::new(&mut slots);
    for &(id, rev, del) in obs {
        assert!(r.observe(id, rev, del));
    }
    assert_eq!(r.len(), 3);
    assert_eq!(r.winner_rev(1), Some(1));
    assert!(!r.is_gone(1));
    assert_eq!(r.winner_rev(2), Some(2));
    assert!(r.is_gone(2));
    assert_eq!(r.winner_rev(3), Some(0));
    assert_eq!(r.winner_rev(99), None);

    // keep(): only the winning, non-deleted revisions.
    assert!(keep(&r, &rec(1, 1, false)));
    assert!(!keep(&r, &rec(1, 0, false))); // old revision
    assert!(!keep(&r, &rec(2, 2, true))); // deleted
    assert!(!keep(&r, &rec(2, 0, false))); // old revision of a gone id
    assert!(keep(&r, &rec(3, 0, false)));
    assert!(keep(&r, &rec(0, 0, false))); // unnumbered: always kept
}

fn rec(id: u32, rev: u16, deleted: bool) -> Record {
    let mut r = contact(id, b"K1ABC", 20261225, 120000, 14_074_000, b"FT8");
    r.rev = rev;
    r.deleted = deleted;
    r
}

#[test]
fn tidy_writes_only_winners_through_the_journal() {
    // A journal with edits and a delete; tidy reads it, keeps winners, and
    // the tidied journal reads back as just those contacts.
    let mut journal = Vec::new();
    let push = |j: &mut Vec<u8>, r: &Record| {
        let mut l = [0u8; MAX_RECORD];
        let n = write_record(r, &mut l).unwrap();
        j.extend_from_slice(&l[..n]);
    };
    // id 10: original then edited (grid added); id 11: logged then deleted;
    // id 12: just logged.
    let mut a0 = contact(10, b"K1ABC", 20261225, 120000, 14_074_000, b"FT8");
    push(&mut journal, &a0);
    a0.rev = 1;
    a0.grid.set_upper(b"FN42");
    push(&mut journal, &a0);
    let mut b0 = contact(11, b"K2XYZ", 20261225, 130000, 7_074_000, b"CW");
    push(&mut journal, &b0);
    b0.rev = 1;
    b0.deleted = true;
    push(&mut journal, &b0);
    let c0 = contact(12, b"K3PDQ", 20261225, 140000, 21_074_000, b"SSB");
    push(&mut journal, &c0);

    // Pass 1: fill the resolver from the journal.
    let mut slots = vec![Slot::EMPTY; 64];
    let mut res = Resolver::new(&mut slots);
    {
        let mut buf = [0u8; 1024];
        let mut r = JournalReader::new(&mut buf);
        r.feed(&journal, |rec| {
            res.observe(rec.id, rec.rev, rec.deleted);
        });
        r.finish();
    }
    assert!(res.is_gone(11));

    // Pass 2: write a tidied journal of the records keep() accepts.
    let mut tidied = Vec::new();
    {
        let mut buf = [0u8; 1024];
        let mut r = JournalReader::new(&mut buf);
        r.feed(&journal, |rec| {
            if keep(&res, rec) {
                let mut l = [0u8; MAX_RECORD];
                let n = write_record(rec, &mut l).unwrap();
                tidied.extend_from_slice(&l[..n]);
            }
        });
        r.finish();
    }

    // Read the tidied journal: id 10 (rev 1, with grid), id 12; not 11.
    let mut got = Vec::new();
    {
        let mut buf = [0u8; 1024];
        let mut r = JournalReader::new(&mut buf);
        r.feed(&tidied, |rec| got.push(*rec));
        r.finish();
    }
    assert_eq!(got.len(), 2, "tidy should keep two contacts");
    assert_eq!(got[0].id, 10);
    assert_eq!(got[0].rev, 1);
    assert_eq!(got[0].grid.as_bytes(), b"FN42");
    assert_eq!(got[1].id, 12);
    assert!(
        got.iter().all(|r| r.id != 11),
        "the deleted contact survived"
    );
}
