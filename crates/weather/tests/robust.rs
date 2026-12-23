//! Bad, cut and huge input: every reader returns an error or something
//! sound, never a panic; the cache record refuses any damage.

use weather::alerts::Alerts;
use weather::nws::{self, Forecast};
use weather::store::{Pos, PosSrc, Weather};
use weather::swpc::{File, SpaceWx};
use weather::{cache, Weather as W};

fn data(name: &str) -> Vec<u8> {
    std::fs::read(format!("{}/tests/data/{name}", env!("CARGO_MANIFEST_DIR"))).unwrap()
}

const FILES: [&str; 12] = [
    "points.json",
    "points_ld.json",
    "problem_404.json",
    "forecast.json",
    "stations.json",
    "obs.json",
    "alerts.json",
    "alerts_empty.json",
    "noaa-scales.json",
    "kp.json",
    "f107.json",
    "geomag.txt",
];

/// Every reader on `b`; only checks that nothing panics and that text
/// kept is printable ASCII.
fn all_readers(b: &[u8]) {
    if let Ok(p) = nws::parse_point(b) {
        assert!(p
            .forecast_url
            .as_bytes()
            .iter()
            .all(|c| c.is_ascii_graphic()));
    }
    let mut f: Forecast<14> = Forecast::new();
    if f.parse_into(b).is_ok() {
        assert!(f.n > 0);
        for p in f.periods() {
            assert!(p.short.as_bytes().iter().all(|c| (0x20..0x7f).contains(c)));
        }
    }
    let _ = nws::parse_stations(b);
    let _ = nws::parse_obs(b);
    let _ = nws::problem(b);
    let mut a: Alerts<8> = Alerts::new();
    let _ = a.parse_into(b);
    let mut sw = SpaceWx::new();
    for k in [
        File::KpJson,
        File::F107Json,
        File::GeomagTxt,
        File::ScalesJson,
    ] {
        let _ = sw.take(k, b);
    }
}

#[test]
fn every_cut_of_every_answer() {
    for name in FILES {
        let d = data(name);
        for n in 0..d.len() {
            all_readers(&d[..n]);
        }
    }
}

#[test]
fn byte_changes_never_panic() {
    // Deterministic pseudo-random flips (xorshift), many per file.
    let mut x: u32 = 0x1234_5678;
    let mut rnd = || {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        x
    };
    let specials = [
        b'"', b'\\', b'{', b'}', b'[', b']', b',', b':', b'-', b'0', 0, 0xff, b'u',
    ];
    for name in FILES {
        let d = data(name);
        for _ in 0..1500 {
            let mut m = d.clone();
            for _ in 0..1 + rnd() % 4 {
                let i = rnd() as usize % m.len();
                m[i] = if rnd() % 2 == 0 {
                    specials[rnd() as usize % specials.len()]
                } else {
                    rnd() as u8
                };
            }
            all_readers(&m);
        }
    }
}

