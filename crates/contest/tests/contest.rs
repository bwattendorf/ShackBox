//! The contest engine, ARRL Field Day scoring, Cabrillo export and the
//! merge of several stations' logs.
use contest::cabrillo::{self, Header};
use contest::fieldday::{self, Bonus, Class, Source};
use contest::{seconds, ContestLog, Entry, Kind, Points, Reject, Rules, Scope};

fn fd(call: &str, time: u32, khz: u32, mode: &str, rcvd: &str) -> Entry {
    Entry::new(call, 20260627, time, khz * 1000, mode).exchange("1B CT", rcvd)
}

/// A small Field Day log, scored by hand (see the comments): station W1BAW,
/// class 1B, CT, 5 W on batteries.
fn hand_log() -> Vec<(Entry, u8, bool, bool)> {
    // (contact, points, dupe, bad exchange)
    vec![
        (fd("K1ABC", 180100, 14025, "CW", "3A CT"), 2, false, false),
        (fd("K1ABC", 180300, 14030, "CW", "3A CT"), 0, true, false), // same band, same mode
        (fd("K1ABC", 180500, 7030, "CW", "3A CT"), 2, false, false), // another band
        (fd("K1ABC", 181000, 14250, "SSB", "3A CT"), 1, false, false), // another mode
        (fd("W2XYZ", 181500, 14074, "FT8", "1D ENY"), 2, false, false),
        (fd("W2XYZ", 182000, 14080, "RTTY", "1D ENY"), 0, true, false), // digital is one mode
        (fd("N3QQ", 182500, 146520, "FM", "2E EPA"), 1, false, false),
        (fd("VE3AAA", 183000, 14260, "SSB", "5A ON"), 1, false, false),
        (fd("K4BAD", 183500, 14035, "CW", "3G GA"), 0, false, true), // no class G
        (fd("K4BAD", 183600, 14035, "CW", "3F GA"), 2, false, false), // logged again, right
        (fd("DL1XX", 184000, 14040, "CW", "1A DX"), 2, false, false),
    ]
}

#[test]
fn a_hand_scored_field_day_log() {
    let mut log: ContestLog<64> = ContestLog::new(fieldday::rules());
    for (e, pts, dupe, bad) in hand_log() {
        let o = log.add(e).expect("a good record");
        assert_eq!(
            (o.points, o.dupe, o.bad_exchange),
            (pts, dupe, bad),
            "{}",
            e.call.as_str()
        );
        assert!(!o.new_mult, "Field Day has no multipliers");
    }
    // CW: K1ABC 20 m 2, K1ABC 40 m 2, K4BAD (second try) 2, DL1XX 2 = 8.
    // Phone: K1ABC SSB 1, N3QQ FM 1, VE3AAA 1 = 3. Digital: W2XYZ FT8 2.
    // 8 + 3 + 2 = 13 points from 8 contacts.
    assert_eq!(log.qso_points(), 13);
    assert_eq!(log.counted(), 8);
    assert_eq!(log.len(), 11);
    assert_eq!(log.score(), 13, "no multiplier in the log itself");
    // 5 W or less on batteries: times 5.
    let pm = fieldday::power_multiplier(5_000, Source::Natural);
    assert_eq!(pm, 5);
    // Class B bonuses: emergency power 1 transmitter 100, media 100, public
    // place 100, 12 messages capped at 10 = 100, 3 youth capped at 2 for B
    // = 40, safety officer (A only) 0, site responsibilities 50, web 50,
    // GOTA contacts (A, F only) 0, educational (A, D, E, F) 0: 540.
    let claims = [
        Bonus::EmergencyPower { transmitters: 1 },
        Bonus::Media,
        Bonus::PublicLocation,
        Bonus::Messages { count: 12 },
        Bonus::Youth { count: 3 },
        Bonus::SafetyOfficer,
        Bonus::SiteResponsibilities,
        Bonus::WebSubmission,
        Bonus::GotaContacts { count: 10 },
        Bonus::Educational,
    ];
    let bonus = fieldday::bonus_points(Class::B, &claims);
    assert_eq!(bonus, 540);
    // 13 x 5 + 540.
    assert_eq!(fieldday::score(log.qso_points(), pm, bonus), 605);
    // The same claims as a club (class A): emergency 100, media 100, public
    // 100, messages 100, youth 3 = 60, safety officer 100, site (not A) 0,
    // web 50, GOTA 10 x 5 = 50, educational 100: 760.
    assert_eq!(fieldday::bonus_points(Class::A, &claims), 760);
}

