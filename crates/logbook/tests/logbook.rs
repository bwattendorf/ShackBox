use logbook::adif::{parse_mhz, write_header, write_record, Reader};
use logbook::{band, Log, Qso, Reject};

fn qso(call: &str, date: u32, time: u32, hz: u32, mode: &str) -> Qso {
    let mut q = Qso::new();
    q.call.set_upper(call.as_bytes());
    q.date = date;
    q.time = time;
    q.set_freq(hz);
    q.mode.set_upper(mode.as_bytes());
    q
}

fn full() -> Qso {
    let mut q = qso("k1abc/p", 20261215, 134502, 14_062_500, "cw");
    q.rst_sent.set(b"599");
    q.rst_rcvd.set(b"579");
    q.name.set(b"Ann <& Bob>");
    q.grid.set_upper(b"fn42");
    q.my_park.set_upper(b"k-1234");
    q.their_park.set_upper(b"k-0001");
    q
}

#[test]
fn a_record_written_then_read_back_is_the_same_record() {
    let mut buf = [0u8; 600];
    for q in [full(), qso("W1BAW", 20260101, 0, 144_489_000, "WSPR")] {
        let n = write_record(&q, b"W1BAW", &mut buf).unwrap();
        let mut r = Reader::new(&buf[..n]);
        assert_eq!(r.next_record(), Some(q));
        assert_eq!(r.next_record(), None);
    }
}

#[test]
fn a_whole_file_round_trips_in_order_and_skips_the_header() {
    let mut file = [0u8; 4000];
    let mut n = write_header(&mut file).unwrap();
    let list = [
        full(),
        qso("N0CALL", 20261216, 1, 7_030_000, "CW"),
        qso("VE3XYZ", 20261216, 235959, 145_500_000, "FM"),
    ];
    for q in &list {
        n += write_record(q, b"W1BAW", &mut file[n..]).unwrap();
    }
    let mut r = Reader::new(&file[..n]);
    for q in &list {
        assert_eq!(r.next_record().as_ref(), Some(q));
    }
    assert_eq!(r.next_record(), None);
}

#[test]
fn reads_adif_written_by_someone_else() {
    // Mixed case names, type indicators, a length that covers a '<', HHMM
    // time, a band with no frequency, and a header with its own fields.
    let text = b"header text <adif_ver:5>3.1.0 <programid:3>abc <eoh>\r\n\
<call:5>w1baw <qso_date:8:d>20261215 <time_on:4>1345 <band:3>20m \
<mode:3>ssb <name:5>a<b>c <eor>\r\n\
<CALL:6>N0CALL <QSO_DATE:8>20261215 <TIME_ON:6>134500 <FREQ:8>7.030000 <MODE:2>CW <EOR>";
    let mut r = Reader::new(text);
    let a = r.next_record().unwrap();
    assert_eq!(a.call.as_str(), "W1BAW");
    assert_eq!((a.date, a.time), (20261215, 134500));
    assert_eq!(a.band.as_str(), "20M");
    assert_eq!(a.freq_hz, 0);
    assert_eq!(a.mode.as_str(), "SSB");
    assert_eq!(a.name.as_str(), "a<b>c");
    let b = r.next_record().unwrap();
    assert_eq!(b.freq_hz, 7_030_000);
    assert_eq!(b.band.as_str(), "40M");
    assert!(r.next_record().is_none());
}

#[test]
fn a_cut_short_record_is_not_returned() {
    let mut buf = [0u8; 600];
    let n = write_record(&full(), b"W1BAW", &mut buf).unwrap();
    assert_eq!(buf[n - 1], b'\n');
    // The newline after <EOR> is not part of the record.
    assert!(Reader::new(&buf[..n - 1]).next_record().is_some());
    for cut in 0..n - 1 {
        // Nothing short of the whole record, <EOR> included, gives a record.
        assert_eq!(Reader::new(&buf[..cut]).next_record(), None, "cut at {cut}");
    }
}

