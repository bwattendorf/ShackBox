use tz::file::{Error, Source, Table};
use tz::rules::{
    civil_from_days, days_from_civil, last_sunday, nth_sunday, offset_at, transitions, weekday,
};
use tz::{Rule, Zone};

const TABLE: &[u8] = include_bytes!("../data/TZ.BIN");

fn ud(deg: f64) -> i32 {
    (deg * 1e6).round() as i32
}

fn zone(lat: f64, lon: f64) -> Zone {
    let mut src: &[u8] = TABLE;
    let t = Table::open(&mut src).unwrap();
    t.lookup(&mut src, ud(lat), ud(lon)).unwrap()
}

fn unix(y: i32, m: u32, d: u32, h: i64, min: i64) -> i64 {
    days_from_civil(y, m, d) * 86_400 + h * 3600 + min * 60
}

// Standard offsets and rules of places, as generally known (not taken from
// the table's sources).
#[test]
fn places_in_north_america() {
    use Rule::*;
    let cases: &[(&str, f64, f64, i16, Rule)] = &[
        ("Providence RI", 41.82, -71.41, -300, Us),
        ("Boston", 42.36, -71.06, -300, Us),
        ("Orlando", 28.54, -81.38, -300, Us),
        ("Key West", 24.56, -81.78, -300, Us),
        ("Tallahassee", 30.44, -84.28, -300, Us),
        ("Pensacola", 30.42, -87.22, -360, Us),
        ("Indianapolis", 39.77, -86.16, -300, Us),
        ("Louisville", 38.25, -85.76, -300, Us),
        ("Nashville", 36.16, -86.78, -360, Us),
        ("Knoxville", 35.96, -83.92, -300, Us),
        ("Chicago", 41.88, -87.63, -360, Us),
        ("New Orleans", 29.95, -90.07, -360, Us),
        ("Amarillo", 35.22, -101.83, -360, Us),
        ("El Paso", 31.81, -106.38, -420, Us),
        ("Bismarck", 46.81, -100.78, -360, Us),
        ("Rapid City", 44.08, -103.23, -420, Us),
        ("Denver", 39.74, -104.99, -420, Us),
        ("Salt Lake City", 40.76, -111.89, -420, Us),
        ("Boise", 43.62, -116.2, -420, Us),
        ("Coeur d'Alene", 47.68, -116.78, -480, Us),
        ("Phoenix", 33.45, -112.07, -420, None),
        ("Tucson", 32.22, -110.97, -420, None),
        ("Las Vegas", 36.17, -115.14, -480, Us),
        ("San Diego", 32.72, -117.16, -480, Us),
        ("Seattle", 47.61, -122.33, -480, Us),
        ("Anchorage", 61.22, -149.9, -540, Us),
        ("Honolulu", 21.31, -157.86, -600, None),
        ("Halifax", 44.65, -63.57, -240, Us),
        ("St. John's NL", 47.56, -52.71, -210, Us),
        ("Regina", 50.45, -104.61, -360, None),
        ("Whitehorse", 60.72, -135.06, -420, None),
        ("Vancouver", 49.28, -123.12, -480, Us),
        ("Mexico City", 19.43, -99.13, -360, None),
    ];
    for &(name, lat, lon, std, rule) in cases {
        assert_eq!(zone(lat, lon), Zone { std_min: std, rule }, "{name}");
    }
}

