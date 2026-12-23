use aprs::parse::Position;
use aprs::radar::{format_distance, Radar, FADE_FLOOR};
use aprs::stations::Table;

const E6: f64 = 1e6;

fn e6(d: f64) -> i32 {
    (d * E6) as i32
}

fn pos(lat: f64, lon: f64, knots: Option<f32>) -> Position {
    Position {
        lat,
        lon,
        symbol_table: b'/',
        symbol_code: b'>',
        course: Some(90),
        speed_knots: knots,
        altitude_ft: None,
    }
}

fn radar(lat: f64, lon: f64, m_per_px: u32) -> Radar {
    Radar::new(e6(lat), e6(lon), m_per_px, 2000, 2000, 600, 3600).unwrap()
}

#[test]
fn distance_and_bearing_match_published_pairs() {
    // Great-circle values worked out independently (haversine with the
    // mean Earth radius): Boston to New York is the well-known 306 km, London
    // to Paris 344 km at 148 degrees.
    for (name, a, b, km, bearing, m_px) in [
        (
            "boston-nyc",
            (42.3601, -71.0589),
            (40.7128, -74.0060),
            306.109,
            234.23,
            1000,
        ),
        (
            "london-paris",
            (51.5074, -0.1278),
            (48.8566, 2.3522),
            343.557,
            148.12,
            1000,
        ),
        (
            "sydney-auckland",
            (-33.8688, 151.2093),
            (-36.8485, 174.7633),
            2155.901,
            105.58,
            5000,
        ),
    ] {
        let r = radar(a.0, a.1, m_px);
        let (_, _, d, brg) = r
            .locate(e6(b.0), e6(b.1))
            .unwrap_or_else(|| panic!("{name} outside the window"));
        assert!((d as f64 / 1000.0 - km).abs() < km * 0.002, "{name}: {d} m");
        assert!((brg as f64 - bearing).abs() <= 1.0, "{name}: {brg} degrees");
    }
}

#[test]
fn north_is_up_east_is_right_and_pixels_are_distance() {
    let r = radar(42.0, -71.0, 100);
    let (cx, cy) = (1000, 1000);
    let (x, y, d, b) = r.locate(e6(42.0 + 0.05), e6(-71.0)).unwrap();
    assert_eq!((x, b), (cx, 0));
    assert!(y < cy, "north is up");
    // 0.05 degrees of latitude is 5,560 m = 55.6 px at 100 m/px.
    assert!((i32::from(cy) - i32::from(y) - 56).abs() <= 1, "y = {y}");
    assert!((d as i64 - 5560).abs() < 30, "{d}");
    let (x, y, _, b) = r.locate(e6(42.0), e6(-71.0 + 0.1)).unwrap();
    assert!(x > cx && (y - cy).abs() <= 1 && b == 90, "{x} {y} {b}");
    let (_, y, _, b) = r.locate(e6(42.0 - 0.05), e6(-71.0)).unwrap();
    assert!(y > cy && b == 180);
    let (x, _, _, b) = r.locate(e6(42.0), e6(-71.0 - 0.1)).unwrap();
    assert!(x < cx && b == 270);
}

#[test]
fn the_date_line_the_poles_and_the_far_side_stay_sane() {
    // Across the date line: 0.2 degrees of longitude at the equator, due east.
    let (x, _, d, b) = radar(0.0, 179.9, 100).locate(e6(0.0), e6(-179.9)).unwrap();
    assert!(
        b == 90 && x > 1000 && (d as i64 - 22_239).abs() < 100,
        "{x} {d} {b}"
    );
    // And due west the other way.
    let (_, _, _, b) = radar(0.0, -179.9, 100).locate(e6(0.0), e6(179.9)).unwrap();
    assert_eq!(b, 270);
    // Over the pole: same latitude, opposite longitude, 0.2 degrees apart.
    let (_, y, d, b) = radar(89.9, 0.0, 100).locate(e6(89.9), e6(180.0)).unwrap();
    assert!(
        b == 0 && y < 1000 && (d as i64 - 22_239).abs() < 100,
        "{y} {d} {b}"
    );
    // Standing on the pole itself: the distance is right (the bearing is a convention there).
    let r = radar(90.0, 0.0, 1000);
    let (_, _, d, _) = r.locate(e6(89.0), e6(45.0)).unwrap();
    assert!((d as i64 - 111_195).abs() < 400, "{d}");
    // The exact opposite point is 20,000 km away: outside any window, no panic.
    assert_eq!(radar(0.0, 0.0, 1000).locate(0, e6(180.0)), None);
    assert_eq!(radar(90.0, 0.0, 1000).locate(e6(-90.0), 0), None);
    // Own position on a station: distance zero.
    let (x, y, d, _) = radar(10.0, 20.0, 100).locate(e6(10.0), e6(20.0)).unwrap();
    assert_eq!((x, y, d), (1000, 1000, 0));
}

