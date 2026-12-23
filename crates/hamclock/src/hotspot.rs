//! Who is live on ShackBox's built-in hotspot, for the HamClock page's
//! hotspot list and map (`GET /hamclock/hotspot.json`, see
//! docs/HAMCLOCK_ENDPOINTS.md):
//!
//! ```text
//! {"v":1,"now":5000,"on":true,"mode":"DMR","tg":91,
//!  "callers":[{"call":"K1ABC","mode":"DMR","dir":"net","tg":3100,
//!    "lat":42.500000,"lon":-71.000000,"grid":"FN42","fix":"grid","approx":true,
//!    "age":12,"fade":100}, ...]}
//! ```
//!
//! One entry per call (a new over from the same call replaces it), the
//! oldest given up when full. A caller's place is optional: a position it
//! sent (`pos`, exact), the middle of a grid it sent (`grid`), or its
//! call prefix's point (`prefix`); `approx` is true for the last two. With
//! no place the caller is listed but not drawn. Callers [`fade::GONE`] old
//! are left out; the newest come first and the list stops at the first one
//! that does not fit, so the output is always whole JSON.

use crate::fade;
use crate::grid;
use crate::jstr;
use crate::spots::{Fix, MAX_CALL, MAX_MODE};
use crate::SliceWriter;
use core::fmt::Write;

/// Longest room or reflector name kept (`REF001 C`, `M17-XXX C`,
/// `America-Link`).
pub const MAX_ROOM: usize = 16;

/// Which side the over came from.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Dir {
    /// From a radio on RF, heard by the 705.
    Rf,
    /// From the network (reflector, talk group, room).
    Net,
}

impl Dir {
    pub fn name(self) -> &'static str {
        match self {
            Dir::Rf => "rf",
            Dir::Net => "net",
        }
    }
}

/// A talk group, or a room / reflector by name, or none.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Target {
    None,
    /// DMR talk group, YSF/P25/NXDN numbered room.
    Tg(u32),
    /// A named room or reflector module.
    Room([u8; MAX_ROOM], u8),
}

fn room_ok(c: u8) -> bool {
    c.is_ascii_alphanumeric() || matches!(c, b' ' | b'-' | b'_' | b'.' | b'/' | b'#')
}

impl Target {
    /// A named room: 1-16 of letters, digits, space and `-_./#`; `None`
    /// otherwise.
    pub fn room(name: &[u8]) -> Option<Target> {
        if name.is_empty() || name.len() > MAX_ROOM || !name.iter().all(|&c| room_ok(c)) {
            return None;
        }
        let mut b = [0u8; MAX_ROOM];
        b[..name.len()].copy_from_slice(name);
        Some(Target::Room(b, name.len() as u8))
    }

    fn write(&self, w: &mut impl Write) {
        match self {
            Target::None => {}
            Target::Tg(n) => {
                let _ = write!(w, ",\"tg\":{n}");
            }
            Target::Room(b, n) => {
                let _ = w.write_str(",\"room\":");
                jstr::write(w, b.get(..usize::from(*n)).unwrap_or(&[]));
            }
        }
    }
}

/// Where a caller is.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Place {
    pub lat_e6: i32,
    pub lon_e6: i32,
    pub fix: Fix,
    grid: [u8; 8],
    grid_len: u8,
}

impl Place {
    /// The middle of a locator (2-8 characters).
    pub fn grid(g: &[u8]) -> Option<Place> {
        let (lat_e6, lon_e6) = grid::centre(g)?;
        let mut b = [0u8; 8];
        for (i, (d, s)) in b.iter_mut().zip(g).enumerate() {
            *d = if i < 2 {
                s.to_ascii_uppercase()
            } else {
                s.to_ascii_lowercase()
            };
        }
        Some(Place {
            lat_e6,
            lon_e6,
            fix: Fix::Grid,
            grid: b,
            grid_len: g.len() as u8,
        })
    }

    /// A sent position (`Fix::Pos`, its grid worked out) or a prefix's
    /// point (`Fix::Prefix`).
    pub fn at(lat_e6: i32, lon_e6: i32, fix: Fix) -> Option<Place> {
        if !(-90_000_000..=90_000_000).contains(&lat_e6)
            || !(-180_000_000..=180_000_000).contains(&lon_e6)
        {
            return None;
        }
        let mut p = Place {
            lat_e6,
            lon_e6,
            fix,
            grid: [0; 8],
            grid_len: 0,
        };
        match fix {
            Fix::Grid => return None,
            Fix::Pos => {
                let g = grid::from_pos(lat_e6, lon_e6)?;
                p.grid[..6].copy_from_slice(&g);
                p.grid_len = 6;
            }
            Fix::Prefix => {}
        }
        Some(p)
    }

