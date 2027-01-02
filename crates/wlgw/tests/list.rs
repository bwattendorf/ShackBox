//! The gateway list end to end: a made-up web-API answer (shaped like the
//! documented GatewayStatus answer; every call, place and frequency is
//! invented) read in pieces, written to the card format, read back, and
//! searched nearest-first. Distances are checked against a separate
//! great-circle formula written here.

use wlgw::file::{self, Reader, Writer, SOURCE_API};
use wlgw::query::{Filter, Nearest};
use wlgw::status::{StatusError, StatusReader};
use wlgw::{Channel, Family, FLAG_FM, FLAG_NO_POS, FLAG_POS_FROM_GRID, FLAG_PUBLIC};

/// Invented gateways around an invented radio at 41.5 N 71.5 W.
const ANSWER: &str = r#"{"Gateways":[
 {"Timestamp":"\/Date(1797000000000)\/","Callsign":"N0GATE-10","BaseCallsign":"N0GATE",
  "Latitude":41.6,"Longitude":-71.4,"HoursSinceStatus":1,"LastStatus":"Fri, 18 Dec 2026 12:00:00 UTC",
  "Comments":"made up","RequestedMode":"AnyAll","GatewayChannels":[
  {"Timestamp":"\/Date(1797000000000)\/","SupportedModes":"Packet 1200","Mode":0,"Gridsquare":"FN41ho",
   "Frequency":145050000,"OperatingHours":"00-23","Baud":"1200","RadioRange":"8","Antenna":"Omni","ServiceCode":"PUBLIC"},
  {"Timestamp":"\/Date(1797000000000)\/","SupportedModes":"ARDOP 2000","Mode":43,"Gridsquare":"FN41ho",
   "Frequency":7101500,"OperatingHours":"06-22","Baud":"0","RadioRange":"","Antenna":"Dipole","ServiceCode":"PUBLIC"}]},
 {"GatewayChannels":[
  {"SupportedModes":"VARA 2750","Mode":54,"Gridsquare":"FN42","Frequency":14108500.0,"ServiceCode":"PUBLIC",
   "Extra":{"nested":[1,2,{"x":"y"}]},"Timestamp":"\/Date(1796990000000)\/"}],
  "Callsign":"k1abc","Latitude":0,"Longitude":0,"Timestamp":"\/Date(1796990000000)\/"},
 {"Callsign":"N0FAR-5","Latitude":-33.9,"Longitude":151.2,"Timestamp":"\/Date(1797000000000)\/","GatewayChannels":[
  {"SupportedModes":"VARA FM WIDE","Mode":52,"Gridsquare":"QF56","Frequency":145220000,"ServiceCode":"PUBLIC"},
  {"SupportedModes":"Pactor 2,3,4","Mode":18,"Gridsquare":"QF56","Frequency":10145000,"ServiceCode":"EMCOMM"}]},
 {"Callsign":"N0OLD","Latitude":42.0,"Longitude":-72.0,"Timestamp":"\/Date(1796000000000)\/","GatewayChannels":[
  {"SupportedModes":"ARDOP 2000 FM","Mode":44,"Gridsquare":"FN42","Frequency":145510000,"ServiceCode":"PUBLIC"}]},
 {"Callsign":"N0NOPOS","GatewayChannels":[
  {"SupportedModes":"Packet 9600","Mode":3,"Gridsquare":"","Frequency":440950000,"ServiceCode":"PUBLIC"},
  {"SupportedModes":"Packet 1200","Mode":0,"Gridsquare":"FN41"}]},
 {"Callsign":"BAD CALL!","Latitude":41.0,"Longitude":-71.0,"GatewayChannels":[
  {"SupportedModes":"Packet 1200","Frequency":144990000}]}
],"ResponseStatus":{}}"#;

const RADIO: (i32, i32) = (415_000_000, -715_000_000);
const NOW: u32 = 1_797_003_600; // an hour after the newest report

fn read_answer(text: &[u8], piece: usize) -> (Vec<Channel>, StatusReader) {
    let mut r = StatusReader::new();
    let mut v = vec![];
    for p in text.chunks(piece.max(1)) {
        r.feed(p, &mut |c: &Channel| v.push(*c)).unwrap();
    }
    (v, r)
}

fn call(c: &Channel) -> String {
    String::from_utf8_lossy(c.call()).into_owned()
}