#[test]
fn a_field_that_claims_more_bytes_than_exist_ends_the_read() {
    assert_eq!(Reader::new(b"<CALL:99>K1ABC <EOR>").next_record(), None);
    assert_eq!(
        Reader::new(b"<CALL:4294967295>K1ABC <EOR>").next_record(),
        None
    );
    assert_eq!(Reader::new(b"<CALL:x>K1ABC <EOR>").next_record(), None);
}

#[test]
fn a_small_buffer_gives_none_never_a_panic() {
    let q = full();
    let mut big = [0u8; 600];
    let n = write_record(&q, b"W1BAW", &mut big).unwrap();
    for size in 0..n {
        let mut small = vec![0u8; size];
        assert_eq!(write_record(&q, b"W1BAW", &mut small), None, "size {size}");
    }
    let mut exact = vec![0u8; n];
    assert_eq!(write_record(&q, b"W1BAW", &mut exact), Some(n));
}

#[test]
fn frequency_text_and_hertz_agree() {
    for hz in [
        135_700,
        1_840_000,
        7_074_000,
        10_136_000,
        14_095_600,
        50_313_000,
        144_489_000,
        146_520_000,
        432_100_000,
        1_296_100_000,
    ] {
        let q = qso("K1ABC", 20261215, 0, hz, "CW");
        let mut buf = [0u8; 300];
        let n = write_record(&q, b"W1BAW", &mut buf).unwrap();
        let back = Reader::new(&buf[..n]).next_record().unwrap();
        assert_eq!(back.freq_hz, hz);
    }
    assert_eq!(parse_mhz(b"14.0955"), Some(14_095_500));
    assert_eq!(
        parse_mhz(b"14.0955009"),
        Some(14_095_500),
        "extra digits dropped"
    );
    assert_eq!(parse_mhz(b"144"), Some(144_000_000));
    for bad in [&b""[..], b".", b"1.2.3", b"abc", b"-1", b"99999"] {
        assert_eq!(parse_mhz(bad), None, "{bad:?}");
    }
}

#[test]
fn band_names_follow_the_edges() {
    assert_eq!(band::name(14_074_000), "20M");
    assert_eq!(band::name(13_999_999), "");
    assert_eq!(band::name(14_000_000), "20M");
    assert_eq!(band::name(14_350_000), "20M");
    assert_eq!(band::name(14_350_001), "");
    assert_eq!(band::name(144_489_000), "2M");
    assert_eq!(band::name(432_000_000), "70CM");
    assert_eq!(band::name(0), "");
}

#[test]
fn dupes_need_same_call_band_day_and_kind_of_mode() {
    let mut log: Log<16> = Log::new();
    log.add(qso("K1ABC", 20261215, 100, 14_062_000, "CW"))
        .unwrap();
    let again = |c, d, hz, m| log.is_dupe(&qso(c, d, 5, hz, m));
    assert!(
        again("K1ABC", 20261215, 14_030_000, "CW"),
        "same band, later"
    );
    assert!(again("k1abc", 20261215, 14_030_000, "cw"), "case");
    assert!(!again("K1ABC", 20261216, 14_030_000, "CW"), "next UTC day");
    assert!(!again("K1ABC", 20261215, 7_030_000, "CW"), "other band");
    assert!(!again("K1ABD", 20261215, 14_030_000, "CW"), "other call");
    assert!(
        !again("K1ABC", 20261215, 14_030_000, "SSB"),
        "other kind of mode"
    );
    assert!(
        !again("K1ABC", 20261215, 14_074_000, "FT8"),
        "data is not CW"
    );

    log.add(qso("N0CALL", 20261215, 100, 14_250_000, "SSB"))
        .unwrap();
    assert!(
        log.is_dupe(&qso("N0CALL", 20261215, 5, 14_200_000, "FM")),
        "phone is one group"
    );
}