#[test]
fn bad_settings_are_refused() {
    assert!(Radar::new(91 * 1_000_000, 0, 100, 320, 240, 600, 3600).is_none());
    assert!(Radar::new(0, 181 * 1_000_000, 100, 320, 240, 600, 3600).is_none());
    assert!(Radar::new(0, 0, 0, 320, 240, 600, 3600).is_none());
    assert!(Radar::new(0, 0, 1_000_001, 320, 240, 600, 3600).is_none());
    assert!(Radar::new(0, 0, 100, 0, 240, 600, 3600).is_none());
    assert!(Radar::new(0, 0, 100, 320, 240, 3600, 3600).is_none());
}

#[test]
fn stations_fade_with_age_and_are_dropped_when_old() {
    let r = radar(42.0, -71.0, 100);
    let mut t = Table::new();
    t.update(b"W1AAA", pos(42.01, -71.0, None), 1000, false);
    let mut last = 256u32;
    let mut seen_expire = false;
    for age in [0u32, 300, 600, 1200, 2400, 3599, 3600, 5000] {
        let mut items = vec![blank(); 4];
        let n = r.place(&t, 1000 + age, 0, &mut items);
        if age >= 3600 {
            assert_eq!(n, 0, "age {age} is expired");
            seen_expire = true;
            continue;
        }
        assert_eq!(n, 1);
        let f = u32::from(items[0].fade);
        assert_eq!(items[0].age_s, age);
        if age <= 600 {
            assert_eq!(f, 255);
        } else {
            assert!(
                f < last && f >= u32::from(FADE_FLOOR),
                "age {age}: {f} after {last}"
            );
        }
        last = f;
    }
    assert!(seen_expire);
    assert!(
        last <= u32::from(FADE_FLOOR) + 2,
        "just before expiry it is nearly at the floor: {last}"
    );
}

fn blank() -> aprs::radar::Item {
    aprs::radar::Item {
        station: 0,
        x: 0,
        y: 0,
        dist_m: 0,
        bearing_deg: 0,
        age_s: 0,
        fade: 0,
        symbol_table: 0,
        symbol_code: 0,
        course_deg: 0,
        speed_dkn: 0,
        moving: false,
        draw: false,
    }
}

#[test]
fn a_moving_station_moves_across_the_screen() {
    let r = radar(42.0, -71.0, 100);
    let mut t = Table::new();
    let mut xs = Vec::new();
    for step in 0..5 {
        t.update(
            b"W1MOV-9",
            pos(42.0, -71.0 + 0.02 * (step + 1) as f64, Some(35.0)),
            100 + step as u32 * 60,
            false,
        );
        let mut items = vec![blank(); 4];
        assert_eq!(r.place(&t, 100 + step as u32 * 60, 0, &mut items), 1);
        assert!(items[0].moving && items[0].speed_dkn == 350 && items[0].course_deg == 90);
        xs.push(items[0].x);
    }
    assert!(xs.windows(2).all(|w| w[1] > w[0]), "{xs:?}");
    assert_eq!(t.len(), 1, "same station, updated");
}

#[test]
fn a_crowded_spot_shows_the_moving_station_then_the_recent_one() {
    let r = radar(42.0, -71.0, 100);
    let mut t = Table::new();
    // Three stations within a few pixels of each other, the oldest first in the table.
    t.update(b"OLD", pos(42.020, -71.0, None), 2000, false);
    t.update(b"NEW", pos(42.0201, -71.0, None), 5000, false);
    t.update(b"MOVER", pos(42.0202, -71.0, Some(40.0)), 4000, false);
    let mut items = vec![blank(); 8];
    let n = r.place(&t, 5100, 20, &mut items);
    assert_eq!(n, 3);
    let drawn: Vec<u16> = items[..n]
        .iter()
        .filter(|i| i.draw)
        .map(|i| i.station)
        .collect();
    assert_eq!(drawn.len(), 1);
    assert_eq!(t.nth(drawn[0] as usize).unwrap().name(), b"MOVER");
    // Without the keep-out all three are drawn.
    let n = r.place(&t, 5100, 0, &mut items);
    assert!(items[..n].iter().all(|i| i.draw));
    // Without the mover, the recently heard one wins over the old one.
    let mut t2 = Table::new();
    t2.update(b"OLD", pos(42.020, -71.0, None), 2000, false);
    t2.update(b"NEW", pos(42.0201, -71.0, None), 5000, false);
    let n = r.place(&t2, 5100, 20, &mut items);
    let drawn: Vec<u16> = items[..n]
        .iter()
        .filter(|i| i.draw)
        .map(|i| i.station)
        .collect();
    assert_eq!(t2.nth(drawn[0] as usize).unwrap().name(), b"NEW");
}

