//! The readers on hand-made answers in the published layouts
//! (tests/data; made-up place "Sampleton", office XYZ, station KXYZ).

use weather::alerts::{Alerts, Severity};
use weather::nws::{self, Error, Forecast};
use weather::swpc::{self, File, SpaceWx};
use weather::time::parse_iso;

fn data(name: &str) -> Vec<u8> {
    std::fs::read(format!("{}/tests/data/{name}", env!("CARGO_MANIFEST_DIR"))).unwrap()
}

fn t(s: &str) -> u32 {
    parse_iso(s.as_bytes()).unwrap()
}

#[test]
fn points_geojson_and_json_ld() {
    for f in ["points.json", "points_ld.json"] {
        let p = nws::parse_point(&data(f)).unwrap();
        assert_eq!(p.office.as_bytes(), b"XYZ", "{f}");
        assert_eq!((p.grid_x, p.grid_y), (61, 87));
        assert_eq!(
            p.forecast_url.as_bytes(),
            b"https://api.weather.gov/gridpoints/XYZ/61,87/forecast"
        );
        assert_eq!(
            p.hourly_url.as_bytes(),
            b"https://api.weather.gov/gridpoints/XYZ/61,87/forecast/hourly"
        );
        assert_eq!(
            p.stations_url.as_bytes(),
            b"https://api.weather.gov/gridpoints/XYZ/61,87/stations"
        );
        assert_eq!(p.city.as_bytes(), b"Sampleton");
        assert_eq!(p.state.as_bytes(), b"PA");
    }
}

#[test]
fn problem_answers() {
    let b = data("problem_404.json");
    assert_eq!(nws::parse_point(&b), Err(Error::Problem(404)));
    assert_eq!(nws::problem(&b), Some(404));
    assert_eq!(nws::problem(&data("points.json")), None);
    let mut f: Forecast<14> = Forecast::new();
    assert_eq!(f.parse_into(&b), Err(Error::Problem(404)));
    assert_eq!(Alerts::<8>::new().parse_into(&b), Err(Error::Problem(404)));
    assert_eq!(nws::parse_obs(&b), Err(Error::Problem(404)));
    assert_eq!(nws::parse_stations(&b), Err(Error::Problem(404)));
}

#[test]
fn daily_forecast() {
    let mut f: Forecast<14> = Forecast::new();
    f.parse_into(&data("forecast.json")).unwrap();
    assert_eq!(f.updated, t("2026-12-20T15:40:00Z"));
    // Period 8's start time is broken: skipped, the rest kept.
    let p = f.periods();
    assert_eq!(p.len(), 7);
    assert_eq!(p[0].name.as_bytes(), b"This Afternoon");
    assert_eq!(p[0].start, t("2026-12-20T16:00:00Z"));
    assert_eq!(p[0].end, t("2026-12-20T23:00:00Z"));
    assert!(p[0].is_day);
    assert_eq!(p[0].temp_c10, Some(11)); // 34 F
    assert_eq!(p[0].pop, Some(20));
    assert_eq!((p[0].wind_lo, p[0].wind_hi), (Some(80), Some(161))); // 5-10 mph
    assert_eq!(p[0].wind_dir, Some(315));
    assert_eq!(p[0].short.as_bytes(), b"Slight Chance Snow Showers");
    // Null chance, calm, empty direction.
    assert!(!p[1].is_day);
    assert_eq!(p[1].pop, None);
    assert_eq!((p[1].wind_lo, p[1].wind_hi), (Some(0), Some(0)));
    assert_eq!(p[1].wind_dir, None);
    assert_eq!(p[1].temp_c10, Some(-72)); // 19 F
                                          // A long text is cut, not refused.
    assert_eq!(
        p[2].short.as_bytes(),
        b"Rain And Snow Likely then Chance Rain And Snow Showers"
    );
    // Quantitative-value forms.
    assert_eq!(p[3].temp_c10, Some(-33));
    assert_eq!((p[3].wind_lo, p[3].wind_hi), (Some(150), Some(250)));
    // A dash outside ASCII becomes '?'.
    assert_eq!(p[4].short.as_bytes(), b"Sunny ? breezy");
    // Fewer slots than periods: the first ones are kept.
    let mut small: Forecast<3> = Forecast::new();
    small.parse_into(&data("forecast.json")).unwrap();
    assert_eq!(small.periods().len(), 3);
    assert_eq!(small.periods()[2].name.as_bytes(), b"Monday");
}