/// Great circle by the spherical law of cosines (a different formula
/// from the crate's haversine), km and initial bearing.
fn reference(lat1: f64, lon1: f64, lat2: f64, lon2: f64) -> (f64, f64) {
    let (p1, p2) = (lat1.to_radians(), lat2.to_radians());
    let dl = (lon2 - lon1).to_radians();
    let c = (p1.sin() * p2.sin() + p1.cos() * p2.cos() * dl.cos()).clamp(-1.0, 1.0);
    let d = 6371.0088 * c.acos();
    let y = dl.sin() * p2.cos();
    let x = p1.cos() * p2.sin() - p1.sin() * p2.cos() * dl.cos();
    (d, (y.atan2(x).to_degrees() + 360.0) % 360.0)
}

#[test]
fn reads_every_field_of_the_answer() {
    let (v, r) = read_answer(ANSWER.as_bytes(), 4096);
    let st = r.finish().unwrap();
    assert_eq!(st.gateways, 6);
    assert_eq!(st.channels, 7);
    // the channel with no frequency, and the one under a bad call
    assert_eq!(st.dropped, 2);
    let names: Vec<String> = v.iter().map(call).collect();
    assert_eq!(
        names,
        [
            "N0GATE-10",
            "N0GATE-10",
            "K1ABC",
            "N0FAR-5",
            "N0FAR-5",
            "N0OLD",
            "N0NOPOS"
        ]
    );

    let a = v[0];
    assert_eq!((a.lat_e7, a.lon_e7), (416_000_000, -714_000_000));
    assert_eq!((a.freq_hz, a.dial_hz()), (145_050_000, 145_050_000));
    assert_eq!((a.family, a.param, a.mode_code), (Family::Packet, 1200, 0));
    assert_eq!(a.flags, FLAG_PUBLIC);
    assert_eq!(a.hours, [0, 23]);
    assert_eq!(a.grid(), b"FN41ho");
    assert_eq!(a.last_seen, 1_797_000_000);

    let b = v[1];
    assert_eq!((b.family, b.param), (Family::Ardop, 2000));
    assert_eq!((b.freq_hz, b.dial_hz()), (7_101_500, 7_100_000));
    assert_eq!(b.hours, [6, 22]);

    // keys in another order, a zero position: placed by its grid
    let c = v[2];
    assert_eq!(c.family, Family::VaraHf);
    assert_eq!(c.freq_hz, 14_108_500);
    assert_eq!(c.flags, FLAG_PUBLIC | FLAG_POS_FROM_GRID);
    assert_eq!((c.lat_e7, c.lon_e7), (425_000_000, -710_000_000));
    assert_eq!(c.last_seen, 1_796_990_000);
    assert_eq!(c.hours, [0xFF, 0xFF]);
    assert_eq!(c.mode_code, 54);

    assert_eq!((v[3].family, v[3].param), (Family::VaraFm, 1));
    assert_eq!(
        (v[4].family, v[4].param, v[4].flags),
        (Family::Pactor, 4, 0)
    );
    assert_eq!(v[4].dial_hz(), 10_143_500);
    assert_eq!(v[5].flags, FLAG_PUBLIC | FLAG_FM);
    assert_eq!(v[5].dial_hz(), 145_510_000);
    // no position and no grid
    assert_eq!(v[6].flags, FLAG_PUBLIC | FLAG_NO_POS);
    assert_eq!(v[6].grid(), b"");
}

#[test]
fn every_split_of_the_answer_reads_the_same() {
    let text = ANSWER.as_bytes();
    let (whole, _) = read_answer(text, text.len());
    for cut in (0..=text.len()).step_by(7) {
        let mut r = StatusReader::new();
        let mut v = vec![];
        r.feed(&text[..cut], &mut |c: &Channel| v.push(*c)).unwrap();
        r.feed(&text[cut..], &mut |c: &Channel| v.push(*c)).unwrap();
        r.finish().unwrap();
        assert_eq!(v, whole, "cut {cut}");
    }
    let (one, r) = read_answer(text, 1);
    r.finish().unwrap();
    assert_eq!(one, whole);
}

