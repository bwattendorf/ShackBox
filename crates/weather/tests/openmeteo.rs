//! The Open-Meteo reader on hand-made answers in the published layout
//! (tests/data/openmeteo_*.json; made-up ocean/city grids, invented
//! values). No answer was fetched; the layout is from Open-Meteo's
//! documentation (docs/PROVENANCE.md).

use weather::openmeteo::{self, wmo_text, Error, Forecast, Hourly};
use weather::time::parse_iso;

fn data(name: &str) -> Vec<u8> {
    std::fs::read(format!("{}/tests/data/{name}", env!("CARGO_MANIFEST_DIR"))).unwrap()
}

#[test]
fn full_forecast_unix_times() {
    let mut f: Forecast<7> = Forecast::new();
    f.parse_into(&data("openmeteo_forecast.json")).unwrap();
    assert_eq!((f.lat_e6, f.lon_e6), (51_500_000, -125_000));
    assert_eq!(f.elevation_m, Some(23));

    let c = f.current.unwrap();
    assert_eq!(c.time, 1_766_577_600);
    assert_eq!(c.code, Some(3));
    assert_eq!(wmo_text(c.code.unwrap()), "Overcast");
    assert_eq!(c.temp_c10, Some(53)); // 5.3 C
    assert_eq!(c.feels_c10, Some(21)); // 2.1 C
    assert_eq!(c.rh, Some(82));
    assert_eq!(c.press_hpa10, Some(10124)); // 1012.4 hPa
    assert_eq!(c.wind_kmh10, Some(148)); // 14.8 km/h
    assert_eq!(c.gust_kmh10, Some(310));
    assert_eq!(c.wind_dir, Some(230));

    let d = f.daily.days();
    assert_eq!(d.len(), 4);
    assert_eq!(d[0].date, 1_766_534_400);
    assert_eq!(d[0].code, Some(3));
    assert_eq!(d[0].hi_c10, Some(71));
    assert_eq!(d[0].lo_c10, Some(20));
    assert_eq!(d[0].pop, Some(20));
    assert_eq!(d[0].wind_hi_kmh10, Some(220));
    assert_eq!(d[0].wind_dir, Some(230));
    assert_eq!(d[1].code, Some(61));
    assert_eq!(wmo_text(d[1].code.unwrap()), "Light rain");
    assert_eq!(d[2].lo_c10, Some(-34)); // -3.4 C
    assert_eq!(d[3].code, Some(0));
}

#[test]
fn iso_times_and_short_arrays() {
    let mut f: Forecast<7> = Forecast::new();
    f.parse_into(&data("openmeteo_iso.json")).unwrap();
    assert_eq!((f.lat_e6, f.lon_e6), (-33_867_800, 151_207_300));

    let c = f.current.unwrap();
    assert_eq!(c.time, parse_iso(b"2026-12-24T12:00").unwrap());
    assert_eq!(c.temp_c10, Some(246));
    assert_eq!(c.feels_c10, Some(259));

    // The daily arrays differ in length: every day with a date is kept,
    // and a field missing for a later day is None, never a wrong value.
    let d = f.daily.days();
    assert_eq!(d.len(), 3);
    assert_eq!(d[0].date, parse_iso(b"2026-12-24T00:00").unwrap());
    assert_eq!(d[0].pop, Some(10));
    assert_eq!(d[0].wind_hi_kmh10, Some(200));
    assert_eq!(d[1].code, Some(95));
    assert_eq!(d[1].pop, Some(70));
    assert_eq!(d[1].wind_hi_kmh10, None); // wind array had only one entry
    assert_eq!(d[2].pop, None); // pop array had only two entries
    assert_eq!(d[2].wind_dir, Some(70));
}