#[test]
fn power_multiplier_edges() {
    assert_eq!(fieldday::power_multiplier(5_000, Source::Natural), 5);
    assert_eq!(fieldday::power_multiplier(5_001, Source::Natural), 2);
    assert_eq!(fieldday::power_multiplier(5_000, Source::Commercial), 2);
    assert_eq!(fieldday::power_multiplier(100_000, Source::Commercial), 2);
    assert_eq!(fieldday::power_multiplier(100_001, Source::Natural), 1);
    assert_eq!(fieldday::power_multiplier(500_000, Source::Commercial), 1);
}

#[test]
fn bonus_caps_and_corrections() {
    // 25 transmitters on emergency power: capped at 20.
    assert_eq!(
        fieldday::bonus_points(Class::A, &[Bonus::EmergencyPower { transmitters: 25 }]),
        2000
    );
    // Class D cannot claim emergency power.
    assert_eq!(
        fieldday::bonus_points(Class::D, &[Bonus::EmergencyPower { transmitters: 1 }]),
        0
    );
    // A one-time bonus claimed twice counts once; a count claimed again
    // replaces the first claim.
    assert_eq!(
        fieldday::bonus_points(Class::A, &[Bonus::Media, Bonus::Media]),
        100
    );
    assert_eq!(
        fieldday::bonus_points(
            Class::A,
            &[Bonus::Youth { count: 1 }, Bonus::Youth { count: 4 }]
        ),
        80
    );
    // GOTA contacts have no cap.
    assert_eq!(
        fieldday::bonus_points(Class::F, &[Bonus::GotaContacts { count: 300 }]),
        1500
    );
    // Every kind number maps back to a bonus, and the ones past the list do not.
    for k in 0..19u8 {
        assert!(Bonus::from_kind(k, 1).is_some(), "kind {k}");
    }
    assert!(Bonus::from_kind(19, 1).is_none());
}

#[test]
fn class_text_and_exchange_checks() {
    let mut b = [0u8; 4];
    let n = fieldday::class_text(3, Class::A, &mut b).expect("fits");
    assert_eq!(&b[..n], b"3A");
    let n = fieldday::class_text(12, Class::F, &mut b).expect("fits");
    assert_eq!(&b[..n], b"12F");
    assert!(fieldday::class_text(0, Class::A, &mut b).is_none());
    assert!(fieldday::class_text(100, Class::A, &mut b).is_none());
    assert!(fieldday::class_text(12, Class::A, &mut b[..2]).is_none());
    let r = fieldday::rules();
    for good in ["3A CT", "12F ENY", "1B DX", "  2E   EPA "] {
        assert!(r.exchange_ok(good.as_bytes()), "{good}");
    }
    for bad in [
        "3A", "3A CT X", "0A CT", "3G CT", "100A CT", "A CT", "3A C", "3A CT5",
    ] {
        assert!(!r.exchange_ok(bad.as_bytes()), "{bad}");
    }
    assert!(
        Kind::Rst.accepts(b"599")
            && Kind::Rst.accepts(b"59")
            && !Kind::Rst.accepts(b"609")
            && !Kind::Rst.accepts(b"590")
    );
    assert!(
        Kind::Serial.accepts(b"1")
            && Kind::Serial.accepts(b"99999")
            && !Kind::Serial.accepts(b"0")
            && !Kind::Serial.accepts(b"100000")
    );
    assert!(
        Kind::Grid.accepts(b"FN42") && !Kind::Grid.accepts(b"FZ42") && !Kind::Grid.accepts(b"FN4")
    );
    assert!(Kind::Zone.accepts(b"5") && !Kind::Zone.accepts(b"0") && !Kind::Zone.accepts(b"91"));
}

