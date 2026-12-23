//! The input side of the GPS track logger: NMEA 0183 sentences in, checked
//! position fixes out, and the rule for when a track file is full.
//!
//! - [`Assembler`]: bytes from the GPS receiver in, one [`Fix`] per second
//!   out. Only RMC (date, time, position, speed, course, valid flag) and
//!   GGA (fix quality, satellites, HDOP, altitude) are read; any talker
//!   (`GP`, `GN`, `GL`, `GA`, `BD`...). A sentence must carry a good
//!   checksum. RMC and GGA of the same second are merged; an RMC with no
//!   GGA still gives a fix (no altitude).
//! - [`Filter`]: which fixes a track may use: no fix, too few satellites,
//!   HDOP too high, time not moving forward, or a jump faster than a
//!   vehicle can go are refused. After several refused jumps that agree
//!   with each other, the new place is taken (the old one was the bad one).
//! - [`Splitter`]: when to start a new file: a new UTC day, or the file
//!   would pass a size; 8.3 names (the card's FAT code has no long names),
//!   `TYYMMDDn.GPX`.
//!
//! The [`Fix`] uses the units of the track crate on branch
//! `cloud/gps-track` (`crates/track`: which points to keep, GPX and CSV
//! text), so its fields pass straight on.
//!
//! Formats: NMEA 0183 sentence structure, RMC and GGA fields as commonly
//! documented (receiver manuals and public summaries of NMEA 0183); the
//! standard itself is sold by the NMEA and was not read. No code from gpsd
//! or any other GPS program.
#![cfg_attr(not(test), no_std)]

/// Longest line kept (NMEA allows 82 characters with `$` and CR LF; some
/// receivers send longer).
pub const MAX_LINE: usize = 120;

/// A position fix. Coordinates in 1e-7 degree (north and east positive),
/// time in UTC seconds since 1970 plus milliseconds.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Fix {
    pub t: u32,
    pub ms: u16,
    pub lat_e7: i32,
    pub lon_e7: i32,
    /// Above mean sea level, decimetres (GGA).
    pub alt_dm: Option<i32>,
    /// Ground speed, centimetres a second.
    pub speed_cms: u32,
    /// Course over ground, hundredths of a degree (empty when standing).
    pub course_cdeg: Option<u16>,
    /// Satellites used (GGA).
    pub sats: Option<u8>,
    /// Horizontal dilution of precision times 100 (GGA).
    pub hdop_x100: Option<u16>,
    /// RMC said valid (status A, mode not N) and GGA, when present, had a
    /// fix quality above 0.
    pub valid: bool,
}

/// What [`Assembler::push`] counted.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Counts {
    /// Lines that started with `$` and ended.
    pub lines: u32,
    /// Missing or wrong checksum.
    pub bad_checksum: u32,
    /// RMC or GGA with a field that does not read.
    pub bad_field: u32,
    /// Good sentences of other types (GSA, GSV, VTG...).
    pub other: u32,
    /// Lines longer than [`MAX_LINE`].
    pub too_long: u32,
    /// Fixes given out.
    pub fixes: u32,
}

/// Read `s` as a decimal number scaled by 10^`k` (extra digits dropped,
/// rounded at the last kept digit). Digits, one optional point, optional
/// leading minus. Empty or anything else: `None`.
fn dec(s: &[u8], k: u32) -> Option<i64> {
    let (neg, s) = match s.split_first() {
        Some((b'-', rest)) => (true, rest),
        _ => (false, s),
    };
    if s.is_empty() {
        return None;
    }
    let mut v: i64 = 0;
    let mut frac: Option<u32> = None;
    let mut round = false;
    let mut digits = 0;
    for &c in s {
        match c {
            b'.' if frac.is_none() => frac = Some(0),
            b'0'..=b'9' => {
                digits += 1;
                let d = i64::from(c - b'0');
                match frac {
                    Some(f) if f >= k => {
                        if f == k {
                            round = d >= 5;
                        }
                        frac = Some(f.saturating_add(1));
                    }
                    Some(f) => {
                        v = v.checked_mul(10)?.checked_add(d)?;
                        frac = Some(f + 1);
                    }
                    None => v = v.checked_mul(10)?.checked_add(d)?,
                }
            }
            _ => return None,
        }
    }
    if digits == 0 {
        return None;
    }
    let have = frac.unwrap_or(0).min(k);
    v = v.checked_mul(10i64.checked_pow(k - have)?)?;
    if round {
        v = v.checked_add(1)?;
    }
    Some(if neg { -v } else { v })
}

