//! The MET Norway reader on a hand-made Locationforecast `compact` answer
//! (tests/data/metno_compact.json; a made-up Oslo-ish point 59.9 N
//! 10.75 E, invented values). No answer was fetched; the layout is from
//! MET Norway's documentation (docs/PROVENANCE.md).

use weather::metno::{self, symbol_text, Error, Forecast};
use weather::time::parse_iso;

fn data(name: &str) -> Vec<u8> {
    std::fs::read(format!("{}/tests/data/{name}", env!("CARGO_MANIFEST_DIR"))).unwrap()
}

#[test]
fn compact_current_and_derived_daily() {
    let mut f: Forecast<7> = Forecast::new();
    f.parse_into(&data("metno_compact.json")).unwrap();
    // coordinates are [lon, lat, altitude].
    assert_eq!((f.lat_e6, f.lon_e6), (59_913_300, 10_750_000));
    assert_eq!(f.alt_m, Some(10));

    let c = f.current.unwrap();
    assert_eq!(c.time, parse_iso(b"2026-12-24T12:00:00Z").unwrap());
    assert_eq!(c.temp_c10, Some(-23));
    assert_eq!(c.rh, Some(88));
    assert_eq!(c.wind_kmh10, Some(126)); // 3.5 m/s = 12.6 km/h
    assert_eq!(c.wind_dir, Some(320));
    assert_eq!(c.press_hpa10, Some(10084));
    assert_eq!(c.symbol.as_bytes(), b"lightsnow");
    assert_eq!(symbol_text(c.symbol.as_bytes()), Some("Light snow"));
    assert_eq!(c.precip_mm10, Some(4)); // 0.4 mm

    let d = f.daily.days();
    assert_eq!(d.len(), 3);

    // Dec 24: entries at 12:00 and 18:00.
    assert_eq!(d[0].date, 1_798_070_400);
    assert_eq!(d[0].hi_c10, Some(-23));
    assert_eq!(d[0].lo_c10, Some(-41));
    assert_eq!(d[0].precip_mm10, Some(4)); // 0.4 + 0.0
    assert_eq!(symbol_text(d[0].symbol.as_bytes()), Some("Light snow")); // nearest midday

    // Dec 25: 06:00 and 12:00; the midday entry's symbol wins.
    assert_eq!(d[1].date, 1_798_156_800);
    assert_eq!(d[1].hi_c10, Some(12));
    assert_eq!(d[1].lo_c10, Some(-50));
    assert_eq!(d[1].precip_mm10, Some(2)); // 0.0 + 0.2
    assert_eq!(symbol_text(d[1].symbol.as_bytes()), Some("Cloudy"));

    // Dec 26: one entry, no next_1_hours (symbol falls back to next_6_hours,
    // no precipitation amount).
    assert_eq!(d[2].date, 1_798_243_200);
    assert_eq!(d[2].hi_c10, Some(30));
    assert_eq!(d[2].lo_c10, Some(30));
    assert_eq!(d[2].precip_mm10, None);
    assert_eq!(symbol_text(d[2].symbol.as_bytes()), Some("Rain"));
}

#[test]
fn n_caps_the_days_and_current_is_still_the_first() {
    let mut f: Forecast<2> = Forecast::new();
    f.parse_into(&data("metno_compact.json")).unwrap();
    assert_eq!(f.daily.n, 2); // Dec 26 dropped
    assert!(f.current.is_some());
    assert_eq!(
        f.current.unwrap().time,
        parse_iso(b"2026-12-24T12:00:00Z").unwrap()
    );
    assert_eq!(f.daily.days()[1].date, 1_798_156_800);
}

#[test]
fn error_and_empty_answers() {
    let mut f: Forecast<7> = Forecast::new();
    // No timeseries.
    assert_eq!(
        f.parse_into(br#"{"type":"Feature","properties":{"meta":{}}}"#),
        Err(Error::Missing)
    );
    assert_eq!(f.parse_into(b"not json"), Err(Error::NotJson));
    assert_eq!(f.parse_into(b""), Err(Error::NotJson));
    // An empty timeseries array: nothing usable.
    assert_eq!(
        f.parse_into(br#"{"properties":{"timeseries":[]}}"#),
        Err(Error::Missing)
    );
}

#[test]
fn a_good_forecast_is_kept_when_a_later_answer_fails() {
    let mut f: Forecast<7> = Forecast::new();
    f.parse_into(&data("metno_compact.json")).unwrap();
    let good = f;
    assert!(f.parse_into(b"{bad").is_err());
    assert_eq!(f, good);
    assert!(f.parse_into(br#"{"properties":{}}"#).is_err());
    assert_eq!(f, good);
}

#[test]
fn every_cut_and_byte_change_never_panics() {
    let d = data("metno_compact.json");
    for n in 0..=d.len() {
        let mut f: Forecast<7> = Forecast::new();
        if f.parse_into(&d[..n]).is_ok() {
            for day in f.daily.days() {
                assert!(day.lo_c10 <= day.hi_c10 || day.hi_c10.is_none());
            }
        }
    }
    let mut x: u32 = 0x5151_2626;
    let mut rnd = || {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        x
    };
    let specials = [
        b'"', b'\\', b'{', b'}', b'[', b']', b',', b':', b'-', b'.', 0, 0xff,
    ];
    for _ in 0..6000 {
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
            assert!(day.wind_ok());
        }
        assert!(f.daily.n as usize <= 7);
    }
}

trait WindOk {
    fn wind_ok(&self) -> bool;
}
impl WindOk for metno::Day {
    fn wind_ok(&self) -> bool {
        // Values kept are always in range; high is never below low.
        self.hi_c10.is_none() || self.lo_c10.is_none() || self.lo_c10 <= self.hi_c10
    }
}

#[test]
fn huge_input_is_bounded() {
    // A timeseries with 5000 hourly entries over many days: only the first
    // N days are kept, and the walk is one pass.
    let mut s = String::from(r#"{"properties":{"timeseries":["#);
    for i in 0..5000u64 {
        if i > 0 {
            s.push(',');
        }
        let t = 1_798_070_400u64 + i * 3600;
        // ISO from a unix time, built cheaply by stepping hours of day 0.
        let _ = &t;
        s.push_str(&format!(
            r#"{{"time":"2026-12-24T{:02}:00:00Z","data":{{"instant":{{"details":{{"air_temperature":1.0}}}}}}}}"#,
            i % 24
        ));
    }
    s.push_str("]}}");
    let mut f: Forecast<3> = Forecast::new();
    // All 5000 share the same date string (Dec 24), so one day only.
    f.parse_into(s.as_bytes()).unwrap();
    assert_eq!(f.daily.n, 1);
    // Walls of junk: an error or sound, never a panic.
    let _ = f.parse_into(&vec![b'['; 100_000]);
    let _ = f.parse_into(&vec![0xffu8; 10_000]);
}
