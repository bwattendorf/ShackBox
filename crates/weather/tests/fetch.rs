//! The fetch side on saved answers: real NWS and SWPC answers fetched
//! once on 2026-12-21 for a made-up position (40.5 N, 75.5 W) and
//! trimmed (tests/data/http, sources in docs/PROVENANCE.md), plus
//! hand-made heads for the cases the services did not show us (429, 500,
//! redirect chains). Every answer is fed in every piece size; the reduced
//! body must read exactly as the whole body does.

use weather::alerts::Alerts;
use weather::fetch::{self, End, Fetch, Progress, Reply, Unreadable};
use weather::http::{self, Response};
use weather::jsonr;
use weather::nws::{self, Forecast};
use weather::openmeteo;
use weather::plan::{Outcome, Res};
use weather::swpc::{File, SpaceWx};

const NOW: u32 = 1_797_820_000;

fn data(name: &str) -> Vec<u8> {
    std::fs::read(format!(
        "{}/tests/data/http/{name}",
        env!("CARGO_MANIFEST_DIR")
    ))
    .unwrap()
}

/// The whole body of an answer, framing undone (no reduction).
fn raw_body(a: &[u8]) -> Vec<u8> {
    let mut r = Response::new();
    let mut body = Vec::new();
    r.feed(a, &mut |b: &[u8]| {
        body.extend_from_slice(b);
        true
    })
    .unwrap();
    assert!(r.complete());
    body
}

/// What a reader makes of a body, as text to compare.
fn read(r: Res, body: &[u8]) -> String {
    match r {
        Res::Points => format!("{:?}", nws::parse_point(body)),
        Res::Forecast => {
            let mut f: Forecast<14> = Forecast::new();
            format!("{:?} {:?}", f.parse_into(body), f)
        }
        Res::Alerts => {
            let mut a: Alerts<8> = Alerts::new();
            format!("{:?} {:?}", a.parse_into(body), a)
        }
        Res::Stations => format!("{:?}", nws::parse_stations(body)),
        Res::Obs => format!("{:?}", nws::parse_obs(body)),
        Res::World => {
            let mut f: openmeteo::Forecast<4> = openmeteo::Forecast::new();
            let mut h: openmeteo::Hourly<12> = openmeteo::Hourly::new();
            let fr = f.parse_into(body);
            let hr = h.parse_into(body);
            format!("{fr:?} {f:?} {hr:?} {h:?}")
        }
        Res::Scales | Res::Kp | Res::F107 | Res::Geomag => {
            let f = match r {
                Res::Scales => File::ScalesJson,
                Res::Kp => File::KpJson,
                Res::F107 => File::F107Json,
                _ => File::GeomagTxt,
            };
            let mut s = SpaceWx::new();
            let ok = s.take(f, body);
            format!("{ok} {s:?}")
        }
    }
}

const URL: &[u8] = b"https://api.weather.gov/points/40.5,-75.5";

/// Feed `a` in pieces of `step` and finish with `how`.
fn run(r: Res, url: &[u8], a: &[u8], step: usize, how: End, work: &mut [u8]) -> (Reply, Fetch) {
    let mut f = Fetch::new();
    assert!(f.begin(r, url));
    for p in a.chunks(step.max(1)) {
        if f.feed(p, work) != Progress::More {
            break;
        }
    }
    let reply = f.finish(how, NOW, work);
    (reply, f)
}