#[test]
fn places_elsewhere() {
    use Rule::*;
    let cases: &[(&str, f64, f64, i16, Rule)] = &[
        ("London", 51.51, -0.13, 0, Eu),
        ("Berlin", 52.52, 13.4, 60, Eu),
        ("Reykjavik", 64.15, -21.94, 0, None),
        ("Istanbul", 41.01, 28.98, 180, None),
        ("Kaliningrad", 54.71, 20.51, 120, None),
        ("Moscow", 55.76, 37.62, 180, None),
        ("Volgograd", 48.71, 44.51, 180, None),
        ("Samara", 53.2, 50.15, 240, None),
        ("Yekaterinburg", 56.84, 60.6, 300, None),
        ("Omsk", 54.99, 73.37, 360, None),
        ("Novosibirsk", 55.03, 82.92, 420, None),
        ("Irkutsk", 52.29, 104.3, 480, None),
        ("Chita", 52.03, 113.5, 540, None),
        ("Yakutsk", 62.03, 129.73, 540, None),
        ("Vladivostok", 43.12, 131.89, 600, None),
        ("Magadan", 59.57, 150.8, 660, None),
        ("Petropavlovsk-Kamchatsky", 53.02, 158.65, 720, None),
        ("Almaty", 43.24, 76.89, 300, None),
        ("Kolkata", 22.57, 88.36, 330, None),
        ("Kathmandu", 27.72, 85.32, 345, None),
        ("Tokyo", 35.68, 139.69, 540, None),
        ("Brisbane", -27.47, 153.03, 600, None),
        ("Sydney", -33.87, 151.21, 600, Au),
        ("Adelaide", -34.93, 138.6, 570, Au),
        ("Darwin", -12.46, 130.84, 570, None),
        ("Perth", -31.95, 115.86, 480, None),
        ("Auckland", -36.85, 174.76, 720, Nz),
        ("Caracas", 10.49, -66.88, -240, None),
        ("Santiago", -33.45, -70.67, -240, Unknown),
    ];
    for &(name, lat, lon, std, rule) in cases {
        assert_eq!(zone(lat, lon), Zone { std_min: std, rule }, "{name}");
    }
}

#[test]
fn open_sea_has_nautical_or_polygon_zones() {
    // Mid-Atlantic at 40 W: UTC-3 (nautical band 37.5-52.5 W).
    assert_eq!(
        zone(35.0, -40.0),
        Zone {
            std_min: -180,
            rule: Rule::None
        }
    );
    // Poles and the date line still answer.
    for (lat, lon) in [
        (90.0, 0.0),
        (-90.0, 0.0),
        (0.0, 180.0),
        (0.0, -180.0),
        (89.99, 179.99),
    ] {
        let z = zone(lat, lon);
        assert!((-720..=840).contains(&z.std_min), "{lat} {lon}: {z:?}");
    }
}

#[test]
fn civil_dates() {
    assert_eq!(days_from_civil(1970, 1, 1), 0);
    assert_eq!(days_from_civil(2000, 3, 1), 11_017);
    assert_eq!(weekday(days_from_civil(2026, 12, 17)), 4); // a Thursday
    for d in [-800_000i64, -1, 0, 59, 10_957, 20_000, 2_932_896] {
        let (y, m, dd) = civil_from_days(d);
        assert_eq!(days_from_civil(y, m, dd), d);
    }
    assert_eq!(civil_from_days(days_from_civil(2024, 2, 29)), (2024, 2, 29));
    assert_eq!(nth_sunday(2027, 3, 2), days_from_civil(2027, 3, 14));
    assert_eq!(last_sunday(2026, 10), days_from_civil(2026, 10, 25));
}

// Published change-over dates (as generally known) for 2024.
#[test]
fn changeover_instants_2024() {
    let us = Zone {
        std_min: -300,
        rule: Rule::Us,
    };
    assert_eq!(
        transitions(us, 2024),
        Some((unix(2024, 3, 10, 7, 0), unix(2024, 11, 3, 6, 0)))
    );
    let pac = Zone {
        std_min: -480,
        rule: Rule::Us,
    };
    assert_eq!(
        transitions(pac, 2024),
        Some((unix(2024, 3, 10, 10, 0), unix(2024, 11, 3, 9, 0)))
    );
    let eu = Zone {
        std_min: 60,
        rule: Rule::Eu,
    };
    assert_eq!(
        transitions(eu, 2024),
        Some((unix(2024, 3, 31, 1, 0), unix(2024, 10, 27, 1, 0)))
    );
    let au = Zone {
        std_min: 600,
        rule: Rule::Au,
    };
    // Starts 6 Oct 02:00 AEST (5 Oct 16:00 UTC); ends 7 Apr 03:00 AEDT
    // (6 Apr 16:00 UTC).
    assert_eq!(
        transitions(au, 2024),
        Some((unix(2024, 10, 5, 16, 0), unix(2024, 4, 6, 16, 0)))
    );
    let nz = Zone {
        std_min: 720,
        rule: Rule::Nz,
    };
    // Starts 29 Sep 02:00 NZST (28 Sep 14:00 UTC); ends 7 Apr 03:00 NZDT
    // (6 Apr 14:00 UTC).
    assert_eq!(
        transitions(nz, 2024),
        Some((unix(2024, 9, 28, 14, 0), unix(2024, 4, 6, 14, 0)))
    );
    assert_eq!(
        transitions(
            Zone {
                std_min: -420,
                rule: Rule::None
            },
            2024
        ),
        None
    );
}