/// `ddmm.mmmm` (or `dddmm.mmmm`) and a hemisphere letter to 1e-7 degree.
fn coord(v: &[u8], hemi: &[u8], max_deg: i64, pos: u8, neg: u8) -> Option<i32> {
    // The degrees are everything before the last two digits ahead of the
    // point; at least `ddmm`.
    let point = v.iter().position(|&c| c == b'.').unwrap_or(v.len());
    if point < 4 {
        return None;
    }
    let x = dec(v, 7)?;
    if x < 0 {
        return None;
    }
    let deg = x / 1_000_000_000;
    let min_e7 = x % 1_000_000_000;
    if min_e7 >= 600_000_000 || deg > max_deg {
        return None;
    }
    let e7 = deg * 10_000_000 + (min_e7 + 30) / 60;
    if e7 > max_deg * 10_000_000 {
        return None;
    }
    let sign = match hemi {
        [c] if *c == pos => 1,
        [c] if *c == neg => -1,
        _ => return None,
    };
    i32::try_from(sign * e7).ok()
}

/// `hhmmss[.sss]` to milliseconds of the day.
fn time_of_day(s: &[u8]) -> Option<u32> {
    if s.len() < 6 || s.iter().take(6).any(|c| !c.is_ascii_digit()) {
        return None;
    }
    let ms = dec(s, 3)?;
    let hh = ms / 10_000_000;
    let mm = ms / 100_000 % 100;
    let ss = ms % 100_000;
    // 60 allowed for a leap second.
    if hh > 23 || mm > 59 || ss >= 61_000 {
        return None;
    }
    u32::try_from((hh * 3600 + mm * 60) * 1000 + ss).ok()
}

/// Days since 1970-01-01 of a civil date (proleptic Gregorian).
pub fn days_from_civil(y: i64, m: u32, d: u32) -> i64 {
    let y = if m <= 2 { y - 1 } else { y };
    let era = y.div_euclid(400);
    let yoe = y - era * 400;
    let mp = i64::from((m + 9) % 12);
    let doy = (153 * mp + 2) / 5 + i64::from(d) - 1;
    let doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    era * 146_097 + doe - 719_468
}

/// Civil date of days since 1970: (year, month, day).
pub fn civil_from_days(z: i64) -> (i64, u32, u32) {
    let z = z + 719_468;
    let era = z.div_euclid(146_097);
    let doe = z - era * 146_097;
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = (doy - (153 * mp + 2) / 5 + 1) as u32;
    let m = if mp < 10 { mp + 3 } else { mp - 9 } as u32;
    (yoe + era * 400 + i64::from(m <= 2), m, d)
}

/// `ddmmyy` to days since 1970. Two-digit years 80..99 are 1980..1999,
/// the rest 2000..2079 (the usual reading; a receiver whose week number
/// rolled over will still give a wrong date).
fn date(s: &[u8]) -> Option<i64> {
    if s.len() != 6 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    let n = dec(s, 0)?;
    let (d, m, y) = ((n / 10_000) as u32, (n / 100 % 100) as u32, n % 100);
    let y = if y >= 80 { 1900 + y } else { 2000 + y };
    let leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    let mdays = [
        31,
        if leap { 29 } else { 28 },
        31,
        30,
        31,
        30,
        31,
        31,
        30,
        31,
        30,
        31,
    ];
    let max = *mdays.get(m.checked_sub(1)? as usize)?;
    if d == 0 || d > max {
        return None;
    }
    Some(days_from_civil(y, m, d))
}