fn url_of(r: Res) -> &'static [u8] {
    match r {
        Res::Points => URL,
        Res::Alerts => b"https://api.weather.gov/alerts/active?point=40.5,-75.5",
        Res::Forecast => b"https://api.weather.gov/gridpoints/PHI/35,102/forecast",
        Res::Stations => b"https://api.weather.gov/gridpoints/PHI/35,102/stations",
        Res::Obs => b"https://api.weather.gov/stations/KUKT/observations/latest",
        Res::World => b"https://api.open-meteo.com/v1/forecast?latitude=40.5&longitude=-75.5&current=temperature_2m&daily=weather_code&hourly=temperature_2m&forecast_hours=12&forecast_days=4&timeformat=unixtime&timezone=GMT",
        Res::Scales => weather::request::SWPC_SCALES.as_bytes(),
        Res::Kp => weather::request::SWPC_KP.as_bytes(),
        Res::F107 => weather::request::SWPC_F107.as_bytes(),
        Res::Geomag => weather::request::SWPC_GEOMAG.as_bytes(),
    }
}

const FILES: [(&str, Res); 13] = [
    ("points.http", Res::Points),
    ("forecast.http", Res::Forecast),
    // Open-Meteo (the world source outside NWS coverage): current, daily
    // and hourly in one answer, reduced with the Open-Meteo key set.
    ("world.http", Res::World),
    ("alerts.http", Res::Alerts),
    ("alerts_many.http", Res::Alerts),
    ("stations.http", Res::Stations),
    // The same answer framed as api.weather.gov frames it (seen on every
    // live station list 2026-12-23): chunk sizes as 8 zero-padded digits.
    ("stations_padded.http", Res::Stations),
    ("obs.http", Res::Obs),
    ("scales.http", Res::Scales),
    ("kp.http", Res::Kp),
    ("f107.http", Res::F107),
    ("geomag.http", Res::Geomag),
    ("outside.http", Res::Points),
];

fn steps(len: usize) -> Vec<usize> {
    if len <= 6000 {
        (1..=len).collect()
    } else {
        let mut v: Vec<usize> = (1..=300).collect();
        v.extend([307, 511, 700, 701, 1023, 1024, 4096, 9973, len - 1, len]);
        v
    }
}

#[test]
fn every_answer_in_every_piece_size_reads_as_the_whole_body() {
    let mut work = vec![0u8; fetch::WORK_SIZE];
    for (name, r) in FILES {
        let a = data(name);
        let body = raw_body(&a);
        let whole = read(r, &body);
        assert!(
            !whole.contains("Err") || name == "outside.http",
            "{name}: {whole}"
        );
        let mut first = None;
        for step in steps(a.len()) {
            let (reply, _) = run(r, url_of(r), &a, step, End::Closed, &mut work);
            match reply {
                Reply::Answer {
                    status: 200,
                    body: n,
                    ..
                } => {
                    assert_eq!(read(r, &work[..n]), whole, "{name} step {step}");
                    assert!(n <= body.len());
                    if first.is_none() {
                        first = Some(n);
                    }
                    assert_eq!(Some(n), first, "{name}: same result at every step");
                }
                Reply::Answer {
                    status: 404,
                    body: 0,
                    ..
                } if name == "outside.http" => {
                    assert_eq!(reply.outcome(r), Some(Outcome::Outside));
                }
                other => panic!("{name} step {step}: {other:?}"),
            }
        }
        if let Some(n) = first {
            println!(
                "{name}: {} bytes on the wire, body {} -> {n} reduced",
                a.len(),
                body.len()
            );
        }
    }
}

#[test]
fn headers_reach_the_planner() {
    let mut work = vec![0u8; fetch::WORK_SIZE];
    let (reply, _) = run(
        Res::Forecast,
        url_of(Res::Forecast),
        &data("forecast.http"),
        4096,
        End::Closed,
        &mut work,
    );
    let Reply::Answer {
        max_age,
        retry_after,
        ..
    } = reply
    else {
        panic!("{reply:?}")
    };
    assert_eq!((max_age, retry_after), (Some(3600), None));
    // points.http says max-age=62051, s-maxage=86400: max-age is ours.
    let (reply, _) = run(
        Res::Points,
        URL,
        &data("points.http"),
        4096,
        End::Closed,
        &mut work,
    );
    assert!(
        matches!(
            reply,
            Reply::Answer {
                max_age: Some(62051),
                ..
            }
        ),
        "{reply:?}"
    );
}