    pub fn grid_text(&self) -> &[u8] {
        self.grid.get(..usize::from(self.grid_len)).unwrap_or(&[])
    }
}

/// One caller.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Caller {
    call: [u8; MAX_CALL],
    call_len: u8,
    mode: [u8; MAX_MODE],
    mode_len: u8,
    pub dir: Dir,
    pub target: Target,
    pub place: Option<Place>,
    /// When last heard, on the caller's seconds clock.
    pub heard: u32,
}

impl Caller {
    /// `call`: 1-12 of letters, digits, `/`, `-` (raised to upper case);
    /// `mode`: 1-8 of letters, digits, `-` (`DMR`, `YSF`, `D-STAR`, `M17`,
    /// `P25`, `NXDN`). `None` for either not valid.
    pub fn new(
        call: &[u8],
        mode: &[u8],
        dir: Dir,
        target: Target,
        place: Option<Place>,
        heard: u32,
    ) -> Option<Caller> {
        let call_ok = |c: &u8| c.is_ascii_alphanumeric() || *c == b'/' || *c == b'-';
        let mode_ok = |c: &u8| c.is_ascii_alphanumeric() || *c == b'-';
        if call.is_empty() || call.len() > MAX_CALL || !call.iter().all(call_ok) {
            return None;
        }
        if mode.is_empty() || mode.len() > MAX_MODE || !mode.iter().all(mode_ok) {
            return None;
        }
        let mut c = [0u8; MAX_CALL];
        for (d, s) in c.iter_mut().zip(call) {
            *d = s.to_ascii_uppercase();
        }
        let mut m = [0u8; MAX_MODE];
        m[..mode.len()].copy_from_slice(mode);
        Some(Caller {
            call: c,
            call_len: call.len() as u8,
            mode: m,
            mode_len: mode.len() as u8,
            dir,
            target,
            place,
            heard,
        })
    }

    pub fn call(&self) -> &[u8] {
        self.call.get(..usize::from(self.call_len)).unwrap_or(&[])
    }

    pub fn mode(&self) -> &[u8] {
        self.mode.get(..usize::from(self.mode_len)).unwrap_or(&[])
    }
}

/// Up to `N` callers.
pub struct Callers<const N: usize> {
    c: [Option<Caller>; N],
}

impl<const N: usize> Default for Callers<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> Callers<N> {
    pub const fn new() -> Self {
        Callers { c: [None; N] }
    }

    pub fn clear(&mut self) {
        self.c = [None; N];
    }

    pub fn len(&self) -> usize {
        self.c.iter().flatten().count()
    }

    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }

    /// Add an over. The same call replaces its entry (unless older than the
    /// one kept; a new over without a place keeps the place already
    /// known); else a free slot; else the oldest is given up.
    pub fn add(&mut self, mut c: Caller) {
        if let Some(e) = self.c.iter_mut().flatten().find(|e| e.call() == c.call()) {
            if c.heard >= e.heard {
                if c.place.is_none() {
                    c.place = e.place;
                }
                *e = c;
            }
            return;
        }
        if let Some(e) = self.c.iter_mut().find(|e| e.is_none()) {
            *e = Some(c);
            return;
        }
        if let Some(e) = self.c.iter_mut().flatten().min_by_key(|e| e.heard) {
            if c.heard >= e.heard {
                *e = c;
            }
        }
    }

    /// Forget callers heard more than `max_age` seconds before `now`.
    pub fn expire(&mut self, now: u32, max_age: u32) {
        for e in self.c.iter_mut() {
            if e.is_some_and(|c| now.saturating_sub(c.heard) > max_age) {
                *e = None;
            }
        }
    }

    /// The entries newest first (stable for equal times).
    fn newest_first<'a>(&'a self, out: &mut [Option<&'a Caller>; N]) -> usize {
        let mut n = 0;
        for c in self.c.iter().flatten() {
            if let Some(slot) = out.get_mut(n) {
                *slot = Some(c);
                n += 1;
            }
        }
        let heard = |x: &Option<&Caller>| x.map_or(0, |c| c.heard);
        for k in 1..n {
            let mut j = k;
            while j > 0 && heard(&out[j]) > heard(&out[j - 1]) {
                out.swap(j, j - 1);
                j -= 1;
            }
        }
        n
    }
}

/// The hotspot's own state for the head of the document.
#[derive(Clone, Copy, Debug)]
pub struct Head<'a> {
    /// The seconds clock the callers' times are on.
    pub now: u32,
    /// Running or not.
    pub on: bool,
    /// The network mode (`DMR`, `YSF`...); empty or odd text is left out.
    pub mode: &'a [u8],
    /// Where it is linked.
    pub target: Target,
}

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

fn txt(b: &[u8]) -> &str {
    core::str::from_utf8(b).unwrap_or("")
}