#[test]
fn hourly_forecast() {
    let mut h: Hourly<24> = Hourly::new();
    h.parse_into(&data("openmeteo_forecast.json")).unwrap();
    let hr = h.hours();
    assert_eq!(hr.len(), 5);
    assert_eq!(hr[0].time, 1_766_577_600);
    assert_eq!(hr[0].temp_c10, Some(53)); // 5.3 C
    assert_eq!(hr[0].pop, Some(20));
    assert_eq!(hr[0].code, Some(3));
    assert_eq!(wmo_text(hr[0].code.unwrap()), "Overcast");
    assert_eq!(hr[0].wind_kmh10, Some(148));
    assert_eq!(hr[0].wind_dir, Some(230));
    assert_eq!(hr[3].pop, Some(60));
    assert_eq!(hr[4].code, Some(73));
    // The hours are an hour apart.
    assert_eq!(hr[1].time - hr[0].time, 3600);
}

#[test]
fn hourly_cap_and_no_block() {
    // H caps the hours kept.
    let mut h: Hourly<3> = Hourly::new();
    h.parse_into(&data("openmeteo_forecast.json")).unwrap();
    assert_eq!(h.n, 3);
    // An answer with no hourly block is Missing, and the last good hours
    // are left in place.
    let good = h;
    assert_eq!(
        h.parse_into(&data("openmeteo_current_only.json")),
        Err(Error::Missing)
    );
    assert_eq!(h, good);
    // A broken document is NotJson and changes nothing.
    assert_eq!(h.parse_into(b"{bad"), Err(Error::NotJson));
    assert_eq!(h, good);
    // Open-Meteo's own error answer is reported.
    assert_eq!(
        h.parse_into(&data("openmeteo_error.json")),
        Err(Error::Api)
    );
    assert_eq!(h, good);
}