#[test]
fn the_request_carries_nothing_but_what_is_needed() {
    let mut f = Fetch::new();
    assert!(f.begin(Res::Alerts, url_of(Res::Alerts)));
    assert_eq!(f.host(), Some("api.weather.gov"));
    let mut b = [0u8; 400];
    let n = f.request(&mut b).unwrap();
    let req = std::str::from_utf8(&b[..n]).unwrap();
    assert_eq!(
        req,
        "GET /alerts/active?point=40.5,-75.5 HTTP/1.1\r\nHost: api.weather.gov\r\nUser-Agent: ShackBox\r\nAccept: application/geo+json\r\nConnection: close\r\n\r\n"
    );
    assert!(!req.contains("W1BAW") && !req.to_ascii_lowercase().contains("cookie"));
    let mut f = Fetch::new();
    for bad in [
        &b"http://api.weather.gov/points/1,2"[..],
        b"https://example.com/x",
        b"https://api.weather.gov/a b",
    ] {
        assert!(!f.begin(Res::Points, bad));
        assert_eq!(f.request(&mut b), None);
        assert_eq!(f.host(), None);
    }
}

/// A head-only answer.
fn head(status: &str, extra: &str) -> Vec<u8> {
    format!("HTTP/1.1 {status}\r\n{extra}Content-Length: 0\r\n\r\n").into_bytes()
}

#[test]
fn redirects_are_followed_on_the_same_host_only() {
    let mut work = vec![0u8; fetch::WORK_SIZE];
    // The NWS's own redirect for too many decimals (a real answer).
    let mut f = Fetch::new();
    assert!(f.begin(
        Res::Points,
        b"https://api.weather.gov/points/40.123456,-75.5"
    ));
    assert_eq!(
        f.feed(&data("redirect_precision.http"), &mut work),
        Progress::Complete
    );
    assert_eq!(f.finish(End::Closed, NOW, &mut work), Reply::Redirect);
    assert_eq!(f.path(), b"/points/40.1235,-75.5");
    let mut b = [0u8; 400];
    let n = f.request(&mut b).unwrap();
    assert!(b[..n].starts_with(b"GET /points/40.1235,-75.5 HTTP/1.1\r\nHost: api.weather.gov\r\n"));
    f.feed(&data("points.http"), &mut work);
    assert!(matches!(
        f.finish(End::Closed, NOW, &mut work),
        Reply::Answer { status: 200, .. }
    ));
    assert_eq!(f.res(), None);

    // The redirect's head is enough even if the server cuts the body.
    let mut f = Fetch::new();
    assert!(f.begin(Res::Points, URL));
    let r = data("redirect_precision.http");
    f.feed(&r[..r.len() - 100], &mut work);
    assert_eq!(f.finish(End::Reset, NOW, &mut work), Reply::Redirect);

    let follow = |locs: &[&str]| {
        let mut work = vec![0u8; 1024];
        let mut f = Fetch::new();
        assert!(f.begin(
            Res::Forecast,
            b"https://api.weather.gov/gridpoints/PHI/35,102/forecast"
        ));
        let mut last = Reply::Idle;
        for l in locs {
            f.feed(&head("302 Found", &format!("Location: {l}\r\n")), &mut work);
            last = f.finish(End::Closed, NOW, &mut work);
            if last != Reply::Redirect {
                break;
            }
        }
        (last, f.path().to_vec())
    };
    // Relative forms.
    assert_eq!(follow(&["/a/b"]), (Reply::Redirect, b"/a/b".to_vec()));
    assert_eq!(
        follow(&["c?x=1#frag"]),
        (Reply::Redirect, b"/gridpoints/PHI/35,102/c?x=1".to_vec())
    );
    assert_eq!(
        follow(&["//api.weather.gov/d"]),
        (Reply::Redirect, b"/d".to_vec())
    );
    assert_eq!(
        follow(&["https://API.weather.gov:443/e"]),
        (Reply::Redirect, b"/e".to_vec())
    );
    // Three redirects are followed, the fourth is not.
    assert_eq!(follow(&["/1", "/2", "/3"]).0, Reply::Redirect);
    assert_eq!(follow(&["/1", "/2", "/3", "/4"]).0, Reply::BadRedirect);
    // A loop, back to the start or between two.
    assert_eq!(
        follow(&["/gridpoints/PHI/35,102/forecast"]).0,
        Reply::BadRedirect
    );
    assert_eq!(follow(&["/1", "/2", "/1"]).0, Reply::BadRedirect);
    // Other hosts, schemes and ports, downgrades, tricks.
    for bad in [
        "http://api.weather.gov/x",
        "https://services.swpc.noaa.gov/x",
        "https://evil.example/x",
        "//evil.example/x",
        "https://api.weather.gov:80/x",
        "https://user@api.weather.gov/x",
        "javascript:alert(1)",
        "/a/../b",
        "/a b",
        "",
    ] {
        let (r, _) = follow(&[bad]);
        assert_eq!(r, Reply::BadRedirect, "{bad:?}");
        assert_eq!(r.outcome(Res::Forecast), Some(Outcome::Refused));
    }
    // A redirect with no Location, or two.
    let mut f = Fetch::new();
    f.begin(Res::Forecast, url_of(Res::Forecast));
    f.feed(&head("301 Moved", ""), &mut work);
    assert_eq!(f.finish(End::Closed, NOW, &mut work), Reply::BadRedirect);
    f.begin(Res::Forecast, url_of(Res::Forecast));
    f.feed(
        &head("301 Moved", "Location: /a\r\nLocation: /b\r\n"),
        &mut work,
    );
    assert_eq!(f.finish(End::Closed, NOW, &mut work), Reply::BadRedirect);
}