#[test]
fn stations_outside_the_window_are_left_out_and_room_is_respected() {
    let r = Radar::new(e6(42.0), e6(-71.0), 100, 320, 240, 600, 3600).unwrap();
    let mut t = Table::new();
    t.update(b"NEAR", pos(42.005, -71.0, None), 10, false);
    t.update(b"FAR", pos(43.0, -71.0, None), 10, false);
    let mut items = vec![blank(); 8];
    assert_eq!(r.place(&t, 10, 0, &mut items), 1);
    assert_eq!(
        r.place(&t, 10, 0, &mut items[..0]),
        0,
        "no room, nothing written"
    );
}

#[test]
fn rings_are_one_two_five_steps_never_closer_than_asked_and_inside_the_screen() {
    for m_px in [1u32, 7, 50, 333, 1000, 12_345, 250_000] {
        let r = Radar::new(0, 0, m_px, 320, 240, 600, 3600).unwrap();
        let mut rings = [aprs::radar::Ring {
            metres: 0,
            radius_px: 0,
        }; 12];
        let n = r.rings(40, &mut rings);
        for w in rings[..n].windows(2) {
            assert!(
                w[1].radius_px >= w[0].radius_px + 39,
                "m/px {m_px}: {rings:?}"
            );
        }
        if n > 0 {
            let first = rings[0].metres;
            let lead = first / 10u32.pow(first.ilog10());
            assert!(
                matches!(lead, 1 | 2 | 5) && first % 10u32.pow(first.ilog10()) == 0,
                "{first}"
            );
            // The next smaller step would have been under the gap.
            assert!(u64::from(first) >= u64::from(m_px) * 40);
        }
        for ring in &rings[..n] {
            assert!(ring.radius_px <= 120, "inside the shorter half-side");
            assert_eq!(
                u64::from(ring.radius_px),
                u64::from(ring.metres) / u64::from(m_px)
            );
        }
    }
    // A very coarse scale has no ring that fits: none, not a bad one.
    let r = Radar::new(0, 0, 1_000_000, 320, 240, 600, 3600).unwrap();
    let mut rings = [aprs::radar::Ring {
        metres: 0,
        radius_px: 0,
    }; 4];
    assert_eq!(r.rings(40, &mut rings), 0);
    // Zoom changes the rings.
    let mut r = Radar::new(0, 0, 100, 320, 240, 600, 3600).unwrap();
    let mut a = [aprs::radar::Ring {
        metres: 0,
        radius_px: 0,
    }; 8];
    let na = r.rings(40, &mut a);
    r.zoom_out();
    let mut b = [aprs::radar::Ring {
        metres: 0,
        radius_px: 0,
    }; 8];
    let nb = r.rings(40, &mut b);
    assert!(na > 0 && nb > 0 && b[0].metres > a[0].metres);
}

#[test]
fn a_touch_picks_the_nearest_drawn_station() {
    let r = radar(42.0, -71.0, 100);
    let mut t = Table::new();
    t.update(b"A", pos(42.01, -71.0, None), 10, false);
    t.update(b"B", pos(42.01, -70.97, None), 10, false);
    let mut items = vec![blank(); 4];
    let n = r.place(&t, 10, 0, &mut items);
    let ia = items[..n]
        .iter()
        .position(|i| t.nth(i.station as usize).unwrap().name() == b"A")
        .unwrap();
    let ib = 1 - ia;
    assert_eq!(
        r.hit(&items[..n], items[ia].x + 2, items[ia].y - 1, 10),
        Some(ia)
    );
    assert_eq!(r.hit(&items[..n], items[ib].x, items[ib].y, 10), Some(ib));
    assert_eq!(r.hit(&items[..n], 5, 5, 10), None);
    items[ia].draw = false;
    assert_eq!(
        r.hit(&items[..n], items[ia].x, items[ia].y, 10),
        None,
        "hidden ones cannot be tapped"
    );
}

#[test]
fn distances_read_as_text() {
    for (m, want) in [
        (0u32, "0 m"),
        (850, "850 m"),
        (999, "999 m"),
        (1000, "1.0 km"),
        (2500, "2.5 km"),
        (9999, "9.9 km"),
        (10_000, "10 km"),
        (42_300, "42 km"),
    ] {
        let mut b = [0u8; 16];
        let n = format_distance(m, &mut b);
        assert_eq!(std::str::from_utf8(&b[..n]).unwrap(), want);
    }
    let mut small = [0u8; 3];
    assert!(format_distance(12_345, &mut small) <= 3, "cut, not overrun");
}