#[test]
fn api_errors_and_wrong_answers() {
    let mut r = StatusReader::new();
    r.feed(
        br#"{"ResponseStatus":{"ErrorCode":"Unauthorized","Message":"Invalid access key"}}"#,
        &mut |_: &Channel| {},
    )
    .unwrap();
    assert_eq!(r.finish(), Err(StatusError::Api));
    assert_eq!(
        r.api_error(),
        (&b"Unauthorized"[..], &b"Invalid access key"[..])
    );

    let mut r = StatusReader::new();
    r.feed(br#"{"Something":[]}"#, &mut |_: &Channel| {})
        .unwrap();
    assert_eq!(r.finish(), Err(StatusError::NoList));

    // cut short: the channels of complete gateways were handed out, but
    // the answer does not finish
    let text = ANSWER.as_bytes();
    let mut r = StatusReader::new();
    let mut n = 0;
    r.feed(&text[..text.len() / 2], &mut |_: &Channel| n += 1)
        .unwrap();
    assert!(r.finish().is_err());

    let mut r = StatusReader::new();
    assert!(r.feed(b"<html>", &mut |_: &Channel| {}).is_err());
}

#[test]
fn too_many_channels_on_one_gateway_are_counted() {
    let mut t = String::from(
        r#"{"Gateways":[{"Callsign":"N0BIG","Latitude":40,"Longitude":-70,"GatewayChannels":["#,
    );
    for i in 0..60 {
        if i > 0 {
            t.push(',');
        }
        t.push_str(&format!(
            r#"{{"SupportedModes":"Packet 1200","Frequency":{}}}"#,
            144_900_000 + i * 10_000
        ));
    }
    t.push_str("]}]}");
    let (v, r) = read_answer(t.as_bytes(), 100);
    let st = r.finish().unwrap();
    assert_eq!(v.len(), wlgw::status::CHANNELS_MAX);
    assert_eq!(st.dropped as usize, 60 - wlgw::status::CHANNELS_MAX);
}

/// Modems the list gives by a name of their own, as the mode or as the
/// service code (where the mode may say VARA, whose place they take).
const NAMED: &str = r#"{"Gateways":[
 {"Callsign":"N0MERC","Latitude":41.6,"Longitude":-71.4,"GatewayChannels":[
  {"SupportedModes":"VARA 2300","Frequency":7103500,"ServiceCode":"MERCURY"},
  {"ServiceCode":"PUBLIC Data2G","SupportedModes":"VARA 500","Frequency":14108500},
  {"SupportedModes":"ARDOP 500","Frequency":3591500,"ServiceCode":"PUBLIC"}]},
 {"Callsign":"N0OTHER","Latitude":42,"Longitude":-72,"GatewayChannels":[
  {"SupportedModes":"Newmode 1000","Frequency":10145000,"ServiceCode":"PUBLIC"},
  {"SupportedModes":"Mercury 2300","Frequency":10146500,"ServiceCode":"PUBLIC"},
  {"SupportedModes":"VARA FM","Frequency":145510000,"ServiceCode":"MERCURY"},
  {"SupportedModes":"Secret 1","Frequency":10147000,"ServiceCode":"EMCOMM"},
  {"SupportedModes":"VARA 2300","Frequency":7105500,"ServiceCode":"EMCOMM MERCURY"},
  {"SupportedModes":"VARA 2300","Frequency":7106500,"ServiceCode":"EMCOMM"}]}
]}"#;

#[test]
fn modems_go_by_the_name_the_list_gives() {
    let (v, r) = read_answer(NAMED.as_bytes(), 11);
    assert_eq!(r.finish().unwrap().channels, 9);
    let (v, f) = {
        let f = to_file(&v);
        let mut back = vec![];
        let mut rd = Reader::new();
        rd.feed(&f, &mut |c: &Channel| back.push(*c)).unwrap();
        rd.finish().unwrap();
        assert_eq!(back, v, "the card keeps the names");
        (back, f)
    };
    let got: Vec<(String, Family, u16, u32, bool)> = v
        .iter()
        .map(|c| {
            (
                String::from_utf8_lossy(c.modem()).into_owned(),
                c.family,
                c.param,
                c.dial_hz(),
                c.flags & FLAG_PUBLIC != 0,
            )
        })
        .collect();
    let want = [
        ("MERCURY", Family::Other, 2300, 7_102_000, true),
        ("DATA2G", Family::Other, 500, 14_107_000, true),
        ("ARDOP", Family::Ardop, 500, 3_590_000, true),
        ("NEWMODE", Family::Other, 1000, 10_145_000, true),
        ("MERCURY", Family::Other, 2300, 10_145_000, true),
        ("MERCURY", Family::Other, 0, 145_510_000, true),
        ("SECRET", Family::Other, 1, 10_147_000, false),
        ("MERCURY", Family::Other, 2300, 7_104_000, false),
        ("VARA", Family::VaraHf, 2300, 7_105_000, false),
    ];
    for (g, w) in got.iter().zip(want) {
        assert_eq!((g.0.as_str(), g.1, g.2, g.3, g.4), w);
    }

    let at = Filter {
        public_only: true,
        ..Filter::at(RADIO.0, RADIO.1)
    };
    let q = search::<16>(&f, at);
    let names: Vec<&[u8]> = q.others().map(|m| &m[..7]).collect();
    // the group's own modem is not offered
    assert_eq!(names, [&b"MERCURY"[..], b"DATA2G\0", b"NEWMODE"]);
    assert_eq!(q.count(), 6);
    let q = search::<16>(
        &f,
        Filter {
            modem: wlgw::modem(b"Mercury"),
            ..at
        },
    );
    assert_eq!(q.count(), 3);
    assert!(q.found().all(|x| x.ch.modem() == b"MERCURY"));
    assert_eq!(q.others().count(), 3, "the other names stay on offer");
    // VARA is VARA, not what stands in for it
    let q = search::<16>(
        &f,
        Filter {
            families: Family::VaraHf.bit() | Family::VaraFm.bit(),
            ..at
        },
    );
    assert_eq!(q.count(), 0);
}

