//! SAME / EAS message framing and parsing (47 CFR 11.31).
//!
//! The ASCII header, after its preamble, has the form
//! `ZCZC-ORG-EEE-PSSCCC-PSSCCC...+TTTT-JJJHHMM-LLLLLLLL-` (11.31(c)):
//! - `ORG` is the three-character originator (e.g. `WXR`, `EAS`, `CIV`,
//!   `PEP`).
//! - `EEE` is the three-character event code (e.g. `TOR`, `SVR`, `RWT`).
//! - each `PSSCCC` is a six-digit location code: `P` a part-of-county
//!   digit, `SS` the state (FIPS), `CCC` the county (FIPS, `000` meaning
//!   the whole state); up to 31, separated by `-`.
//! - `+TTTT` is the valid time period `HHMM`, attached to the last
//!   location with a `+`.
//! - `JJJHHMM` is the issue time: Julian day of year `001`-`366` then the
//!   UTC hour and minute.
//! - `LLLLLLLL` is the up-to-eight-character station identifier, and a
//!   final `-` ends the header.
//!
//! The End Of Message code (11.31(a)(1)) is the four characters `NNNN`
//! after their own preamble.
//!
//! Written from the regulation only; no decoder's source read. Receive
//! only.

/// Up to 31 location codes in a header (11.31(c)).
pub const MAX_LOC: usize = 31;
/// The longest station identifier.
pub const STATION_MAX: usize = 8;

/// A six-digit location code `PSSCCC`.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Default)]
pub struct Location(pub u32);

impl Location {
    /// The part-of-county digit `P` (0 = the whole area).
    pub fn part(self) -> u8 {
        (self.0 / 100_000 % 10) as u8
    }

    /// The state FIPS `SS`.
    pub fn state(self) -> u16 {
        (self.0 / 1000 % 100) as u16
    }

    /// The county FIPS `CCC` (0 = every county of the state).
    pub fn county(self) -> u16 {
        (self.0 % 1000) as u16
    }

    /// True if an alert at this location covers the receiver's location
    /// `u`: the states must match, and either side's `000` county is a
    /// whole-state wildcard. The part-of-county digit is not used for the
    /// match (a county-wide alert reaches every part of it).
    pub fn covers(self, u: Location) -> bool {
        self.state() == u.state()
            && (self.county() == 0 || u.county() == 0 || self.county() == u.county())
    }
}

/// A parsed `ZCZC` header.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Header {
    pub org: [u8; 3],
    pub event: [u8; 3],
    pub locations: [Location; MAX_LOC],
    pub loc_count: u8,
    /// Valid time period in minutes (from `+TTTT`).
    pub purge_min: u16,
    /// Issue day of year, 1..=366 (`JJJ`).
    pub issue_day: u16,
    pub issue_hour: u8,
    pub issue_min: u8,
    pub station: [u8; STATION_MAX],
    pub station_len: u8,
}

impl Header {
    /// The location codes actually present.
    pub fn locs(&self) -> &[Location] {
        let n = (self.loc_count as usize).min(MAX_LOC);
        &self.locations[..n]
    }

    /// The station identifier bytes actually present.
    pub fn station(&self) -> &[u8] {
        let n = (self.station_len as usize).min(STATION_MAX);
        &self.station[..n]
    }

    /// The expiry time as `(day-of-year, hour, minute)`: the issue time
    /// plus the valid period, wrapping the day within a year of
    /// `year_days` (365 or 366). The caller supplies the year length
    /// because the header carries no year.
    pub fn expiry(&self, year_days: u16) -> (u16, u8, u8) {
        let total = self.issue_hour as u32 * 60 + self.issue_min as u32 + self.purge_min as u32;
        let add_days = total / (24 * 60);
        let rem = total % (24 * 60);
        let hour = (rem / 60) as u8;
        let min = (rem % 60) as u8;
        let yd = year_days.max(1) as u32;
        // Days of year are 1-based.
        let day0 = self.issue_day.max(1) as u32 - 1;
        let day = (day0 + add_days) % yd + 1;
        (day as u16, hour, min)
    }

    /// True if any of the header's locations covers one of the receiver's
    /// own `user` locations (see [`Location::covers`]). An empty `user`
    /// list means "no filter": always true.
    pub fn covers_any(&self, user: &[Location]) -> bool {
        user.is_empty()
            || self
                .locs()
                .iter()
                .any(|m| user.iter().any(|u| m.covers(*u)))
    }
}

/// A decoded SAME message.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Msg {
    Alert(Header),
    /// End Of Message (`NNNN`).
    Eom,
}

