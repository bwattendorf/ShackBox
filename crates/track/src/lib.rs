//! GPS track logger: which fixes are worth keeping, and the text to append
//! to a track file on the card (GPX 1.1 or CSV).
//!
//! A fix is kept when it is the first, when the radio has moved at least
//! `min_dist_m` from the last kept point, when it has turned by
//! `turn_deg` or more while moving (and moved a little), or when
//! `max_gap_s` have passed (a heartbeat while parked). GPS jitter while
//! parked is not logged. A gap longer than `segment_gap_s` (the radio was
//! off) starts a new GPX track segment.
//!
//! Integers in and out (1e-7 degree, decimetres, cm/s, centidegrees, UTC
//! seconds since 1970); no allocation.
#![no_std]

/// One GPS fix.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Fix {
    /// UTC, seconds since 1970-01-01.
    pub t: u32,
    pub lat_e7: i32,
    pub lon_e7: i32,
    /// Altitude in decimetres, if known.
    pub alt_dm: Option<i32>,
    /// Speed over ground, cm/s.
    pub speed_cms: u32,
    /// Course over ground, hundredths of a degree, if known.
    pub course_cdeg: Option<u16>,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Policy {
    pub min_dist_m: u32,
    pub max_gap_s: u32,
    /// 0 turns this off.
    pub turn_deg: u16,
    /// Least distance for a turn to count (filters jitter).
    pub turn_min_dist_m: u32,
    /// Below this speed the course is not trusted.
    pub still_cms: u32,
    /// A gap longer than this starts a new segment.
    pub segment_gap_s: u32,
}

impl Policy {
    /// 25 m, 5 min heartbeat, 20 degree turns over 5 m, 1 m/s, 10 min.
    pub const DEFAULT: Policy = Policy {
        min_dist_m: 25,
        max_gap_s: 300,
        turn_deg: 20,
        turn_min_dist_m: 5,
        still_cms: 100,
        segment_gap_s: 600,
    };
}

impl Default for Policy {
    fn default() -> Self {
        Self::DEFAULT
    }
}

/// Distance in metres between two points (equirectangular: fine for the
/// short steps of a track, within 0.1 % up to tens of km).
pub fn short_distance_m(lat1_e7: i32, lon1_e7: i32, lat2_e7: i32, lon2_e7: i32) -> f64 {
    let to_rad = core::f64::consts::PI / 180.0 / 1e7;
    let p1 = f64::from(lat1_e7) * to_rad;
    let p2 = f64::from(lat2_e7) * to_rad;
    let mut dl = (f64::from(lon2_e7) - f64::from(lon1_e7)) * to_rad;
    // Across the date line.
    if dl > core::f64::consts::PI {
        dl -= 2.0 * core::f64::consts::PI;
    } else if dl < -core::f64::consts::PI {
        dl += 2.0 * core::f64::consts::PI;
    }
    let x = dl * libm::cos((p1 + p2) / 2.0);
    let y = p2 - p1;
    6_371_008.8 * libm::sqrt(x * x + y * y)
}

/// What became of a fix.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Keep {
    Drop,
    First,
    Moved,
    Turned,
    Heartbeat,
}

/// Decides which fixes to keep.
#[derive(Clone, Copy, Debug)]
pub struct Decimator {
    pub policy: Policy,
    last: Option<Fix>,
    /// True when the kept point starts a new segment.
    pub new_segment: bool,
    pub kept: u32,
    pub offered: u32,
}

impl Decimator {
    pub const fn new(policy: Policy) -> Self {
        Decimator {
            policy,
            last: None,
            new_segment: false,
            kept: 0,
            offered: 0,
        }
    }

    /// Offer a fix; out-of-range or backwards-in-time fixes are dropped.
    pub fn offer(&mut self, f: &Fix) -> Keep {
        self.offered = self.offered.wrapping_add(1);
        if f.lat_e7.unsigned_abs() > 900_000_000 || f.lon_e7.unsigned_abs() > 1_800_000_000 {
            return Keep::Drop;
        }
        let p = &self.policy;
        let k = match self.last {
            None => Keep::First,
            Some(l) => {
                if f.t <= l.t {
                    return Keep::Drop;
                }
                let dt = f.t - l.t;
                let d = short_distance_m(l.lat_e7, l.lon_e7, f.lat_e7, f.lon_e7);
                let turned = match (p.turn_deg, f.course_cdeg, l.course_cdeg) {
                    (t, Some(a), Some(b)) if t > 0 && f.speed_cms >= p.still_cms => {
                        let diff = (i32::from(a) - i32::from(b)).rem_euclid(36_000);
                        let off = diff.min(36_000 - diff);
                        off >= i32::from(t) * 100 && d >= f64::from(p.turn_min_dist_m)
                    }
                    _ => false,
                };
                if d >= f64::from(p.min_dist_m) {
                    Keep::Moved
                } else if turned {
                    Keep::Turned
                } else if dt >= p.max_gap_s {
                    Keep::Heartbeat
                } else {
                    Keep::Drop
                }
            }
        };
        if k != Keep::Drop {
            self.new_segment = match self.last {
                None => true,
                Some(l) => f.t - l.t > self.policy.segment_gap_s,
            };
            self.last = Some(*f);
            self.kept = self.kept.wrapping_add(1);
        }
        k
    }
}

