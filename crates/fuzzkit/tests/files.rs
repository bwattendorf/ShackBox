//! Files from the SD card or the network: presets, the repeater CSV,
//! weather answers and the weather cache, ADIF logs, satellite elements,
//! the baked street map (and the OpenStreetMap reader that makes it), the
//! time-zone table and the update manifest.
#![allow(clippy::unwrap_used, dead_code)]

use std::hint::black_box;

#[path = "../../update/tests/common/mod.rs"]
mod update_common;

fn lines(b: &[u8]) -> impl Iterator<Item = &[u8]> {
    b.split(|&c| c == b'\n')
        .map(|l| l.strip_suffix(b"\r").unwrap_or(l))
}

// ---- presets ----

#[test]
fn presets_file() {
    let mut seed = String::from("# presets\n");
    for d in presets::DEFAULTS {
        seed.push_str(d);
        seed.push('\n');
    }
    let extra = "Rpt;146940000;FM;1;MAIN;duplex=-;offset=600000;tone=1000\nX;7074000;USB;9;FT8;ft8off=99999;wpm=99;path=A,B,C,D,E,F,G,H,I,J";
    fuzzkit::bytes(
        "presets_file",
        100_000,
        &[seed.as_bytes(), extra.as_bytes()],
        4000,
        |b| {
            let mut list = Box::new(presets::List::<16>::new());
            for l in lines(b) {
                if let Ok(Some(p)) = presets::Preset::parse(l) {
                    // what we write back must read back as the same preset
                    let mut out = [0u8; 400];
                    let n = p.write(&mut out).expect("a parsed preset writes");
                    let again = presets::Preset::parse(&out[..n]);
                    assert_eq!(
                        again,
                        Ok(Some(p)),
                        "write: {:?}",
                        String::from_utf8_lossy(&out[..n])
                    );
                    let _ = black_box(p.check(&[]));
                }
                let _ = list.load_line(l);
            }
            assert!(list.iter().count() <= 16);
            let _ = black_box(list.reports().count());
        },
    );
}

// ---- repeater directory ----

#[test]
fn repeater_csv() {
    let seed: &[u8] = b"Frequency,Offset,Tone,Mode,Call,Name,Lat,Lon\n\
146.940,-0.600,100.0,FM,TEST1,Hilltop,42.3601,-71.0589\n\
145.670,,,DSTAR,TEST2,\"Town, Main St\",42.0,-71.5\n\
442.100,+5.000,88.5,DMR,W1BAW,\"Quoted \"\"name\"\"\",41.5,-70.9\n";
    let seed2: &[u8] =
        b"Name,Lon,Lat,Call,Mode,Frequency,Input,DCS\nX,-71,42,K1ABC,FM,147.000,147.600,023\n";
    fuzzkit::bytes("repeaters_csv", 100_000, &[seed, seed2], 4000, |b| {
        let filter = repeaters::Filter {
            lat_e7: 420_000_000,
            lon_e7: -710_000_000,
            max_km: 0,
            bands: 0,
            modes: 0,
            ahead: Some((90, 45)),
        };
        let mut near = repeaters::Nearest::<8>::new(filter);
        for l in lines(b) {
            near.line(l);
            let _ = black_box(repeaters::fixed(l, 7));
        }
        assert!(near.count() <= 8);
        let mut list = Box::new(presets::List::<16>::new());
        let n = presets::rpt::add_nearest(&near, &mut list, 8);
        assert!(n <= 8);
    });
}

// ---- weather ----

fn wx_data(name: &str) -> Vec<u8> {
    std::fs::read(format!(
        "{}/../weather/tests/data/{name}",
        env!("CARGO_MANIFEST_DIR")
    ))
    .unwrap()
}