fn caller(w: &mut SliceWriter, c: &Caller, age: u32, fade: u8) {
    // Call and mode were checked when the caller was made: no escaping.
    let _ = write!(
        w,
        "{{\"call\":\"{}\",\"mode\":\"{}\",\"dir\":\"{}\"",
        txt(c.call()),
        txt(c.mode()),
        c.dir.name()
    );
    c.target.write(w);
    if let Some(p) = c.place {
        let _ = w.write_str(",\"lat\":");
        e6(w, p.lat_e6);
        let _ = w.write_str(",\"lon\":");
        e6(w, p.lon_e6);
        if !p.grid_text().is_empty() {
            let _ = write!(w, ",\"grid\":\"{}\"", txt(p.grid_text()));
        }
        let _ = write!(
            w,
            ",\"fix\":\"{}\",\"approx\":{}",
            p.fix.name(),
            p.fix != Fix::Pos
        );
    }
    let _ = write!(w, ",\"age\":{age},\"fade\":{fade}}}");
}

/// Longest head and caller record.
const HEAD_MAX: usize = 160;
const CALLER_MAX: usize = 256;

/// Write the hotspot document into `out`; returns its length, or 0 if not
/// even the head and an empty list fit.
pub fn hotspot_json<const N: usize>(h: &Head, t: &Callers<N>, out: &mut [u8]) -> usize {
    const TAIL: &[u8] = b"]}";
    let mut hb = [0u8; HEAD_MAX];
    let mut hw = SliceWriter::new(&mut hb);
    let _ = write!(hw, "{{\"v\":1,\"now\":{},\"on\":{}", h.now, h.on);
    let m = h.mode;
    if !m.is_empty()
        && m.len() <= MAX_MODE
        && m.iter().all(|c| c.is_ascii_alphanumeric() || *c == b'-')
    {
        let _ = write!(hw, ",\"mode\":\"{}\"", txt(m));
    }
    h.target.write(&mut hw);
    let _ = hw.write_str(",\"callers\":[");
    if hw.full || hw.len + TAIL.len() > out.len() {
        return 0;
    }
    let hl = hw.len;
    let mut w = SliceWriter::new(out);
    w.put(hw.as_bytes());
    debug_assert_eq!(w.len, hl);
    let mut order: [Option<&Caller>; N] = [None; N];
    let n = t.newest_first(&mut order);
    let mut first = true;
    for c in order.iter().take(n).flatten() {
        let age = h.now.saturating_sub(c.heard);
        let Some(f) = fade::percent(age) else {
            continue;
        };
        let mut cb = [0u8; CALLER_MAX];
        let mut cw = SliceWriter::new(&mut cb);
        if !first {
            cw.put(b",");
        }
        caller(&mut cw, c, age, f);
        if cw.full || w.len + cw.len + TAIL.len() > w.buf.len() {
            break;
        }
        w.put(cw.as_bytes());
        first = false;
    }
    w.put(TAIL);
    w.len
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn widest_records_fit_their_scratch() {
        let p = Place::at(-90_000_000, -180_000_000, Fix::Pos).unwrap();
        let room = Target::room(b"################").unwrap();
        let c = Caller::new(b"VE3/K1ABC/QR", b"ABCDEFGH", Dir::Net, room, Some(p), 0).unwrap();
        let mut cb = [0u8; CALLER_MAX];
        let mut cw = SliceWriter::new(&mut cb);
        cw.put(b",");
        caller(&mut cw, &c, u32::MAX, 100);
        assert!(!cw.full, "{}", cw.len);
        let t: Callers<1> = Callers::new();
        let h = Head {
            now: u32::MAX,
            on: false,
            mode: b"ABCDEFGH",
            target: room,
        };
        let mut o = [0u8; HEAD_MAX + 2];
        assert!(hotspot_json(&h, &t, &mut o) > 0);
    }

    #[test]
    fn rooms_and_callers_are_checked() {
        assert!(Target::room(b"").is_none());
        assert!(Target::room(b"a\"b").is_none());
        assert!(Target::room(b"12345678901234567").is_none());
        assert!(Target::room(b"REF001 C").is_some());
        assert!(Caller::new(b"", b"DMR", Dir::Rf, Target::None, None, 0).is_none());
        assert!(Caller::new(b"K1ABC", b"", Dir::Rf, Target::None, None, 0).is_none());
        assert!(Caller::new(b"K1ABC", b"bad mode", Dir::Rf, Target::None, None, 0).is_none());
        assert!(Place::at(0, 181_000_000, Fix::Pos).is_none());
        assert!(Place::at(0, 0, Fix::Grid).is_none());
        assert!(Place::grid(b"ZZ99").is_none());
        assert_eq!(Place::grid(b"fn42AB").unwrap().grid_text(), b"FN42ab");
    }
}
