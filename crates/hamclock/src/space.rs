//! The page's solar and propagation panel (`GET /hamclock/space.json`, see
//! docs/HAMCLOCK_ENDPOINTS.md): the 10.7 cm flux, planetary K and A, the
//! X-ray class and sunspot number, NOAA's R/S/G scales now and for the
//! next days, how old it all is and where it came from, and the band
//! conditions table ([`crate::bands`], an estimate, plus what was heard).
//!
//! ```text
//! {"v":1,"utc":1797600000,"src":"NOAA SWPC","ok":true,"fetched":1797590000,"age":10000,
//!  "sfi":142.0,"sfi_t":...,"kp":2.33,"kp_t":...,"a":8,"a_t":...,"ssn":96,"ssn_t":...,
//!  "xray":"C1.2","xray_t":...,
//!  "scales":{"t":...,"r":0,"s":0,"g":0,"days":[{"t":...,"r_minor":35,"r_major":5,"s":5,"g":1},...]},
//!  "bands":{"kind":"estimate","basis":"sfi kp a r g","window":1800,
//!    "groups":[{"band":"160-80m","day":"poor","night":"good","heard":0},...]}}
//! ```
//!
//! With nothing known, `"ok":false` with `"why"` (a code) and `"why_text"`
//! say why, and the band rows read `"unknown"`. A value older than the
//! limits below is still shown (the page marks it old) but not used for
//! the estimate. Numbers are written from integers; always whole JSON (a
//! buffer too small gives 0, never half a document).

use crate::bands::{self, Heard, Inputs, GROUPS};
use crate::jstr;
use crate::solar::{At, Solar};
use crate::SliceWriter;
use core::fmt::Write;

/// Flux older than this (seconds) is not used for the estimate.
pub const SFI_MAX_AGE: u32 = 3 * 86_400;
/// K, A and the scales older than this are not used for the estimate.
pub const GEO_MAX_AGE: u32 = 86_400;
/// Data fetched longer ago than this is reported stale.
pub const STALE_AFTER: u32 = 12 * 3600;

/// The scales now: R, S, G 0..5.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ScalesNow {
    pub t: u32,
    pub r: Option<u8>,
    pub s: Option<u8>,
    pub g: Option<u8>,
}

/// One forecast day of the scales.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ScaleDay {
    pub t: u32,
    /// Chance of an R1-R2 and an R3+ blackout, and of an S1+ storm, %.
    pub r_minor_pct: Option<u8>,
    pub r_major_pct: Option<u8>,
    pub s_pct: Option<u8>,
    /// Expected G scale.
    pub g: Option<u8>,
}

/// Why there is no (fresh) space weather. Codes go in the JSON as `why`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum NoData {
    /// No weather record yet (never fetched, or none on the card).
    NoRecord = 1,
    WifiOff = 2,
    NotJoined = 3,
    NoInternet = 4,
    RateLimited = 5,
    Refused = 6,
    ParseError = 7,
    /// Fetched long ago (page not opened on Wi-Fi, background fetch OFF).
    Stale = 8,
    /// Nothing wrong found: the first fetch is due.
    Waiting = 9,
}

impl NoData {
    pub fn text(self) -> &'static str {
        match self {
            NoData::NoRecord => "No space weather fetched yet",
            NoData::WifiOff => "Wi-Fi is off",
            NoData::NotJoined => "Wi-Fi is not joined to a network",
            NoData::NoInternet => "No internet through this Wi-Fi",
            NoData::RateLimited => "NOAA busy (rate limit), will retry",
            NoData::Refused => "NOAA refused the request",
            NoData::ParseError => "NOAA answer could not be read",
            NoData::Stale => "Space weather is old: open the WEATHER page on Wi-Fi to refresh",
            NoData::Waiting => "Getting space weather",
        }
    }
}

/// Everything the panel shows.
#[derive(Clone, Copy, Debug, Default)]
pub struct Space {
    pub solar: Solar,
    pub scales: Option<ScalesNow>,
    pub days: [Option<ScaleDay>; 3],
    /// When the space weather was last fetched (UTC), if ever.
    pub fetched: Option<u32>,
    /// What the network side says is wrong, if anything (shown only when
    /// nothing is known or it is stale).
    pub problem: Option<NoData>,
}

impl Space {
    fn has_any(&self) -> bool {
        !self.solar.is_empty() || self.scales.is_some()
    }

    /// The estimate's inputs at `utc` (0: unknown, ages not checked).
    pub fn inputs(&self, utc: u32) -> Inputs {
        let fresh = |t: u32, max: u32| utc == 0 || utc.saturating_sub(t) <= max;
        let v = |a: Option<At<u16>>, max| a.filter(|a| fresh(a.t, max)).map(|a| a.v);
        let sc = self.scales.filter(|s| fresh(s.t, GEO_MAX_AGE));
        Inputs {
            sfi_x10: v(self.solar.sfi_x10, SFI_MAX_AGE),
            kp_x100: v(self.solar.kp_x100, GEO_MAX_AGE),
            a: v(self.solar.a, GEO_MAX_AGE),
            r: sc.and_then(|s| s.r),
            g: sc.and_then(|s| s.g),
        }
    }

