//! NMEA in, fixes out, filter and file splitting. All positions are made
//! up (open ocean near 10 N 40 W); no real track is used.
use nmea::{
    checked_body, civil_from_days, days_from_civil, distance_m, file_name, Assembler, Filter,
    FilterCfg, Fix, Place, SplitRule, Splitter, Verdict,
};

/// A sentence with its checksum and CR LF.
fn s(body: &str) -> String {
    let c = body.bytes().fold(0u8, |a, b| a ^ b);
    format!("${body}*{c:02X}\r\n")
}

fn feed(a: &mut Assembler, text: &str) -> Vec<Fix> {
    text.bytes().filter_map(|b| a.push(b)).collect()
}

const RMC: &str = "GNRMC,123456.50,A,1030.0000,N,04015.0000,W,10.0,090.5,171226,,,A";
const GGA: &str = "GNGGA,123456.50,1030.0000,N,04015.0000,W,1,08,0.9,12.3,M,40.0,M,,";

#[test]
fn checksums() {
    assert!(
        checked_body(b"$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A")
            .is_some()
    );
    assert!(
        checked_body(b"$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6a")
            .is_some()
    );
    assert!(
        checked_body(b"$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6B")
            .is_none()
    );
    assert!(
        checked_body(b"$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W")
            .is_none()
    );
    assert!(
        checked_body(b"$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A0")
            .is_none()
    );
    assert!(checked_body(b"$GPRMC,123519*").is_none());
    assert!(checked_body(b"GPRMC,1*00").is_none());
}

#[test]
fn rmc_and_gga_merge_into_one_fix() {
    let want = Fix {
        t: 1_797_510_896,
        ms: 500,
        lat_e7: 105_000_000,
        lon_e7: -402_500_000,
        alt_dm: Some(123),
        speed_cms: 514,
        course_cdeg: Some(9050),
        sats: Some(8),
        hdop_x100: Some(90),
        valid: true,
    };
    // Either order gives the fix as soon as the second sentence is in.
    let mut a = Assembler::new();
    assert_eq!(feed(&mut a, &s(RMC)), vec![]);
    assert_eq!(feed(&mut a, &s(GGA)), vec![want]);
    let mut a = Assembler::new();
    assert_eq!(feed(&mut a, &s(GGA)), vec![]);
    assert_eq!(feed(&mut a, &s(RMC)), vec![want]);
    assert_eq!(a.flush(), None);
    let c = a.counts();
    assert_eq!(
        (c.lines, c.fixes, c.bad_checksum, c.bad_field, c.other),
        (2, 1, 0, 0, 0)
    );
}

#[test]
fn rmc_alone_and_seconds_that_do_not_match() {
    let mut a = Assembler::new();
    let r2 = RMC.replace("123456.50", "123457.50");
    // RMC only: the first comes out when the next second's RMC arrives,
    // without altitude.
    assert_eq!(feed(&mut a, &s(RMC)), vec![]);
    let f = feed(&mut a, &s(&r2));
    assert_eq!(f.len(), 1);
    assert_eq!(
        (f[0].t, f[0].alt_dm, f[0].sats, f[0].valid),
        (1_797_510_896, None, None, true)
    );
    // A GGA of another second does not join it; the waiting RMC comes out.
    let g3 = GGA.replace("123456.50", "123458.50");
    let f = feed(&mut a, &s(&g3));
    assert_eq!(f.len(), 1);
    assert_eq!((f[0].t, f[0].alt_dm), (1_797_510_897, None));
    // The flush gives nothing more (the GGA waits for its RMC).
    assert_eq!(a.flush(), None);
    let r3 = RMC.replace("123456.50", "123458.50");
    let f = feed(&mut a, &s(&r3));
    assert_eq!((f.len(), f[0].alt_dm), (1, Some(123)));
    // An RMC at end of input comes out with flush.
    feed(&mut a, &s(&RMC.replace("123456.50", "123459.00")));
    assert_eq!(a.flush().map(|f| (f.t, f.ms)), Some((1_797_510_899, 0)));
}