fn status_of(a: &[u8], r: Res) -> (Reply, Option<Outcome>) {
    let mut work = vec![0u8; 2048];
    let (reply, _) = run(r, url_of(r), a, 7, End::Closed, &mut work);
    (reply, reply.outcome(r))
}

#[test]
fn rate_limits_and_errors() {
    // 429 with seconds, with a date, without.
    let (_, o) = status_of(
        &head("429 Too Many Requests", "Retry-After: 30\r\n"),
        Res::Alerts,
    );
    assert_eq!(
        o,
        Some(Outcome::RateLimited {
            retry_after: Some(30)
        })
    );
    let (_, o) = status_of(
        &head(
            "429 Too Many Requests",
            "Retry-After: Tue, 22 Dec 2026 00:00:30 GMT\r\n",
        ),
        Res::Alerts,
    );
    let at = weather::request::http_date(b"Tue, 22 Dec 2026 00:00:30 GMT").unwrap();
    assert_eq!(
        o,
        Some(Outcome::RateLimited {
            retry_after: Some(at - NOW)
        })
    );
    let (_, o) = status_of(&head("429 Too Many Requests", ""), Res::Kp);
    assert_eq!(o, Some(Outcome::RateLimited { retry_after: None }));
    // 503: rate limited only with Retry-After.
    let (_, o) = status_of(
        &head("503 Service Unavailable", "Retry-After: 5\r\n"),
        Res::Forecast,
    );
    assert_eq!(
        o,
        Some(Outcome::RateLimited {
            retry_after: Some(5)
        })
    );
    let (_, o) = status_of(&head("503 Service Unavailable", ""), Res::Forecast);
    assert_eq!(o, Some(Outcome::Refused));
    // 404 is "outside" only for /points.
    let p404 = b"HTTP/1.1 404 Not Found\r\nContent-Type: application/problem+json\r\nContent-Length: 15\r\n\r\n{\"status\":404}";
    assert_eq!(status_of(p404, Res::Points).1, Some(Outcome::Outside));
    assert_eq!(status_of(p404, Res::Forecast).1, Some(Outcome::Refused));
    // An error answer cut in its body still counts by its status.
    assert_eq!(
        status_of(&p404[..p404.len() - 4], Res::Points).1,
        Some(Outcome::Outside)
    );
    // A 500 with a problem+json body (its body is never read).
    let p500 = b"HTTP/1.1 500 Internal Server Error\r\nContent-Type: application/problem+json\r\nTransfer-Encoding: chunked\r\n\r\n10\r\n{\"status\": 500}\n\r\n0\r\n\r\n";
    let (reply, o) = status_of(p500, Res::Obs);
    assert_eq!(o, Some(Outcome::Refused));
    assert!(matches!(
        reply,
        Reply::Answer {
            status: 500,
            body: 0,
            ..
        }
    ));
    // An HTML error page where JSON was expected.
    let html =
        b"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 15\r\n\r\n<html>oops</ht>";
    assert_eq!(
        status_of(html, Res::Kp).0,
        Reply::Unreadable(Unreadable::Json(jsonr::Error::Syntax))
    );
    assert_eq!(status_of(html, Res::Kp).1, Some(Outcome::Parse));
    // gzip is refused (we never ask for it).
    let gz = b"HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nContent-Length: 3\r\n\r\nabc";
    assert_eq!(
        status_of(gz, Res::Kp).0,
        Reply::Unreadable(Unreadable::Http(http::Error::Unsupported))
    );
}