#[test]
fn hourly_never_panics_on_junk() {
    let d = data("openmeteo_forecast.json");
    for n in 0..=d.len() {
        let mut h: Hourly<24> = Hourly::new();
        if h.parse_into(&d[..n]).is_ok() {
            for hr in h.hours() {
                assert!(hr.pop.map(|p| p <= 100).unwrap_or(true));
                assert!(hr.wind_dir.map(|w| w <= 360).unwrap_or(true));
            }
        }
    }
    // A wall of hours: the first H kept, no overrun.
    let mut s = String::from(r#"{"hourly":{"time":["#);
    for i in 0..5000u64 {
        if i > 0 {
            s.push(',');
        }
        s.push_str(&format!("{}", 1_766_577_600u64 + i * 3600));
    }
    s.push_str(r#"],"weather_code":["#);
    for i in 0..5000 {
        if i > 0 {
            s.push(',');
        }
        s.push('3');
    }
    s.push_str("]}}");
    let mut h: Hourly<24> = Hourly::new();
    h.parse_into(s.as_bytes()).unwrap();
    assert_eq!(h.n, 24);
    let _ = h.parse_into(&vec![b'{'; 100_000]);
    let _ = h.parse_into(&vec![0xffu8; 10_000]);
}

#[test]
fn current_only_answer() {
    let mut f: Forecast<7> = Forecast::new();
    f.parse_into(&data("openmeteo_current_only.json")).unwrap();
    assert!(f.current.is_some());
    assert_eq!(f.daily.n, 0);
    let c = f.current.unwrap();
    assert_eq!(c.temp_c10, Some(-64));
    assert_eq!(c.code, Some(73));
    assert_eq!(c.wind_dir, Some(360));
    // Fields the answer omitted stay None.
    assert_eq!(c.rh, None);
    assert_eq!(c.press_hpa10, None);
    assert_eq!(c.feels_c10, None);
}

#[test]
fn error_and_empty_answers() {
    let mut f: Forecast<7> = Forecast::new();
    // An Open-Meteo error answer: reported, and the last good forecast
    // (here, nothing) is left untouched.
    assert_eq!(f.parse_into(&data("openmeteo_error.json")), Err(Error::Api));
    assert_eq!(f, Forecast::new());
    // No current and no daily block.
    assert_eq!(
        f.parse_into(br#"{"latitude":1.0,"longitude":2.0}"#),
        Err(Error::Missing)
    );
    // Not JSON at all.
    assert_eq!(f.parse_into(b"not json"), Err(Error::NotJson));
    assert_eq!(f.parse_into(b""), Err(Error::NotJson));
}

#[test]
fn a_good_forecast_is_kept_when_a_later_answer_fails() {
    let mut f: Forecast<7> = Forecast::new();
    f.parse_into(&data("openmeteo_forecast.json")).unwrap();
    let good = f;
    // A later broken answer must not wipe what we have.
    assert!(f.parse_into(b"{bad").is_err());
    assert_eq!(f, good);
    assert_eq!(f.parse_into(&data("openmeteo_error.json")), Err(Error::Api));
    assert_eq!(f, good);
}

#[test]
fn n_caps_the_days_kept() {
    let mut f: Forecast<2> = Forecast::new();
    f.parse_into(&data("openmeteo_forecast.json")).unwrap();
    assert_eq!(f.daily.n, 2);
    assert_eq!(f.daily.days()[1].code, Some(61));
}

#[test]
fn every_cut_and_byte_change_never_panics() {
    let files = [
        "openmeteo_forecast.json",
        "openmeteo_iso.json",
        "openmeteo_error.json",
        "openmeteo_current_only.json",
    ];
    // Every truncation.
    for name in files {
        let d = data(name);
        for n in 0..=d.len() {
            let mut f: Forecast<7> = Forecast::new();
            if f.parse_into(&d[..n]).is_ok() {
                for day in f.daily.days() {
                    assert!(day.pop.map(|p| p <= 100).unwrap_or(true));
                }
            }
        }
    }
    // Deterministic pseudo-random byte flips.
    let mut x: u32 = 0x9e37_79b9;
    let mut rnd = || {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        x
    };
    let specials = [
        b'"', b'\\', b'{', b'}', b'[', b']', b',', b':', b'-', b'.', 0, 0xff,
    ];
    for name in files {
        let d = data(name);
        for _ in 0..3000 {
            let mut m = d.clone();
            for _ in 0..1 + rnd() % 4 {
                let i = rnd() as usize % m.len();
                m[i] = if rnd() % 2 == 0 {
                    specials[rnd() as usize % specials.len()]
                } else {
                    rnd() as u8
                };
            }
            let mut f: Forecast<7> = Forecast::new();
            let _ = f.parse_into(&m);
            for day in f.daily.days() {
                assert!(day.rh_ok());
            }
        }
    }
}

trait RhOk {
    fn rh_ok(&self) -> bool;
}
impl RhOk for openmeteo::Day {
    fn rh_ok(&self) -> bool {
        self.pop.map(|p| p <= 100).unwrap_or(true)
            && self.wind_dir.map(|d| d <= 360).unwrap_or(true)
    }
}

#[test]
fn huge_and_deep_input() {
    // A daily block with 5000 days: the first N kept, no overrun.
    let mut s = String::from(r#"{"daily":{"time":["#);
    for i in 0..5000 {
        if i > 0 {
            s.push(',');
        }
        s.push_str(&format!("{}", 1_766_534_400u64 + i * 86_400));
    }
    s.push_str(r#"],"weather_code":["#);
    for i in 0..5000 {
        if i > 0 {
            s.push(',');
        }
        s.push('3');
    }
    s.push_str("]}}");
    let mut f: Forecast<7> = Forecast::new();
    f.parse_into(s.as_bytes()).unwrap();
    assert_eq!(f.daily.n, 7);
    // Deeply nested junk and a wall of braces: an error, never a panic.
    let deep = format!("{}{}", "[".repeat(10_000), "]".repeat(10_000));
    let _ = f.parse_into(deep.as_bytes());
    let _ = f.parse_into(&vec![b'{'; 100_000]);
    let _ = f.parse_into(&vec![0xffu8; 10_000]);
}