fn to_file(v: &[Channel]) -> Vec<u8> {
    let mut w = Writer::new();
    let mut body = vec![];
    for c in v {
        body.extend_from_slice(&w.record(c).unwrap());
    }
    let mut f = w.header(NOW, SOURCE_API).to_vec();
    f.extend(body);
    f
}

fn search<const N: usize>(f: &[u8], filter: Filter) -> Nearest<N> {
    let mut q = Nearest::<N>::new(filter);
    let mut r = Reader::new();
    for p in f.chunks(50) {
        r.feed(p, &mut |c: &Channel| q.offer(c)).unwrap();
    }
    r.finish().unwrap();
    q
}

#[test]
fn nearest_first_from_the_card_file() {
    let (v, _) = read_answer(ANSWER.as_bytes(), 300);
    let f = to_file(&v);
    let q = search::<16>(&f, Filter::at(RADIO.0, RADIO.1));
    let got: Vec<(String, u32)> = q.found().map(|x| (call(&x.ch), x.ch.freq_hz)).collect();
    // the no-position channel is left out; the rest by distance
    assert_eq!(got.len(), 6);
    assert_eq!(got[0].0, "N0GATE-10");
    assert_eq!(got[1].0, "N0GATE-10");
    assert_eq!(got[5].0, "N0FAR-5");
    let mut last = 0;
    for x in q.found() {
        let (d, b) = reference(
            f64::from(RADIO.0) / 1e7,
            f64::from(RADIO.1) / 1e7,
            f64::from(x.ch.lat_e7) / 1e7,
            f64::from(x.ch.lon_e7) / 1e7,
        );
        assert!(
            (f64::from(x.dist_m) - d * 1000.0).abs() < 2.0,
            "{} {} {}",
            call(&x.ch),
            x.dist_m,
            d
        );
        let db = (f64::from(x.bearing) - b).abs();
        assert!(
            db.min(360.0 - db) <= 0.51,
            "{} {} {}",
            call(&x.ch),
            x.bearing,
            b
        );
        assert!(x.dist_m >= last);
        last = x.dist_m;
    }
    // N0GATE-10 is about 14 km to the north-east
    let first = q.get(0).unwrap();
    assert!((13_000..15_000).contains(&first.dist_m) && (30..60).contains(&first.bearing));
}

#[test]
fn filters() {
    let (v, _) = read_answer(ANSWER.as_bytes(), 300);
    let f = to_file(&v);
    let at = Filter::at(RADIO.0, RADIO.1);
    let calls = |q: &Nearest<16>| {
        q.found()
            .map(|x| (call(&x.ch), x.ch.freq_hz))
            .collect::<Vec<_>>()
    };

    // 2 m only
    let q = search::<16>(
        &f,
        Filter {
            bands: 1 << 11,
            ..at
        },
    );
    assert_eq!(
        calls(&q),
        [
            ("N0GATE-10".into(), 145_050_000),
            ("N0OLD".into(), 145_510_000),
            ("N0FAR-5".into(), 145_220_000)
        ]
    );
    // HF ARDOP and VARA
    let q = search::<16>(
        &f,
        Filter {
            families: Family::Ardop.bit() | Family::VaraHf.bit(),
            ..at
        },
    );
    assert_eq!(
        calls(&q),
        [
            ("N0GATE-10".into(), 7_101_500),
            ("N0OLD".into(), 145_510_000),
            ("K1ABC".into(), 14_108_500)
        ]
    );
    // within 100 km
    let q = search::<16>(&f, Filter { max_km: 100, ..at });
    assert_eq!(q.count(), 3);
    assert!(q.found().all(|x| x.dist_m <= 100_000));
    // heard in the last day (N0OLD last reported 11 days earlier)
    let q = search::<16>(
        &f,
        Filter {
            now: NOW,
            max_age_s: 86_400,
            ..at
        },
    );
    assert!(q.found().all(|x| call(&x.ch) != "N0OLD"));
    assert_eq!(q.count(), 5);
    // public only drops the EMCOMM Pactor channel
    let q = search::<16>(
        &f,
        Filter {
            public_only: true,
            ..at
        },
    );
    assert!(q.found().all(|x| x.ch.family != Family::Pactor));
    assert_eq!(q.count(), 5);
    // only the two nearest kept
    let q = search::<2>(&f, at);
    assert_eq!(q.count(), 2);
    assert!(q.found().all(|x| call(&x.ch) == "N0GATE-10"));
}