#[test]
fn a_bad_forecast_leaves_the_last_good_one() {
    let mut f: Forecast<14> = Forecast::new();
    f.parse_into(&data("forecast.json")).unwrap();
    let before = f;
    assert_eq!(
        f.parse_into(b"{\"properties\":{\"periods\":[]}}"),
        Err(Error::Missing)
    );
    assert_eq!(
        f.parse_into(b"{\"properties\":{\"periods\":[{\"name\":\"x\"}]}}"),
        Err(Error::Missing)
    );
    assert_eq!(f.parse_into(b"{\"properties\":{}}"), Err(Error::Missing));
    let body = data("forecast.json");
    assert_eq!(f.parse_into(&body[..body.len() / 2]), Err(Error::NotJson));
    assert_eq!(f, before);
}

#[test]
fn stations_and_current_conditions() {
    assert_eq!(
        nws::parse_stations(&data("stations.json"))
            .unwrap()
            .as_bytes(),
        b"KXYZ"
    );
    // Only the URL list: the last part of the first URL.
    assert_eq!(
        nws::parse_stations(
            br#"{"observationStations":["https://api.weather.gov/stations/KABC"]}"#
        )
        .unwrap()
        .as_bytes(),
        b"KABC"
    );
    assert_eq!(
        nws::parse_stations(br#"{"features":[]}"#),
        Err(Error::Missing)
    );
    assert_eq!(
        nws::parse_stations(br#"{"features":[{"properties":{"stationIdentifier":"../../x"}}]}"#),
        Err(Error::Missing)
    );

    let o = nws::parse_obs(&data("obs.json")).unwrap();
    assert_eq!(o.time, t("2026-12-20T15:51:00Z"));
    assert_eq!(o.station.as_bytes(), b"KXYZ");
    assert_eq!(o.text.as_bytes(), b"Light Snow");
    assert_eq!(o.temp_c10, Some(-11));
    assert_eq!(o.dew_c10, Some(-44));
    assert_eq!(o.feels_c10, Some(-67));
    assert_eq!(o.wind_dir, Some(310));
    assert_eq!(o.wind_kmh10, Some(184));
    assert_eq!(o.gust_kmh10, None);
    assert_eq!(o.press_hpa10, Some(10163));
    assert_eq!(o.rh, Some(78));
    assert_eq!(o.vis_m, Some(4020));
    assert_eq!(
        nws::parse_obs(br#"{"properties":{"textDescription":"x"}}"#),
        Err(Error::Missing)
    );
}

#[test]
fn alerts_most_important_first_tests_and_cancels_left_out() {
    let mut a: Alerts<8> = Alerts::new();
    a.parse_into(&data("alerts.json")).unwrap();
    let l = a.as_slice();
    let events: Vec<_> = l
        .iter()
        .map(|x| String::from_utf8(x.event.as_bytes().to_vec()).unwrap())
        .collect();
    assert_eq!(
        events,
        [
            "Winter Storm Warning",
            "Special Weather Statement",
            "Winter Weather Advisory"
        ]
    );
    assert_eq!(l[0].severity, Severity::Severe);
    assert!(l[0].severity.is_red() && l[1].severity.is_red() && !l[2].severity.is_red());
    assert_eq!(
        l[0].headline.as_bytes(),
        b"Winter Storm Warning ? heavy snow, 8\" to 12\""
    );
    assert_eq!(l[0].onset, t("2026-12-21T11:00:00Z"));
    assert_eq!(l[0].ends, t("2026-12-22T11:00:00Z"));
    // In force by end time (ends, else expires).
    let now = t("2026-12-20T16:30:00Z");
    assert_eq!(a.active_count(now), 2);
    assert_eq!(
        a.active(now, 0).unwrap().event.as_bytes(),
        b"Winter Storm Warning"
    );
    assert_eq!(
        a.active(now, 1).unwrap().event.as_bytes(),
        b"Winter Weather Advisory"
    );
    assert!(a.active(now, 2).is_none());
    // Two slots: the least important is dropped and counted.
    let mut two: Alerts<2> = Alerts::new();
    two.parse_into(&data("alerts.json")).unwrap();
    assert_eq!(two.n, 2);
    assert_eq!(two.dropped, 1);
    // No alerts is a good, empty answer that replaces the old list.
    a.parse_into(&data("alerts_empty.json")).unwrap();
    assert_eq!(a.n, 0);
}

#[test]
fn space_weather() {
    let s = swpc::scales_json(&data("noaa-scales.json")).unwrap();
    assert_eq!(s.t(), t("2026-12-19T17:19:00Z"));
    assert_eq!(
        (s.now().r, s.now().s, s.now().g),
        (Some(1), Some(0), Some(0))
    );
    assert_eq!(
        (
            s.days[1].r,
            s.days[1].r_minor_pct,
            s.days[1].r_major_pct,
            s.days[1].s_pct
        ),
        (None, Some(35), Some(5), Some(1))
    );
    assert_eq!(s.days[3].g, Some(2));
    assert_eq!(s.days[3].t, t("2026-12-21T00:00:00Z"));
    assert_eq!(
        swpc::scales_json(br#"{"1":{"DateStamp":"2026-12-19","TimeStamp":"00:00:00"}}"#),
        None
    );
    assert_eq!(
        swpc::scales_json(br#"{"0":{"DateStamp":"bad","TimeStamp":"00:00:00"}}"#),
        None
    );
    assert_eq!(
        swpc::scales_json(
            br#"{"0":{"DateStamp":"2026-12-19","TimeStamp":"00:00:00","R":{"Scale":"9"}}}"#
        )
        .unwrap()
        .now()
        .r,
        None
    );

    let mut sw = SpaceWx::new();
    assert_eq!(sw.oldest(), 0);
    assert!(sw.take(File::KpJson, &data("kp.json")));
    assert!(sw.take(File::F107Json, &data("f107.json")));
    assert!(sw.take(File::GeomagTxt, &data("geomag.txt")));
    assert!(sw.take(File::ScalesJson, &data("noaa-scales.json")));
    let sol = sw.solar;
    assert_eq!(sol.kp_x100.unwrap().v, 267);
    assert_eq!(sol.kp_x100.unwrap().t, t("2026-12-20T12:00:00Z"));
    assert_eq!(sol.sfi_x10.unwrap().v, 1523);
    assert_eq!(sol.a.unwrap().v, 10);
    assert_eq!(sol.a.unwrap().t, t("2026-12-20T00:00:00Z"));
    assert_eq!(sw.oldest(), t("2026-12-19T17:19:00Z"));
    // A broken file changes nothing.
    let before = sw;
    assert!(!sw.take(File::KpJson, b"[{\"time_tag\":"));
    assert!(!sw.take(File::ScalesJson, b"<html>"));
    assert_eq!(sw, before);
    // An older scales file does not replace a newer one.
    let older = String::from_utf8(data("noaa-scales.json"))
        .unwrap()
        .replace(
            "2026-12-19\", \"TimeStamp\": \"17:19",
            "2026-12-18\", \"TimeStamp\": \"17:19",
        );
    assert!(sw.take(File::ScalesJson, older.as_bytes()));
    assert_eq!(sw.scales.unwrap().t(), t("2026-12-19T17:19:00Z"));
}
