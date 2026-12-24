//! Card-file (DVDIR.BIN / DVFAV.BIN) tests: build and read round trips,
//! search and nearest, favourites, and that a corrupt file is refused
//! without a panic. Made-up data throughout.

use dvdir::parse::Parser;
use dvdir::{Builder, Dir, Entry, Error, FavKey, Favourites, Kind, Nearest, Query};

fn ysf(num: u32, name: &str, host: &str, country: &str) -> Entry {
    let mut e = Entry::new(Kind::YsfReflector);
    e.number = num;
    e.port = 42000;
    e.set_name(name.as_bytes());
    e.set_host(host.as_bytes());
    e.set_loc(country.as_bytes());
    e
}

fn repeater(call: &str, lat_e7: i32, lon_e7: i32) -> Entry {
    let mut e = Entry::new(Kind::DstarRepeater);
    e.set_name(call.as_bytes());
    e.lat_e7 = lat_e7;
    e.lon_e7 = lon_e7;
    e
}

fn build(entries: &[Entry], built_unix: u32) -> Vec<u8> {
    let mut buf = vec![0u8; 64 * 1024];
    let len = {
        let mut b = Builder::new(&mut buf, built_unix).unwrap();
        for e in entries {
            assert!(b.push(e));
        }
        b.finish().unwrap().len()
    };
    buf.truncate(len);
    buf
}

#[test]
fn round_trip_every_field() {
    let mut rpt = repeater("W1ABC", 420_000_000, -715_000_000);
    rpt.number = 145_670;
    rpt.flags = u16::from(b'B');
    let entries = [ysf(12345, "TEST ROOM", "ysf.example.org", "Testland"), rpt];
    let bytes = build(&entries, 1_765_000_000);
    let dir = Dir::open(&bytes).unwrap();
    assert_eq!(dir.len(), 2);
    assert_eq!(dir.built_unix(), 1_765_000_000);

    let a = dir.get(0).unwrap();
    assert_eq!(a, entries[0]);
    assert_eq!(a.port, 42000);

    let b = dir.get(1).unwrap();
    assert_eq!(b, entries[1]);
    assert_eq!(b.module(), Some(b'B'));
    assert_eq!(b.pos(), Some((420_000_000, -715_000_000)));

    assert!(dir.get(2).is_none());
}

#[test]
fn fcs_entry_round_trips_and_is_greyed_out() {
    let mut fcs = Entry::new(Kind::FcsReflector);
    fcs.number = 199;
    fcs.set_name(b"FCS00199");
    fcs.set_loc(b"Test Room");
    let entries = [fcs];
    let bytes = build(&entries, 0);
    let dir = Dir::open(&bytes).unwrap();
    let got = dir.get(0).unwrap();
    assert_eq!(got, entries[0]);
    assert!(!got.supported, "FCS carried, not linkable yet");
    assert_eq!(got.port, 0, "FCS has no stored port (derived from the id)");
    assert!(got.host_bytes().is_empty());
    // A favourite of an FCS room is keyed by its number, so it survives a
    // directory rebuild.
    let k = FavKey::of(&got);
    assert_eq!(k.kind, Kind::FcsReflector);
    assert_eq!(k.number, 199);
    // supported_only filters FCS out.
    let q = Query {
        kinds: 0,
        name: b"",
        country: b"",
        supported_only: true,
    };
    assert_eq!(dir.find(&q).count(), 0);
}

#[test]
fn support_flag_defaults_per_kind() {
    let entries = [
        Entry::new(Kind::DstarXrf),
        Entry::new(Kind::DstarRef),
        Entry::new(Kind::DstarDcs),
    ];
    let bytes = build(&entries, 0);
    let dir = Dir::open(&bytes).unwrap();
    assert!(dir.get(0).unwrap().supported);
    assert!(!dir.get(1).unwrap().supported);
    assert!(!dir.get(2).unwrap().supported);
}