const WX_FILES: [&str; 12] = [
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

fn wx_readers(b: &[u8]) {
    use weather::swpc::{File, SpaceWx};
    let _ = black_box(weather::nws::parse_point(b));
    let mut f = Box::new(weather::nws::Forecast::<14>::new());
    if f.parse_into(b).is_ok() {
        let _ = black_box(f.periods().len());
    }
    let _ = black_box(weather::nws::parse_stations(b));
    let _ = black_box(weather::nws::parse_obs(b));
    let _ = black_box(weather::nws::problem(b));
    let mut a = Box::new(weather::alerts::Alerts::<8>::new());
    let _ = a.parse_into(b);
    let _ = black_box(a.active_count(1_766_246_000));
    let mut sw = Box::new(SpaceWx::new());
    for k in [
        File::KpJson,
        File::F107Json,
        File::GeomagTxt,
        File::ScalesJson,
    ] {
        let _ = sw.take(k, b);
    }
    let _ = black_box(weather::swpc::scales_json(b));
    let _ = black_box(weather::time::parse_iso(b));
}

#[test]
fn weather_answers() {
    let d: Vec<Vec<u8>> = WX_FILES.iter().map(|f| wx_data(f)).collect();
    let r: Vec<&[u8]> = d.iter().map(|v| v.as_slice()).collect();
    fuzzkit::bytes("weather_answers", 20_000, &r, 64 * 1024, wx_readers);
}

fn full_weather() -> Box<weather::Weather> {
    use weather::swpc::File;
    let mut w = Box::new(weather::Weather::new());
    w.pos = Some(weather::store::Pos {
        lat_e6: 40_500_000,
        lon_e6: -75_500_000,
        src: weather::store::PosSrc::Gps,
    });
    w.point = weather::nws::parse_point(&wx_data("points.json")).ok();
    w.forecast.parse_into(&wx_data("forecast.json")).unwrap();
    w.station = weather::nws::parse_stations(&wx_data("stations.json")).unwrap();
    w.obs = weather::nws::parse_obs(&wx_data("obs.json")).ok();
    w.alerts.parse_into(&wx_data("alerts.json")).unwrap();
    for (k, f) in [
        (File::KpJson, "kp.json"),
        (File::F107Json, "f107.json"),
        (File::GeomagTxt, "geomag.txt"),
        (File::ScalesJson, "noaa-scales.json"),
    ] {
        w.space.take(k, &wx_data(f));
    }
    w
}

fn fix_wx_crc(v: &mut [u8]) {
    if v.len() >= weather::cache::SIZE {
        let body = weather::cache::SIZE - 4;
        let c = weather::cache::crc32(&v[..body]).to_le_bytes();
        v[body..body + 4].copy_from_slice(&c);
    }
}

#[test]
fn weather_cache_record() {
    let w = full_weather();
    let mut full = vec![0u8; weather::cache::SIZE];
    assert_eq!(
        weather::cache::save(&w, &mut full),
        Some(weather::cache::SIZE)
    );
    let mut empty = vec![0u8; weather::cache::SIZE];
    weather::cache::save(&weather::Weather::new(), &mut empty).unwrap();
    fuzzkit::bytes_fixed(
        "weather_cache",
        100_000,
        &[&full, &empty],
        weather::cache::SIZE + 8,
        |v: &mut Vec<u8>| fix_wx_crc(v),
        |b| {
            if let Some(w) = weather::cache::load(b) {
                // a record that loads saves again to a record that loads
                let mut again = vec![0u8; weather::cache::SIZE];
                assert_eq!(
                    weather::cache::save(&w, &mut again),
                    Some(weather::cache::SIZE)
                );
                assert!(weather::cache::load(&again).is_some());
            }
        },
    );
}

// ---- ADIF ----

#[test]
fn adif_reader() {
    let a: &[u8] = b"header text <adif_ver:5>3.1.0 <programid:3>abc <eoh>\r\n\
<call:5>w1baw <qso_date:8:d>20261215 <time_on:4>1345 <band:3>20m \
<mode:3>ssb <name:5>a<b>c <eor>\r\n\
<CALL:6>N0CALL <QSO_DATE:8>20261215 <TIME_ON:6>134500 <FREQ:8>7.030000 <MODE:2>CW <EOR>\n\
<CALL:5>K1ABC <QSO_DATE:8>20261216 <TIME_ON:6>010203 <FREQ:9>14.074000 <MODE:3>FT8 <RST_SENT:3>-10 \
<SIG:4>POTA <SIG_INFO:7>US-0001 <MY_SIG:4>POTA <MY_SIG_INFO:7>US-1234 <EOR>";
    fuzzkit::bytes("adif_read", 100_000, &[a], 8000, |b| {
        let mut r = logbook::adif::Reader::new(b);
        let mut n = 0;
        while let Some(q) = r.next_record() {
            let _ = black_box(q.validate());
            let mut out = [0u8; 1024];
            let _ = black_box(logbook::adif::write_record(&q, b"W1BAW", &mut out));
            n += 1;
            assert!(n <= b.len(), "more records than bytes");
        }
        let _ = black_box(logbook::adif::parse_mhz(b));
    });
}

// ---- satellite elements ----

const TLE: &str = "ISS (ZARYA)\n\
1 25544U 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  2927\n\
2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.72125391563537\n\
TEST DEEP\n\
1 26900U 01039A   06106.74503247  .00000045  00000-0  10000-3 0  8290\n\
2 26900   0.0164 266.5378 0003319  86.1794 182.2590  1.00273847 16981\n";

fn fix_tle(v: &mut Vec<u8>) {
    let mut out = Vec::with_capacity(v.len());
    for (i, l) in v.split(|&c| c == b'\n').enumerate() {
        if i > 0 {
            out.push(b'\n');
        }
        let mut l = l.to_vec();
        if l.len() >= 69 && (l.starts_with(b"1 ") || l.starts_with(b"2 ")) {
            l[68] = b'0' + sat::tle::checksum(&l[..68]);
        }
        out.extend(l);
    }
    *v = out;
}

#[test]
fn tle_file_and_propagation() {
    fuzzkit::bytes_fixed("sat_tle", 20_000, &[TLE.as_bytes()], 4000, fix_tle, |b| {
        let text = String::from_utf8_lossy(b);
        let obs = sat::look::Observer::new(42.0, -71.0, 30.0).unwrap();
        for e in sat::tle::CardFile::new(&text).take(50) {
            if let sat::tle::Entry::Ok(t) = e {
                let _ = black_box(t.name_str());
                if let Ok(s) = sat::sgp4::Sgp4::new(&t) {
                    for m in [0.0, 1.0, 90.0, 1440.0, -1440.0, 1e6] {
                        let _ = black_box(s.propagate(m));
                    }
                    let _ = black_box(obs.look(&s, t.epoch_unix_days + 0.3));
                    let mut passes = [sat::pass::Pass::default(); 4];
                    let _ = black_box(sat::pass::find_passes(
                        &s,
                        &obs,
                        t.epoch_unix_days,
                        t.epoch_unix_days + 0.25,
                        10.0,
                        &mut passes,
                    ));
                }
            }
        }
    });
}

// ---- baked street map ----

const OSM: &str = include_str!("../../../tools/mapbake/tests/fixture.osm");

fn map_file() -> Vec<u8> {
    let area = mapbake::Area {
        min_lat_e6: 41_999_000,
        min_lon_e6: -71_001_000,
        max_lat_e6: 42_011_000,
        max_lon_e6: -70_986_000,
    };
    mapbake::bake(&mapbake::Osm::parse(OSM), area, Some(10)).unwrap()
}

fn fix_map(v: &mut [u8]) {
    let h = mapfile::HEADER_LEN;
    let t = mapfile::TRAILER_LEN;
    if v.len() < h + t {
        return;
    }
    // payload length and CRC as the file now is
    let payload = (v.len() - h - t) as u32;
    v[32..36].copy_from_slice(&payload.to_le_bytes());
    let body = v.len() - t;
    let c = mapfile::crc32(0, &v[..body]);
    v[body..].copy_from_slice(&c.to_le_bytes());
}

struct FlakySrc<'a>(fuzzkit::Flaky<'a>);
impl mapfile::Source for FlakySrc<'_> {
    fn len(&self) -> u32 {
        self.0.data.len() as u32
    }
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> usize {
        self.0.read(offset, buf)
    }
}