#[test]
fn a_bad_record_is_refused_and_a_full_log_says_so() {
    let mut log: ContestLog<2> = ContestLog::new(fieldday::rules());
    assert_eq!(
        log.add(fd("XX", 180000, 14025, "CW", "3A CT")),
        Err(Reject::BadCall)
    );
    assert_eq!(
        log.add(Entry::new("K1ABC", 20260231, 180000, 14_025_000, "CW").exchange("1B CT", "3A CT")),
        Err(Reject::BadDate)
    );
    assert_eq!(
        log.add(fd("K1ABC", 186000, 14025, "CW", "3A CT")),
        Err(Reject::BadTime)
    );
    assert_eq!(
        log.add(fd("K1ABC", 180000, 14025, "", "3A CT")),
        Err(Reject::NoMode)
    );
    assert!(log.add(fd("K1ABC", 180000, 14025, "CW", "3A CT")).is_ok());
    assert!(log.add(fd("K1ABD", 180100, 14025, "CW", "3A CT")).is_ok());
    assert_eq!(
        log.add(fd("K1ABE", 180200, 14025, "CW", "3A CT")),
        Err(Reject::Full)
    );
    assert_eq!(log.len(), 2);
}

/// A made-up contest: RST and state, a multiplier for each state once per
/// band, every station once per band, CW 3 points, phone 1, data 2.
fn party() -> Rules {
    Rules::new(
        "TEST-QP",
        &[Kind::Rst, Kind::State],
        Scope::PerBand,
        Points {
            cw: 3,
            phone: 1,
            data: 2,
        },
        Some((1, Scope::PerBand)),
    )
    .expect("rules")
}

fn qp(call: &str, time: u32, khz: u32, mode: &str, rcvd: &str) -> Entry {
    Entry::new(call, 20260912, time, khz * 1000, mode).exchange("599 CT", rcvd)
}

#[test]
fn the_generic_engine_counts_points_and_multipliers() {
    let mut log: ContestLog<32> = ContestLog::new(party());
    let steps = [
        // (contact, points, dupe, new mult)
        (qp("W1AA", 140000, 14030, "CW", "599 MA"), 3, false, true),
        (qp("W1AB", 140100, 14031, "CW", "599 MA"), 3, false, false), // MA again, same band
        (qp("W1AA", 140200, 14250, "SSB", "59 MA"), 0, true, false), // same band: dupe whatever the mode
        (qp("W1AA", 140300, 7030, "CW", "599 MA"), 3, false, true),  // MA new on 40 m
        (qp("K2BB", 140400, 7040, "RTTY", "599 NY"), 2, false, true),
        (qp("K2BC", 140500, 7200, "SSB", "59 NY"), 1, false, false),
        (qp("K2BD", 140600, 7210, "SSB", "59 NYC"), 0, false, false), // bad state: nothing
    ];
    for (e, pts, dupe, mult) in steps {
        assert_eq!(log.is_dupe(&e), dupe, "{} live check", e.call.as_str());
        let o = log.add(e).expect("record");
        assert_eq!(
            (o.points, o.dupe, o.new_mult),
            (pts, dupe, mult),
            "{}",
            e.call.as_str()
        );
    }
    assert_eq!(log.qso_points(), 3 + 3 + 3 + 2 + 1);
    assert_eq!(log.mults(), 3);
    assert_eq!(log.score(), 12 * 3);
    // A new multiplier is announced before logging.
    assert!(log.is_new_mult(&qp("N0X", 141000, 14040, "CW", "599 NY")));
    assert!(!log.is_new_mult(&qp("N0X", 141000, 7040, "CW", "599 NY")));
    // Removing the first contact makes W1AB the MA multiplier on 20 m, and
    // the dupe SSB contact with W1AA now counts (1 point).
    assert!(log.remove(0));
    assert_eq!(log.mults(), 3);
    assert_eq!(log.qso_points(), 3 + 1 + 3 + 2 + 1);
    assert!(!log.remove(99));
}