/// Parse the voted message bytes (everything after the preamble). The
/// header is read up to its terminating `-`; anything after it is ignored.
/// `None` if the bytes are neither a well-formed header nor `NNNN`.
pub fn parse(b: &[u8]) -> Option<Msg> {
    if b.len() >= 4 && &b[..4] == b"NNNN" {
        return Some(Msg::Eom);
    }
    Header::parse(b).map(Msg::Alert)
}

impl Header {
    /// Parse a `ZCZC...-` header. `None` on any structural fault.
    pub fn parse(b: &[u8]) -> Option<Header> {
        let mut c = Cursor { b, i: 0 };
        c.tag(b"ZCZC")?;
        c.dash()?;
        let org = c.triplet()?;
        c.dash()?;
        let event = c.triplet()?;
        c.dash()?;

        let mut locations = [Location::default(); MAX_LOC];
        let mut loc_count = 0usize;
        let purge_min;
        loop {
            if loc_count >= MAX_LOC {
                return None;
            }
            let code = c.digits6()?;
            locations[loc_count] = Location(code);
            loc_count += 1;
            match c.peek() {
                Some(b'-') => {
                    c.i += 1;
                }
                Some(b'+') => {
                    c.i += 1;
                    let (hh, mm) = c.hhmm()?;
                    purge_min = hh as u16 * 60 + mm as u16;
                    break;
                }
                _ => return None,
            }
        }
        c.dash()?;
        let (issue_day, issue_hour, issue_min) = c.jjjhhmm()?;
        c.dash()?;

        let mut station = [0u8; STATION_MAX];
        let mut station_len = 0usize;
        while let Some(ch) = c.peek() {
            if ch == b'-' {
                break;
            }
            if station_len >= STATION_MAX {
                return None;
            }
            // Printable ASCII only in the identifier.
            if !(0x20..0x7f).contains(&ch) {
                return None;
            }
            station[station_len] = ch;
            station_len += 1;
            c.i += 1;
        }
        // A station identifier is always present (11.31(c)). The final '-'
        // may be present or missing (a truncated copy); either is accepted
        // and anything after it is ignored.
        if station_len == 0 {
            return None;
        }

        Some(Header {
            org,
            event,
            locations,
            loc_count: loc_count as u8,
            purge_min,
            issue_day,
            issue_hour,
            issue_min,
            station,
            station_len: station_len as u8,
        })
    }
}

struct Cursor<'a> {
    b: &'a [u8],
    i: usize,
}

