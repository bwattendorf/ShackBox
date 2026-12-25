use aprs::map::{bearing_deg, cos_q15, declutter, distance_m, scale_bar, Marker, View};

const DEG: i32 = 1_000_000;

fn view(lat: i32, lon: i32, m: u32) -> View {
    View::new(lat, lon, m, 320, 240).unwrap()
}

#[test]
fn the_centre_is_the_middle_of_the_screen() {
    for (lat, lon) in [(42 * DEG, -71 * DEG), (-33 * DEG, 151 * DEG), (0, 0)] {
        assert_eq!(view(lat, lon, 50).to_screen(lat, lon), Some((160, 120)));
    }
}

#[test]
fn north_is_up_and_a_kilometre_is_a_kilometre_in_pixels() {
    let v = view(42 * DEG, -71 * DEG, 10);
    // 0.01 degree of latitude is 1,111.95 m = about 111 px at 10 m/px.
    let (x, y) = v.to_screen(42 * DEG + 10_000, -71 * DEG).unwrap();
    assert_eq!(x, 160);
    assert!((120 - y - 111).abs() <= 1, "y = {y}");
    let (_, y) = v.to_screen(42 * DEG - 10_000, -71 * DEG).unwrap();
    assert!(y > 120, "south is down");
    let (x, _) = v.to_screen(42 * DEG, -71 * DEG + 10_000).unwrap();
    assert!(x > 160, "east is right");
}

#[test]
fn east_west_shrinks_with_the_cosine_of_latitude() {
    let mut last = i64::MAX;
    for lat in [0, 30, 45, 60, 75] {
        let v = View::new(lat * DEG, 0, 100, 2000, 100).unwrap();
        let (x, _) = v.to_screen_unclipped(lat * DEG, DEG).unwrap();
        let px = x - 1000;
        assert!(px < last, "wider at lower latitude");
        last = px;
        // Compare with the exact value: 111,195 m * cos(lat) / 100.
        let exact = 111_195.0 * (lat as f64).to_radians().cos() / 100.0;
        assert!(
            (px as f64 - exact).abs() <= 1.5,
            "lat {lat}: {px} vs {exact}"
        );
    }
}

#[test]
fn cosine_table_follows_the_real_cosine() {
    for tenth in 0..=900 {
        let d = tenth as f64 / 10.0;
        let got = cos_q15((d * DEG as f64) as i32) as f64 / 32768.0;
        assert!((got - d.to_radians().cos()).abs() < 0.0005, "{d}");
    }
    assert_eq!(cos_q15(-45 * DEG), cos_q15(45 * DEG));
    assert_eq!(cos_q15(90 * DEG), 0);
}

#[test]
fn a_pixel_maps_back_to_within_a_pixel_of_where_it_came_from() {
    for (lat, lon, m) in [
        (42 * DEG, -71 * DEG, 20u32),
        (-34 * DEG, 18 * DEG, 500),
        (64 * DEG, -22 * DEG, 5),
    ] {
        let v = view(lat, lon, m);
        for x in (0..320).step_by(37) {
            for y in (0..240).step_by(29) {
                let (la, lo) = v.from_screen(x, y);
                let (bx, by) = v.to_screen(la, lo).unwrap();
                assert!(
                    (bx - x).abs() <= 1 && (by - y).abs() <= 1,
                    "{x},{y} -> {bx},{by}"
                );
            }
        }
    }
}

#[test]
fn points_outside_the_window_are_not_placed() {
    let v = view(42 * DEG, -71 * DEG, 10);
    assert!(v.to_screen(43 * DEG, -71 * DEG).is_none());
    assert!(v.to_screen(42 * DEG, -70 * DEG).is_none());
    let (x, y) = v.to_screen_unclipped(43 * DEG, -71 * DEG).unwrap();
    assert!(y < 0 && x == 160);
}

#[test]
fn the_view_wraps_at_the_date_line() {
    let v = view(0, 179_950_000, 50);
    // 0.06 degree east across the line is 6.67 km = 133 px right of centre.
    let (east, _) = v.to_screen(0, -179_990_000).unwrap();
    let (west, _) = v.to_screen(0, 179_900_000).unwrap();
    assert!((i32::from(east) - 160 - 133).abs() <= 1, "{east}");
    assert!(west < 160, "{west}");
    // 0.1 degree = 11.1 km = 222 px, off this window but still placed.
    let (e, _) = v.to_screen_unclipped(0, -179_950_000).unwrap();
    assert!((e - 160 - 222).abs() <= 1, "{e}");
    // Panning across the line keeps the longitude in range.
    let mut v = view(0, 179_990_000, 50);
    v.pan(-200, 0);
    assert!(v.center_lon_e6 < -170 * DEG, "{}", v.center_lon_e6);
}