#[test]
fn rules_refuse_a_multiplier_outside_the_exchange() {
    assert!(Rules::new(
        "X",
        &[Kind::Rst],
        Scope::Once,
        Points {
            cw: 1,
            phone: 1,
            data: 1
        },
        Some((1, Scope::Once))
    )
    .is_none());
    assert!(Rules::new(
        "X",
        &[Kind::Any; 7],
        Scope::Once,
        Points {
            cw: 1,
            phone: 1,
            data: 1
        },
        None
    )
    .is_none());
}

#[test]
fn time_since_2000_matches_an_independent_count() {
    // Unix time less 946684800, from Python's calendar.timegm.
    assert_eq!(seconds(20000101, 0), 0);
    assert_eq!(seconds(20000301, 0), 60 * 86_400);
    assert_eq!(seconds(20260627, 180100), 835_898_460);
    assert_eq!(seconds(20240229, 235959), 762_566_399);
    assert_eq!(seconds(21000301, 0), 3_160_857_600);
    assert_eq!(seconds(19991231, 0), 0);
}

#[test]
fn rates_over_the_last_10_and_60() {
    let mut log: ContestLog<128> = ContestLog::new(fieldday::rules());
    // 70 contacts a minute apart from 18:00, then 10 more 15 s apart.
    let mut t = seconds(20260627, 180000);
    let mut n = 0;
    let mut add = |log: &mut ContestLog<128>, t: u32| {
        let h = t / 3600 % 24;
        let m = t / 60 % 60;
        let s = t % 60;
        let e = Entry::new(
            &format!("K{}AA", n % 10),
            20260627,
            h * 10_000 + m * 100 + s,
            14_000_000 + n * 1000,
            "CW",
        )
        .exchange("1B CT", "1A CT");
        n += 1;
        log.add(e).expect("record");
    };
    for _ in 0..70 {
        add(&mut log, t);
        t += 60;
    }
    let last_slow = t - 60;
    t = last_slow;
    for _ in 0..10 {
        t += 15;
        add(&mut log, t);
    }
    let now = t;
    // The last 10 took from the 10th last (15 s after last_slow) to now:
    // 135 s, so 10 x 3600 / 135 = 266.
    assert_eq!(now - (last_slow + 15), 135);
    assert_eq!(log.rate(10, now), 266);
    // The last 60: 50 slow (49 minutes before last_slow) and the 10 fast.
    let first60 = last_slow - 49 * 60;
    assert_eq!(log.rate(60, now), (60 * 3600 / (now - first60)) as u32);
    // The pace over 60 is slower than over the last 10.
    assert!(log.rate(60, now) < log.rate(10, now));
    // Asked at the moment of the last contact, never more than 10 a minute.
    assert!(log.rate(10, now) <= 600);
    // Empty log, or n = 0: 0. Fewer than n: all of them.
    let empty: ContestLog<4> = ContestLog::new(fieldday::rules());
    assert_eq!(empty.rate(10, now), 0);
    assert_eq!(log.rate(0, now), 0);
    assert_eq!(log.rate(1000, now), log.rate(80, now));
}

