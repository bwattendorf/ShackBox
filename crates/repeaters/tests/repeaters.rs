use repeaters::*;

#[test]
fn fixed_point_numbers() {
    assert_eq!(fixed(b"146.940", 3), Some(146_940));
    assert_eq!(fixed(b"146.94", 3), Some(146_940));
    assert_eq!(fixed(b" 146.9405 ", 3), Some(146_940));
    assert_eq!(fixed(b"-0.600", 3), Some(-600));
    assert_eq!(fixed(b"+5", 3), Some(5_000));
    assert_eq!(fixed(b"-71.0589", 7), Some(-710_589_000));
    assert_eq!(fixed(b"41.8", 7), Some(418_000_000));
    assert_eq!(fixed(b"100.0", 1), Some(1000));
    for bad in [
        &b""[..],
        b"-",
        b".",
        b"1.2.3",
        b"12a",
        b"1234567890.1",
        b"--1",
    ] {
        assert_eq!(fixed(bad, 3), None, "{:?}", String::from_utf8_lossy(bad));
    }
}

const HEADER: &[u8] = b"Frequency,Offset,Tone,Mode,Call,Name,Lat,Lon";

fn one(line: &[u8]) -> Result<Option<Repeater>, LineError> {
    let mut r = Reader::new();
    assert_eq!(r.line(HEADER), Ok(None));
    r.line(line)
}

#[test]
fn reads_lines() {
    let r = one(b"146.940,-0.600,100.0,FM,TEST1,Hilltop,42.3601,-71.0589")
        .unwrap()
        .unwrap();
    assert_eq!(
        (r.out_khz, r.offset_khz, r.tone_dhz, r.mode),
        (146_940, -600, 1000, Mode::Fm)
    );
    assert_eq!((r.lat_e7, r.lon_e7), (423_601_000, -710_589_000));
    assert_eq!(&r.call[..5], b"TEST1");
    assert_eq!(&r.name[..7], b"Hilltop");
    // Empty tone and offset, quoted name with a comma, D-STAR.
    let r = one(b"145.670,,,DSTAR,TEST2,\"Town, Main St\",42.0,-71.5")
        .unwrap()
        .unwrap();
    assert_eq!((r.offset_khz, r.tone_dhz, r.mode), (0, 0, Mode::Dv));
    assert_eq!(&r.name[..12], b"Town, Main S");
    // Comments and blank lines.
    assert_eq!(one(b"# a comment"), Ok(None));
    assert_eq!(one(b"   "), Ok(None));
    // Bad values.
    assert_eq!(one(b"abc,,,FM,X,Y,42,-71"), Err(LineError::BadValue));
    assert_eq!(one(b"146.94,,50.0,FM,X,Y,42,-71"), Err(LineError::BadValue));
    assert_eq!(one(b"146.94,,,FM,X,Y,95,-71"), Err(LineError::BadValue));
    assert_eq!(one(b"146.94,,,FM,X,Y,42,"), Err(LineError::BadValue));
    assert_eq!(
        one(b"146.94,,,FM,X,\"unclosed,42,-71"),
        Err(LineError::TooLong)
    );
    let many = [b"1,".repeat(30), b"1".to_vec()].concat();
    assert_eq!(one(&many), Err(LineError::TooLong));
}

#[test]
fn header_in_any_order_with_input_and_dcs() {
    let mut r = Reader::new();
    assert_eq!(
        r.line(b"Lon,Lat,Callsign,Output,Input,DCS,PL,Extra,Location"),
        Ok(None)
    );
    let x = r
        .line(b"-71.1,42.2,TEST3,442.500,447.500,023,,whatever,Ridge")
        .unwrap()
        .unwrap();
    assert_eq!(
        (x.out_khz, x.offset_khz, x.dcs, x.tone_dhz),
        (442_500, 5_000, 23, 0)
    );
    assert_eq!(&x.name[..5], b"Ridge");
    let mut r = Reader::new();
    assert_eq!(r.line(b"Frequency,Call,Lat"), Err(LineError::BadHeader));
    assert_eq!(r.errors, 1);
}

#[test]
fn modes() {
    for (s, m) in [
        ("FM", Mode::Fm),
        ("nfm", Mode::Nfm),
        ("D-STAR", Mode::Dv),
        ("DMR", Mode::Dmr),
        ("C4FM", Mode::Ysf),
        ("YSF", Mode::Ysf),
        ("P25", Mode::P25),
        ("NXDN", Mode::Nxdn),
        ("M17", Mode::M17),
        ("ATV", Mode::Other),
        ("", Mode::Fm),
    ] {
        let line = format!("146.94,,,{s},X,Y,42,-71");
        assert_eq!(one(line.as_bytes()).unwrap().unwrap().mode, m, "{s}");
    }
}