fn hex(c: u8) -> Option<u8> {
    match c {
        b'0'..=b'9' => Some(c - b'0'),
        b'A'..=b'F' => Some(c - b'A' + 10),
        b'a'..=b'f' => Some(c - b'a' + 10),
        _ => None,
    }
}

/// The body between `$` and `*` of a line whose checksum is right.
pub fn checked_body(line: &[u8]) -> Option<&[u8]> {
    let rest = line.strip_prefix(b"$")?;
    let star = rest.iter().rposition(|&c| c == b'*')?;
    let (body, tail) = rest.split_at(star);
    let (Some(&h), Some(&l)) = (tail.get(1), tail.get(2)) else {
        return None;
    };
    if tail.len() != 3 {
        return None;
    }
    let want = (hex(h)? << 4) | hex(l)?;
    let got = body.iter().fold(0u8, |a, &c| a ^ c);
    (want == got).then_some(body)
}

/// The `n`th comma-separated field (0 is the address).
fn field(body: &[u8], n: usize) -> &[u8] {
    body.split(|&c| c == b',').nth(n).unwrap_or(&[])
}

#[derive(Clone, Copy, Debug)]
struct Rmc {
    tod: u32,
    days: i64,
    valid: bool,
    lat: i32,
    lon: i32,
    speed_cms: u32,
    course: Option<u16>,
}

#[derive(Clone, Copy, Debug)]
struct Gga {
    tod: u32,
    quality: u8,
    lat: Option<(i32, i32)>,
    sats: Option<u8>,
    hdop: Option<u16>,
    alt_dm: Option<i32>,
}

enum Sentence {
    Rmc(Rmc),
    Gga(Gga),
    /// RMC with no fix and empty fields: carries only "invalid".
    NoFix,
    Other,
}

fn parse(body: &[u8]) -> Option<Sentence> {
    let addr = field(body, 0);
    if addr.len() != 5 || addr.first() == Some(&b'P') {
        return Some(Sentence::Other);
    }
    match addr.get(2..) {
        Some(b"RMC") => {
            let status = field(body, 2);
            let mode = field(body, 12);
            let valid = status == b"A" && mode != b"N";
            if !valid && field(body, 3).is_empty() {
                return Some(Sentence::NoFix);
            }
            let tod = time_of_day(field(body, 1))?;
            let lat = coord(field(body, 3), field(body, 4), 90, b'N', b'S')?;
            let lon = coord(field(body, 5), field(body, 6), 180, b'E', b'W')?;
            let sp = field(body, 7);
            let kn_milli = if sp.is_empty() { 0 } else { dec(sp, 3)? };
            if kn_milli < 0 {
                return None;
            }
            // 1 knot = 1852 m / 3600 s.
            let speed_cms =
                u32::try_from(kn_milli.checked_mul(1852)?.checked_add(18_000)? / 36_000).ok()?;
            let cs = field(body, 8);
            let course = if cs.is_empty() {
                None
            } else {
                Some(u16::try_from(dec(cs, 2)?.rem_euclid(36_000)).ok()?)
            };
            let days = date(field(body, 9))?;
            Some(Sentence::Rmc(Rmc {
                tod,
                days,
                valid,
                lat,
                lon,
                speed_cms,
                course,
            }))
        }
        Some(b"GGA") => {
            let tod = time_of_day(field(body, 1))?;
            let q = field(body, 6);
            let quality = u8::try_from(dec(q, 0)?).ok()?;
            let lat = if field(body, 2).is_empty() {
                None
            } else {
                Some((
                    coord(field(body, 2), field(body, 3), 90, b'N', b'S')?,
                    coord(field(body, 4), field(body, 5), 180, b'E', b'W')?,
                ))
            };
            let opt = |f: &[u8], k| {
                if f.is_empty() {
                    Ok(None)
                } else {
                    dec(f, k).map(Some).ok_or(())
                }
            };
            let sats = opt(field(body, 7), 0)
                .ok()?
                .and_then(|v| u8::try_from(v).ok());
            let hdop = opt(field(body, 8), 2)
                .ok()?
                .and_then(|v| u16::try_from(v).ok());
            let alt = opt(field(body, 9), 1).ok()?;
            let alt_dm = match (alt, field(body, 10)) {
                (Some(a), b"M") => i32::try_from(a).ok(),
                _ => None,
            };
            Some(Sentence::Gga(Gga {
                tod,
                quality,
                lat,
                sats,
                hdop,
                alt_dm,
            }))
        }
        _ => Some(Sentence::Other),
    }
}