fn add_park<const N: usize>(
    log: &mut Log<N>,
    call: &str,
    date: u32,
    hz: u32,
    mode: &str,
    park: &str,
) {
    let mut q = qso(call, date, 10, hz, mode);
    q.my_park.set_upper(park.as_bytes());
    log.add(q).unwrap();
}

#[test]
fn only_unique_contacts_from_the_park_count_toward_an_activation() {
    let mut log: Log<32> = Log::new();
    for i in 0..10 {
        add_park(
            &mut log,
            &format!("K1AA{}", (b'A' + i) as char),
            20261215,
            14_062_000,
            "CW",
            "K-1234",
        );
    }
    assert_eq!(log.count_unique(20261215, b"K-1234"), 10);
    // Dupes are kept in the log but do not count.
    add_park(&mut log, "K1AAA", 20261215, 14_030_000, "CW", "K-1234");
    assert_eq!(log.len(), 11);
    assert_eq!(log.count_unique(20261215, b"K-1234"), 10);
    // The same station on another band, or in another mode, does.
    add_park(&mut log, "K1AAA", 20261215, 7_030_000, "CW", "K-1234");
    add_park(&mut log, "K1AAA", 20261215, 14_030_000, "SSB", "K-1234");
    assert_eq!(log.count_unique(20261215, b"K-1234"), 12);
    // Other days and other parks are counted on their own.
    add_park(&mut log, "K1AAA", 20261216, 14_030_000, "CW", "K-1234");
    add_park(&mut log, "K1AAA", 20261215, 14_030_000, "CW", "K-9999");
    assert_eq!(log.count_unique(20261215, b"K-1234"), 12);
    assert_eq!(log.count_unique(20261216, b"K-1234"), 1);
    assert_eq!(log.count_unique(20261215, b"K-9999"), 1);
}

#[test]
fn bad_records_are_refused_and_a_full_log_says_so() {
    let mut log: Log<2> = Log::new();
    let good = qso("K1ABC", 20261215, 120000, 14_062_000, "CW");
    let with = |f: fn(&mut Qso)| {
        let mut q = good;
        f(&mut q);
        q
    };
    assert_eq!(log.add(with(|q| q.call.set(b"AB"))), Err(Reject::BadCall));
    assert_eq!(
        log.add(with(|q| q.call.set(b"ABCDEF"))),
        Err(Reject::BadCall),
        "no digit"
    );
    assert_eq!(
        log.add(with(|q| q.call.set(b"K1 ABC"))),
        Err(Reject::BadCall)
    );
    assert_eq!(log.add(with(|q| q.date = 20261301)), Err(Reject::BadDate));
    assert_eq!(log.add(with(|q| q.date = 20270229)), Err(Reject::BadDate));
    assert_eq!(log.add(with(|q| q.date = 20280229)), Ok(()));
    assert_eq!(log.add(with(|q| q.time = 240000)), Err(Reject::BadTime));
    assert_eq!(log.add(with(|q| q.time = 126000)), Err(Reject::BadTime));
    assert_eq!(
        log.add(with(|q| q.mode = Default::default())),
        Err(Reject::NoMode)
    );
    assert_eq!(log.len(), 1);
    assert_eq!(log.add(good), Ok(()));
    assert_eq!(log.add(good), Err(Reject::Full));
}

#[test]
fn control_characters_never_reach_a_field() {
    let mut q = qso("K1ABC", 20261215, 0, 14_062_000, "CW");
    q.name.set(b"Bo\r\nb\x00\x1b[2J");
    assert_eq!(q.name.as_str(), "Bob[2J");
    let mut buf = [0u8; 300];
    let n = write_record(&q, b"W1BAW", &mut buf).unwrap();
    // The only line break in a record is the one that ends it.
    assert_eq!(buf[..n].iter().filter(|&&b| b == b'\n').count(), 1);
}