#[test]
fn pan_moves_the_map_under_the_finger_and_zoom_halves_the_scale() {
    let mut v = view(42 * DEG, -71 * DEG, 100);
    let p = v.from_screen(250, 60);
    v.pan(30, -20); // drag right and up by (30, -20)
    let (x, y) = v.to_screen(p.0, p.1).unwrap();
    assert!((x - 280).abs() <= 1 && (y - 40).abs() <= 1, "{x},{y}");
    v.zoom_in();
    assert_eq!(v.m_per_px, 50);
    v.zoom_out();
    v.zoom_out();
    assert_eq!(v.m_per_px, 200);
    for _ in 0..40 {
        v.zoom_out();
    }
    assert_eq!(v.m_per_px, 1_000_000);
    for _ in 0..40 {
        v.zoom_in();
    }
    assert_eq!(v.m_per_px, 1);
}

#[test]
fn bad_views_are_refused() {
    assert!(View::new(91 * DEG, 0, 10, 320, 240).is_none());
    assert!(View::new(0, 181 * DEG, 10, 320, 240).is_none());
    assert!(View::new(0, 0, 0, 320, 240).is_none());
    assert!(View::new(0, 0, 2_000_000, 320, 240).is_none());
    assert!(View::new(0, 0, 10, 0, 240).is_none());
    // The pole is allowed and can still be inverted.
    let v = View::new(90 * DEG, 0, 1000, 320, 240).unwrap();
    let _ = v.from_screen(0, 0);
}

#[test]
fn distances_agree_with_the_view_and_with_known_values() {
    // One degree of latitude.
    assert_eq!(distance_m(0, 0, DEG, 0), 111_195);
    // Symmetric, zero to itself.
    assert_eq!(
        distance_m(42 * DEG, -71 * DEG, 43 * DEG, -70 * DEG),
        distance_m(43 * DEG, -70 * DEG, 42 * DEG, -71 * DEG)
    );
    assert_eq!(distance_m(5, 5, 5, 5), 0);
    // Boston to Providence is about 66 km (great circle 66.6 km).
    let d = distance_m(42_360_000, -71_058_000, 41_824_000, -71_413_000);
    assert!((63_000..=69_000).contains(&d), "{d}");
    // Across the date line it is short, not round the world.
    assert!(distance_m(0, 179_900_000, 0, -179_900_000) < 25_000);
    // The same pair seen through a view is that many metres apart in pixels.
    let v = view(42 * DEG, -71 * DEG, 1000);
    let (x, y) = v.to_screen(42_500_000, -70_500_000).unwrap();
    let px = (((x - 160) as f64).powi(2) + ((y - 120) as f64).powi(2)).sqrt();
    let m = distance_m(42 * DEG, -71 * DEG, 42_500_000, -70_500_000) as f64;
    assert!((px * 1000.0 - m).abs() < 1500.0, "{px} px vs {m} m");
}

#[test]
fn bearings_point_the_right_way() {
    // Due north, east, south, west from a mid-latitude point.
    let (lat, lon) = (42 * DEG, -71 * DEG);
    assert_eq!(bearing_deg(lat, lon, lat + DEG, lon), 0);
    assert_eq!(bearing_deg(lat, lon, lat, lon + DEG), 90);
    assert_eq!(bearing_deg(lat, lon, lat - DEG, lon), 180);
    assert_eq!(bearing_deg(lat, lon, lat, lon - DEG), 270);
    // A point to the north-east is about 45 degrees (east shrinks with the
    // cosine of the latitude, so not exactly 45 for equal lat/lon steps).
    let ne = bearing_deg(0, 0, DEG, DEG);
    assert_eq!(ne, 45);
    let ne2 = bearing_deg(lat, lon, lat + DEG, lon + DEG);
    assert!((30..=44).contains(&ne2), "{ne2}");
    // Same point: 0, not a panic or a wild value.
    assert_eq!(bearing_deg(lat, lon, lat, lon), 0);
    // Always in range, for a sweep of directions.
    for dlat in [-2, -1, 0, 1, 2] {
        for dlon in [-2, -1, 0, 1, 2] {
            let b = bearing_deg(lat, lon, lat + dlat * DEG, lon + dlon * DEG);
            assert!(b < 360, "{b}");
        }
    }
    // Opposite directions differ by 180 (within rounding) when not the
    // same point.
    let a = i32::from(bearing_deg(lat, lon, lat + DEG, lon + DEG / 2));
    let b = i32::from(bearing_deg(lat + DEG, lon + DEG / 2, lat, lon));
    assert!(((a - b).abs() - 180).abs() <= 1, "{a} vs {b}");
}