#[test]
fn no_answer_timeouts_and_cuts() {
    let mut work = vec![0u8; fetch::WORK_SIZE];
    for how in [End::NoConnection, End::Timeout, End::Reset, End::Closed] {
        let (reply, _) = run(Res::Points, URL, b"", 1, how, &mut work);
        assert_eq!(reply, Reply::NoAnswer, "{how:?}");
        assert_eq!(reply.outcome(Res::Points), Some(Outcome::NoAnswer));
    }
    let a = data("forecast.http");
    for how in [End::Timeout, End::Reset, End::Closed] {
        let (reply, _) = run(
            Res::Forecast,
            url_of(Res::Forecast),
            &a[..a.len() / 2],
            512,
            how,
            &mut work,
        );
        assert!(matches!(reply, Reply::Unreadable(_)), "{how:?} {reply:?}");
        assert_eq!(reply.outcome(Res::Forecast), Some(Outcome::Parse));
    }
    // A whole answer and then a time-out is still a whole answer.
    let (reply, _) = run(
        Res::Forecast,
        url_of(Res::Forecast),
        &a,
        512,
        End::Timeout,
        &mut work,
    );
    assert!(
        matches!(reply, Reply::Answer { status: 200, .. }),
        "{reply:?}"
    );
    // finish twice, or without begin.
    let mut f = Fetch::new();
    assert_eq!(f.finish(End::Closed, NOW, &mut work), Reply::Idle);
    assert_eq!(f.feed(b"x", &mut work), Progress::Failed);
}

#[test]
fn every_truncation_is_refused() {
    let mut work = vec![0u8; fetch::WORK_SIZE];
    for (name, r) in FILES {
        let a = data(name);
        let step = (a.len() / 2000).max(1);
        for cut in (0..a.len()).step_by(step) {
            for how in [End::Closed, End::Reset, End::Timeout] {
                let (reply, _) = run(r, url_of(r), &a[..cut], 997, how, &mut work);
                // A cut is never taken for data. (An error answer whose
                // head arrived whole counts by its status: its body is
                // never used.)
                let head_end = a.windows(4).position(|w| w == b"\r\n\r\n").unwrap() + 4;
                let error_status = matches!(
                    reply,
                    Reply::Answer {
                        status: 400..=599,
                        body: 0,
                        ..
                    }
                ) && cut >= head_end;
                assert!(
                    error_status || matches!(reply, Reply::NoAnswer | Reply::Unreadable(_)),
                    "{name} cut {cut} {how:?}: {reply:?}"
                );
            }
        }
    }
}