#[test]
fn no_fix_is_marked_or_dropped() {
    let mut a = Assembler::new();
    // Status V with empty fields: nothing at all.
    assert_eq!(
        feed(&mut a, &s("GPRMC,123456.00,V,,,,,,,171226,,,N")),
        vec![]
    );
    assert_eq!(a.flush(), None);
    // Status V with an old position: a fix marked not valid.
    let v = RMC.replace(",A,1030", ",V,1030");
    feed(&mut a, &s(&v));
    assert!(!a.flush().unwrap().valid);
    // Mode N.
    feed(&mut a, &s(&RMC.replace(",,,A", ",,,N")));
    assert!(!a.flush().unwrap().valid);
    // GGA quality 0.
    feed(&mut a, &s(&GGA.replace(",W,1,08", ",W,0,08")));
    assert!(!feed(&mut a, &s(RMC))[0].valid);
    // GGA quality 0 with empty position.
    feed(&mut a, &s("GPGGA,123456.50,,,,,0,00,99.9,,,,,,"));
    assert!(!feed(&mut a, &s(RMC))[0].valid);
    // Standing still: empty course and speed.
    feed(
        &mut a,
        &s("GPRMC,000000,A,1030.0000,N,04015.0000,W,,,010127,,"),
    );
    let f = a.flush().unwrap();
    assert_eq!((f.speed_cms, f.course_cdeg, f.t), (0, None, 1_798_761_600));
}

#[test]
fn other_lines_and_junk() {
    let mut a = Assembler::new();
    let mut text = String::new();
    text += "garbage before $ the first line\n";
    text += &s("GPGSV,3,1,11,03,03,111,00,04,15,270,00,06,01,010,00,13,06,292,00");
    text += &s("GPGSA,A,3,04,05,,09,12,,,24,,,,,2.5,1.3,2.1");
    text += &s("PUBX,00,123456.00,1030.0000,N"); // proprietary
    text += "$GPRMC,broken*00\r\n"; // bad checksum
    text += &s("GPRMC,123456,A,1099.0000,N,04015.0000,W,1,1,171226,,"); // bad minutes
    text += &s("GPRMC,123456,A,1030.0000,N,04015.0000,W,1,1,321226,,"); // bad date
    text += &format!("${}\r\n", "X".repeat(200)); // too long
    text += &s(RMC);
    text += "\n\n";
    text += &s(GGA)[..20]; // cut off, then a new line starts
    text += &s(GGA);
    let f = feed(&mut a, &text);
    assert_eq!(f.len(), 1);
    let c = a.counts();
    assert_eq!(c.other, 3);
    assert_eq!(c.bad_checksum, 2, "the broken one and the cut-off line");
    assert_eq!(c.bad_field, 2);
    assert_eq!(c.too_long, 1);
    // LF only works too.
    let mut a = Assembler::new();
    let lf = s(RMC).replace("\r\n", "\n") + &s(GGA).replace("\r\n", "\n");
    assert_eq!(feed(&mut a, &lf).len(), 1);
}

#[test]
fn every_single_byte_change_is_caught_or_harmless() {
    let line = s(RMC) + &s(GGA);
    let mut good = Assembler::new();
    let want = feed(&mut good, &line);
    let bytes = line.as_bytes();
    let mut checked = 0;
    for k in 0..bytes.len() {
        for v in [
            b'0', b'5', b'9', b'A', b'N', b'S', b',', b'.', b'*', b'$', b'\n', 0x80, b'a',
        ] {
            if bytes[k] == v {
                continue;
            }
            let mut b = bytes.to_vec();
            b[k] = v;
            let mut a = Assembler::new();
            let mut got: Vec<Fix> = b.iter().filter_map(|&c| a.push(c)).collect();
            got.extend(a.flush());
            // Either the same fix (e.g. a lower-case checksum digit, the
            // altitude unit, a byte outside the sentence) or the RMC alone
            // or nothing; never a fix with other numbers.
            for f in &got {
                let w = want[0];
                assert_eq!(
                    (f.t, f.ms, f.lat_e7, f.lon_e7, f.speed_cms, f.course_cdeg),
                    (w.t, w.ms, w.lat_e7, w.lon_e7, w.speed_cms, w.course_cdeg),
                    "byte {k} -> {v}"
                );
                assert!(f.alt_dm.is_none() || f.alt_dm == w.alt_dm);
            }
            checked += 1;
        }
    }
    println!("{checked} single-byte changes checked");
}