impl Cursor<'_> {
    fn peek(&self) -> Option<u8> {
        self.b.get(self.i).copied()
    }

    fn take(&mut self) -> Option<u8> {
        let v = self.peek()?;
        self.i += 1;
        Some(v)
    }

    fn tag(&mut self, t: &[u8]) -> Option<()> {
        if self.b.len() >= self.i + t.len() && &self.b[self.i..self.i + t.len()] == t {
            self.i += t.len();
            Some(())
        } else {
            None
        }
    }

    fn dash(&mut self) -> Option<()> {
        if self.take()? == b'-' {
            Some(())
        } else {
            None
        }
    }

    /// Three characters that are not a dash (ORG, EEE). The regulation uses
    /// upper-case letters; accept any printable non-dash so an unusual code
    /// still reads, and reject control bytes.
    fn triplet(&mut self) -> Option<[u8; 3]> {
        let mut t = [0u8; 3];
        for v in t.iter_mut() {
            let c = self.take()?;
            if c == b'-' || !(0x20..0x7f).contains(&c) {
                return None;
            }
            *v = c;
        }
        Some(t)
    }

    fn digit(&mut self) -> Option<u8> {
        let c = self.take()?;
        if c.is_ascii_digit() {
            Some(c - b'0')
        } else {
            None
        }
    }

    /// Six digits as one number 0..=999999.
    fn digits6(&mut self) -> Option<u32> {
        let mut n = 0u32;
        for _ in 0..6 {
            n = n * 10 + self.digit()? as u32;
        }
        Some(n)
    }

    /// `HHMM` (hours 0..=99 as the field allows; minutes 0..=59).
    fn hhmm(&mut self) -> Option<(u8, u8)> {
        let hh = self.digit()? * 10 + self.digit()?;
        let mm = self.digit()? * 10 + self.digit()?;
        if mm > 59 {
            return None;
        }
        Some((hh, mm))
    }

    /// `JJJHHMM`: day of year 1..=366, hour 0..=23, minute 0..=59.
    fn jjjhhmm(&mut self) -> Option<(u16, u8, u8)> {
        let day = self.digit()? as u16 * 100 + self.digit()? as u16 * 10 + self.digit()? as u16;
        if !(1..=366).contains(&day) {
            return None;
        }
        let hour = self.digit()? * 10 + self.digit()?;
        let min = self.digit()? * 10 + self.digit()?;
        if hour > 23 || min > 59 {
            return None;
        }
        Some((day, hour, min))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn hdr(s: &str) -> Header {
        Header::parse(s.as_bytes()).expect("parses")
    }

    #[test]
    fn parses_a_full_header() {
        let h = hdr("ZCZC-WXR-TOR-039173-139069+0030-1822115-KGRR/NWS-");
        assert_eq!(&h.org, b"WXR");
        assert_eq!(&h.event, b"TOR");
        assert_eq!(h.loc_count, 2);
        assert_eq!(h.locations[0], Location(39173));
        assert_eq!(h.locations[1], Location(139069));
        assert_eq!(h.purge_min, 30);
        assert_eq!(h.issue_day, 182);
        assert_eq!(h.issue_hour, 21);
        assert_eq!(h.issue_min, 15);
        assert_eq!(h.station(), b"KGRR/NWS");
    }

    #[test]
    fn location_fields_and_cover() {
        let l = Location(139069);
        assert_eq!(l.part(), 1);
        assert_eq!(l.state(), 39);
        assert_eq!(l.county(), 69);
        // Same county (part ignored).
        assert!(l.covers(Location(39069)));
        // Different county, same state: not covered.
        assert!(!l.covers(Location(39070)));
        // Whole-state alert covers any county of that state.
        assert!(Location(39000).covers(Location(39070)));
        // Different state: never.
        assert!(!Location(39069).covers(Location(26069)));
    }

    #[test]
    fn covers_any_and_empty_filter() {
        let h = hdr("ZCZC-WXR-TOR-039173-139069+0030-1822115-KGRR/NWS-");
        assert!(h.covers_any(&[])); // no filter
        assert!(h.covers_any(&[Location(39069)]));
        assert!(!h.covers_any(&[Location(12086)]));
        // Whole-state alert.
        let w = hdr("ZCZC-WXR-SVR-039000+0100-1822115-KGRR/NWS-");
        assert!(w.covers_any(&[Location(39151)]));
    }

    #[test]
    fn expiry_adds_and_wraps() {
        // 182 day, 21:15 + 0:30 = 21:45 same day.
        let h = hdr("ZCZC-WXR-TOR-039173+0030-1822115-KGRR/NWS-");
        assert_eq!(h.expiry(365), (182, 21, 45));
        // Crossing midnight.
        let h2 = hdr("ZCZC-WXR-TOR-039173+0100-1822330-KGRR/NWS-");
        assert_eq!(h2.expiry(365), (183, 0, 30));
        // Crossing the year end wraps to day 1.
        let h3 = hdr("ZCZC-WXR-TOR-039173+0200-3652330-KGRR/NWS-");
        assert_eq!(h3.expiry(365), (1, 1, 30));
    }

    #[test]
    fn parses_eom() {
        assert_eq!(parse(b"NNNN"), Some(Msg::Eom));
        assert_eq!(parse(b"NNNN----"), Some(Msg::Eom));
    }

    #[test]
    fn rejects_malformed() {
        assert!(Header::parse(b"XCZC-WXR-TOR-039173+0030-1822115-KGRR-").is_none());
        // Bad day of year.
        assert!(Header::parse(b"ZCZC-WXR-TOR-039173+0030-9992115-KGRR-").is_none());
        // Non-digit in a location.
        assert!(Header::parse(b"ZCZC-WXR-TOR-03A173+0030-1822115-KGRR-").is_none());
        // No station.
        assert!(Header::parse(b"ZCZC-WXR-TOR-039173+0030-1822115--").is_none());
        // Bad minute in the issue time.
        assert!(Header::parse(b"ZCZC-WXR-TOR-039173+0030-1822199-KGRR-").is_none());
        assert_eq!(parse(b"hello world"), None);
    }

    #[test]
    fn full_31_locations_and_missing_final_dash() {
        let mut s = String::from("ZCZC-WXR-TOR");
        for i in 0..31 {
            s.push_str(&format!("-{:06}", 39000 + i));
        }
        s.push_str("+0045-1822115-KGRR/NWS"); // no final dash
        let h = Header::parse(s.as_bytes()).expect("31 locations");
        assert_eq!(h.loc_count, 31);
        // A 32nd location must be rejected.
        let mut s2 = String::from("ZCZC-WXR-TOR");
        for i in 0..32 {
            s2.push_str(&format!("-{:06}", 39000 + i));
        }
        s2.push_str("+0045-1822115-KGRR-");
        assert!(Header::parse(s2.as_bytes()).is_none());
    }
}
