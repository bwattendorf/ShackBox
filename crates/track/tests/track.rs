use track::*;

fn fix(t: u32, lat: f64, lon: f64) -> Fix {
    Fix {
        t,
        lat_e7: (lat * 1e7).round() as i32,
        lon_e7: (lon * 1e7).round() as i32,
        alt_dm: None,
        speed_cms: 0,
        course_cdeg: None,
    }
}

fn csv(f: &Fix) -> String {
    let mut b = [0u8; 128];
    let n = csv_point(f, &mut b).unwrap();
    String::from_utf8(b[..n].to_vec()).unwrap()
}

#[test]
fn utc_dates_match_a_reference() {
    // Checked against Python's datetime.
    for (t, want) in [
        (0u32, "1970-01-01T00:00:00Z"),
        (951_782_400, "2000-02-29T00:00:00Z"),
        (1_709_164_800, "2024-02-29T00:00:00Z"),
        (1_797_533_683, "2026-12-17T18:54:43Z"),
        (4_107_542_399, "2100-02-28T23:59:59Z"),
        (u32::MAX, "2106-02-07T06:28:15Z"),
    ] {
        let s = csv(&fix(t, 0.0, 0.0));
        assert_eq!(&s[..20], want, "{t}");
    }
    // Every day for 140 years: the date always advances by one day.
    let mut prev = civil(-1);
    for d in 0..(140 * 366) {
        let c = civil(d);
        let next_ok = (c.0 == prev.0 && c.1 == prev.1 && c.2 == prev.2 + 1)
            || (c.0 == prev.0 && c.1 == prev.1 + 1 && c.2 == 1)
            || (c.0 == prev.0 + 1 && c.1 == 1 && c.2 == 1 && prev.1 == 12 && prev.2 == 31);
        assert!(next_ok, "{prev:?} -> {c:?}");
        prev = c;
    }
}

#[test]
fn short_distances() {
    // 0.001 degree of latitude is about 111.2 m.
    let d = short_distance_m(423_600_000, -710_600_000, 423_610_000, -710_600_000);
    assert!((d - 111.2).abs() < 0.2, "{d}");
    // One minute of latitude is about 1853 m.
    let d = short_distance_m(0, 0, 166_667, 0);
    assert!((d - 1853.2).abs() < 1.0, "{d}");
    // East-west shrinks with the cosine of the latitude.
    let d = short_distance_m(600_000_000, 0, 600_000_000, 10_000);
    assert!((d - 55.6).abs() < 0.2, "{d}");
    // Across the date line.
    let d = short_distance_m(0, 1_799_999_000, 0, -1_799_999_000);
    assert!((d - 22.2).abs() < 0.2, "{d}");
}

#[test]
fn csv_lines() {
    let f = Fix {
        t: 1_797_533_683,
        lat_e7: 423_601_234,
        lon_e7: -710_589_000,
        alt_dm: Some(123),
        speed_cms: 2500,
        course_cdeg: Some(9050),
    };
    assert_eq!(
        csv(&f),
        "2026-12-17T18:54:43Z,42.3601234,-71.0589000,12.3,90.0,90.50\n"
    );
    let f = Fix {
        t: 0,
        lat_e7: -5,
        lon_e7: 7,
        alt_dm: Some(-5),
        speed_cms: 100,
        course_cdeg: None,
    };
    assert_eq!(
        csv(&f),
        "1970-01-01T00:00:00Z,-0.0000005,0.0000007,-0.5,3.6,\n"
    );
    let mut small = [0u8; 10];
    assert_eq!(csv_point(&f, &mut small), None);
    assert_eq!(CSV_HEADER.iter().filter(|&&c| c == b',').count(), 5);
}

#[test]
fn gpx_text() {
    let mut b = [0u8; 512];
    let n = gpx_begin(b"Trip <1> & \"more\"\x01", &mut b).unwrap();
    let head = String::from_utf8(b[..n].to_vec()).unwrap();
    assert!(head.starts_with("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gpx version=\"1.1\""));
    assert!(head.contains("<name>Trip &lt;1&gt; &amp; &quot;more&quot;?</name>"));
    assert!(head.ends_with("<trkseg>\n"));
    let f = Fix {
        t: 951_782_400,
        lat_e7: 423_601_000,
        lon_e7: -710_589_000,
        alt_dm: Some(150),
        speed_cms: 0,
        course_cdeg: None,
    };
    let n = gpx_point(&f, false, &mut b).unwrap();
    assert_eq!(
        std::str::from_utf8(&b[..n]).unwrap(),
        "<trkpt lat=\"42.3601000\" lon=\"-71.0589000\"><ele>15.0</ele><time>2000-02-29T00:00:00Z</time></trkpt>\n"
    );
    let n = gpx_point(&Fix { alt_dm: None, ..f }, true, &mut b).unwrap();
    let s = std::str::from_utf8(&b[..n]).unwrap();
    assert!(s.starts_with("</trkseg>\n<trkseg>\n<trkpt") && !s.contains("<ele>"));
    let n = gpx_end(&mut b).unwrap();
    assert_eq!(
        std::str::from_utf8(&b[..n]).unwrap(),
        "</trkseg>\n</trk>\n</gpx>\n"
    );
    assert_eq!(gpx_point(&f, false, &mut [0u8; 30]), None);
}

