//! The page's JSON feed (docs/HAMCLOCK_WEB.md):
//!
//! ```text
//! {"v":1,"now":5100,"utc":1797600000,
//!  "own":{"lat":41.500000,"lon":-73.000000,"grid":"FN31mm"},
//!  "radio":{"hz":14074000,"band":"20m","mode":"USB"},
//!  "solar":{"sfi":86.0,"sfi_t":1797544800,"ssn":30,"ssn_t":...,"a":5,"a_t":...,
//!           "kp":1.33,"kp_t":...,"xray":"B1.6","xray_t":...},
//!  "stations":[{"call":"K1ABC","lat":42.500000,"lon":-71.000000,"grid":"FN42",
//!    "fix":"grid","src":"FT8","mode":"FT8","band":"20m","khz":14075,"snr":-12,"age":30,"fade":100}, ...]}
//! ```
//!
//! `utc`, `own`, `radio` and `solar` (and each solar value) are left out
//! when unknown; a station's `grid`, `band`, `khz` and `snr` likewise.
//! `age` is seconds since heard on the `now` clock and `fade` the strength
//! to draw it with, percent ([`crate::fade`]); stations [`crate::fade::GONE`]
//! old or older are left out. The newest stations
//! come first; the list stops at the first one that does not fit, so what
//! is sent is always the newest ones and never half a record. Numbers are
//! written from integers.

use crate::band;
use crate::fade;
use crate::grid;
use crate::solar::Solar;
use crate::spots::{Spot, Spots};
use crate::SliceWriter;
use core::fmt::Write;

/// Feed format version.
pub const VERSION: u32 = 1;

/// The operator's position.
#[derive(Clone, Copy, Debug)]
pub struct Own<'a> {
    pub lat_e6: i32,
    pub lon_e6: i32,
    /// The locator to show; empty: worked out from the position.
    pub grid: &'a [u8],
}

/// What the radio is tuned to.
#[derive(Clone, Copy, Debug)]
pub struct Radio<'a> {
    pub hz: u32,
    /// `USB`, `FM`, `DV`...; letters, digits and `-` only, at most 8, else
    /// left out.
    pub mode: &'a [u8],
}

/// Everything above the station list.
#[derive(Clone, Copy, Debug, Default)]
pub struct Header<'a> {
    /// The clock the stations' `heard` times are on (seconds).
    pub now: u32,
    /// UTC, seconds since 1970, if the radio knows it.
    pub utc: Option<u32>,
    pub own: Option<Own<'a>>,
    pub radio: Option<Radio<'a>>,
    pub solar: Option<&'a Solar>,
}

/// A microdegree value as a decimal number with six places.
fn e6(w: &mut impl Write, v: i32) {
    let a = v.unsigned_abs();
    let _ = write!(
        w,
        "{}{}.{:06}",
        if v < 0 { "-" } else { "" },
        a / 1_000_000,
        a % 1_000_000
    );
}

/// A value in hundredths or tenths as a decimal number.
fn fixed(w: &mut impl Write, v: u16, places: u32) {
    let d = 10u16.pow(places);
    let _ = write!(w, "{}.{:0width$}", v / d, v % d, width = places as usize);
}

fn clean(t: &[u8]) -> Option<&str> {
    if t.is_empty() || t.len() > 8 || !t.iter().all(|c| c.is_ascii_alphanumeric() || *c == b'-') {
        return None;
    }
    core::str::from_utf8(t).ok()
}

fn head(w: &mut SliceWriter, h: &Header) {
    let _ = write!(w, "{{\"v\":{VERSION},\"now\":{}", h.now);
    if let Some(u) = h.utc {
        let _ = write!(w, ",\"utc\":{u}");
    }
    if let Some(o) = h.own {
        if (-90_000_000..=90_000_000).contains(&o.lat_e6)
            && (-180_000_000..=180_000_000).contains(&o.lon_e6)
        {
            let _ = w.write_str(",\"own\":{\"lat\":");
            e6(w, o.lat_e6);
            let _ = w.write_str(",\"lon\":");
            e6(w, o.lon_e6);
            let made = grid::from_pos(o.lat_e6, o.lon_e6);
            let g = if grid::valid(o.grid) {
                Some(o.grid)
            } else {
                made.as_ref().map(|g| &g[..])
            };
            if let Some(g) = g.and_then(|g| core::str::from_utf8(g).ok()) {
                let _ = write!(w, ",\"grid\":\"{g}\"");
            }
            let _ = w.write_str("}");
        }
    }
    if let Some(r) = h.radio {
        let _ = write!(w, ",\"radio\":{{\"hz\":{}", r.hz);
        if let Some(b) = band::of_hz(r.hz) {
            let _ = write!(w, ",\"band\":\"{b}\"");
        }
        if let Some(m) = clean(r.mode) {
            let _ = write!(w, ",\"mode\":\"{m}\"");
        }
        let _ = w.write_str("}");
    }
    if let Some(s) = h.solar.filter(|s| !s.is_empty()) {
        let _ = w.write_str(",\"solar\":{");
        let mut sep = "";
        if let Some(v) = s.sfi_x10 {
            let _ = write!(w, "\"sfi\":");
            fixed(w, v.v, 1);
            let _ = write!(w, ",\"sfi_t\":{}", v.t);
            sep = ",";
        }
        if let Some(v) = s.ssn {
            let _ = write!(w, "{sep}\"ssn\":{},\"ssn_t\":{}", v.v, v.t);
            sep = ",";
        }
        if let Some(v) = s.a {
            let _ = write!(w, "{sep}\"a\":{},\"a_t\":{}", v.v, v.t);
            sep = ",";
        }
        if let Some(v) = s.kp_x100 {
            let _ = write!(w, "{sep}\"kp\":");
            fixed(w, v.v, 2);
            let _ = write!(w, ",\"kp_t\":{}", v.t);
            sep = ",";
        }
        if let Some(v) = s.xray {
            let _ = write!(w, "{sep}\"xray\":\"{}", char::from(v.v.letter));
            fixed(w, v.v.tenths, 1);
            let _ = write!(w, "\",\"xray_t\":{}", v.t);
        }
        let _ = w.write_str("}");
    }
    let _ = w.write_str(",\"stations\":[");
}