fn filter() -> Filter {
    // Boston.
    Filter {
        lat_e7: 423_601_000,
        lon_e7: -710_589_000,
        max_km: 0,
        bands: 0,
        modes: 0,
        ahead: None,
    }
}

fn rpt(khz: u32, mode: Mode, lat: f64, lon: f64, tag: u8) -> Repeater {
    let mut call = [0u8; CALL_LEN];
    call[0] = tag;
    Repeater {
        out_khz: khz,
        offset_khz: 0,
        tone_dhz: 0,
        dcs: 0,
        mode,
        call,
        name: [0; NAME_LEN],
        lat_e7: (lat * 1e7) as i32,
        lon_e7: (lon * 1e7) as i32,
    }
}

#[test]
fn known_distance_and_bearing() {
    let mut n: Nearest<4> = Nearest::new(filter());
    // New York City.
    n.offer(rpt(147_000, Mode::Fm, 40.7128, -74.0060, b'N'));
    let f = n.get(0).unwrap();
    assert!((f.dist_m as i64 - 306_000).abs() < 2_000, "{}", f.dist_m);
    assert!((225..=240).contains(&f.bearing), "{}", f.bearing);
}

#[test]
fn keeps_the_nearest_in_order() {
    let mut s: u64 = 5;
    let mut rnd = || {
        s = s
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        ((s >> 33) as f64) / 2147483648.0
    };
    for _ in 0..50 {
        let mut n: Nearest<8> = Nearest::new(filter());
        let mut all = vec![];
        for k in 0..60 {
            let r = rpt(
                146_000 + k,
                Mode::Fm,
                40.0 + rnd() * 5.0,
                -75.0 + rnd() * 8.0,
                k as u8,
            );
            n.offer(r);
            let (d, _) = aprs::stations::distance_bearing(
                42.3601,
                -71.0589,
                f64::from(r.lat_e7) / 1e7,
                f64::from(r.lon_e7) / 1e7,
            );
            all.push(((d * 1000.0).round() as u32, r.out_khz));
        }
        all.sort();
        let got: Vec<(u32, u32)> = n.found().map(|f| (f.dist_m, f.rpt.out_khz)).collect();
        assert_eq!(got.len(), 8);
        assert_eq!(
            got.iter().map(|x| x.1).collect::<Vec<_>>(),
            all[..8].iter().map(|x| x.1).collect::<Vec<_>>()
        );
        assert!(got.windows(2).all(|w| w[0].0 <= w[1].0));
        assert_eq!(n.matched, 60);
    }
}

#[test]
fn filters() {
    let near = (42.40, -71.00); // a few km NE of Boston
    let mut f = filter();
    f.bands = band_bit(146_940); // 2 m only
    f.modes = Mode::Fm.bit() | Mode::Dmr.bit();
    f.max_km = 100;
    let mut n: Nearest<8> = Nearest::new(f);
    n.offer(rpt(146_940, Mode::Fm, near.0, near.1, b'a')); // kept
    n.offer(rpt(442_500, Mode::Fm, near.0, near.1, b'b')); // 70 cm: no
    n.offer(rpt(145_670, Mode::Dv, near.0, near.1, b'c')); // D-STAR: no
    n.offer(rpt(145_330, Mode::Dmr, near.0, near.1, b'd')); // kept
    n.offer(rpt(146_520, Mode::Fm, 40.7128, -74.0060, b'e')); // 306 km: no
    n.offer(rpt(7_100, Mode::Fm, near.0, near.1, b'f')); // not a listed band
    let tags: Vec<u8> = n.found().map(|x| x.rpt.call[0]).collect();
    assert_eq!(tags.len(), 2);
    assert!(tags.contains(&b'a') && tags.contains(&b'd'));
    assert_eq!(band_bit(7_100), 0);
    assert_eq!(band_bit(446_000), 1 << 4);
}