#[test]
fn a_big_made_up_list_matches_a_full_sort() {
    let mut seed = 99u64;
    let mut rnd = |m: u64| {
        seed = seed
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        (seed >> 33) % m
    };
    let modes = [
        "Packet 1200",
        "ARDOP 2000",
        "VARA",
        "VARA FM",
        "Pactor 3",
        "Robust Packet",
    ];
    let mut t = String::from(r#"{"Gateways":["#);
    for g in 0..2000 {
        if g > 0 {
            t.push(',');
        }
        let lat = rnd(160_000) as f64 / 1000.0 - 80.0;
        let lon = rnd(360_000) as f64 / 1000.0 - 180.0;
        t.push_str(&format!(
            r#"{{"Callsign":"N{}X{}","Latitude":{lat},"Longitude":{lon},"GatewayChannels":["#,
            g % 10,
            g
        ));
        let n = 1 + rnd(3);
        for c in 0..n {
            if c > 0 {
                t.push(',');
            }
            let m = modes[rnd(modes.len() as u64) as usize];
            let fq = if m.starts_with("Packet") || m == "VARA FM" {
                144_000_000 + rnd(4000) * 1000
            } else {
                7_000_000 + rnd(300) * 1000
            };
            t.push_str(&format!(
                r#"{{"SupportedModes":"{m}","Frequency":{fq},"ServiceCode":"PUBLIC"}}"#
            ));
        }
        t.push_str("]}");
    }
    t.push_str("]}");
    let (v, r) = read_answer(t.as_bytes(), 1500);
    r.finish().unwrap();
    assert!(v.len() > 3000);
    let f = to_file(&v);
    assert_eq!(f.len(), file::HEADER_LEN + v.len() * file::RECORD_LEN);
    let filt = Filter {
        families: Family::Ardop.bit() | Family::VaraHf.bit(),
        ..Filter::at(RADIO.0, RADIO.1)
    };
    let q = search::<20>(&f, filt);
    // the same twenty by a full sort with the reference formula
    let mut all: Vec<(f64, &Channel)> = v
        .iter()
        .filter(|c| matches!(c.family, Family::Ardop | Family::VaraHf))
        .map(|c| {
            let (d, _) = reference(
                41.5,
                -71.5,
                f64::from(c.lat_e7) / 1e7,
                f64::from(c.lon_e7) / 1e7,
            );
            (d, c)
        })
        .collect();
    all.sort_by(|a, b| a.0.partial_cmp(&b.0).unwrap());
    let want: Vec<&Channel> = all.iter().take(20).map(|x| x.1).collect();
    let got: Vec<&Channel> = q.found().map(|x| &x.ch).collect();
    assert_eq!(got, want);
}

#[test]
fn catalog_request_is_a_valid_message() {
    use winlink::message::{parse, Date, Head, Writer as MsgWriter};
    let mut body = [0u8; 64];
    let n = wlgw::catalog::request_body(&[wlgw::catalog::PUB_PACTOR], &mut body).unwrap();
    let mut out = [0u8; 1024];
    let head = Head {
        mid: b"CATREQ000001",
        date: Date {
            year: 2026,
            month: 12,
            day: 18,
            hour: 12,
            minute: 0,
        },
        from: b"N0CALL",
        subject: wlgw::catalog::SUBJECT,
        mbo: b"N0CALL",
    };
    let mut w = MsgWriter::begin(&mut out, &head).unwrap();
    w.to(&mut out, wlgw::catalog::INQUIRY).unwrap();
    w.body(&mut out, &body[..n]).unwrap();
    let len = w.finish().unwrap();
    let m = parse(&out[..len]).unwrap();
    assert_eq!(m.subject(), b"REQUEST");
    assert_eq!(m.get(b"To"), Some(&b"INQUIRY"[..]));
    assert_eq!(m.body(), b"PUB_PACTOR\r\n");
}