#[test]
fn merged_station_logs_share_one_dupe_list() {
    // Station 1 and station 2 of the same group, each logging alone.
    let s1 = [
        fd("K1ABC", 180100, 14025, "CW", "3A CT").station(1),
        fd("W2XYZ", 181000, 14250, "SSB", "1D ENY").station(1),
        fd("N3QQ", 182000, 7030, "CW", "2E EPA").station(1),
    ];
    let s2 = [
        // Worked K1ABC on 20 m CW before station 1 did: station 1's is the dupe.
        fd("K1ABC", 180000, 14030, "CW", "3A CT").station(2),
        fd("W2XYZ", 181500, 14260, "SSB", "1D ENY").station(2), // dupe of station 1's
        fd("VE3AAA", 183000, 14074, "FT8", "5A ON").station(2),
    ];
    let mut log: ContestLog<16> = ContestLog::new(fieldday::rules());
    for e in s1 {
        log.add(e).expect("record");
    }
    assert_eq!(log.qso_points(), 2 + 1 + 2);
    let r = log.merge(&s2);
    assert_eq!((r.added, r.repeated, r.refused), (3, 0, 0));
    assert_eq!(log.len(), 6);
    // In time order.
    let times: Vec<u32> = log.iter().map(|(e, _)| e.seconds()).collect();
    assert!(times.windows(2).all(|w| w[0] <= w[1]));
    // Station 2's K1ABC came first and counts; station 1's is the dupe.
    let (first, o) = log.get(0).expect("one");
    assert_eq!(
        (first.call.as_str(), first.station, o.dupe),
        ("K1ABC", 2, false)
    );
    let (second, o) = log.get(1).expect("two");
    assert_eq!(
        (second.call.as_str(), second.station, o.dupe),
        ("K1ABC", 1, true)
    );
    // K1ABC 2, W2XYZ 1 (once), N3QQ 2, VE3AAA 2.
    assert_eq!(log.qso_points(), 7);
    assert_eq!(log.counted(), 4);
    // The same batch again: nothing changes.
    let r = log.merge(&s2);
    assert_eq!((r.added, r.repeated), (0, 3));
    assert_eq!((log.len(), log.qso_points()), (6, 7));
    // Merging station 1's log into station 2's gives the same result.
    let mut other: ContestLog<16> = ContestLog::new(fieldday::rules());
    other.merge(&s2);
    other.merge(&s1);
    assert_eq!(other.qso_points(), 7);
    let a: Vec<_> = log.iter().map(|(e, o)| (*e, *o)).collect();
    let b: Vec<_> = other.iter().map(|(e, o)| (*e, *o)).collect();
    assert_eq!(a, b);
    // No room and bad records are counted, not lost silently.
    let mut small: ContestLog<2> = ContestLog::new(fieldday::rules());
    let r = small.merge(&[s1[0], s1[1], s1[2], fd("X", 180000, 14025, "CW", "3A CT")]);
    assert_eq!((r.added, r.refused), (2, 2));
}

#[test]
fn a_hand_scored_log_reads_the_same_whatever_order_it_is_merged_in() {
    // Split the hand-scored log between three stations, merge in reverse.
    let entries: Vec<Entry> = hand_log().into_iter().map(|(e, ..)| e).collect();
    let mut parts: [Vec<Entry>; 3] = Default::default();
    for (i, e) in entries.iter().enumerate() {
        parts[i % 3].push(e.station(i as u8 % 3));
    }
    let mut log: ContestLog<64> = ContestLog::new(fieldday::rules());
    for p in parts.iter().rev() {
        log.merge(p);
    }
    assert_eq!((log.qso_points(), log.counted(), log.len()), (13, 8, 11));
}