#[test]
fn map_file_reader() {
    let f = map_file();
    fuzzkit::bytes_fixed(
        "mapfile",
        50_000,
        &[&f],
        64 * 1024,
        |v: &mut Vec<u8>| fix_map(v),
        |b| {
            let mut src = mapfile::SliceSource(b);
            let Ok(info) = mapfile::open(&mut src) else {
                return;
            };
            let _ = black_box(mapfile::pick(&[Some(info), None], 42_005_000, -70_990_000));
            let views = [
                aprs::map::View::new(
                    (info.min_lat_e6 / 2).saturating_add(info.max_lat_e6 / 2),
                    (info.min_lon_e6 / 2).saturating_add(info.max_lon_e6 / 2),
                    2,
                    480,
                    272,
                ),
                aprs::map::View::new(42_005_000, -70_990_000, 1_000_000, 1, 1),
                aprs::map::View::new(-89_000_000, 179_000_000, 50, 480, 272),
            ];
            let mut d = Box::new(mapfile::Drawer::new());
            for v in views.into_iter().flatten() {
                let mut items = 0usize;
                let r = d.draw(&mut src, &info, &v, |it| {
                    items += 1;
                    if let mapfile::Item::Label { text, .. } = it {
                        let _ = black_box(text.len());
                    }
                });
                let _ = black_box(r);
                // the same file through a card that stops answering half way
                let mut flaky = FlakySrc(fuzzkit::Flaky {
                    data: b,
                    cut: b.len() / 2,
                });
                let _ = black_box(d.draw(&mut flaky, &info, &v, |_| {}));
                assert!(items <= 10 * b.len() + 10);
            }
        },
    );
}