#[test]
fn huge_and_deep_input() {
    // A forecast with 5000 periods: the first 14 kept.
    let one = r#"{"name":"P","startTime":"2026-12-20T11:00:00-05:00","endTime":"2026-12-20T18:00:00-05:00","isDaytime":true,"temperature":34,"temperatureUnit":"F","windSpeed":"5 mph","windDirection":"N","shortForecast":"Sunny"}"#;
    let mut s = String::from(r#"{"properties":{"periods":["#);
    for i in 0..5000 {
        if i > 0 {
            s.push(',');
        }
        s.push_str(one);
    }
    s.push_str("]}}");
    let mut f: Forecast<14> = Forecast::new();
    f.parse_into(s.as_bytes()).unwrap();
    assert_eq!(f.n, 14);
    // A 100 kB string and a very long number.
    let long = format!(
        r#"{{"properties":{{"textDescription":"{}","timestamp":"2026-12-20T15:51:00+00:00","temperature":{{"unitCode":"wmoUnit:degC","value":1{}}}}}}}"#,
        "x".repeat(100_000),
        "0".repeat(5000)
    );
    let o = nws::parse_obs(long.as_bytes()).unwrap();
    assert_eq!(o.text.as_bytes().len(), 32);
    assert_eq!(o.temp_c10, None);
    // Nesting deeper than the reader allows.
    let deep = format!("{}{}", "[".repeat(10_000), "]".repeat(10_000));
    all_readers(deep.as_bytes());
    let deep = format!(
        r#"{{"properties":{}{}}}"#,
        "{\"a\":".repeat(5000),
        "}".repeat(5000)
    );
    all_readers(deep.as_bytes());
    all_readers(&vec![b'{'; 100_000]);
    all_readers(&vec![0xffu8; 10_000]);
}

fn full_weather() -> Weather {
    let mut w = W::new();
    w.pos = Some(Pos {
        lat_e6: 40_500_000,
        lon_e6: -75_500_000,
        src: PosSrc::Gps,
    });
    w.point = Some(nws::parse_point(&data("points.json")).unwrap());
    w.point_at = 1_766_246_000;
    w.forecast.parse_into(&data("forecast.json")).unwrap();
    w.forecast_at = 1_766_246_100;
    w.station = nws::parse_stations(&data("stations.json")).unwrap();
    w.obs = Some(nws::parse_obs(&data("obs.json")).unwrap());
    w.obs_at = 1_766_246_200;
    w.alerts.parse_into(&data("alerts.json")).unwrap();
    w.alerts_at = 1_766_246_300;
    for (k, f) in [
        (File::KpJson, "kp.json"),
        (File::F107Json, "f107.json"),
        (File::GeomagTxt, "geomag.txt"),
        (File::ScalesJson, "noaa-scales.json"),
    ] {
        assert!(w.space.take(k, &data(f)));
    }
    w.space.solar.xray = Some(weather::swpc::At {
        v: weather::swpc::Xray {
            letter: b'M',
            tenths: 12,
        },
        t: 1_766_246_400,
    });
    w.space_at = 1_766_246_400;
    w
}

#[test]
fn cache_round_trip() {
    let w = full_weather();
    let mut buf = vec![0u8; cache::SIZE + 10];
    assert_eq!(cache::save(&w, &mut buf), Some(cache::SIZE));
    assert_eq!(cache::load(&buf), Some(w));
    // An empty one too.
    assert_eq!(cache::save(&W::new(), &mut buf), Some(cache::SIZE));
    assert_eq!(cache::load(&buf), Some(W::new()));
    // Too small a buffer writes nothing usable.
    let mut small = vec![0u8; cache::SIZE - 1];
    assert_eq!(cache::save(&w, &mut small), None);
    assert_eq!(cache::crc32(b"123456789"), 0xcbf4_3926);
}

#[test]
fn cache_refuses_any_damage() {
    let w = full_weather();
    let mut good = vec![0u8; cache::SIZE];
    cache::save(&w, &mut good).unwrap();
    for i in 0..good.len() {
        let mut b = good.clone();
        b[i] ^= 0x01;
        assert_eq!(cache::load(&b), None, "flip at {i}");
    }
    for n in 0..good.len() {
        assert_eq!(cache::load(&good[..n]), None);
    }
    // A sound CRC over a bad field (a text with a control character, a
    // count past the slots, another version) is still refused.
    let refix = |b: &mut Vec<u8>| {
        let c = cache::crc32(&b[..cache::SIZE - 4]).to_le_bytes();
        b[cache::SIZE - 4..].copy_from_slice(&c);
    };
    let mut b = good.clone();
    b[4] = 2;
    refix(&mut b);
    assert_eq!(cache::load(&b), None, "version");
    let mut b = good.clone();
    b[8] = 7;
    refix(&mut b);
    assert_eq!(cache::load(&b), None, "position source");
    // Random damage under a good CRC: refused or sound, never a panic.
    let mut x: u32 = 99;
    for _ in 0..3000 {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        let mut b = good.clone();
        let i = 8 + x as usize % (cache::SIZE - 12);
        b[i] = (x >> 8) as u8;
        refix(&mut b);
        if let Some(back) = cache::load(&b) {
            for p in back.forecast.periods() {
                assert!(p.short.as_bytes().iter().all(|c| (0x20..0x7f).contains(c)));
            }
            assert!(back.alerts.as_slice().len() <= 8);
        }
    }
}