#[test]
fn offsets_through_the_year() {
    let east = Zone {
        std_min: -300,
        rule: Rule::Us,
    };
    // Today (17 Dec 2026): EST, -5 h.
    let o = offset_at(east, unix(2026, 12, 17, 18, 0));
    assert_eq!((o.minutes, o.dst, o.known), (-300, false, true));
    // The second before and the second of the 2027 change (14 March,
    // 02:00 EST = 07:00 UTC).
    assert_eq!(offset_at(east, unix(2027, 3, 14, 7, 0) - 1).minutes, -300);
    assert_eq!(offset_at(east, unix(2027, 3, 14, 7, 0)).minutes, -240);
    assert_eq!(
        offset_at(east, unix(2027, 3, 8, 12, 0)).minutes,
        -300,
        "8 March 2027 is still EST"
    );
    // Back on 7 Nov 2027 at 02:00 EDT = 06:00 UTC.
    assert_eq!(offset_at(east, unix(2027, 11, 7, 6, 0) - 1).minutes, -240);
    assert_eq!(offset_at(east, unix(2027, 11, 7, 6, 0)).minutes, -300);
    // Arizona never changes.
    let az = Zone {
        std_min: -420,
        rule: Rule::None,
    };
    assert_eq!(offset_at(az, unix(2027, 7, 1, 0, 0)).minutes, -420);
    // Sydney: summer in January, winter in July.
    let syd = Zone {
        std_min: 600,
        rule: Rule::Au,
    };
    assert_eq!(offset_at(syd, unix(2027, 1, 10, 0, 0)).minutes, 660);
    assert_eq!(offset_at(syd, unix(2027, 7, 10, 0, 0)).minutes, 600);
    // New Year in Auckland (31 Dec 11:00 UTC) is in summer time.
    let akl = Zone {
        std_min: 720,
        rule: Rule::Nz,
    };
    assert!(offset_at(akl, unix(2026, 12, 31, 11, 0)).dst);
    // A rule not built in gives the standard offset, marked unknown.
    let o = offset_at(
        Zone {
            std_min: -240,
            rule: Rule::Unknown,
        },
        unix(2027, 1, 1, 0, 0),
    );
    assert_eq!((o.minutes, o.dst, o.known), (-240, false, false));
}

#[test]
fn damaged_tables_are_refused() {
    let mut src: &[u8] = TABLE;
    assert!(Table::open(&mut src).is_ok());
    // Flipped bytes at many places: refused, never a panic.
    let mut copy = TABLE.to_vec();
    let step = TABLE.len() / 997;
    for i in (0..TABLE.len()).step_by(step.max(1)) {
        copy[i] ^= 0x41;
        let mut s: &[u8] = &copy;
        let r = Table::open(&mut s);
        assert!(r.is_err(), "flip at {i} accepted");
        copy[i] ^= 0x41;
    }
    // Cut short anywhere: refused.
    for n in [0, 5, 14, 15, 100, 5000, TABLE.len() / 2, TABLE.len() - 1] {
        let mut s: &[u8] = &TABLE[..n];
        assert!(Table::open(&mut s).is_err(), "cut at {n}");
    }
    // A short read during a lookup is an error, not a wrong zone.
    struct Short<'a>(&'a [u8], bool);
    impl Source for Short<'_> {
        fn len(&self) -> u32 {
            self.0.len() as u32
        }
        fn read(&mut self, offset: u32, buf: &mut [u8]) -> usize {
            let mut s = self.0;
            let n = s.read(offset, buf);
            if self.1 {
                n / 2
            } else {
                n
            }
        }
    }
    let mut s = Short(TABLE, false);
    let t = Table::open(&mut s).unwrap();
    s.1 = true;
    assert_eq!(t.lookup(&mut s, 0, 0), Err(Error::Read));
}

