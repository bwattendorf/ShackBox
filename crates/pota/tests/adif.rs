use pota::adif::{self, Cursor, Next, Reader};
use pota::log::{Contact, Log, MyParks, Reject, TheirParks};
use pota::Ref;

type L = Log<64, 4>;
const D1: u32 = 20261221;

fn r(s: &str) -> Ref {
    Ref::parse(s.as_bytes()).unwrap()
}

fn c(call: &str, time: u32, hz: u32, mode: &str) -> Contact {
    let mut q = Contact::new();
    q.call.set_upper(call.as_bytes());
    q.date = D1;
    q.time = time;
    q.set_freq(hz);
    q.mode.set_upper(mode.as_bytes());
    q.rst_sent.set(b"599");
    q.rst_rcvd.set(b"579");
    q
}

fn export(l: &L, park: &str) -> (Vec<u8>, usize) {
    let mut f = vec![0u8; 256];
    let n = adif::write_header(&mut f).unwrap();
    f.truncate(n);
    let mut cur = Cursor::default();
    let mut buf = [0u8; adif::RECORD_MAX];
    let mut recs = 0;
    loop {
        match adif::next_record(l, D1, &r(park), &mut cur, &mut buf) {
            Next::Record(n) => {
                f.extend_from_slice(&buf[..n]);
                recs += 1;
            }
            Next::End => return (f, recs),
            Next::TooSmall => panic!("record too long"),
        }
    }
}

fn sample() -> L {
    let mut l = L::new();
    l.set_station(b"W1BAW");
    l.set_site(&MyParks::parse(b"US-1234,US-5678@US-RI").unwrap())
        .unwrap();
    l.log(&c("K1ABC", 150000, 14_062_500, "CW")).unwrap();
    l.log(&c("K1ABC", 150100, 14_062_500, "CW")).unwrap(); // dupe
    let mut ft4 = c("N2XYZ", 150200, 14_080_000, "MFSK");
    ft4.submode.set_upper(b"FT4");
    l.log(&ft4).unwrap();
    let mut q = c("K3DEF", 150300, 7_030_000, "CW");
    q.their = TheirParks::parse(b"US-0005,US-0006").unwrap();
    l.log(&q).unwrap();
    l
}

#[test]
fn each_park_gets_a_file_with_pota_fields_and_no_dupe_rows() {
    let l = sample();
    let (f, recs) = export(&l, "US-1234");
    // K1ABC once, N2XYZ, K3DEF twice (one row per park of theirs).
    assert_eq!(recs, 4);
    let s = String::from_utf8(f).unwrap();
    assert!(s.contains("<ADIF_VER:5>3.1.4"));
    assert_eq!(s.matches("<MY_SIG:4>POTA").count(), 4);
    assert_eq!(s.matches("<MY_SIG_INFO:7>US-1234").count(), 4);
    assert_eq!(s.matches("<MY_POTA_REF:7>US-1234").count(), 4);
    assert_eq!(s.matches("<STATION_CALLSIGN:5>W1BAW").count(), 4);
    assert_eq!(s.matches("<CALL:5>K1ABC").count(), 1);
    assert!(s.contains("<SIG_INFO:7>US-0005") && s.contains("<POTA_REF:7>US-0006"));
    assert!(s.contains("<MODE:4>MFSK <SUBMODE:3>FT4"));
    assert!(s.contains("<FREQ:9>14.062500"));
    assert!(!s.contains("US-5678"));
    // The second park's file: the location stays in MY_POTA_REF only.
    let (g, recs2) = export(&l, "US-5678@US-RI");
    assert_eq!(recs2, 4);
    let g = String::from_utf8(g).unwrap();
    assert_eq!(g.matches("<MY_SIG_INFO:7>US-5678 ").count(), 4);
    assert_eq!(g.matches("<MY_POTA_REF:13>US-5678@US-RI").count(), 4);
    // A park not activated that day: an empty file.
    assert_eq!(export(&l, "US-9999").1, 0);
}

