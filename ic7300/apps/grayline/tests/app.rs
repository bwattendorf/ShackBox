//! The grayline app on the made-up radio, and its sun.

use app_grayline::{rise_set, Grayline, Sun};
use kit::fake::with;
use kit::sim::{noise, Sim};
use kit::world;

type S = Sim<Grayline, 4096>;

const DEG: f32 = std::f32::consts::PI / 180.0;

fn near(got: Option<u32>, hhmm: u32) {
    let want = hhmm / 100 * 60 + hhmm % 100;
    let got = got.expect("a time");
    assert!(got.abs_diff(want) <= 4, "{got} not near {want}");
}

#[test]
fn the_sun_is_where_the_almanac_has_it() {
    // June solstice (day 172), 12:00 UTC.
    let s = Sun::at(172, 720);
    assert!((s.dec / DEG - 23.44).abs() < 0.1, "{}", s.dec / DEG);
    assert!((s.lon / DEG - 0.4).abs() < 0.3, "{}", s.lon / DEG);
    // March equinox (day 79), about 14:45 UTC. The series is a four year
    // average, so up to a day of declination (0.4 degrees) out.
    assert!((Sun::at(79, 885).dec / DEG).abs() < 0.5);
    // London, December 31st: 08:06 and 16:02 UTC.
    let (rise, set) = rise_set(365, 0, 51, 0);
    near(rise, 806);
    near(set, 1601);
    // The far north at midsummer: neither.
    assert_eq!(rise_set(172, 0, 80, 0), (None, None));
}

#[test]
fn locators_and_land() {
    assert_eq!(world::grid4(b"FN42"), Some((4_250, -7_100)));
    assert_eq!(world::grid4(b"ZZ00"), None);
    assert_eq!(world::grid4(b"RR7"), None);
    for (grid, land) in [
        (b"EN34", true),
        (b"JO62", true),
        (b"GF05", true),
        (b"AK00", false),
    ] {
        let (la, lo) = world::grid4(grid).unwrap();
        let (c, r) = world::cell_of(la, lo);
        assert_eq!(world::land(c, r), land, "{:?}", std::str::from_utf8(grid));
    }
}

#[test]
fn shows_the_time_in_utc_and_keeps_home() {
    with(|r| {
        r.settings.insert(c"zone".into(), -300);
        r.settings.insert(c"lat".into(), 42);
        r.settings.insert(c"lon".into(), -72);
        (r.clock.year, r.clock.month, r.clock.day) = (2026, 12, 31);
        (r.clock.hour, r.clock.min, r.clock.sec) = (17, 30, 0);
        r.freq = 7_074_000;
    });
    let mut s = S::new();
    s.open();
    s.hear(&noise(3.0, 10.0, 1));
    s.page("grayline_map");
    // UTC 22:30 on the last day of the year: the next rise is at home's
    // 12:16 UTC, the next set 21:25.
    s.button(1);
    s.button(0);
    s.button(3);
    s.button(5);
    s.hear(&noise(1.0, 10.0, 2));
    assert_eq!(with(|r| r.settings[c"lon"]), -70);
    assert_eq!(with(|r| r.settings[c"lat"]), 44);
    s.help();
    s.page("grayline_help");
    s.exit();
    assert_eq!(with(|r| r.freq), 7_074_000);
}