#[test]
fn ahead_cone() {
    let mut f = filter();
    f.ahead = Some((90, 45)); // heading east
    let mut n: Nearest<8> = Nearest::new(f);
    n.offer(rpt(146_000, Mode::Fm, 42.36, -70.5, b'E')); // east, ~46 km: kept
    n.offer(rpt(146_010, Mode::Fm, 42.36, -71.6, b'W')); // west, ~44 km: no
    n.offer(rpt(146_020, Mode::Fm, 42.80, -71.06, b'N')); // north: no
    n.offer(rpt(146_030, Mode::Fm, 42.36, -71.09, b'w')); // west but ~2.5 km: kept
    n.offer(rpt(146_040, Mode::Fm, 42.0, -70.6, b's')); // ~55 km at about 137 degrees: 47 off the course
    let tags: Vec<u8> = n.found().map(|x| x.rpt.call[0]).collect();
    assert!(
        tags.contains(&b'E') && tags.contains(&b'w'),
        "{:?}",
        String::from_utf8_lossy(&tags)
    );
    assert!(!tags.contains(&b'W') && !tags.contains(&b'N') && !tags.contains(&b's'));
    // Across north: heading 350 with a 30 degree cone keeps a bearing of 10.
    let mut f = filter();
    f.ahead = Some((350, 30));
    let mut n: Nearest<8> = Nearest::new(f);
    n.offer(rpt(146_000, Mode::Fm, 42.9, -70.94, b'x'));
    assert_eq!(n.count(), 1);
    assert!(n.get(0).unwrap().bearing < 20);
}

#[test]
fn whole_file_through_the_reader() {
    let file = b"# my repeaters\nFrequency,Offset,Tone,Mode,Call,Name,Lat,Lon\n\
146.940,-0.600,100.0,FM,TEST1,A,42.40,-71.00\n\
bad line\n\
147.000,+0.600,,FM,TEST2,B,40.7128,-74.0060\n\
\n\
442.500,+5.000,88.5,FM,TEST3,C,42.30,-71.10\n";
    let mut n: Nearest<2> = Nearest::new(filter());
    for line in file.split(|c| *c == b'\n') {
        n.line(line.strip_suffix(b"\r").unwrap_or(line));
    }
    assert_eq!(n.reader.errors, 1);
    let calls: Vec<&[u8]> = n.found().map(|f| &f.rpt.call[..5]).collect();
    // TEST1 is about 6.2 km away, TEST3 about 7.5 km, TEST2 306 km.
    assert_eq!(calls, vec![&b"TEST1"[..], &b"TEST3"[..]]);
}

#[test]
fn random_lines_never_panic() {
    let mut s: u64 = 77;
    let mut n: Nearest<4> = Nearest::new(filter());
    n.line(HEADER);
    let alphabet = b"0123456789.,-+\" abcFMDSTR#\t";
    for _ in 0..200_000 {
        s = s
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        let len = ((s >> 33) % 80) as usize;
        let mut b = vec![0u8; len];
        for x in b.iter_mut() {
            s = s
                .wrapping_mul(6364136223846793005)
                .wrapping_add(1442695040888963407);
            *x = alphabet[((s >> 33) % alphabet.len() as u64) as usize];
        }
        n.line(&b);
    }
    assert!(n.count() <= 4);
}

#[test]
fn without_a_position() {
    // A repeater saved on the radio may have none: listed last, whatever
    // the distance asked; not ahead of anybody.
    let text: [&[u8]; 4] = [
        HEADER,
        b"146.700,-0.600,123.0,FM,TEST1,No place,,",
        b"146.940,-0.600,100.0,FM,TEST2,Far,43.0,-71.0589",
        b"146.820,-0.600,,FM,TEST3,Near,42.37,-71.0589",
    ];
    let mut f = filter();
    let mut n: Nearest<16> = Nearest::new(f);
    text.iter().for_each(|l| n.line(l));
    let khz: Vec<u32> = n.found().map(|x| x.rpt.out_khz).collect();
    assert_eq!(khz, [146_820, 146_940, 146_700]);
    assert_eq!(n.reader.errors, 0);
    let last = n.get(2).unwrap();
    assert!(!last.rpt.has_pos() && last.dist_m == repeaters::NO_DIST);
    assert!(n.get(0).unwrap().rpt.has_pos());
    f.max_km = 10;
    let mut n: Nearest<2> = Nearest::new(f);
    text.iter().for_each(|l| n.line(l));
    let khz: Vec<u32> = n.found().map(|x| x.rpt.out_khz).collect();
    assert_eq!(khz, [146_820, 146_700]);
    // Full of nearer ones: it is the one left out.
    n.line(b"146.760,,,FM,TEST4,Near too,42.38,-71.0589");
    let khz: Vec<u32> = n.found().map(|x| x.rpt.out_khz).collect();
    assert_eq!(khz, [146_820, 146_760]);
    f.ahead = Some((0, 60));
    let mut n: Nearest<16> = Nearest::new(f);
    text.iter().for_each(|l| n.line(l));
    assert!(n.found().all(|x| x.rpt.has_pos()));
    // Half a position is a mistake, not none.
    assert_eq!(one(b"146.94,,,FM,X,Y,,-71"), Err(LineError::BadValue));
}