#[test]
fn the_files_read_back_through_the_logbook_reader() {
    let l = sample();
    let (f, _) = export(&l, "US-1234");
    let mut rd = logbook::adif::Reader::new(&f);
    let mut got = vec![];
    while let Some(q) = rd.next_record() {
        got.push(q);
    }
    assert_eq!(got.len(), 4);
    let k1 = &got[0];
    assert_eq!(k1.call.as_str(), "K1ABC");
    assert_eq!((k1.date, k1.time, k1.freq_hz), (D1, 150000, 14_062_500));
    assert_eq!(k1.band.as_str(), "20M");
    assert_eq!(k1.mode.as_str(), "CW");
    assert_eq!(k1.rst_sent.as_str(), "599");
    assert_eq!(k1.my_park.as_str(), "US-1234");
    assert!(k1.their_park.is_empty());
    assert!(k1.validate().is_ok());
    assert_eq!(got[2].their_park.as_str(), "US-0005");
    assert_eq!(got[3].their_park.as_str(), "US-0006");
}

#[test]
fn the_files_read_back_into_a_log_give_the_same_counts() {
    let mut l = sample();
    for i in 0..9 {
        l.log(&c(&format!("K{i}ZZ"), 160000 + i, 21_062_000, "CW"))
            .unwrap();
    }
    let (f, _) = export(&l, "US-1234");
    let (g, _) = export(&l, "US-5678@US-RI");
    let mut back = L::new();
    back.set_station(b"W1BAW");
    for file in [&f, &g] {
        let mut pos = 0;
        while let Some(res) = adif::load_one(&mut back, file, &mut pos) {
            let a = res.unwrap();
            assert!(!a.dupe, "the export leaves dupe rows out");
        }
    }
    for p in ["US-1234", "US-5678@US-RI"] {
        assert_eq!(back.count(D1, &r(p)), l.count(D1, &r(p)), "{p}");
        assert!(back.valid(D1, &r(p)));
        // And exporting again gives the same file.
        assert_eq!(export(&back, p).0, export(&l, p).0, "{p}");
    }
}

#[test]
fn reading_takes_comma_lists_sig_info_and_skips_bad_references() {
    let text = b"<CALL:5>K1ABC<QSO_DATE:8>20261221<TIME_ON:4>1500<BAND:3>20m<MODE:2>CW\
<MY_SIG:4>pota<MY_SIG_INFO:7>us-1234<SIG:4>POTA<SIG_INFO:7>US-0005<EOR>\
<CALL:5>K2ABC<QSO_DATE:8>20261221<TIME_ON:6>150100<BAND:3>20M<MODE:2>CW\
<MY_POTA_REF:15>US-1234,US-5678<POTA_REF:2>XX<EOR>\
<CALL:5>K3ABC<QSO_DATE:8>20261221<TIME_ON:6>150200<BAND:3>20M<MODE:2>CW\
<MY_POTA_REF:15>US-1234,US-5678<EOR>";
    let mut rd = Reader::new(text);
    let a = rd.next_record().unwrap().unwrap();
    assert_eq!(a.c.call.as_str(), "K1ABC");
    assert_eq!(a.c.time, 150000);
    assert_eq!(a.c.band.as_str(), "20M");
    assert_eq!(a.mine.as_slice(), &[r("US-1234")]);
    assert_eq!(a.c.their.as_slice(), &[r("US-0005")]);
    assert_eq!(rd.next_record(), Some(Err(Reject::BadRef)));
    let b = rd.next_record().unwrap().unwrap();
    assert_eq!(b.mine.as_slice(), &[r("US-1234"), r("US-5678")]);
    assert_eq!(rd.next_record(), None);
}

#[test]
fn a_record_with_no_park_of_ours_is_refused_when_loading() {
    let text = b"<CALL:5>K1ABC<QSO_DATE:8>20261221<TIME_ON:4>1500<BAND:3>20M<MODE:2>CW<EOR>";
    let mut l = L::new();
    let mut pos = 0;
    assert_eq!(
        adif::load_one(&mut l, text, &mut pos),
        Some(Err(Reject::NoSite))
    );
    assert_eq!(adif::load_one(&mut l, text, &mut pos), None);
}