fn txt(b: &[u8]) -> &str {
    core::str::from_utf8(b).unwrap_or("")
}

fn station(w: &mut SliceWriter, s: &Spot, age: u32, fade: u8) {
    // Calls, grids and modes hold only letters, digits, `/` and `-` (checked
    // when the spot was made), so they need no escaping.
    let _ = write!(w, "{{\"call\":\"{}\",\"lat\":", txt(s.call()));
    e6(w, s.lat_e6);
    let _ = w.write_str(",\"lon\":");
    e6(w, s.lon_e6);
    if !s.grid().is_empty() {
        let _ = write!(w, ",\"grid\":\"{}\"", txt(s.grid()));
    }
    let _ = write!(
        w,
        ",\"fix\":\"{}\",\"src\":\"{}\",\"mode\":\"{}\"",
        s.fix.name(),
        s.src.name(),
        txt(s.mode())
    );
    if s.khz != 0 {
        if let Some(b) = band::of_khz(s.khz) {
            let _ = write!(w, ",\"band\":\"{b}\"");
        }
        let _ = write!(w, ",\"khz\":{}", s.khz);
    }
    if let Some(snr) = s.snr {
        let _ = write!(w, ",\"snr\":{snr}");
    }
    let _ = write!(w, ",\"age\":{age},\"fade\":{fade}}}");
}

/// Longest head: every field at its widest.
const HEAD_MAX: usize = 512;
/// Longest station record.
const STATION_MAX: usize = 256;

/// Write the feed into `out`; returns the length, or 0 if not even the
/// head and an empty list fit.
pub fn feed_json<const N: usize>(h: &Header, spots: &Spots<N>, out: &mut [u8]) -> usize {
    const TAIL: &[u8] = b"]}";
    let mut hb = [0u8; HEAD_MAX];
    let mut hw = SliceWriter::new(&mut hb);
    head(&mut hw, h);
    if hw.full || hw.len + TAIL.len() > out.len() {
        return 0;
    }
    let hl = hw.len;
    out[..hl].copy_from_slice(&hb[..hl]);
    let mut w = SliceWriter::new(out);
    w.len = hl;
    let mut order = [0u16; N];
    let n = spots.newest_first(&mut order);
    let mut first = true;
    for &i in &order[..n] {
        let Some(s) = spots.get(usize::from(i)) else {
            continue;
        };
        let age = h.now.saturating_sub(s.heard);
        let Some(fade) = fade::percent(age) else {
            continue;
        };
        let mut sb = [0u8; STATION_MAX];
        let mut sw = SliceWriter::new(&mut sb);
        if !first {
            sw.put(b",");
        }
        station(&mut sw, s, age, fade);
        if sw.full || w.len + sw.len + TAIL.len() > w.buf.len() {
            break;
        }
        w.put(sw.as_bytes());
        first = false;
    }
    w.put(TAIL);
    w.len
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::solar::{At, Xray};
    use crate::spots::{Fix, Source};

    #[test]
    fn the_widest_head_and_station_fit_their_scratch() {
        let s = Solar {
            sfi_x10: Some(At {
                v: u16::MAX,
                t: u32::MAX,
            }),
            ssn: Some(At {
                v: u16::MAX,
                t: u32::MAX,
            }),
            a: Some(At {
                v: u16::MAX,
                t: u32::MAX,
            }),
            kp_x100: Some(At {
                v: u16::MAX,
                t: u32::MAX,
            }),
            xray: Some(At {
                v: Xray {
                    letter: b'X',
                    tenths: u16::MAX,
                },
                t: u32::MAX,
            }),
        };
        let h = Header {
            now: u32::MAX,
            utc: Some(u32::MAX),
            own: Some(Own {
                lat_e6: -90_000_000,
                lon_e6: -180_000_000,
                grid: b"FN31pr00",
            }),
            radio: Some(Radio {
                hz: 449_999_999,
                mode: b"ABCDEFGH",
            }),
            solar: Some(&s),
        };
        let mut hb = [0u8; HEAD_MAX];
        let mut hw = SliceWriter::new(&mut hb);
        head(&mut hw, &h);
        assert!(!hw.full && hw.len < HEAD_MAX, "{}", hw.len);
        let sp = Spot::at_pos(
            b"VE3/K1ABC/QR",
            -90_000_000,
            -180_000_000,
            Fix::Pos,
            Source::Wspr,
            0,
        )
        .unwrap()
        .with_mode(b"ABCDEFGH")
        .with_signal(449_999, Some(-128));
        let mut sb = [0u8; STATION_MAX];
        let mut sw = SliceWriter::new(&mut sb);
        sw.put(b",");
        station(&mut sw, &sp, u32::MAX, 100);
        assert!(!sw.full && sw.len < STATION_MAX, "{}", sw.len);
    }
}