/// Bytes in, fixes out.
pub struct Assembler {
    line: [u8; MAX_LINE],
    len: usize,
    in_line: bool,
    overflow: bool,
    rmc: Option<Rmc>,
    gga: Option<Gga>,
    counts: Counts,
}

impl Default for Assembler {
    fn default() -> Self {
        Self::new()
    }
}

impl Assembler {
    pub const fn new() -> Self {
        Self {
            line: [0; MAX_LINE],
            len: 0,
            in_line: false,
            overflow: false,
            rmc: None,
            gga: None,
            counts: Counts {
                lines: 0,
                bad_checksum: 0,
                bad_field: 0,
                other: 0,
                too_long: 0,
                fixes: 0,
            },
        }
    }

    pub fn counts(&self) -> Counts {
        self.counts
    }

    /// One byte from the receiver. A fix comes out when RMC and GGA of the
    /// same second have both arrived, or when an RMC's second is over
    /// without a GGA (then at the next RMC or GGA of another second).
    pub fn push(&mut self, c: u8) -> Option<Fix> {
        match c {
            b'$' => {
                self.in_line = true;
                self.overflow = false;
                self.len = 0;
                self.add(c);
                None
            }
            b'\r' | b'\n' if self.in_line => {
                self.in_line = false;
                if self.overflow {
                    self.counts.too_long += 1;
                    return None;
                }
                self.counts.lines += 1;
                let n = self.len;
                let line = self.line;
                self.sentence(line.get(..n).unwrap_or(&[]))
            }
            _ if self.in_line => {
                self.add(c);
                None
            }
            _ => None,
        }
    }

    fn add(&mut self, c: u8) {
        match self.line.get_mut(self.len) {
            Some(v) => {
                *v = c;
                self.len += 1;
            }
            None => self.overflow = true,
        }
    }

    /// Give out an RMC still waiting for its GGA (end of input).
    pub fn flush(&mut self) -> Option<Fix> {
        let r = self.rmc.take()?;
        self.out(r, None)
    }

    fn sentence(&mut self, line: &[u8]) -> Option<Fix> {
        let Some(body) = checked_body(line) else {
            self.counts.bad_checksum += 1;
            return None;
        };
        match parse(body) {
            None => {
                self.counts.bad_field += 1;
                None
            }
            Some(Sentence::Other) => {
                self.counts.other += 1;
                None
            }
            Some(Sentence::NoFix) => {
                // Anything waiting belongs to a second that is over.
                let f = self.flush();
                self.gga = None;
                f
            }
            Some(Sentence::Rmc(r)) => {
                let older = self.rmc.take();
                let done = older.and_then(|o| self.out(o, None));
                match self.gga.take() {
                    Some(g) if g.tod == r.tod => done.or_else(|| self.out(r, Some(g))),
                    _ => {
                        self.rmc = Some(r);
                        done
                    }
                }
            }
            Some(Sentence::Gga(g)) => match self.rmc.take() {
                Some(r) if r.tod == g.tod => self.out(r, Some(g)),
                Some(r) => {
                    self.gga = Some(g);
                    self.out(r, None)
                }
                None => {
                    self.gga = Some(g);
                    None
                }
            },
        }
    }