/// A drive: 20 m/s east for 5 minutes, a right turn, 2 minutes south,
/// then parked for an hour with GPS jitter.
#[test]
fn a_drive_then_parked() {
    let mut d = Decimator::new(Policy::DEFAULT);
    let (mut lat, mut lon) = (42.0f64, -71.0f64);
    let m_per_deg_lat = 111_195.0;
    let m_per_deg_lon = m_per_deg_lat * (42.0f64).to_radians().cos();
    let mut t = 1_797_500_000u32;
    let mut kinds = vec![];
    let mut s: u64 = 9;
    let mut jitter = || {
        s = s
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        ((s >> 33) as f64 / 2147483648.0 - 0.5) * 6.0 // +-3 m
    };
    for _ in 0..300 {
        lon += 20.0 / m_per_deg_lon;
        let mut f = fix(t, lat, lon);
        f.speed_cms = 2000;
        f.course_cdeg = Some(9000);
        kinds.push(d.offer(&f));
        t += 1;
    }
    let east_kept = kinds.iter().filter(|k| **k != Keep::Drop).count();
    // 6000 m in 25 m steps from 20 m steps: a point every 2 s.
    assert!((145..=155).contains(&east_kept), "{east_kept}");
    let before_turn = kinds.len();
    for i in 0..120 {
        lat -= 20.0 / m_per_deg_lat;
        let mut f = fix(t, lat, lon);
        f.speed_cms = 2000;
        f.course_cdeg = Some(18000);
        let k = d.offer(&f);
        if i == 0 {
            // The corner is always kept (moved 25 m, or turned 90).
            assert!(matches!(k, Keep::Turned | Keep::Moved), "{k:?}");
        }
        kinds.push(k);
        t += 1;
    }
    let south = kinds[before_turn..]
        .iter()
        .filter(|k| **k != Keep::Drop)
        .count();
    assert!((55..=62).contains(&south), "{south}");
    // Parked: an hour of 1 s fixes jittering +-3 m.
    let parked_from = kinds.len();
    for _ in 0..3600 {
        let f = fix(
            t,
            lat + jitter() / m_per_deg_lat,
            lon + jitter() / m_per_deg_lon,
        );
        kinds.push(d.offer(&f));
        t += 1;
    }
    let parked: Vec<Keep> = kinds[parked_from..]
        .iter()
        .copied()
        .filter(|k| *k != Keep::Drop)
        .collect();
    assert_eq!(parked.len(), 12, "{parked:?}");
    assert!(parked.iter().all(|k| *k == Keep::Heartbeat));
    assert_eq!(kinds[0], Keep::First);
    assert_eq!(d.offered as usize, kinds.len());
}

#[test]
fn segments_bad_fixes_and_time() {
    let mut d = Decimator::new(Policy::DEFAULT);
    assert_eq!(d.offer(&fix(1000, 42.0, -71.0)), Keep::First);
    assert!(d.new_segment);
    // Same time or earlier: dropped.
    assert_eq!(d.offer(&fix(1000, 42.1, -71.0)), Keep::Drop);
    assert_eq!(d.offer(&fix(900, 42.1, -71.0)), Keep::Drop);
    // Off the globe.
    assert_eq!(
        d.offer(&Fix {
            lat_e7: 950_000_000,
            ..fix(2000, 0.0, 0.0)
        }),
        Keep::Drop
    );
    // Moved after a short gap: same segment.
    assert_eq!(d.offer(&fix(1060, 42.01, -71.0)), Keep::Moved);
    assert!(!d.new_segment);
    // After the radio was off for 20 minutes: a new segment.
    assert_eq!(d.offer(&fix(1060 + 1200, 42.02, -71.0)), Keep::Moved);
    assert!(d.new_segment);
    // Turns while slow do not count.
    let mut d = Decimator::new(Policy::DEFAULT);
    let mut f = fix(0, 42.0, -71.0);
    f.course_cdeg = Some(0);
    f.speed_cms = 50;
    d.offer(&f);
    let mut g = fix(1, 42.0001, -71.0);
    g.course_cdeg = Some(9000);
    g.speed_cms = 50;
    assert_eq!(d.offer(&g), Keep::Drop);
    g.speed_cms = 500;
    g.t = 2;
    assert_eq!(d.offer(&g), Keep::Turned);
}

/// A whole GPX file: the tags balance (it was also read by Python's
/// xml.etree once, by hand, when this was written).
#[test]
fn whole_gpx_file() {
    let mut file = Vec::new();
    let mut b = [0u8; 512];
    let n = gpx_begin(b"Test drive", &mut b).unwrap();
    file.extend_from_slice(&b[..n]);
    let mut d = Decimator::new(Policy::DEFAULT);
    for i in 0..2000u32 {
        // Moving north 10 m/s, with the radio off for 20 minutes half way.
        let t = 1_000_000 + i + if i >= 1000 { 1200 } else { 0 };
        let f = fix(t, 42.0 + f64::from(i) * 10.0 / 111_195.0, -71.0);
        if d.offer(&f) != Keep::Drop {
            let n = gpx_point(&f, d.new_segment && d.kept > 1, &mut b).unwrap();
            file.extend_from_slice(&b[..n]);
        }
    }
    let n = gpx_end(&mut b).unwrap();
    file.extend_from_slice(&b[..n]);
    let s = String::from_utf8(file).unwrap();
    assert_eq!(s.matches("<trkseg>").count(), 2);
    assert_eq!(s.matches("</trkseg>").count(), 2);
    assert_eq!(s.matches("<trkpt ").count(), s.matches("</trkpt>").count());
    assert_eq!(s.matches("<trkpt ").count(), d.kept as usize);
    if std::env::var("TRACK_GPX_OUT").is_ok() {
        std::fs::write(std::env::var("TRACK_GPX_OUT").unwrap(), &s).unwrap();
    }
}