#[test]
fn search_by_name_number_country_and_kind() {
    let entries = [
        ysf(91, "WORLD WIDE", "a.example.org", "Global"),
        ysf(310, "USA LINK", "b.example.org", "United States"),
        {
            let mut e = Entry::new(Kind::M17Reflector);
            e.set_name(b"M17-USA");
            e
        },
    ];
    let bytes = build(&entries, 0);
    let dir = Dir::open(&bytes).unwrap();

    // Case-insensitive name substring.
    let hits: Vec<_> = dir.search_name(b"usa").collect();
    assert_eq!(hits.len(), 2, "USA LINK and M17-USA");

    // By number, optionally restricted to a kind.
    assert_eq!(dir.by_number(91, None).count(), 1);
    assert_eq!(dir.by_number(91, Some(Kind::M17Reflector)).count(), 0);

    // By country text.
    assert_eq!(dir.search_country(b"united").count(), 1);

    // By kind.
    assert_eq!(dir.of_kind(Kind::YsfReflector).count(), 2);

    // Compound query.
    let q = Query {
        kinds: Kind::YsfReflector.bit(),
        name: b"link",
        country: b"",
        supported_only: true,
    };
    assert_eq!(dir.find(&q).count(), 1);
}

#[test]
fn nearest_repeaters_closest_first() {
    // Three repeaters at increasing distance from FN42 centre (-71, 42.5).
    let here = (425_000_000, -710_000_000);
    let entries = [
        repeater("FAR", 400_000_000, -740_000_000),
        repeater("NEAR", 426_000_000, -711_000_000),
        repeater("MID", 430_000_000, -720_000_000),
        // A YSF entry must be ignored by Nearest.
        ysf(1, "NOT A REPEATER", "x.example.org", "X"),
    ];
    let bytes = build(&entries, 0);
    let dir = Dir::open(&bytes).unwrap();
    let mut n = Nearest::<4>::new(here.0, here.1);
    n.scan(&dir);
    let names: Vec<String> = n
        .found()
        .map(|f| String::from_utf8(f.entry.name_bytes().to_vec()).unwrap())
        .collect();
    assert_eq!(names, vec!["NEAR", "MID", "FAR"]);
    assert_eq!(n.matched, 3);
    // Distances strictly increasing.
    let d: Vec<u32> = n.found().map(|f| f.dist_m).collect();
    assert!(d.windows(2).all(|w| w[0] <= w[1]));
}

#[test]
fn open_rejects_short_bad_magic_version() {
    assert_eq!(Dir::open(&[]), Err(Error::Short));
    assert_eq!(Dir::open(b"XXXX............"), Err(Error::Magic));
    let entries = [ysf(1, "A", "a.example.org", "X")];
    let mut bytes = build(&entries, 0);
    bytes[4] = 99; // version
    assert_eq!(Dir::open(&bytes), Err(Error::Version));
}

#[test]
fn open_rejects_oversized_count() {
    let entries = [ysf(1, "A", "a.example.org", "X")];
    let mut bytes = build(&entries, 0);
    // Claim a huge count: the file is then far too short.
    bytes[12..16].copy_from_slice(&0xFFFF_FFFFu32.to_le_bytes());
    assert!(matches!(
        Dir::open(&bytes),
        Err(Error::Short) | Err(Error::Header)
    ));
}

#[test]
fn every_single_byte_flip_is_refused() {
    let entries = [
        ysf(12345, "TEST", "ysf.example.org", "Testland"),
        repeater("W1ABC", 420_000_000, -715_000_000),
    ];
    let good = build(&entries, 1_765_000_000);
    assert!(Dir::open(&good).is_ok());
    // Flipping any single byte must make open() fail (the CRC, magic,
    // version or length no longer agree); never a panic, never a silent
    // acceptance of changed data.
    for i in 0..good.len() {
        let mut bad = good.clone();
        bad[i] ^= 0xFF;
        assert!(Dir::open(&bad).is_err(), "byte {i} flip was accepted");
    }
}

#[test]
fn builder_refuses_overflow_without_corrupting() {
    // A buffer that holds only one record plus header and trailer.
    let mut buf = vec![0u8; dvdir::HEADER_LEN + dvdir::REC_LEN + dvdir::TRAILER_LEN];
    let mut b = Builder::new(&mut buf, 0).unwrap();
    assert!(b.push(&ysf(1, "A", "a.example.org", "X")));
    assert!(
        !b.push(&ysf(2, "B", "b.example.org", "Y")),
        "no room for a second"
    );
    assert!(b.is_full());
    assert_eq!(b.count(), 1);
    let bytes = b.finish().unwrap().to_vec();
    let dir = Dir::open(&bytes).unwrap();
    assert_eq!(dir.len(), 1);
}

#[test]
fn builder_needs_a_minimum_buffer() {
    let mut tiny = [0u8; 4];
    assert!(Builder::new(&mut tiny, 0).is_none());
}