#[test]
fn scale_bars_are_one_two_five_and_fit() {
    for m_per_px in [1u32, 3, 7, 10, 20, 50, 130, 999, 20_000, 1_000_000] {
        for max_px in [20u16, 80, 100, 150] {
            let (m, px) = scale_bar(m_per_px, max_px).unwrap();
            let lead = {
                let mut x = m;
                while x >= 10 {
                    assert_eq!(x % 10, 0);
                    x /= 10;
                }
                x
            };
            assert!([1, 2, 5].contains(&lead), "{m}");
            assert!(px <= max_px);
            // It is the longest that fits: the next step up would not.
            let next = match lead {
                1 => m * 2,
                2 => m / 2 * 5,
                _ => m * 2,
            };
            assert!(
                u64::from(next) > u64::from(m_per_px) * u64::from(max_px),
                "{m_per_px} {max_px}"
            );
            assert!(
                (u32::from(px) * m_per_px).abs_diff(m) < m_per_px,
                "pixel length matches"
            );
        }
    }
    assert!(scale_bar(0, 100).is_none());
    assert!(scale_bar(10, 0).is_none());
    assert!(scale_bar(1_000_000, 0).is_none());
}

fn mk(x: i16, y: i16, priority: u8) -> Marker {
    Marker { x, y, priority }
}

#[test]
fn declutter_keeps_the_important_one_of_a_pile() {
    let m = [
        mk(100, 100, 1),
        mk(103, 102, 5),
        mk(300, 200, 0),
        mk(104, 99, 3),
    ];
    let mut keep = [false; 4];
    assert_eq!(declutter(&m, 10, &mut keep), 2);
    assert_eq!(keep, [false, true, true, false]);
    // Equal priority: the earlier one wins.
    let m = [mk(0, 0, 2), mk(1, 1, 2)];
    let mut keep = [false; 2];
    declutter(&m, 10, &mut keep);
    assert_eq!(keep, [true, false]);
    // A zero distance keeps everything, even on top of each other.
    declutter(&m, 0, &mut keep);
    assert_eq!(keep, [true, true]);
}

#[test]
fn declutter_never_leaves_two_close_markers_and_never_drops_without_cause() {
    // A scatter from a simple generator.
    let mut seed = 12345u32;
    let mut next = || {
        seed = seed.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
        (seed >> 8) as i32
    };
    let markers: Vec<Marker> = (0..120)
        .map(|_| {
            mk(
                (next() % 320) as i16,
                (next() % 240) as i16,
                (next() % 4) as u8,
            )
        })
        .collect();
    let mut keep = vec![false; markers.len()];
    let d = 14u16;
    let kept = declutter(&markers, d, &mut keep);
    assert_eq!(kept, keep.iter().filter(|&&k| k).count());
    let near = |a: &Marker, b: &Marker| {
        (i32::from(a.x) - i32::from(b.x)).abs() < i32::from(d)
            && (i32::from(a.y) - i32::from(b.y)).abs() < i32::from(d)
    };
    for i in 0..markers.len() {
        for j in 0..i {
            assert!(
                !(keep[i] && keep[j] && near(&markers[i], &markers[j])),
                "{i} {j} both kept and close"
            );
        }
        if !keep[i] {
            // Dropped only because a kept marker of at least its priority is close.
            assert!(
                (0..markers.len()).any(|j| keep[j]
                    && near(&markers[i], &markers[j])
                    && markers[j].priority >= markers[i].priority),
                "marker {i} dropped for no reason"
            );
        }
    }
    // A short keep slice is respected and does not panic.
    let mut small = [true; 5];
    declutter(&markers, d, &mut small);
}