    /// The reason to show, or `None` when the data is there and fresh.
    pub fn why(&self, utc: u32) -> Option<NoData> {
        if !self.has_any() {
            return Some(self.problem.unwrap_or(if self.fetched.is_some() {
                NoData::ParseError
            } else {
                NoData::NoRecord
            }));
        }
        // SWPC files handed over since (a browser's, the card's) count too:
        // Kp and the X-ray class are the values with a time of the day.
        let files = [
            self.solar.kp_x100.map(|v| v.t),
            self.solar.xray.map(|v| v.t),
        ];
        let last = files.into_iter().flatten().chain(self.fetched).max();
        let stale = match (self.fetched.and(last), utc) {
            (Some(f), u) if u != 0 => u.saturating_sub(f) > STALE_AFTER,
            _ => false,
        };
        stale.then(|| self.problem.unwrap_or(NoData::Stale))
    }
}

fn fixed(w: &mut impl Write, v: u16, places: u32) {
    let d = 10u16.pow(places);
    let _ = write!(w, "{}.{:0width$}", v / d, v % d, width = places as usize);
}

fn opt(w: &mut impl Write, k: &str, v: Option<u8>) {
    if let Some(v) = v {
        let _ = write!(w, ",\"{k}\":{v}");
    }
}

fn body(w: &mut SliceWriter, sp: &Space, heard: &[Heard; GROUPS.len()], utc: u32) {
    let _ = w.write_str("{\"v\":1");
    if utc != 0 {
        let _ = write!(w, ",\"utc\":{utc}");
    }
    let _ = write!(w, ",\"src\":\"NOAA SWPC\",\"ok\":{}", sp.has_any());
    if let Some(f) = sp.fetched {
        let _ = write!(w, ",\"fetched\":{f}");
        if utc != 0 {
            let _ = write!(w, ",\"age\":{}", utc.saturating_sub(f));
        }
    }
    if let Some(why) = sp.why(utc) {
        let _ = write!(w, ",\"why\":{},\"why_text\":", why as u8);
        jstr::write(w, why.text().as_bytes());
    }
    let s = &sp.solar;
    if let Some(v) = s.sfi_x10 {
        let _ = w.write_str(",\"sfi\":");
        fixed(w, v.v, 1);
        let _ = write!(w, ",\"sfi_t\":{}", v.t);
    }
    if let Some(v) = s.kp_x100 {
        let _ = w.write_str(",\"kp\":");
        fixed(w, v.v, 2);
        let _ = write!(w, ",\"kp_t\":{}", v.t);
    }
    if let Some(v) = s.a {
        let _ = write!(w, ",\"a\":{},\"a_t\":{}", v.v, v.t);
    }
    if let Some(v) = s.ssn {
        let _ = write!(w, ",\"ssn\":{},\"ssn_t\":{}", v.v, v.t);
    }
    if let Some(v) = s.xray {
        let _ = write!(w, ",\"xray\":\"{}", char::from(v.v.letter));
        fixed(w, v.v.tenths, 1);
        let _ = write!(w, "\",\"xray_t\":{}", v.t);
    }
    if let Some(n) = sp.scales {
        let _ = write!(w, ",\"scales\":{{\"t\":{}", n.t);
        opt(w, "r", n.r);
        opt(w, "s", n.s);
        opt(w, "g", n.g);
        let _ = w.write_str(",\"days\":[");
        let mut sep = "";
        for d in sp.days.iter().flatten() {
            let _ = write!(w, "{sep}{{\"t\":{}", d.t);
            opt(w, "r_minor", d.r_minor_pct);
            opt(w, "r_major", d.r_major_pct);
            opt(w, "s", d.s_pct);
            opt(w, "g", d.g);
            let _ = w.write_str("}");
            sep = ",";
        }
        let _ = w.write_str("]}");
    }
    let inp = sp.inputs(utc);
    let _ = w.write_str(",\"bands\":{\"kind\":\"estimate\",\"basis\":\"");
    let mut sep = "";
    for (k, on) in [
        ("sfi", inp.sfi_x10.is_some()),
        ("kp", inp.kp_x100.is_some()),
        ("a", inp.a.is_some()),
        ("r", inp.r.is_some()),
        ("g", inp.g.is_some()),
    ] {
        if on {
            let _ = write!(w, "{sep}{k}");
            sep = " ";
        }
    }
    let _ = write!(w, "\",\"window\":{},\"groups\":[", bands::HEARD_WINDOW);
    for (i, (g, h)) in GROUPS.iter().zip(heard).enumerate() {
        let (d, n) =
            bands::estimate(g, &inp).map_or(("unknown", "unknown"), |(d, n)| (d.name(), n.name()));
        let _ = write!(
            w,
            "{}{{\"band\":\"{}\",\"day\":\"{d}\",\"night\":\"{n}\",\"heard\":{}",
            if i == 0 { "" } else { "," },
            g.name,
            h.count
        );
        if let Some(a) = h.newest_age {
            let _ = write!(w, ",\"heard_age\":{a}");
        }
        let _ = w.write_str("}");
    }
    let _ = w.write_str("]}}");
}

/// The panel document into `out`; its length, or 0 if it does not fit
/// whole (1 KB is always enough, see the tests).
pub fn space_json(sp: &Space, heard: &[Heard; GROUPS.len()], utc: u32, out: &mut [u8]) -> usize {
    let mut w = SliceWriter::new(out);
    body(&mut w, sp, heard, utc);
    if w.full {
        0
    } else {
        w.len
    }
}

/// The most the panel can take, for the caller's buffer.
pub const MAX_LEN: usize = 1536;