#[test]
fn favourites_add_remove_toggle_contains() {
    let a = ysf(91, "WW", "a.example.org", "G");
    let b = {
        let mut e = Entry::new(Kind::M17Reflector);
        e.set_name(b"M17-ABC");
        e
    };
    let mut f = Favourites::<8>::new();
    assert!(!f.contains(&a));
    assert!(f.add(&a));
    assert!(f.contains(&a));
    assert_eq!(f.len(), 1);
    // Adding again is idempotent.
    assert!(f.add(&a));
    assert_eq!(f.len(), 1);
    // A numberless M17 entry is keyed by its name hash.
    assert!(f.toggle(&b));
    assert!(f.contains(&b));
    assert_eq!(f.len(), 2);
    assert!(!f.toggle(&b));
    assert!(!f.contains(&b));
    f.remove(&a);
    assert!(f.is_empty());
}

#[test]
fn favourites_survive_a_name_case_change() {
    // The M17 key is a hash of the lower-cased name, so re-reading the same
    // reflector with a different case still matches.
    let mut e1 = Entry::new(Kind::M17Reflector);
    e1.set_name(b"M17-abc");
    let mut e2 = Entry::new(Kind::M17Reflector);
    e2.set_name(b"M17-ABC");
    assert_eq!(FavKey::of(&e1), FavKey::of(&e2));
}

#[test]
fn favourites_full() {
    let mut f = Favourites::<2>::new();
    assert!(f.add(&ysf(1, "A", "a.example.org", "X")));
    assert!(f.add(&ysf(2, "B", "b.example.org", "X")));
    assert!(f.is_full());
    assert!(!f.add(&ysf(3, "C", "c.example.org", "X")));
}

#[test]
fn favourites_file_round_trip() {
    let mut f = Favourites::<8>::new();
    f.add(&ysf(91, "WW", "a.example.org", "G"));
    f.add(&{
        let mut e = Entry::new(Kind::DmrMaster);
        e.number = 9999;
        e.set_name(b"BM");
        e
    });
    let mut buf = vec![0u8; 4096];
    let written = f.write(&mut buf).unwrap().to_vec();
    let back = Favourites::<8>::load(&written).unwrap();
    assert_eq!(back.len(), 2);
    assert!(
        back.contains(&ysf(91, "WW", "other.example.org", "Z")),
        "matched by number, not host"
    );
    // A corrupt favourites file is refused.
    let mut bad = written.clone();
    let n = bad.len();
    bad[n - 1] ^= 0x01;
    assert_eq!(Favourites::<8>::load(&bad), Err(Error::Crc));
    assert_eq!(Favourites::<8>::load(b"ZZZZ...."), Err(Error::Magic));
}

#[test]
fn favourites_pick_entries_from_a_directory() {
    let entries = [
        ysf(91, "WW", "a.example.org", "G"),
        ysf(310, "USA", "b.example.org", "US"),
        ysf(235, "UK", "c.example.org", "UK"),
    ];
    let bytes = build(&entries, 0);
    let dir = Dir::open(&bytes).unwrap();
    let mut f = Favourites::<8>::new();
    f.add(&entries[2]);
    f.add(&entries[0]);
    let got: Vec<u32> = f.entries(&dir).map(|e| e.number).collect();
    // Directory order, not insert order.
    assert_eq!(got, vec![91, 235]);
}

#[test]
fn end_to_end_parse_then_build_then_read_drops_password() {
    // Parse a small mixed file, build the card, and confirm the DMR
    // password never appears anywhere in the card bytes.
    let mut p = Parser::new();
    let entries = vec![
        p.dmr_line(b"BM_3100 3100 bm.example.org MYsecretPW 62031")
            .unwrap()
            .unwrap(),
        p.ysf_line(b"12345;ROOM;Place;ysf.example.org;42000;0")
            .unwrap()
            .unwrap(),
        p.dstar_reflector_auto(b"XRF999 xrf.example.org")
            .unwrap()
            .unwrap(),
    ];
    let bytes = build(&entries, 1_765_000_000);
    assert!(
        !bytes.windows(8).any(|w| w == b"MYsecret"),
        "password leaked into the card file"
    );
    let dir = Dir::open(&bytes).unwrap();
    assert_eq!(dir.len(), 3);
    assert_eq!(dir.of_kind(Kind::DmrMaster).next().unwrap().number, 3100);
}
