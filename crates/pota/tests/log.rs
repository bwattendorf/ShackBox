use pota::log::{Contact, Log, MyParks, Reject, TheirParks};
use pota::{Ref, RefList};

type L = Log<64, 4>;

fn r(s: &str) -> Ref {
    Ref::parse(s.as_bytes()).unwrap()
}

fn parks(s: &str) -> MyParks {
    RefList::parse(s.as_bytes()).unwrap()
}

fn c(call: &str, date: u32, time: u32, hz: u32, mode: &str) -> Contact {
    let mut q = Contact::new();
    q.call.set_upper(call.as_bytes());
    q.date = date;
    q.time = time;
    q.set_freq(hz);
    q.mode.set_upper(mode.as_bytes());
    q
}

fn p2p(mut q: Contact, theirs: &str) -> Contact {
    q.their = TheirParks::parse(theirs.as_bytes()).unwrap();
    q
}

fn log_at(site: &str) -> L {
    let mut l = L::new();
    l.set_station(b"W1BAW");
    l.set_site(&parks(site)).unwrap();
    l
}

const D1: u32 = 20261221;
const D2: u32 = 20261222;

#[test]
fn ten_different_stations_make_a_valid_activation_nine_do_not() {
    let mut l = log_at("US-1234");
    for i in 0..9 {
        l.log(&c(&format!("K{i}ABC"), D1, 150000 + i, 14_062_000, "CW"))
            .unwrap();
    }
    assert_eq!(l.count(D1, &r("US-1234")), 9);
    assert!(!l.valid(D1, &r("US-1234")));
    l.log(&c("N9XYZ", D1, 151000, 14_062_000, "CW")).unwrap();
    assert_eq!(l.count(D1, &r("US-1234")), 10);
    assert!(l.valid(D1, &r("US-1234")));
    // Another park was not activated.
    assert_eq!(l.count(D1, &r("US-1235")), 0);
}

#[test]
fn the_count_starts_again_at_utc_midnight() {
    let mut l = log_at("US-1234");
    for i in 0..6 {
        l.log(&c(&format!("K{i}ABC"), D1, 235000 + i, 7_030_000, "CW"))
            .unwrap();
    }
    for i in 6..10 {
        l.log(&c(&format!("K{i}ABC"), D2, 1000 + i, 7_030_000, "CW"))
            .unwrap();
    }
    assert_eq!(l.count(D1, &r("US-1234")), 6);
    assert_eq!(l.count(D2, &r("US-1234")), 4);
    assert!(!l.valid(D1, &r("US-1234")));
    assert!(!l.valid(D2, &r("US-1234")));
    // The same station again after midnight is a new contact.
    let a = l.log(&c("K0ABC", D2, 2000, 7_030_000, "CW")).unwrap();
    assert!(!a.dupe);
    assert_eq!(l.count(D2, &r("US-1234")), 5);
}

#[test]
fn a_dupe_is_same_call_band_mode_and_day_kept_but_not_counted() {
    let mut l = log_at("US-1234");
    assert!(
        !l.log(&c("K1ABC", D1, 150000, 14_062_000, "CW"))
            .unwrap()
            .dupe
    );
    // Same band, same mode, other frequency, later: a dupe.
    let a = l.log(&c("K1ABC", D1, 151500, 14_030_000, "cw")).unwrap();
    assert!(a.dupe);
    assert_eq!(l.len(), 2, "a dupe is kept in the log");
    assert_eq!(l.count(D1, &r("US-1234")), 1);
    // Another band: counts.
    assert!(
        !l.log(&c("K1ABC", D1, 152000, 7_030_000, "CW"))
            .unwrap()
            .dupe
    );
    // is_dupe says so before logging.
    assert!(l.is_dupe(&c("K1ABC", D1, 153000, 7_031_000, "CW")));
    assert!(!l.is_dupe(&c("K1ABC", D1, 153000, 21_031_000, "CW")));
    assert_eq!(l.count(D1, &r("US-1234")), 2);
}

#[test]
fn the_mode_is_the_mode_as_logged_so_ssb_and_fm_on_one_band_are_two() {
    // POTA's upload key has MODE, not a CW/phone/data group (the logbook
    // crate's contest-style groups would make this a dupe).
    let mut l = log_at("US-1234");
    l.log(&c("K1ABC", D1, 150000, 29_600_000, "FM")).unwrap();
    let a = l.log(&c("K1ABC", D1, 150500, 28_400_000, "SSB")).unwrap();
    assert!(!a.dupe);
    assert_eq!(l.count(D1, &r("US-1234")), 2);
}

#[test]
fn submode_supersedes_mode_for_the_dupe_rule() {
    let mut l = log_at("US-1234");
    let mut a = c("K1ABC", D1, 150000, 14_080_000, "MFSK");
    a.submode.set_upper(b"FT4");
    let mut b = a;
    b.submode.set_upper(b"FT8");
    b.time = 150100;
    l.log(&a).unwrap();
    assert!(!l.log(&b).unwrap().dupe);
    let mut a2 = a;
    a2.time = 150200;
    assert!(l.log(&a2).unwrap().dupe);
}

#[test]
fn park_to_park_a_new_park_of_theirs_is_a_new_row_but_not_a_new_count() {
    let mut l = log_at("US-1234");
    let a = l
        .log(&p2p(c("K1ABC", D1, 150000, 14_062_000, "CW"), "US-0005"))
        .unwrap();
    assert!(!a.dupe);
    assert_eq!(l.get(0).unwrap().c.their.as_slice(), &[r("US-0005")]);
    // Same park of theirs again: a dupe.
    assert!(
        l.log(&p2p(c("K1ABC", D1, 150100, 14_062_000, "CW"), "US-0005"))
            .unwrap()
            .dupe
    );
    // They moved to another park: POTA takes the row (other SIG_INFO).
    assert!(
        !l.log(&p2p(c("K1ABC", D1, 170000, 14_062_000, "CW"), "US-0006"))
            .unwrap()
            .dupe
    );
    // One station, one band, one mode: one toward the 10.
    assert_eq!(l.count(D1, &r("US-1234")), 1);
}