#[test]
fn osm_xml_reader() {
    fuzzkit::text("mapbake_osm", 5_000, &[OSM], 20_000, |s| {
        let o = mapbake::Osm::parse(s);
        let area = mapbake::Area {
            min_lat_e6: 41_999_000,
            min_lon_e6: -71_001_000,
            max_lat_e6: 42_011_000,
            max_lon_e6: -70_986_000,
        };
        let _ = black_box(mapbake::bake(&o, area, Some(10)));
    });
}

// ---- time-zone table ----

const TZ: &[u8] = include_bytes!("../../tz/data/TZ.BIN");

fn fix_tz(v: &mut [u8]) {
    if v.len() >= 8 {
        let body = v.len() - 4;
        let c = fuzzkit::crc32(&v[..body]).to_le_bytes();
        v[body..].copy_from_slice(&c);
    }
}

#[test]
fn tz_table() {
    // the whole table is large: mutate it in place rather than splice
    fuzzkit::bytes_fixed(
        "tz_table",
        3_000,
        &[TZ],
        TZ.len() + 64,
        |v: &mut Vec<u8>| fix_tz(v),
        |b| {
            let mut src: &[u8] = b;
            let Ok(t) = tz::file::Table::open(&mut src) else {
                return;
            };
            for (lat, lon) in [
                (0, 0),
                (42_000_000, -71_000_000),
                (90_000_000, 180_000_000),
                (-90_000_000, -180_000_000),
                (i32::MAX, i32::MIN),
                (35_000_000, 139_000_000),
            ] {
                let mut src: &[u8] = b;
                let _ = black_box(t.lookup(&mut src, lat, lon));
            }
        },
    );
}

// ---- update manifest (signed with the test key, as the update tests do) ----

#[test]
fn update_manifest() {
    let rel = update_common::release(7, &["APP.BIN", "BOOT.BIN", "DSPPROG.BIN"]);
    let body = update_common::body(7, "beta", 3, &rel);
    let good = update_common::signed(&body, &update_common::test_secret());
    let pk = update_common::test_pk();
    // half the cases: the body mutated and signed again, so the parser
    // behind the signature sees it
    fuzzkit::run(
        fuzzkit::Config::new("update_manifest", 3_000),
        {
            let body = body.clone().into_bytes();
            let good = good.clone();
            move |rng: &mut fuzzkit::Rng| {
                if rng.one_in(2) {
                    fuzzkit::gen_bytes(rng, std::slice::from_ref(&good), 16 * 1024)
                } else {
                    let b = fuzzkit::gen_bytes(rng, std::slice::from_ref(&body), 16 * 1024);
                    let mut s = String::from_utf8_lossy(&b).into_owned();
                    if !s.ends_with("\nend\n") && rng.one_in(2) {
                        s.push_str("\nend\n");
                    }
                    update_common::signed(&s, &update_common::test_secret())
                }
            }
        },
        move |b: &Vec<u8>, _| {
            if let Ok(m) = update::manifest::read(b, &[pk]) {
                for e in m.files() {
                    assert!(
                        update::manifest::allowed(e.path()),
                        "a manifest path that is not allowed was accepted"
                    );
                    let _ = black_box((e.temp_path(), e.prev_path()));
                }
                let _ = black_box((m.total(), m.label()));
            }
        },
        |b: &Vec<u8>| fuzzkit::show_bytes(b),
    );
}
