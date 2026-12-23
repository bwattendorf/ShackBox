//! Space weather from NOAA SWPC (services.swpc.noaa.gov): 10.7 cm solar
//! flux, planetary K and A index (read by the `hamclock` crate's readers,
//! reused here), and the NOAA space weather scales
//! (`products/noaa-scales.json`): R (radio blackouts, which is what HF
//! operators feel first), S (solar radiation storms) and G (geomagnetic
//! storms), now and as forecast for the next days.
//!
//! `noaa-scales.json` (read 2026-12-19): an object keyed `"-1"` (the day
//! before), `"0"` (now), `"1"`..`"3"` (today and the next two days, as
//! forecast). Each holds `DateStamp`, `TimeStamp`, and `R`, `S`, `G`
//! objects with `Scale` (a digit as a string, or null) and, in the
//! forecasts, `MinorProb` / `MajorProb` (R, percent as strings) and
//! `Prob` (S).

use crate::time::parse_date_time;
use hamclock::jscan::{Members, Val};
pub use hamclock::solar::{At, Solar, Xray};

/// Which SWPC file a body is.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum File {
    /// `products/noaa-planetary-k-index.json`
    KpJson,
    /// `json/f107_cm_flux.json`
    F107Json,
    /// `text/daily-geomagnetic-indices.txt` (planetary A)
    GeomagTxt,
    /// `products/noaa-scales.json`
    ScalesJson,
}

/// One day of the scales. `None` where SWPC gives null.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Day {
    /// UTC time of the entry's date and time stamp.
    pub t: u32,
    /// R, S, G scale 0..5.
    pub r: Option<u8>,
    pub s: Option<u8>,
    pub g: Option<u8>,
    /// Forecast chance of an R1-R2 (minor) and R3+ (major) blackout, and
    /// of an S1+ storm, percent.
    pub r_minor_pct: Option<u8>,
    pub r_major_pct: Option<u8>,
    pub s_pct: Option<u8>,
}

/// The scales: [0] now, [1..4] today, tomorrow and the day after.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Scales {
    pub days: [Day; 4],
}

impl Scales {
    pub fn now(&self) -> &Day {
        &self.days[0]
    }

    /// When this was issued (the "now" entry's time).
    pub fn t(&self) -> u32 {
        self.days[0].t
    }
}

fn small(v: Option<Val>, max: i64) -> Option<u8> {
    v.filter(|v| *v != Val::Null)
        .and_then(|v| v.scaled(0))
        .filter(|n| (0..=max).contains(n))
        .and_then(|n| u8::try_from(n).ok())
}

fn day(o: &[u8]) -> Option<Day> {
    let date = Members::get(o, b"DateStamp").and_then(Val::str)?;
    let time = Members::get(o, b"TimeStamp")
        .and_then(Val::str)
        .unwrap_or(b"");
    let t = parse_date_time(date, time)?;
    let sub = |k: &[u8]| match Members::get(o, k) {
        Some(Val::Obj(x)) => Some(x),
        _ => None,
    };
    let (r, s, g) = (sub(b"R"), sub(b"S"), sub(b"G"));
    let f = |x: Option<&[u8]>, k: &[u8], max| x.and_then(|x| small(Members::get(x, k), max));
    Some(Day {
        t,
        r: f(r, b"Scale", 5),
        s: f(s, b"Scale", 5),
        g: f(g, b"Scale", 5),
        r_minor_pct: f(r, b"MinorProb", 100),
        r_major_pct: f(r, b"MajorProb", 100),
        s_pct: f(s, b"Prob", 100),
    })
}

/// Read `noaa-scales.json`. `None` if it is not that file or the "now"
/// entry cannot be read; a missing forecast day is left at default.
pub fn scales_json(text: &[u8]) -> Option<Scales> {
    let mut out = Scales::default();
    let mut have_now = false;
    let mut m = Members::new(text);
    for (k, v) in m.by_ref() {
        let i = match k {
            b"0" => 0,
            b"1" => 1,
            b"2" => 2,
            b"3" => 3,
            _ => continue,
        };
        let Val::Obj(o) = v else { return None };
        let d = day(o)?;
        if let Some(slot) = out.days.get_mut(i) {
            *slot = d;
        }
        have_now |= i == 0;
    }
    (!m.failed && have_now).then_some(out)
}

/// Space weather as known: the solar numbers and the scales.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SpaceWx {
    pub solar: Solar,
    pub scales: Option<Scales>,
}

impl SpaceWx {
    pub const fn new() -> Self {
        SpaceWx {
            solar: Solar::new(),
            scales: None,
        }
    }

    /// Read one whole file and keep what is newer. False if it does not
    /// read (what was known stays).
    pub fn take(&mut self, file: File, body: &[u8]) -> bool {
        let solar = match file {
            File::KpJson => hamclock::solar::kp_json(body),
            File::F107Json => hamclock::solar::f107_json(body),
            File::GeomagTxt => hamclock::solar::daily_geomag_txt(body),
            File::ScalesJson => {
                let Some(s) = scales_json(body) else {
                    return false;
                };
                if self.scales.is_none_or(|old| s.t() >= old.t()) {
                    self.scales = Some(s);
                }
                return true;
            }
        };
        match solar {
            Some(s) => {
                self.solar.merge(&s);
                true
            }
            None => false,
        }
    }

    /// The oldest time among the values the page shows (flux, Kp, A,
    /// scales); 0 if any of them is missing.
    pub fn oldest(&self) -> u32 {
        let ts = [
            self.solar.sfi_x10.map(|a| a.t),
            self.solar.kp_x100.map(|a| a.t),
            self.solar.a.map(|a| a.t),
            self.scales.map(|s| s.t()),
        ];
        ts.iter()
            .try_fold(u32::MAX, |m, t| t.map(|t| m.min(t)))
            .unwrap_or(0)
    }
}
