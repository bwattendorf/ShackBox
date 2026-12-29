//! One weather request from start to answer, without any network code:
//! the firmware opens the TLS connection to [`Fetch::host`] port 443,
//! sends [`Fetch::request`], feeds what comes back to [`Fetch::feed`],
//! and says how the connection ended with [`Fetch::finish`]. Redirects
//! are followed here (at most [`MAX_REDIRECTS`], https on the same host
//! only, no loops): `finish` then answers [`Reply::Redirect`] and the
//! firmware sends the new request on a new connection.
//!
//! The answer's body is reduced as it arrives ([`crate::jsonr`]) into a
//! buffer the firmware lends on every call, so the whole answer is never
//! held: 16 kB is enough for every answer the planner asks for (the
//! largest seen, a 130 kB statewide alert list, reduces to 13 kB).
//! Bodies of error answers (4xx, 5xx) are read for their framing and
//! dropped: only the status counts.

use crate::http::{self, Response};
use crate::jsonr::{self, Keep, Reducer};
use crate::plan::{Outcome, Res};
use crate::request::{self, Host};

/// Redirects followed for one request.
pub const MAX_REDIRECTS: u8 = 3;
/// The longest path (with query) kept. The Open-Meteo forecast path (the
/// world source's current + daily + hourly request) is the longest, about
/// 480 bytes; the NWS and SWPC paths are far shorter.
pub const PATH_CAP: usize = 512;
/// The work buffer the firmware should lend (bytes): every answer seen
/// reduces to well under this.
pub const WORK_SIZE: usize = 16 * 1024;

/// Member names the NWS readers ([`crate::nws`], [`crate::alerts`]) use.
const NWS_KEYS: &[&[u8]] = &[
    b"@graph",
    b"barometricPressure",
    b"certainty",
    b"city",
    b"cwa",
    b"dewpoint",
    b"effective",
    b"endTime",
    b"ends",
    b"event",
    b"expires",
    b"features",
    b"forecast",
    b"forecastHourly",
    b"generatedAt",
    b"gridId",
    b"gridX",
    b"gridY",
    b"headline",
    b"heatIndex",
    b"isDaytime",
    b"maxValue",
    b"messageType",
    b"minValue",
    b"name",
    b"observationStations",
    b"onset",
    b"periods",
    b"probabilityOfPrecipitation",
    b"properties",
    b"relativeHumidity",
    b"relativeLocation",
    b"seaLevelPressure",
    b"severity",
    b"shortForecast",
    b"startTime",
    b"state",
    b"station",
    b"stationId",
    b"stationIdentifier",
    b"status",
    b"temperature",
    b"temperatureUnit",
    b"textDescription",
    b"timestamp",
    b"title",
    b"unitCode",
    b"updated",
    b"urgency",
    b"value",
    b"visibility",
    b"windChill",
    b"windDirection",
    b"windGust",
    b"windSpeed",
];
/// The station list needs far less (its stations' names and links go).
const STATION_KEYS: &[&[u8]] = &[
    b"@graph",
    b"features",
    b"properties",
    b"stationIdentifier",
    b"observationStations",
    b"status",
    b"title",
];
const KP_KEYS: &[&[u8]] = &[b"time_tag", b"Kp"];
const F107_KEYS: &[&[u8]] = &[b"time_tag", b"frequency", b"flux"];
const SCALES_KEYS: &[&[u8]] = &[
    b"DateStamp",
    b"TimeStamp",
    b"R",
    b"S",
    b"G",
    b"Scale",
    b"MinorProb",
    b"MajorProb",
    b"Prob",
];

/// Member names the Open-Meteo reader ([`crate::openmeteo`]) uses: the
/// top-level position and the `current`, `daily` and `hourly` blocks with
/// the field names the request asks for.
const WORLD_KEYS: &[&[u8]] = &[
    b"latitude",
    b"longitude",
    b"elevation",
    b"error",
    b"reason",
    b"current",
    b"daily",
    b"hourly",
    b"time",
    b"interval",
    b"temperature_2m",
    b"relative_humidity_2m",
    b"apparent_temperature",
    b"weather_code",
    b"surface_pressure",
    b"wind_speed_10m",
    b"wind_direction_10m",
    b"wind_gusts_10m",
    b"temperature_2m_max",
    b"temperature_2m_min",
    b"precipitation_probability_max",
    b"wind_speed_10m_max",
    b"wind_direction_10m_dominant",
    b"precipitation_probability",
];