#[test]
fn every_row_reads() {
    // Every row of the real table reads at its west and east ends and in
    // the middle, with sane values.
    let mut src: &[u8] = TABLE;
    let t = Table::open(&mut src).unwrap();
    for r in 0..1800 {
        let lat = 90_000_000 - r * 100_000 - 50_000;
        for lon in [-179_990_000, 0, 179_990_000] {
            let z = t.lookup(&mut src, lat, lon).unwrap();
            assert!((-720..=840).contains(&z.std_min));
        }
    }
}

// More places, added after the table was tuned (none of these were looked
// at while choosing the fixes in tools/tzbake), as a fresh check.
#[test]
fn fresh_places() {
    use Rule::*;
    let cases: &[(&str, f64, f64, i16, Rule)] = &[
        ("Tampa", 27.95, -82.46, -300, Us),
        ("Savannah", 32.08, -81.09, -300, Us),
        ("Atlanta", 33.75, -84.39, -300, Us),
        ("Charlotte", 35.23, -80.84, -300, Us),
        ("Richmond", 37.54, -77.44, -300, Us),
        ("Burlington VT", 44.48, -73.21, -300, Us),
        ("Bangor ME", 44.80, -68.77, -300, Us),
        ("Panama City FL", 30.16, -85.66, -360, Us),
        ("Gulf Shores AL", 30.25, -87.70, -360, Us),
        ("Dallas", 32.78, -96.80, -360, Us),
        ("Houston", 29.76, -95.37, -360, Us),
        ("Kansas City", 39.10, -94.58, -360, Us),
        ("Omaha", 41.26, -95.93, -360, Us),
        ("Minneapolis", 44.98, -93.27, -360, Us),
        ("Fargo", 46.88, -96.79, -360, Us),
        ("Albuquerque", 35.08, -106.65, -420, Us),
        ("Grand Junction", 39.06, -108.55, -420, Us),
        ("Flagstaff", 35.20, -111.65, -420, None),
        ("Yuma", 32.69, -114.63, -420, None),
        ("Spokane", 47.66, -117.43, -480, Us),
        ("Portland OR", 45.52, -122.68, -480, Us),
        ("Toronto", 43.65, -79.38, -300, Us),
        ("Montreal", 45.50, -73.57, -300, Us),
        ("Winnipeg", 49.90, -97.14, -360, Us),
        ("Calgary", 51.05, -114.07, -420, Us),
        ("Edmonton", 53.55, -113.49, -420, Us),
        ("Paris", 48.86, 2.35, 60, Eu),
        ("Madrid", 40.42, -3.70, 60, Eu),
        ("Rome", 41.90, 12.50, 60, Eu),
        ("Athens", 37.98, 23.73, 120, Eu),
        ("Helsinki", 60.17, 24.94, 120, Eu),
        ("Kyiv", 50.45, 30.52, 120, Eu),
        ("Minsk", 53.90, 27.57, 180, None),
        ("Cairo", 30.04, 31.24, 120, Unknown),
        ("Dubai", 25.20, 55.27, 240, None),
        ("Beijing", 39.90, 116.40, 480, None),
        ("Singapore", 1.35, 103.82, 480, None),
        ("Melbourne", -37.81, 144.96, 600, Au),
        ("Canberra", -35.28, 149.13, 600, Au),
        ("Hobart", -42.88, 147.33, 600, Au),
        ("Christchurch", -43.53, 172.64, 720, Nz),
    ];
    let mut wrong = Vec::new();
    for &(name, lat, lon, std, rule) in cases {
        let z = zone(lat, lon);
        if z != (Zone { std_min: std, rule }) {
            wrong.push(format!("{name}: {z:?}"));
        }
    }
    assert!(wrong.is_empty(), "{wrong:#?}");
}