#[test]
fn answers_running_to_the_close() {
    let mut work = vec![0u8; 4096];
    // JSON without a length: accepted only when the document is whole.
    let whole = b"HTTP/1.1 200 OK\r\n\r\n[{\"time_tag\":\"2026-12-20T00:00:00\",\"Kp\":2.33}]";
    let (reply, _) = run(Res::Kp, url_of(Res::Kp), whole, 5, End::Closed, &mut work);
    assert!(
        matches!(reply, Reply::Answer { status: 200, .. }),
        "{reply:?}"
    );
    let (reply, _) = run(
        Res::Kp,
        url_of(Res::Kp),
        &whole[..whole.len() - 3],
        5,
        End::Closed,
        &mut work,
    );
    assert_eq!(
        reply,
        Reply::Unreadable(Unreadable::Json(jsonr::Error::Incomplete))
    );
    // Text without a length: never (a cut file looks whole).
    let txt = b"HTTP/1.1 200 OK\r\n\r\n:Product: Daily Geomagnetic Data\n";
    assert_eq!(
        run(
            Res::Geomag,
            url_of(Res::Geomag),
            txt,
            5,
            End::Closed,
            &mut work
        )
        .0,
        Reply::Unreadable(Unreadable::NoLength)
    );
}

#[test]
fn a_small_work_buffer_is_refused_not_overrun() {
    for (name, r) in FILES {
        let a = data(name);
        let mut work = vec![0u8; 64];
        let (reply, _) = run(r, url_of(r), &a, 1000, End::Closed, &mut work);
        match reply {
            Reply::Unreadable(Unreadable::Json(jsonr::Error::Full) | Unreadable::TooBig) => {}
            Reply::Answer {
                status: 200, body, ..
            } => assert!(body <= 64, "{name}"),
            Reply::Answer { status: 404, .. } if name == "outside.http" => {}
            other => panic!("{name}: {other:?}"),
        }
    }
}

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u32 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        (self.0 >> 16) as u32
    }
}

#[test]
fn garbage_is_never_taken_for_data() {
    let mut rng = Rng(0x5eed_1234_abcd);
    let mut work = vec![0u8; 4096];
    for _ in 0..3000 {
        let n = rng.next() as usize % 600;
        let g: Vec<u8> = (0..n).map(|_| rng.next() as u8).collect();
        for r in [Res::Points, Res::Kp, Res::Geomag] {
            let (reply, _) = run(
                r,
                url_of(r),
                &g,
                (rng.next() % 50 + 1) as usize,
                End::Closed,
                &mut work,
            );
            assert!(
                matches!(reply, Reply::NoAnswer | Reply::Unreadable(_)),
                "{reply:?}"
            );
        }
    }
}

#[test]
fn damaged_answers_never_panic() {
    let mut rng = Rng(0xfeed_beef_0042);
    let mut work = vec![0u8; fetch::WORK_SIZE];
    for (name, r) in FILES {
        let a = data(name);
        let rounds = if a.len() > 10_000 { 150 } else { 600 };
        for _ in 0..rounds {
            let mut d = a.clone();
            for _ in 0..(rng.next() % 6 + 1) {
                let i = rng.next() as usize % d.len();
                match rng.next() % 4 {
                    0 => d[i] = rng.next() as u8,
                    1 => {
                        d.remove(i);
                    }
                    2 => d.insert(i, b"\r\n{}[]\":,;0aF "[rng.next() as usize % 14]),
                    _ => d.truncate(i),
                }
                if d.is_empty() {
                    break;
                }
            }
            let step = (rng.next() % 900 + 1) as usize;
            let (reply, _) = run(r, url_of(r), &d, step, End::Closed, &mut work);
            if let Reply::Answer {
                status: 200, body, ..
            } = reply
            {
                // Whatever was taken reads without a panic, and a JSON
                // body is itself whole JSON.
                let _ = read(r, &work[..body]);
                if let Some(k) = fetch::keep_for(r) {
                    let mut again = jsonr::Reducer::new(k);
                    let mut o = vec![0u8; fetch::WORK_SIZE];
                    again.feed(&mut o, &work[..body]).unwrap();
                    assert_eq!(again.finish(&mut o), Ok(body), "{name}");
                }
            }
        }
    }
}