/// What is kept of `r`'s answer; `None`: a text file, kept as it is.
pub fn keep_for(r: Res) -> Option<Keep> {
    let k = |names| {
        Some(Keep {
            names,
            small_numbers: false,
        })
    };
    match r {
        Res::Points | Res::Alerts | Res::Forecast | Res::Obs => k(NWS_KEYS),
        Res::Stations => k(STATION_KEYS),
        Res::World => k(WORLD_KEYS),
        Res::Kp => k(KP_KEYS),
        Res::F107 => k(F107_KEYS),
        Res::Scales => Some(Keep {
            names: SCALES_KEYS,
            small_numbers: true,
        }),
        Res::Geomag => None,
    }
}

/// How the connection ended, as the firmware saw it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum End {
    /// Closed (by the server, or by the firmware after the answer was
    /// complete or refused).
    Closed,
    /// No connection at all: DNS, connect or TLS failed.
    NoConnection,
    /// Nothing more arrived in time.
    Timeout,
    /// The connection broke (reset, TLS error mid-answer).
    Reset,
}

/// Why an answer could not be used.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Unreadable {
    Http(http::Error),
    Json(jsonr::Error),
    /// A text body larger than the work buffer.
    TooBig,
    /// A text body without a length: a cut one would look whole.
    NoLength,
}

/// The end of one request.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Reply {
    /// Send [`Fetch::request`] again (to the new path, same host), on a
    /// new connection.
    Redirect,
    /// An answer. For 2xx, `body` bytes of the work buffer hold the
    /// reduced body; for any other status `body` is 0.
    Answer {
        status: u16,
        body: usize,
        max_age: Option<u32>,
        retry_after: Option<u32>,
    },
    /// No answer at all.
    NoAnswer,
    /// An answer that could not be read (bad HTTP, cut short, not JSON,
    /// too big for the buffer).
    Unreadable(Unreadable),
    /// A redirect that is not followed: too many, a loop, another host
    /// or scheme, or a bad `Location`.
    BadRedirect,
    /// `finish` without a request.
    Idle,
}