#[test]
fn random_bytes_never_panic() {
    let mut a = Assembler::new();
    let mut x: u32 = 12345;
    let mut n = 0;
    for _ in 0..2_000_000 {
        x = x.wrapping_mul(1_103_515_245).wrapping_add(12345);
        let c = match (x >> 16) % 8 {
            0 => b'$',
            1 => b',',
            2 => b'\n',
            3 => b'*',
            _ => (x >> 8) as u8,
        };
        n += usize::from(a.push(c).is_some());
    }
    println!("random bytes: {n} fixes, counts {:?}", a.counts());
    assert_eq!(n, 0);
}

#[test]
fn dates_round_trip() {
    for d in -1000..80_000 {
        let (y, m, dd) = civil_from_days(d);
        assert_eq!(days_from_civil(y, m, dd), d);
    }
    assert_eq!(days_from_civil(2000, 1, 1) * 86_400, 946_684_800);
}

/// A fix at second `k` of a drive east at `v` m/s from 10 N 40 W.
fn drive(k: u32, v: f64) -> Fix {
    let lon = -40.0 + v * f64::from(k) / (111_195.0 * 10f64.to_radians().cos());
    Fix {
        t: 1_797_510_000 + k,
        ms: 0,
        lat_e7: 100_000_000,
        lon_e7: (lon * 1e7).round() as i32,
        alt_dm: Some(100),
        speed_cms: (v * 100.0) as u32,
        course_cdeg: Some(9000),
        sats: Some(9),
        hdop_x100: Some(90),
        valid: true,
    }
}

#[test]
fn filter_drops_bad_fixes_and_jumps() {
    let mut f = Filter::new(FilterCfg::DEFAULT);
    let a = drive(0, 30.0);
    let b = drive(60, 30.0);
    // 30 m/s for a minute, measured.
    let d = distance_m(&a, &b);
    assert!((d - 1800.0).abs() < 2.0, "{d}");
    let mut verdicts = Vec::new();
    for k in 0..120 {
        let mut x = drive(k, 30.0);
        if (40..42).contains(&k) {
            // Two fixes 5 km north (a multipath jump).
            x.lat_e7 += 450_000;
        }
        if k == 50 {
            x.hdop_x100 = Some(800);
        }
        if k == 51 {
            x.sats = Some(3);
        }
        if k == 52 {
            x.valid = false;
        }
        verdicts.push(f.check(&x));
        if k == 60 {
            // The same second again.
            verdicts.push(f.check(&x));
        }
    }
    let count = |v: Verdict| verdicts.iter().filter(|&&x| x == v).count();
    assert_eq!(count(Verdict::Jump), 2);
    assert_eq!(count(Verdict::Poor), 2);
    assert_eq!(count(Verdict::NoFix), 1);
    assert_eq!(count(Verdict::Old), 1);
    assert_eq!(count(Verdict::Accept), 115);
    // Unknown satellites or HDOP are not held against a fix.
    let mut x = drive(200, 30.0);
    x.sats = None;
    x.hdop_x100 = None;
    assert_eq!(f.check(&x), Verdict::Accept);
}