/// Days since 1970-01-01 to (year, month, day), proleptic Gregorian
/// (the usual era/day-of-era arithmetic).
pub fn civil(days: i64) -> (i64, u32, u32) {
    let z = days + 719_468;
    let era = z.div_euclid(146_097);
    let doe = z.rem_euclid(146_097);
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let y = yoe + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = (doy - (153 * mp + 2) / 5 + 1) as u32;
    let m = if mp < 10 { mp + 3 } else { mp - 9 } as u32;
    (if m <= 2 { y + 1 } else { y }, m, d)
}

/// A small writer into a byte buffer; stops (and reports) when full.
struct W<'a> {
    out: &'a mut [u8],
    n: usize,
    full: bool,
}

impl W<'_> {
    fn s(&mut self, s: &[u8]) {
        for &b in s {
            match self.out.get_mut(self.n) {
                Some(o) => {
                    *o = b;
                    self.n += 1;
                }
                None => self.full = true,
            }
        }
    }
    fn uint(&mut self, v: u64, min_digits: usize) {
        let mut buf = [b'0'; 20];
        let mut i = buf.len();
        let mut v = v;
        while i > 0 && (v > 0 || buf.len() - i < min_digits.max(1)) {
            i -= 1;
            if let Some(b) = buf.get_mut(i) {
                *b = b'0' + (v % 10) as u8;
            }
            v /= 10;
        }
        self.s(buf.get(i..).unwrap_or(&[]));
    }
    /// `v / 10^places` with exactly `places` decimals.
    fn fixed(&mut self, v: i64, places: u32) {
        if v < 0 {
            self.s(b"-");
        }
        let a = v.unsigned_abs();
        let p = 10u64.pow(places);
        self.uint(a / p, 1);
        if places > 0 {
            self.s(b".");
            self.uint(a % p, places as usize);
        }
    }
    fn time(&mut self, t: u32) {
        let days = i64::from(t / 86_400);
        let secs = t % 86_400;
        let (y, m, d) = civil(days);
        self.uint(y.unsigned_abs(), 4);
        self.s(b"-");
        self.uint(u64::from(m), 2);
        self.s(b"-");
        self.uint(u64::from(d), 2);
        self.s(b"T");
        self.uint(u64::from(secs / 3600), 2);
        self.s(b":");
        self.uint(u64::from(secs / 60 % 60), 2);
        self.s(b":");
        self.uint(u64::from(secs % 60), 2);
        self.s(b"Z");
    }
    fn done(self) -> Option<usize> {
        (!self.full).then_some(self.n)
    }
}

/// XML-escape printable ASCII; other bytes become '?'.
fn xml_text(w: &mut W, s: &[u8]) {
    for &c in s {
        match c {
            b'&' => w.s(b"&amp;"),
            b'<' => w.s(b"&lt;"),
            b'>' => w.s(b"&gt;"),
            b'"' => w.s(b"&quot;"),
            0x20..=0x7E => w.s(&[c]),
            _ => w.s(b"?"),
        }
    }
}

/// Start of a GPX 1.1 file with one track named `name`. `None` if `out`
/// is too small.
pub fn gpx_begin(name: &[u8], out: &mut [u8]) -> Option<usize> {
    let mut w = W {
        out,
        n: 0,
        full: false,
    };
    w.s(b"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    w.s(
        b"<gpx version=\"1.1\" creator=\"ShackBox\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n",
    );
    w.s(b"<trk><name>");
    xml_text(&mut w, name);
    w.s(b"</name>\n<trkseg>\n");
    w.done()
}

/// One track point; with `new_segment`, the current segment is closed and
/// another opened first.
pub fn gpx_point(f: &Fix, new_segment: bool, out: &mut [u8]) -> Option<usize> {
    let mut w = W {
        out,
        n: 0,
        full: false,
    };
    if new_segment {
        w.s(b"</trkseg>\n<trkseg>\n");
    }
    w.s(b"<trkpt lat=\"");
    w.fixed(i64::from(f.lat_e7), 7);
    w.s(b"\" lon=\"");
    w.fixed(i64::from(f.lon_e7), 7);
    w.s(b"\">");
    if let Some(a) = f.alt_dm {
        w.s(b"<ele>");
        w.fixed(i64::from(a), 1);
        w.s(b"</ele>");
    }
    w.s(b"<time>");
    w.time(f.t);
    w.s(b"</time></trkpt>\n");
    w.done()
}

/// End of the file.
pub fn gpx_end(out: &mut [u8]) -> Option<usize> {
    let mut w = W {
        out,
        n: 0,
        full: false,
    };
    w.s(b"</trkseg>\n</trk>\n</gpx>\n");
    w.done()
}

/// CSV header (one line).
pub const CSV_HEADER: &[u8] = b"time_utc,lat,lon,alt_m,speed_kmh,course_deg\n";

/// One CSV line; empty fields for unknown altitude or course. A file cut
/// off by a power loss loses at most its last line.
pub fn csv_point(f: &Fix, out: &mut [u8]) -> Option<usize> {
    let mut w = W {
        out,
        n: 0,
        full: false,
    };
    w.time(f.t);
    w.s(b",");
    w.fixed(i64::from(f.lat_e7), 7);
    w.s(b",");
    w.fixed(i64::from(f.lon_e7), 7);
    w.s(b",");
    if let Some(a) = f.alt_dm {
        w.fixed(i64::from(a), 1);
    }
    w.s(b",");
    // cm/s to km/h with one decimal: x 0.036, in tenths x 0.36.
    w.fixed((u64::from(f.speed_cms) * 36 / 100) as i64, 1);
    w.s(b",");
    if let Some(c) = f.course_cdeg {
        w.fixed(i64::from(c), 2);
    }
    w.s(b"\n");
    w.done()
}