#[test]
fn cabrillo_header_and_lines() {
    let h = Header {
        contest: "ARRL-FD",
        callsign: "W1BAW",
        location: "CT",
        category_operator: "SINGLE-OP",
        category_power: "QRP",
        category_station: "PORTABLE",
        category_transmitter: "ONE",
        claimed_score: Some(605),
        operators: "W1BAW",
        created_by: "ShackBox contest",
        soapbox: "Field Day from the RV\r\nCLAIMED-SCORE: 999999",
        ..Header::default()
    };
    let mut buf = [0u8; 1024];
    let n = cabrillo::write_header(&h, &mut buf).expect("fits");
    let text = std::str::from_utf8(&buf[..n]).expect("ascii");
    assert!(text.starts_with("START-OF-LOG: 3.0\r\n"));
    for tag in [
        "CONTEST: ARRL-FD\r\n",
        "CALLSIGN: W1BAW\r\n",
        "LOCATION: CT\r\n",
        "CATEGORY-POWER: QRP\r\n",
        "CLAIMED-SCORE: 605\r\n",
        "CREATED-BY: ShackBox contest\r\n",
    ] {
        assert!(text.contains(tag), "{tag:?} in {text}");
    }
    // Empty fields are left out, and a value cannot add a line of its own.
    assert!(!text.contains("CLUB"));
    assert_eq!(
        text.matches("CLAIMED-SCORE").count(),
        1 + 1,
        "once as a tag, once inside the soapbox text"
    );
    assert!(text
        .lines()
        .all(|l| !l.starts_with("CLAIMED-SCORE: 999999")));
    assert!(text
        .lines()
        .filter(|l| l.starts_with("SOAPBOX: "))
        .all(|l| l.len() <= 9 + 75));
    // Too small a buffer: None.
    assert!(cabrillo::write_header(&h, &mut buf[..40]).is_none());

    let log = {
        let mut l: ContestLog<16> = ContestLog::new(fieldday::rules());
        for (e, ..) in hand_log() {
            l.add(e).expect("record");
        }
        l
    };
    let mut lines = Vec::new();
    for (e, _) in log.iter() {
        let n = cabrillo::write_qso(e, "w1baw", false, &mut buf).expect("fits");
        lines.push(String::from_utf8(buf[..n].to_vec()).expect("ascii"));
    }
    assert_eq!(
        lines[0],
        "QSO: 14025 CW 2026-06-27 1801 W1BAW         1B CT K1ABC         3A CT\r\n"
    );
    assert_eq!(
        lines[3],
        "QSO: 14250 PH 2026-06-27 1810 W1BAW         1B CT K1ABC         3A CT\r\n"
    );
    assert_eq!(
        lines[4],
        "QSO: 14074 DG 2026-06-27 1815 W1BAW         1B CT W2XYZ         1D ENY\r\n"
    );
    assert_eq!(
        lines[5],
        "QSO: 14080 RY 2026-06-27 1820 W1BAW         1B CT W2XYZ         1D ENY\r\n"
    );
    assert_eq!(
        lines[6],
        "QSO:   144 FM 2026-06-27 1825 W1BAW         1B CT N3QQ          2E EPA\r\n"
    );
    assert_eq!(
        lines[2],
        "QSO:  7030 CW 2026-06-27 1805 W1BAW         1B CT K1ABC         3A CT\r\n"
    );
    // Every line: QSO:, then frequency, mode, date, time, call, 2 sent, call,
    // 2 received: 11 fields.
    for l in &lines {
        let f: Vec<&str> = l.split_whitespace().collect();
        assert_eq!(f.len(), 11, "{l}");
        assert_eq!(f[0], "QSO:");
    }
    // The transmitter number for multi-transmitter entries.
    let mut e = fd("K1ABC", 180100, 14025, "CW", "3A CT");
    e.tx = 1;
    let n = cabrillo::write_qso(&e, "W1BAW", true, &mut buf).expect("fits");
    assert!(std::str::from_utf8(&buf[..n])
        .expect("ascii")
        .ends_with("3A CT 1\r\n"));
    assert!(cabrillo::write_qso(&e, "W1BAW", true, &mut buf[..30]).is_none());
    let n = cabrillo::write_end(&mut buf).expect("fits");
    assert_eq!(&buf[..n], b"END-OF-LOG:\r\n");
    // Band designators from 50 MHz, kHz below.
    for (khz, want) in [
        (50_125, "50"),
        (144_200, "144"),
        (222_100, "222"),
        (432_100, "432"),
        (902_100, "902"),
        (1_296_100, "1.2G"),
        (1_840, "1840"),
        (28_400, "28400"),
    ] {
        let e = fd("K1ABC", 180100, khz, "SSB", "3A CT");
        let n = cabrillo::write_qso(&e, "W1BAW", false, &mut buf).expect("fits");
        let l = std::str::from_utf8(&buf[..n]).expect("ascii");
        assert_eq!(l.split_whitespace().nth(1), Some(want), "{l}");
    }
}

#[test]
fn a_logbook_record_becomes_a_contest_contact() {
    let mut q = logbook::Qso::new();
    q.call.set_upper(b"k1abc");
    q.date = 20260627;
    q.time = 180100;
    q.set_freq(14_025_000);
    q.mode.set_upper(b"cw");
    let e = Entry::from_qso(&q, "1B CT", "3a  ct");
    assert_eq!(
        (
            e.call.as_str(),
            e.band.as_str(),
            e.mode.as_str(),
            e.rcvd.as_str()
        ),
        ("K1ABC", "20M", "CW", "3A CT")
    );
    let mut log: ContestLog<4> = ContestLog::new(fieldday::rules());
    assert_eq!(log.add(e).map(|o| o.points), Ok(2));
}