#[test]
fn filter_takes_a_new_place_after_agreeing_jumps() {
    let mut f = Filter::new(FilterCfg::DEFAULT);
    for k in 0..10 {
        assert_eq!(f.check(&drive(k, 1.0)), Verdict::Accept);
    }
    // The receiver now says 50 km away and stays there.
    let mut v = Vec::new();
    for k in 10..20 {
        let mut x = drive(k, 1.0);
        x.lat_e7 += 4_500_000;
        v.push(f.check(&x));
    }
    assert_eq!(
        &v[..5],
        &[Verdict::Jump; 4][..]
            .iter()
            .copied()
            .chain([Verdict::Accept])
            .collect::<Vec<_>>()[..]
    );
    assert!(v[5..].iter().all(|&x| x == Verdict::Accept));
    // Jumps that disagree with each other never re-anchor.
    let mut f = Filter::new(FilterCfg::DEFAULT);
    f.check(&drive(0, 1.0));
    for k in 1..30 {
        let mut x = drive(k, 1.0);
        x.lat_e7 += if k % 2 == 0 { 4_500_000 } else { -4_500_000 };
        assert_eq!(f.check(&x), Verdict::Jump);
    }
    // A slow drive across the date line is not a jump.
    let mut f = Filter::new(FilterCfg::DEFAULT);
    let mut x = drive(0, 1.0);
    x.lon_e7 = 1_799_999_990;
    assert_eq!(f.check(&x), Verdict::Accept);
    x.t += 1;
    x.lon_e7 = -1_799_999_990;
    assert_eq!(f.check(&x), Verdict::Accept);
}

#[test]
fn whole_hour_of_nmea() {
    // One hour at 1 Hz with GSA/GSV between, GGA before RMC, driving.
    let mut text = String::new();
    for k in 0..3600u32 {
        let fx = drive(k, 25.0);
        let lon = -(fx.lon_e7 as f64) / 1e7;
        let lon_s = format!(
            "{:03}{:07.4}",
            lon as u32,
            (lon - (lon as u32) as f64) * 60.0
        );
        let secs = 12 * 3600 + k;
        let tm = format!("{:02}{:02}{:02}.00", secs / 3600, secs / 60 % 60, secs % 60);
        text += &s(&format!(
            "GPGGA,{tm},1000.0000,N,{lon_s},W,1,09,0.9,10.0,M,40.0,M,,"
        ));
        text += &s("GPGSA,A,3,04,05,,09,12,,,24,,,,,2.5,1.3,2.1");
        text += &s(&format!(
            "GPRMC,{tm},A,1000.0000,N,{lon_s},W,48.6,090.0,171226,,,A"
        ));
    }
    let mut a = Assembler::new();
    let mut f = Filter::new(FilterCfg::DEFAULT);
    let fixes = feed(&mut a, &text);
    let accepted = fixes
        .iter()
        .filter(|x| f.check(x) == Verdict::Accept)
        .count();
    let first = fixes[0];
    let last = fixes[fixes.len() - 1];
    let d = distance_m(&first, &last);
    println!(
        "hour of NMEA: {} fixes, {accepted} accepted, {d:.0} m driven (25 m/s x 3599 s = 89975)",
        fixes.len()
    );
    assert_eq!(fixes.len(), 3600);
    assert_eq!(accepted, 3600);
    assert!((d - 89_975.0).abs() < 100.0);
    assert!(fixes.windows(2).all(|w| w[1].t == w[0].t + 1));
    assert_eq!(fixes[0].speed_cms, 2500);
}

#[test]
fn file_names() {
    assert_eq!(&file_name(1_797_510_896, 0, b"GPX"), b"T2612170.GPX");
    assert_eq!(&file_name(1_797_510_896, 10, b"CSV"), b"T261217A.CSV");
    assert_eq!(&file_name(946_684_800, 35, b"GPX"), b"T000101Z.GPX");
}