    fn out(&mut self, r: Rmc, g: Option<Gga>) -> Option<Fix> {
        let t = r
            .days
            .checked_mul(86_400)?
            .checked_add(i64::from(r.tod / 1000))?;
        let t = u32::try_from(t).ok()?;
        self.counts.fixes += 1;
        Some(Fix {
            t,
            ms: (r.tod % 1000) as u16,
            lat_e7: r.lat,
            lon_e7: r.lon,
            alt_dm: g.and_then(|g| g.alt_dm),
            speed_cms: r.speed_cms,
            course_cdeg: r.course,
            sats: g.and_then(|g| g.sats),
            hdop_x100: g.and_then(|g| g.hdop),
            valid: r.valid && g.is_none_or(|g| g.quality > 0 && g.lat.is_some()),
        })
    }
}

/// Ground distance in metres (equirectangular: good to well under 1 % for
/// the short steps of a track; across the date line too).
pub fn distance_m(a: &Fix, b: &Fix) -> f64 {
    const M_PER_E7: f64 = 6_371_000.0 * core::f64::consts::PI / 180.0 / 1e7;
    let mean = (f64::from(a.lat_e7) + f64::from(b.lat_e7)) / 2.0 * 1e-7;
    let dlat = f64::from(b.lat_e7) - f64::from(a.lat_e7);
    let mut dlon = f64::from(b.lon_e7) - f64::from(a.lon_e7);
    if dlon > 1_800_000_000.0 {
        dlon -= 3_600_000_000.0;
    } else if dlon < -1_800_000_000.0 {
        dlon += 3_600_000_000.0;
    }
    let x = dlon * libm::cos(mean.to_radians());
    libm::sqrt(x * x + dlat * dlat) * M_PER_E7
}

/// Limits for [`Filter`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct FilterCfg {
    /// Highest HDOP times 100 taken (when the GPS gives one).
    pub max_hdop_x100: u16,
    /// Fewest satellites taken (when the GPS gives a count).
    pub min_sats: u8,
    /// Fastest believable speed between two fixes, cm/s.
    pub max_speed_cms: u32,
    /// Refused jumps in a row, agreeing with each other, after which the
    /// new place is taken.
    pub reanchor_after: u8,
}

impl FilterCfg {
    /// HDOP 5, 4 satellites, 100 m/s (360 km/h), 5 jumps.
    pub const DEFAULT: FilterCfg = FilterCfg {
        max_hdop_x100: 500,
        min_sats: 4,
        max_speed_cms: 10_000,
        reanchor_after: 5,
    };
}

/// What [`Filter::check`] decided.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Verdict {
    Accept = 0,
    /// The receiver has no fix.
    NoFix = 1,
    /// Too few satellites or HDOP too high.
    Poor = 2,
    /// Not later than the last accepted fix.
    Old = 3,
    /// Too far from the last accepted fix for the time between them.
    Jump = 4,
}

/// Which fixes a track may use.
pub struct Filter {
    pub cfg: FilterCfg,
    last: Option<Fix>,
    jump: Option<Fix>,
    jumps: u8,
}

/// Milliseconds from `a` to `b` (negative if `b` is earlier).
fn dt_ms(a: &Fix, b: &Fix) -> i64 {
    (i64::from(b.t) - i64::from(a.t)) * 1000 + i64::from(b.ms) - i64::from(a.ms)
}

fn too_fast(a: &Fix, b: &Fix, max_cms: u32) -> bool {
    let dt = dt_ms(a, b).max(1) as f64 / 1000.0;
    // Allow 50 m for position noise on top of the speed limit.
    distance_m(a, b) > f64::from(max_cms) / 100.0 * dt + 50.0
}

impl Filter {
    pub const fn new(cfg: FilterCfg) -> Self {
        Self {
            cfg,
            last: None,
            jump: None,
            jumps: 0,
        }
    }

    /// Forget the last accepted fix (a new track).
    pub fn reset(&mut self) {
        self.last = None;
        self.jump = None;
        self.jumps = 0;
    }