impl Reply {
    /// The planner's view of a reply that did not need reading. `None`
    /// for a 2xx answer (its body decides) and for a redirect.
    pub fn outcome(self, r: Res) -> Option<Outcome> {
        match self {
            Reply::Redirect | Reply::Idle => None,
            Reply::NoAnswer => Some(Outcome::NoAnswer),
            Reply::Unreadable(_) => Some(Outcome::Parse),
            Reply::BadRedirect => Some(Outcome::Refused),
            Reply::Answer {
                status,
                retry_after,
                ..
            } => match status {
                200..=299 => None,
                404 if r == Res::Points => Some(Outcome::Outside),
                429 => Some(Outcome::RateLimited { retry_after }),
                503 if retry_after.is_some() => Some(Outcome::RateLimited { retry_after }),
                _ => Some(Outcome::Refused),
            },
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum St {
    Idle,
    /// The request is ready; bytes may come.
    Open,
    /// The answer is complete or refused; waiting for `finish`.
    Over,
}

/// Progress after [`Fetch::feed`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Progress {
    /// Keep reading.
    More,
    /// The answer is complete: close the connection and call `finish`.
    Complete,
    /// The answer is refused: close the connection and call `finish`.
    Failed,
}

/// One request (with its redirects). About 1.2 kB.
#[derive(Clone, Debug)]
pub struct Fetch {
    res: Option<Res>,
    host: Host,
    path: [u8; PATH_CAP],
    path_len: u16,
    redirects: u8,
    seen: [u32; MAX_REDIRECTS as usize + 1],
    resp: Response,
    red: Option<Reducer>,
    text_len: usize,
    body_err: Option<Unreadable>,
    got_any: bool,
    st: St,
}

impl Default for Fetch {
    fn default() -> Self {
        Self::new()
    }
}

fn fnv(host: Host, path: &[u8]) -> u32 {
    let mut h = 0x811c_9dc5_u32;
    for &c in host.name().as_bytes().iter().chain(b"|").chain(path) {
        h = (h ^ u32::from(c)).wrapping_mul(0x0100_0193);
    }
    h
}

fn is_redirect(status: u16) -> bool {
    matches!(status, 301 | 302 | 303 | 307 | 308)
}

impl Fetch {
    pub const fn new() -> Self {
        Fetch {
            res: None,
            host: Host::Nws,
            path: [0; PATH_CAP],
            path_len: 0,
            redirects: 0,
            seen: [0; MAX_REDIRECTS as usize + 1],
            resp: Response::new(),
            red: None,
            text_len: 0,
            body_err: None,
            got_any: false,
            st: St::Idle,
        }
    }

    /// Start a request for `r` at `url` (from [`request::url_for`]).
    /// `false` if the URL is not an https URL on one of the weather hosts
    /// (NWS, SWPC or Open-Meteo) with a safe path (nothing is started
    /// then).
    pub fn begin(&mut self, r: Res, url: &[u8]) -> bool {
        let Some((host, path)) = request::split_url(url) else {
            self.st = St::Idle;
            self.res = None;
            return false;
        };
        if !self.set_path(path) {
            self.st = St::Idle;
            self.res = None;
            return false;
        }
        self.res = Some(r);
        self.host = host;
        self.redirects = 0;
        self.seen = [0; MAX_REDIRECTS as usize + 1];
        if let Some(s) = self.seen.first_mut() {
            *s = fnv(host, path);
        }
        self.arm();
        true
    }

    fn set_path(&mut self, path: &[u8]) -> bool {
        let Some(d) = self.path.get_mut(..path.len()) else {
            return false;
        };
        let Ok(n) = u16::try_from(path.len()) else {
            return false;
        };
        d.copy_from_slice(path);
        self.path_len = n;
        true
    }

    fn arm(&mut self) {
        self.resp = Response::new();
        self.red = self.res.and_then(keep_for).map(Reducer::new);
        self.text_len = 0;
        self.body_err = None;
        self.got_any = false;
        self.st = St::Open;
    }

    /// The request in progress (`None`: none).
    pub fn res(&self) -> Option<Res> {
        if self.st == St::Idle {
            None
        } else {
            self.res
        }
    }

    /// Forget the request.
    pub fn cancel(&mut self) {
        self.st = St::Idle;
        self.res = None;
    }

    /// The host to connect to (TLS, port 443; also the TLS server name).
    pub fn host(&self) -> Option<&'static str> {
        self.res().map(|_| self.host.name())
    }

    /// The HTTP status of the answer read last (0: no status line read);
    /// still there after [`Fetch::finish`], for the firmware's log.
    pub fn status(&self) -> u16 {
        self.resp.status
    }

    /// The path (and query) being asked for.
    pub fn path(&self) -> &[u8] {
        self.path.get(..usize::from(self.path_len)).unwrap_or(&[])
    }

    /// The request bytes into `out`; its length, or `None` (no request,
    /// or `out` too small: 640 bytes is plenty).
    pub fn request(&self, out: &mut [u8]) -> Option<usize> {
        let r = self.res()?;
        request::build_request(self.host, self.path(), request::accept(r), out)
    }

    /// Bytes from the connection. `work` is the lent buffer (the same one
    /// on every call of this request, never shorter than before).
    pub fn feed(&mut self, data: &[u8], work: &mut [u8]) -> Progress {
        match self.st {
            St::Idle => return Progress::Failed,
            St::Over => {
                return if self.failed() {
                    Progress::Failed
                } else {
                    Progress::Complete
                }
            }
            St::Open => {}
        }
        if !data.is_empty() {
            self.got_any = true;
        }
        let rest = match self.resp.feed_head(data) {
            Ok(n) => data.get(n..).unwrap_or(&[]),
            Err(_) => return self.over(),
        };
        if self.resp.head_done() && is_redirect(self.resp.status) {
            // The body of a redirect is not needed.
            return self.over();
        }
        if self.resp.head_done() && !self.resp.complete() && !rest.is_empty() {
            let keep_body = (200..=299).contains(&self.resp.status);
            let Fetch {
                resp,
                red,
                text_len,
                body_err,
                ..
            } = self;
            let mut sink = |b: &[u8]| -> bool {
                if !keep_body {
                    return true;
                }
                match red {
                    Some(r) => match r.feed(work, b) {
                        Ok(()) => true,
                        Err(e) => {
                            *body_err = Some(Unreadable::Json(e));
                            false
                        }
                    },
                    None => {
                        let end = text_len.saturating_add(b.len());
                        match work.get_mut(*text_len..end) {
                            Some(d) => {
                                d.copy_from_slice(b);
                                *text_len = end;
                                true
                            }
                            None => {
                                *body_err = Some(Unreadable::TooBig);
                                false
                            }
                        }
                    }
                }
            };
            if resp.feed(rest, &mut sink).is_err() {
                return self.over();
            }
        }
        if self.resp.complete() {
            return self.over();
        }
        Progress::More
    }

    fn failed(&self) -> bool {
        self.resp.error().is_some() || self.body_err.is_some()
    }

    fn over(&mut self) -> Progress {
        self.st = St::Over;
        if self.failed() {
            Progress::Failed
        } else {
            Progress::Complete
        }
    }

    /// The connection ended (`how`); what came of the request. After
    /// [`Reply::Redirect`] the request is ready again (send
    /// [`Fetch::request`] on a new connection); after anything else the
    /// fetch is idle.
    pub fn finish(&mut self, how: End, now: u32, work: &mut [u8]) -> Reply {
        if self.st == St::Idle {
            return Reply::Idle;
        }
        let reply = self.conclude(how, now, work);
        if reply == Reply::Redirect {
            self.arm();
        } else {
            self.st = St::Idle;
            self.res = None;
        }
        reply
    }

    fn conclude(&mut self, how: End, now: u32, work: &mut [u8]) -> Reply {
        let status = self.resp.status;
        let (max_age, retry_after) = (self.resp.max_age, self.resp.retry_after(now));
        if self.resp.head_done() && !(200..=299).contains(&status) && !is_redirect(status) {
            // An error answer's status stands once its head is read; its
            // body is not used, so a cut or bad body does not matter.
            return Reply::Answer {
                status,
                body: 0,
                max_age,
                retry_after,
            };
        }
        if !self.resp.complete() {
            if how == End::NoConnection || !self.got_any {
                return Reply::NoAnswer;
            }
            // A redirect's head is all that is needed.
            let redirect_head = self.resp.head_done()
                && is_redirect(self.resp.status)
                && self.resp.error().is_none();
            if !redirect_head {
                if let Some(e) = self.body_err {
                    return Reply::Unreadable(e);
                }
                if let Some(e) = self.resp.error() {
                    return Reply::Unreadable(Unreadable::Http(e));
                }
                // Closed: an answer running to the close ends here;
                // anything else ended early.
                let closed = if how == End::Closed {
                    self.resp.close()
                } else {
                    Err(http::Error::Cut)
                };
                if let Err(e) = closed {
                    return Reply::Unreadable(Unreadable::Http(e));
                }
            }
        }
        if is_redirect(status) {
            return self.redirect();
        }
        if let Some(e) = self.body_err {
            return Reply::Unreadable(e);
        }
        let body = match &mut self.red {
            Some(r) => match r.finish(work) {
                Ok(n) => n,
                Err(e) => return Reply::Unreadable(Unreadable::Json(e)),
            },
            None => {
                if self.resp.close_delimited() {
                    return Reply::Unreadable(Unreadable::NoLength);
                }
                self.text_len
            }
        };
        Reply::Answer {
            status,
            body,
            max_age,
            retry_after,
        }
    }

    fn redirect(&mut self) -> Reply {
        if self.redirects >= MAX_REDIRECTS || self.resp.location_bad {
            return Reply::BadRedirect;
        }
        let Some(loc) = self.resp.location() else {
            return Reply::BadRedirect;
        };
        let mut buf = [0u8; PATH_CAP];
        let Some(n) = resolve(self.host, self.path(), loc, &mut buf) else {
            return Reply::BadRedirect;
        };
        let path = buf.get(..n).unwrap_or(&[]);
        let h = fnv(self.host, path);
        let seen = self.seen.get(..=usize::from(self.redirects)).unwrap_or(&[]);
        if seen.contains(&h) {
            return Reply::BadRedirect;
        }
        self.redirects += 1;
        if let Some(s) = self.seen.get_mut(usize::from(self.redirects)) {
            *s = h;
        }
        if !self.set_path(path) {
            return Reply::BadRedirect;
        }
        Reply::Redirect
    }
}

/// Where a redirect's `Location` points, as a path on `host` (written to
/// `out`, its length): an absolute https URL on the same host, a
/// scheme-relative `//host/...`, an absolute path, or a path relative to
/// `base`'s directory. `None` for another host, another scheme (http
/// included: no downgrade), user info, a port other than 443, dot
/// segments or unsafe characters. A fragment is dropped.
pub fn resolve(host: Host, base: &[u8], loc: &[u8], out: &mut [u8]) -> Option<usize> {
    let loc = loc.split(|&c| c == b'#').next()?;
    let mut w = hamclock::SliceWriter::new(out);
    if loc.starts_with(b"//") {
        let mut full = [0u8; PATH_CAP + 16];
        let mut fw = hamclock::SliceWriter::new(&mut full);
        fw.put(b"https:");
        fw.put(loc);
        if fw.full {
            return None;
        }
        let n = fw.len;
        let (h, p) = request::split_url(full.get(..n)?)?;
        if h != host {
            return None;
        }
        w.put(p);
    } else if loc.starts_with(b"/") {
        w.put(loc);
    } else {
        // A scheme (`https:`, `http:`, `ftp:` ...) comes before any `/`,
        // `?` or `#`.
        let first = loc
            .iter()
            .position(|&c| matches!(c, b'/' | b'?'))
            .unwrap_or(loc.len());
        if loc.get(..first)?.contains(&b':') {
            let (h, p) = request::split_url(loc)?;
            if h != host {
                return None;
            }
            w.put(p);
        } else {
            if loc.is_empty() {
                return None;
            }
            let base_path = base.split(|&c| c == b'?').next()?;
            let dir = base_path.iter().rposition(|&c| c == b'/')?;
            w.put(base_path.get(..=dir)?);
            w.put(loc);
        }
    }
    if w.full {
        return None;
    }
    let n = w.len;
    request::safe_path(out.get(..n)?).then_some(n)
}