#[test]
fn splitter_by_day_and_size() {
    let t0 = 1_797_551_990; // 2026-12-17 23:59:50
    let mut sp = Splitter::new(
        SplitRule {
            max_bytes: 1000,
            reserve: 50,
            per_day: true,
        },
        *b"GPX",
    );
    let mut names = Vec::new();
    let mut place = |sp: &mut Splitter, t: u32, len: u32| {
        if let Place::NewFile { name } = sp.place(t, len) {
            names.push(String::from_utf8(name.to_vec()).unwrap());
            sp.wrote(200); // the header
        }
    };
    for k in 0..20 {
        place(&mut sp, t0 + k, 100);
    }
    // Header 200 + points of 100 + 50 reserved: the 8th point would make
    // 200 + 800 + 50 = 1050 > 1000, so it starts the next file; midnight
    // starts the 18th's first file.
    assert_eq!(
        names,
        vec![
            "T2612170.GPX",
            "T2612171.GPX",
            "T2612180.GPX",
            "T2612181.GPX"
        ]
    );
    assert!(sp.bytes() + 50 <= 1000);
    // After the 36th name of a day, the last file keeps growing.
    let mut sp = Splitter::new(
        SplitRule {
            max_bytes: 100,
            reserve: 0,
            per_day: true,
        },
        *b"CSV",
    );
    let mut n = 0;
    for k in 0..50 {
        if let Place::NewFile { name } = sp.place(t0 - 1000 + k, 100) {
            n += 1;
            assert_eq!(name[7], b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ"[n - 1]);
        }
    }
    assert_eq!(n, 36);
    assert_eq!(sp.bytes(), 1500);
    // Without per_day, midnight does not start a file.
    let mut sp = Splitter::new(
        SplitRule {
            max_bytes: 10_000,
            reserve: 0,
            per_day: false,
        },
        *b"GPX",
    );
    assert!(matches!(sp.place(t0, 10), Place::NewFile { .. }));
    assert_eq!(sp.place(t0 + 20, 10), Place::Append);
    // Resume after a restart: appends to the given file, then counts on.
    let mut sp = Splitter::new(
        SplitRule {
            max_bytes: 1000,
            reserve: 0,
            per_day: true,
        },
        *b"GPX",
    );
    sp.resume(t0, 3, 950);
    assert_eq!(sp.place(t0 + 1, 40), Place::Append);
    assert_eq!(
        sp.place(t0 + 2, 40),
        Place::NewFile {
            name: *b"T2612174.GPX"
        }
    );
    sp.close();
    assert_eq!(
        sp.place(t0 + 3, 40),
        Place::NewFile {
            name: *b"T2612175.GPX"
        }
    );
}

#[test]
fn mutated_fields_with_good_checksums_never_panic() {
    // Bytes of RMC and GGA bodies changed at random, checksum made right
    // again, so the field readers see the junk.
    let mut x: u32 = 99;
    let mut rnd = || {
        x = x.wrapping_mul(1_103_515_245).wrapping_add(12345);
        x >> 8
    };
    let alphabet = b"0123456789.,-NSEWAVM*$ \x7f";
    let mut a = Assembler::new();
    let mut fixes = 0;
    for _ in 0..200_000 {
        let base = if rnd() % 2 == 0 { RMC } else { GGA };
        let mut b = base.as_bytes().to_vec();
        for _ in 0..1 + rnd() % 4 {
            let k = (rnd() as usize) % b.len();
            match rnd() % 3 {
                0 => b[k] = alphabet[(rnd() as usize) % alphabet.len()],
                1 => {
                    b.remove(k);
                }
                _ => b.insert(k, alphabet[(rnd() as usize) % alphabet.len()]),
            }
        }
        let body = String::from_utf8_lossy(&b).into_owned();
        for f in feed(&mut a, &s(&body)).into_iter().chain(a.flush()) {
            fixes += 1;
            assert!(f.lat_e7.abs() <= 900_000_000 && f.lon_e7.abs() <= 1_800_000_000);
            assert!(f.ms < 1000);
            assert!(f.course_cdeg.is_none_or(|c| c < 36_000));
        }
    }
    println!("mutated sentences: {fixes} fixes, counts {:?}", a.counts());
}

/// A speed so large that knots x 1852 passes i64::MAX is refused, not
/// wrapped (in release it wrapped to a plausible 0 cm/s; with overflow
/// checks it panicked).
#[test]
fn rmc_speed_past_i64_is_refused() {
    let mut a = Assembler::new();
    // 9960444964206.022 kn: x 1852 in milli-knots is 2^64 + 1128.
    let rmc = RMC.replace(",10.0,", ",9960444964206.022,");
    feed(&mut a, &s(&rmc));
    assert_eq!(a.flush(), None);
    // The same sentence with a sane speed still gives a fix.
    feed(&mut a, &s(RMC));
    assert!(a.flush().is_some());
}