#[test]
fn a_two_fer_counts_each_contact_for_both_parks() {
    let mut l = log_at("US-1234,US-5678");
    for i in 0..10 {
        l.log(&c(&format!("K{i}ABC"), D1, 150000 + i, 14_062_000, "CW"))
            .unwrap();
    }
    assert!(l.valid(D1, &r("US-1234")));
    assert!(l.valid(D1, &r("US-5678")));
    assert_eq!(l.park_of_day(D1, 0), Some(r("US-1234")));
    assert_eq!(l.park_of_day(D1, 1), Some(r("US-5678")));
    assert_eq!(l.park_of_day(D1, 2), None);
}

#[test]
fn moving_to_another_park_starts_its_own_count_and_dupe_list() {
    let mut l = log_at("US-1234");
    l.log(&c("K1ABC", D1, 150000, 14_062_000, "CW")).unwrap();
    l.set_site(&parks("US-5678")).unwrap();
    assert!(
        !l.log(&c("K1ABC", D1, 170000, 14_062_000, "CW"))
            .unwrap()
            .dupe
    );
    assert_eq!(l.count(D1, &r("US-1234")), 1);
    assert_eq!(l.count(D1, &r("US-5678")), 1);
    // A two-fer that includes the first park: the contact is a dupe for
    // US-1234 but new for US-9999, so it is not a dupe.
    l.set_site(&parks("US-1234,US-9999")).unwrap();
    assert!(
        !l.log(&c("K1ABC", D1, 180000, 14_062_000, "CW"))
            .unwrap()
            .dupe
    );
    assert_eq!(l.count(D1, &r("US-1234")), 1);
    assert_eq!(l.count(D1, &r("US-9999")), 1);
    // Back at the first site (same set, other order): same site number.
    let s = l.set_site(&parks("US-9999,US-1234")).unwrap();
    assert_eq!(s, 2);
}

#[test]
fn a_station_cannot_work_itself() {
    let mut l = log_at("US-1234");
    assert_eq!(
        l.log(&c("W1BAW", D1, 150000, 14_062_000, "CW")),
        Err(Reject::SelfContact)
    );
    assert_eq!(
        l.log(&c("W1BAW/P", D1, 150000, 14_062_000, "CW")),
        Err(Reject::SelfContact)
    );
    assert_eq!(
        l.log(&c("VE3/W1BAW", D1, 150000, 14_062_000, "CW")),
        Err(Reject::SelfContact)
    );
    assert!(l.log(&c("W1BAX", D1, 150000, 14_062_000, "CW")).is_ok());
}

#[test]
fn bad_contacts_and_bad_parks_are_refused() {
    let mut l = L::new();
    assert_eq!(
        l.log(&c("K1ABC", D1, 150000, 14_062_000, "CW")),
        Err(Reject::NoSite)
    );
    assert_eq!(l.set_site(&MyParks::new()), Err(Reject::BadRef));
    l.set_site(&parks("K-0059")).unwrap();
    assert_eq!(
        l.log(&c("K1", D1, 150000, 14_062_000, "CW")),
        Err(Reject::BadCall)
    );
    assert_eq!(
        l.log(&c("K1ABC", 20261232, 150000, 14_062_000, "CW")),
        Err(Reject::BadDate)
    );
    assert_eq!(
        l.log(&c("K1ABC", D1, 246000, 14_062_000, "CW")),
        Err(Reject::BadTime)
    );
    assert_eq!(
        l.log(&c("K1ABC", D1, 150000, 14_062_000, "")),
        Err(Reject::NoMode)
    );
    assert_eq!(
        l.log(&c("K1ABC", D1, 150000, 27_185_000, "AM")),
        Err(Reject::NoBand)
    );
    // A band given by name works with no frequency.
    let mut q = c("K1ABC", D1, 150000, 0, "CW");
    q.band.set(b"20M");
    assert!(l.log(&q).is_ok());
    // Reference lists.
    assert!(MyParks::parse(b"US-1234,XX").is_err());
    assert!(TheirParks::parse(b"US-1,US-2,US-3,US-4,US-5").is_err());
    assert!(TheirParks::parse(b"US-0001,US-0002,US-0003,US-0004,US-0005").is_err());
    assert_eq!(TheirParks::parse(b"US-0001, US-0001").unwrap().len(), 1);
}

#[test]
fn a_full_log_says_so() {
    let mut l: Log<3, 1> = Log::new();
    l.set_site(&parks("US-1234")).unwrap();
    for i in 0..3 {
        l.log(&c(&format!("K{i}ABC"), D1, 150000, 14_062_000, "CW"))
            .unwrap();
    }
    assert_eq!(
        l.log(&c("K9ABC", D1, 150000, 14_062_000, "CW")),
        Err(Reject::Full)
    );
    assert_eq!(l.set_site(&parks("US-5678")), Err(Reject::SitesFull));
    l.clear();
    assert!(l.is_empty());
    assert_eq!(
        l.log(&c("K9ABC", D1, 150000, 14_062_000, "CW")),
        Err(Reject::NoSite)
    );
}

#[test]
fn all_zero_bytes_are_an_empty_log() {
    // The C interface makes the log in lent memory by zeroing it.
    let z: L = unsafe { core::mem::zeroed() };
    assert!(z.is_empty());
    assert!(z.current().is_none());
    assert!(z.station().is_empty());
}