    pub fn check(&mut self, f: &Fix) -> Verdict {
        if !f.valid {
            return Verdict::NoFix;
        }
        if f.sats.is_some_and(|s| s < self.cfg.min_sats)
            || f.hdop_x100.is_some_and(|h| h > self.cfg.max_hdop_x100)
        {
            return Verdict::Poor;
        }
        let Some(last) = self.last else {
            self.take(f);
            return Verdict::Accept;
        };
        if dt_ms(&last, f) <= 0 {
            return Verdict::Old;
        }
        if !too_fast(&last, f, self.cfg.max_speed_cms) {
            self.take(f);
            return Verdict::Accept;
        }
        // A jump. Do the refused ones agree with each other?
        match self.jump {
            Some(j) if !too_fast(&j, f, self.cfg.max_speed_cms) => {
                self.jumps = self.jumps.saturating_add(1)
            }
            _ => self.jumps = 1,
        }
        self.jump = Some(*f);
        if self.jumps >= self.cfg.reanchor_after {
            self.take(f);
            return Verdict::Accept;
        }
        Verdict::Jump
    }

    fn take(&mut self, f: &Fix) {
        self.last = Some(*f);
        self.jump = None;
        self.jumps = 0;
    }
}

/// When to start a new track file.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SplitRule {
    /// A file is never written past this many bytes (the caller passes
    /// the length of each piece, closing tags counted in `reserve`).
    pub max_bytes: u32,
    /// Bytes kept free for the closing text (GPX's end tags).
    pub reserve: u32,
    /// A new file at each new UTC day.
    pub per_day: bool,
}

impl SplitRule {
    /// 1 MB files, 64 bytes for the end tags, one file a day at least.
    pub const DEFAULT: SplitRule = SplitRule {
        max_bytes: 1_000_000,
        reserve: 64,
        per_day: true,
    };
}

/// Where the next piece goes.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Place {
    /// Append to the open file.
    Append,
    /// Close the open file (if any) and start this one: an 8.3 name such
    /// as `T261217A.GPX` (`TYYMMDDn`).
    NewFile { name: [u8; 12] },
}

/// Index characters of the files of one day: 0-9 then A-Z.
const INDEX: &[u8; 36] = b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";

/// The file name for a day and an index (0..36): `TYYMMDDn.EXT`.
pub fn file_name(t: u32, index: u8, ext: &[u8; 3]) -> [u8; 12] {
    let (y, m, d) = civil_from_days(i64::from(t / 86_400));
    let yy = y.rem_euclid(100) as u8;
    let i = INDEX.get(usize::from(index)).copied().unwrap_or(b'Z');
    let dig = |v: u8| [b'0' + v / 10 % 10, b'0' + v % 10];
    let [y1, y2] = dig(yy);
    let [m1, m2] = dig(m as u8);
    let [d1, d2] = dig(d as u8);
    let [e1, e2, e3] = *ext;
    [b'T', y1, y2, m1, m2, d1, d2, i, b'.', e1, e2, e3]
}

/// Decides when a track file is full and names the next one.
pub struct Splitter {
    pub rule: SplitRule,
    ext: [u8; 3],
    open: bool,
    /// A name of `day` has been used (so the next one counts on).
    used: bool,
    day: u32,
    index: u8,
    bytes: u32,
}

impl Splitter {
    pub const fn new(rule: SplitRule, ext: [u8; 3]) -> Self {
        Self {
            rule,
            ext,
            open: false,
            used: false,
            day: 0,
            index: 0,
            bytes: 0,
        }
    }

    /// After a restart: the file named for `t`'s day and `index` is open
    /// with `bytes` already in it.
    pub fn resume(&mut self, t: u32, index: u8, bytes: u32) {
        self.open = true;
        self.used = true;
        self.day = t / 86_400;
        self.index = index.min(35);
        self.bytes = bytes;
    }