/// The radio on 2026-12-23: "the station list: the answer was not
/// readable". api.weather.gov sends its chunk sizes as 8 zero-padded hex
/// digits (`0000C000`); the parser refused more than 7 digits, leading
/// zeros counted, so every live station list (tens of kB, chunked) was
/// refused as `BadChunk` while the hand re-chunked fixture read fine.
#[test]
fn a_station_list_chunked_as_the_nws_sends_it_is_read() {
    let a = data("stations_padded.http");
    assert!(a.windows(12).any(|w| w == b"\r\n00002000\r\n"));
    for step in [1usize, 7, 512, 1460, 4096, a.len()] {
        let mut work = vec![0u8; fetch::WORK_SIZE];
        let (reply, _) = run(
            Res::Stations,
            url_of(Res::Stations),
            &a,
            step,
            End::Closed,
            &mut work,
        );
        let Reply::Answer {
            status: 200, body, ..
        } = reply
        else {
            panic!("step {step}: {reply:?}");
        };
        assert_eq!(
            nws::parse_stations(&work[..body]).map(|t| t.as_bytes().to_vec()),
            Ok(b"KUKT".to_vec()),
            "step {step}"
        );
    }
}

/// The path of the world source is longer than 255 bytes: the request
/// must carry it whole, not cut to its length modulo 256. The buffers are
/// the firmware's (wx_fetch.c, wx_fetch.h), the second position the
/// longest to write.
#[test]
fn the_world_request_goes_out_whole() {
    for (lat_e6, lon_e6) in [(51_520_000, -130_000), (-89_123_456, -179_123_456)] {
        let pos = weather::store::Pos {
            lat_e6,
            lon_e6,
            src: weather::store::PosSrc::Gps,
        };
        let w = weather::store::Weather::new();
        let mut url = [0u8; 559];
        let n = weather::request::url_for(Res::World, &w, Some(&pos), &mut url).unwrap();
        let (_, path) = weather::request::split_url(&url[..n]).unwrap();
        assert!(path.len() > 255);
        let mut f = Fetch::new();
        assert!(f.begin(Res::World, &url[..n]));
        assert_eq!(f.path(), path);
        let mut req = [0u8; 640];
        let rn = f.request(&mut req).unwrap();
        println!("url {n}, path {}, request {rn}", path.len());
        let line = req[..rn].split(|&c| c == b'\r').next().unwrap();
        assert_eq!(line, [b"GET ", path, b" HTTP/1.1"].concat());
    }
}

/// Any path up to the cap is kept whole; a longer one is refused.
#[test]
fn paths_up_to_the_cap_are_kept_whole() {
    for len in [
        1,
        255,
        256,
        257,
        fetch::PATH_CAP - 1,
        fetch::PATH_CAP,
        fetch::PATH_CAP + 1,
    ] {
        let mut url = b"https://api.open-meteo.com".to_vec();
        url.push(b'/');
        url.resize(url.len() + len - 1, b'a');
        let mut f = Fetch::new();
        let ok = f.begin(Res::World, &url);
        assert_eq!(ok, len <= fetch::PATH_CAP, "length {len}");
        if ok {
            assert_eq!(f.path().len(), len);
        }
    }
}