#[test]
fn a_small_buffer_leaves_the_cursor_where_it_was() {
    let l = sample();
    let mut cur = Cursor::default();
    let mut small = [0u8; 40];
    assert_eq!(
        adif::next_record(&l, D1, &r("US-1234"), &mut cur, &mut small),
        Next::TooSmall
    );
    assert_eq!(cur, Cursor::default());
    let mut big = [0u8; adif::RECORD_MAX];
    assert!(matches!(
        adif::next_record(&l, D1, &r("US-1234"), &mut cur, &mut big),
        Next::Record(_)
    ));
    assert_eq!(adif::write_header(&mut [0u8; 5]), None);
}

#[test]
fn the_longest_record_fits_record_max() {
    let mut l = L::new();
    l.set_station(b"VE3/W1BAW/QRP");
    // 17 characters: the longest reference.
    let me = "ABCD-12345@AB-CDE";
    l.set_site(&MyParks::parse(me.as_bytes()).unwrap()).unwrap();
    let mut q = c("VE3ABC/MMQRP", 235959, 4_000_000_000, "DIGITALVOICE");
    q.band.set(b"1.25CM");
    q.submode.set(b"ABCDEFGHIJKLMNOP");
    q.rst_sent.set(b"-24 ");
    q.rst_rcvd.set(b"+10 ");
    q.their = TheirParks::parse(
        b"ABCD-12345@AB-CDE,ABCE-12345@AB-CDE,ABCF-12345@AB-CDE,ABCG-12345@AB-CDE",
    )
    .unwrap();
    l.log(&q).unwrap();
    let mut cur = Cursor::default();
    let mut buf = [0u8; adif::RECORD_MAX];
    let mut n = 0;
    while let Next::Record(len) = adif::next_record(&l, D1, &r(me), &mut cur, &mut buf) {
        assert!(len < adif::RECORD_MAX);
        n += 1;
    }
    assert_eq!(n, 4);
}

/// xorshift for the fuzz tests: no dependency, same run every time.
fn rng(seed: &mut u64) -> u64 {
    *seed ^= *seed << 13;
    *seed ^= *seed >> 7;
    *seed ^= *seed << 17;
    *seed
}

#[test]
fn fuzz_the_reader_and_the_loader_never_panic() {
    let l = sample();
    let (good, _) = export(&l, "US-1234");
    let mut seed = 0x9E37_79B9_7F4A_7C15u64;
    for round in 0..20_000 {
        let mut data = good.clone();
        let kind = rng(&mut seed) % 4;
        match kind {
            0 => {
                for _ in 0..1 + rng(&mut seed) % 8 {
                    let i = (rng(&mut seed) as usize) % data.len();
                    data[i] = rng(&mut seed) as u8;
                }
            }
            1 => data.truncate((rng(&mut seed) as usize) % data.len()),
            2 => {
                data = (0..(rng(&mut seed) % 600))
                    .map(|_| rng(&mut seed) as u8)
                    .collect();
            }
            _ => {
                // Plausible tags with random lengths and values.
                data.clear();
                for _ in 0..rng(&mut seed) % 30 {
                    let names: [&[u8]; 9] = [
                        b"CALL",
                        b"MY_POTA_REF",
                        b"POTA_REF",
                        b"SIG_INFO",
                        b"EOR",
                        b"EOH",
                        b"QSO_DATE",
                        b"BAND",
                        b"MODE",
                    ];
                    data.push(b'<');
                    data.extend_from_slice(names[(rng(&mut seed) % 9) as usize]);
                    data.extend_from_slice(format!(":{}>", rng(&mut seed) % 40).as_bytes());
                    for _ in 0..rng(&mut seed) % 30 {
                        data.push(b"US-1234,@K5"[(rng(&mut seed) % 11) as usize]);
                    }
                }
            }
        }
        let mut log: Log<8, 2> = Log::new();
        let mut pos = 0;
        let mut steps = 0;
        while adif::load_one(&mut log, &data, &mut pos).is_some() {
            steps += 1;
            assert!(steps <= data.len() + 1, "round {round}: no progress");
        }
        let mut rd = Reader::new(&data);
        while rd.next_record().is_some() {}
    }
}