    /// A piece of `len` bytes (a track point) at time `t` is about to be
    /// written. Counts it, and says whether it starts a new file. A new
    /// file's own header is added with [`Splitter::wrote`].
    pub fn place(&mut self, t: u32, len: u32) -> Place {
        let day = t / 86_400;
        let need = self
            .bytes
            .saturating_add(len)
            .saturating_add(self.rule.reserve);
        let roll_day = self.rule.per_day && day != self.day;
        // All 36 names of a day used: keep the last file of the day going.
        let today = self.used && day == self.day;
        let names_left = !(today && self.index >= 35);
        if self.open && !roll_day && (need <= self.rule.max_bytes || !names_left) {
            self.bytes = self.bytes.saturating_add(len);
            return Place::Append;
        }
        // Closed with every name of the day used: the last name again
        // (the caller appends to it if it is there).
        self.index = match (today, names_left) {
            (true, true) => self.index + 1,
            (true, false) => self.index,
            (false, _) => 0,
        };
        self.day = day;
        self.open = true;
        self.used = true;
        self.bytes = len;
        Place::NewFile {
            name: file_name(t, self.index, &self.ext),
        }
    }

    /// Bytes written that `place` did not count (a file's header).
    pub fn wrote(&mut self, n: u32) {
        self.bytes = self.bytes.saturating_add(n);
    }

    /// Bytes in the open file so far.
    pub fn bytes(&self) -> u32 {
        self.bytes
    }

    /// The file was closed by the caller (the next piece starts a file,
    /// with the next name of the day).
    pub fn close(&mut self) {
        self.open = false;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn decimals() {
        assert_eq!(dec(b"4807.038", 3), Some(4_807_038));
        assert_eq!(dec(b"4807.0385", 3), Some(4_807_039));
        assert_eq!(dec(b"12", 2), Some(1200));
        assert_eq!(dec(b"-9.5", 1), Some(-95));
        assert_eq!(dec(b"0.", 2), Some(0));
        assert_eq!(dec(b"", 2), None);
        assert_eq!(dec(b".", 2), None);
        assert_eq!(dec(b"1.2.3", 2), None);
        assert_eq!(dec(b"1e3", 0), None);
        assert_eq!(dec(b"99999999999999999999", 0), None);
    }

    #[test]
    fn coordinates() {
        // 48 deg 07.038 min = 48.1173 deg.
        assert_eq!(coord(b"4807.038", b"N", 90, b'N', b'S'), Some(481_173_000));
        assert_eq!(
            coord(b"01131.000", b"W", 180, b'E', b'W'),
            Some(-115_166_667)
        );
        assert_eq!(coord(b"4807.038", b"X", 90, b'N', b'S'), None);
        assert_eq!(coord(b"4860.000", b"N", 90, b'N', b'S'), None);
        assert_eq!(coord(b"9100.000", b"N", 90, b'N', b'S'), None);
        assert_eq!(coord(b"9000.001", b"N", 90, b'N', b'S'), None);
        assert_eq!(
            coord(b"18000.000", b"E", 180, b'E', b'W'),
            Some(1_800_000_000)
        );
        assert_eq!(coord(b"807.0", b"N", 90, b'N', b'S'), None);
    }

    #[test]
    fn times_and_dates() {
        assert_eq!(
            time_of_day(b"123519"),
            Some((12 * 3600 + 35 * 60 + 19) * 1000)
        );
        assert_eq!(time_of_day(b"235959.999"), Some(86_399_999));
        assert_eq!(time_of_day(b"240000"), None);
        assert_eq!(time_of_day(b"126000"), None);
        assert_eq!(time_of_day(b"12:00"), None);
        assert_eq!(date(b"010170"), Some(days_from_civil(2070, 1, 1)));
        assert_eq!(date(b"010180"), Some(days_from_civil(1980, 1, 1)));
        assert_eq!(date(b"290224"), Some(days_from_civil(2024, 2, 29)));
        assert_eq!(date(b"290223"), None);
        assert_eq!(date(b"311126"), None);
        assert_eq!(date(b"001226"), None);
        assert_eq!(date(b"171326"), None);
    }
}
