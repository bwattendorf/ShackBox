//! The cache record: the last good [`Weather`] in a fixed byte layout, so
//! the page can show the last forecast and its age with no network (and
//! after a restart). One file on the card (the firmware picks the name,
//! e.g. `\SHACKBOX\CONFIG\WEATHER.BIN`); always exactly [`SIZE`] bytes.
//!
//! Layout (little-endian; the full table is in docs/cloud/weather.md):
//! `SBWX`, version (1), 0, size (u16), then the fields in a fixed order,
//! then a CRC-32 (IEEE, as zip/PNG) of everything before it. Strings are
//! a length byte and their full fixed size. A missing number is stored as
//! a reserved value (`i16::MIN`, `u16::MAX`, `0xFF`, `u32::MAX`).
//!
//! Reading checks the magic, version, size and CRC, then every field
//! (string lengths and characters, counts, codes); anything wrong gives
//! `None`, never a half-read record. Another version gives `None` too:
//! the page then simply fetches again.

use crate::alerts::{Alert, Severity};
use crate::nws::{Obs, Period, Point};
use crate::store::{Pos, PosSrc, Weather, AL_N, FC_N};
use crate::swpc::{At, Day, Scales, SpaceWx, Xray};
use crate::text::Text;

pub const MAGIC: &[u8; 4] = b"SBWX";
pub const VERSION: u8 = 1;
/// The record's size in bytes (checked by a test against the writer).
pub const SIZE: usize = 3164;

/// CRC-32 (IEEE 802.3, reflected, as zip): `crc32(b"123456789")` is
/// 0xCBF43926. Bit by bit, not with a 1 KB table: the record is read and
/// written now and then, and the table would be RAM in the radio.
pub fn crc32(data: &[u8]) -> u32 {
    let mut c = !0u32;
    for &b in data {
        c ^= u32::from(b);
        for _ in 0..8 {
            c = if c & 1 != 0 {
                0xedb8_8320 ^ (c >> 1)
            } else {
                c >> 1
            };
        }
    }
    !c
}

struct W<'a> {
    b: &'a mut [u8],
    i: usize,
    ok: bool,
}

impl W<'_> {
    fn put(&mut self, s: &[u8]) {
        match self.b.get_mut(self.i..self.i + s.len()) {
            Some(d) => {
                d.copy_from_slice(s);
                self.i += s.len();
            }
            None => self.ok = false,
        }
    }
    fn u8(&mut self, v: u8) {
        self.put(&[v]);
    }
    fn u16(&mut self, v: u16) {
        self.put(&v.to_le_bytes());
    }
    fn u32(&mut self, v: u32) {
        self.put(&v.to_le_bytes());
    }
    fn i32(&mut self, v: i32) {
        self.put(&v.to_le_bytes());
    }
    fn oi16(&mut self, v: Option<i16>) {
        self.put(&v.unwrap_or(i16::MIN).to_le_bytes());
    }
    fn ou16(&mut self, v: Option<u16>) {
        self.u16(v.unwrap_or(u16::MAX));
    }
    fn ou8(&mut self, v: Option<u8>) {
        self.u8(v.unwrap_or(0xff));
    }
    fn ou32(&mut self, v: Option<u32>) {
        self.u32(v.unwrap_or(u32::MAX));
    }
    fn text<const N: usize>(&mut self, t: &Text<N>) {
        let (l, b) = t.raw();
        self.u8(l);
        self.put(b);
    }
    fn at16(&mut self, v: Option<At<u16>>) {
        self.u8(u8::from(v.is_some()));
        self.u16(v.map_or(0, |a| a.v));
        self.u32(v.map_or(0, |a| a.t));
    }
}

struct R<'a> {
    b: &'a [u8],
    i: usize,
}

impl R<'_> {
    fn take(&mut self, n: usize) -> Option<&[u8]> {
        let s = self.b.get(self.i..self.i + n)?;
        self.i += n;
        Some(s)
    }
    fn arr<const K: usize>(&mut self) -> Option<[u8; K]> {
        self.take(K)?.try_into().ok()
    }
    fn u8(&mut self) -> Option<u8> {
        Some(self.arr::<1>()?[0])
    }
    fn bool(&mut self) -> Option<bool> {
        match self.u8()? {
            0 => Some(false),
            1 => Some(true),
            _ => None,
        }
    }
    fn u16(&mut self) -> Option<u16> {
        Some(u16::from_le_bytes(self.arr()?))
    }
    fn u32(&mut self) -> Option<u32> {
        Some(u32::from_le_bytes(self.arr()?))
    }
    fn i32(&mut self) -> Option<i32> {
        Some(i32::from_le_bytes(self.arr()?))
    }
    fn oi16(&mut self) -> Option<Option<i16>> {
        let v = i16::from_le_bytes(self.arr()?);
        Some((v != i16::MIN).then_some(v))
    }
    fn ou16(&mut self) -> Option<Option<u16>> {
        let v = self.u16()?;
        Some((v != u16::MAX).then_some(v))
    }
    fn ou8(&mut self) -> Option<Option<u8>> {
        let v = self.u8()?;
        Some((v != 0xff).then_some(v))
    }
    fn ou32(&mut self) -> Option<Option<u32>> {
        let v = self.u32()?;
        Some((v != u32::MAX).then_some(v))
    }
    fn text<const N: usize>(&mut self) -> Option<Text<N>> {
        let l = self.u8()?;
        let b = self.take(N)?;
        Text::from_raw(l, b)
    }
    fn at16(&mut self) -> Option<Option<At<u16>>> {
        let have = self.bool()?;
        let v = self.u16()?;
        let t = self.u32()?;
        Some(have.then_some(At { v, t }))
    }
}

fn put_period(w: &mut W, p: &Period) {
    w.u32(p.start);
    w.u32(p.end);
    w.u8(u8::from(p.is_day));
    w.oi16(p.temp_c10);
    w.ou8(p.pop);
    w.ou16(p.wind_lo);
    w.ou16(p.wind_hi);
    w.ou16(p.wind_dir);
    w.text(&p.name);
    w.text(&p.short);
}

fn get_period(r: &mut R) -> Option<Period> {
    Some(Period {
        start: r.u32()?,
        end: r.u32()?,
        is_day: r.bool()?,
        temp_c10: r.oi16()?,
        pop: r.ou8()?,
        wind_lo: r.ou16()?,
        wind_hi: r.ou16()?,
        wind_dir: r.ou16()?,
        name: r.text()?,
        short: r.text()?,
    })
}

fn put_alert(w: &mut W, a: &Alert) {
    w.u8(a.severity as u8);
    w.u8(a.urgency);
    w.u8(a.certainty);
    w.u32(a.onset);
    w.u32(a.ends);
    w.u32(a.expires);
    w.text(&a.event);
    w.text(&a.headline);
}

fn get_alert(r: &mut R) -> Option<Alert> {
    let sev = r.u8()?;
    let urgency = r.u8()?;
    let certainty = r.u8()?;
    if sev > 4 || urgency > 4 || certainty > 4 {
        return None;
    }
    Some(Alert {
        severity: Severity::from_code(sev),
        urgency,
        certainty,
        onset: r.u32()?,
        ends: r.u32()?,
        expires: r.u32()?,
        event: r.text()?,
        headline: r.text()?,
    })
}

fn put_day(w: &mut W, d: &Day) {
    w.u32(d.t);
    for v in [d.r, d.s, d.g, d.r_minor_pct, d.r_major_pct, d.s_pct] {
        w.ou8(v);
    }
}

fn get_day(r: &mut R) -> Option<Day> {
    let t = r.u32()?;
    let d = Day {
        t,
        r: r.ou8()?,
        s: r.ou8()?,
        g: r.ou8()?,
        r_minor_pct: r.ou8()?,
        r_major_pct: r.ou8()?,
        s_pct: r.ou8()?,
    };
    let scale_ok = [d.r, d.s, d.g].iter().all(|v| v.is_none_or(|v| v <= 5));
    let pct_ok = [d.r_minor_pct, d.r_major_pct, d.s_pct]
        .iter()
        .all(|v| v.is_none_or(|v| v <= 100));
    (scale_ok && pct_ok).then_some(d)
}

/// Write `w` into `out` (at least [`SIZE`] bytes); the bytes written, or
/// `None` if `out` is too small.
pub fn save(wx: &Weather, out: &mut [u8]) -> Option<usize> {
    let out = out.get_mut(..SIZE)?;
    let mut w = W {
        b: out,
        i: 0,
        ok: true,
    };
    w.put(MAGIC);
    w.u8(VERSION);
    w.u8(0);
    w.u16(SIZE as u16);
    // Position.
    w.u8(wx.pos.map_or(0, |p| p.src as u8));
    w.i32(wx.pos.map_or(0, |p| p.lat_e6));
    w.i32(wx.pos.map_or(0, |p| p.lon_e6));
    // Point.
    let pt = wx.point.unwrap_or_default();
    w.u8(u8::from(wx.point.is_some()));
    w.text(&pt.office);
    w.u16(pt.grid_x);
    w.u16(pt.grid_y);
    w.text(&pt.forecast_url);
    w.text(&pt.hourly_url);
    w.text(&pt.stations_url);
    w.text(&pt.city);
    w.text(&pt.state);
    w.u32(wx.point_at);
    // Forecast.
    w.u32(wx.forecast.updated);
    w.u8(wx.forecast.n);
    for p in &wx.forecast.periods {
        put_period(&mut w, p);
    }
    w.u32(wx.forecast_at);
    w.text(&wx.station);
    // Current conditions.
    let o = wx.obs.unwrap_or_default();
    w.u8(u8::from(wx.obs.is_some()));
    w.u32(o.time);
    w.text(&o.station);
    w.text(&o.text);
    w.oi16(o.temp_c10);
    w.oi16(o.dew_c10);
    w.oi16(o.feels_c10);
    w.ou16(o.wind_dir);
    w.ou16(o.wind_kmh10);
    w.ou16(o.gust_kmh10);
    w.ou16(o.press_hpa10);
    w.ou8(o.rh);
    w.ou32(o.vis_m);
    w.u32(wx.obs_at);
    // Alerts.
    w.u8(wx.alerts.n);
    w.u16(wx.alerts.dropped);
    for a in &wx.alerts.list {
        put_alert(&mut w, a);
    }
    w.u32(wx.alerts_at);
    // Space weather.
    let s = &wx.space.solar;
    w.at16(s.sfi_x10);
    w.at16(s.ssn);
    w.at16(s.a);
    w.at16(s.kp_x100);
    w.u8(u8::from(s.xray.is_some()));
    w.u8(s.xray.map_or(0, |x| x.v.letter));
    w.u16(s.xray.map_or(0, |x| x.v.tenths));
    w.u32(s.xray.map_or(0, |x| x.t));
    w.u8(u8::from(wx.space.scales.is_some()));
    for d in &wx.space.scales.unwrap_or_default().days {
        put_day(&mut w, d);
    }
    w.u32(wx.space_at);
    let n = w.i;
    let crc = crc32(w.b.get(..n)?);
    w.u32(crc);
    (w.ok && w.i == SIZE).then_some(SIZE)
}

/// A whole record of this version: a reader at its first field.
fn open(b: &[u8]) -> Option<R<'_>> {
    let b = b.get(..SIZE)?;
    let (body, crc) = b.split_at(SIZE - 4);
    if crc32(body).to_le_bytes() != *crc {
        return None;
    }
    let mut r = R { b: body, i: 0 };
    if r.take(4)? != MAGIC || r.u8()? != VERSION || r.u8()? != 0 || usize::from(r.u16()?) != SIZE {
        return None;
    }
    Some(r)
}

/// The space weather's fields, the record's last before its CRC: their
/// size, and them with when they were fetched.
const SPACE_SIZE: usize = 4 * 7 + 8 + 1 + 4 * 10 + 4;

fn get_space(r: &mut R) -> Option<(SpaceWx, u32)> {
    let mut space = SpaceWx::default();
    let s = &mut space.solar;
    s.sfi_x10 = r.at16()?;
    s.ssn = r.at16()?;
    s.a = r.at16()?;
    s.kp_x100 = r.at16()?;
    let have_x = r.bool()?;
    let letter = r.u8()?;
    let tenths = r.u16()?;
    let t = r.u32()?;
    if have_x && !matches!(letter, b'A' | b'B' | b'C' | b'M' | b'X') {
        return None;
    }
    s.xray = have_x.then_some(At {
        v: Xray { letter, tenths },
        t,
    });
    let have_scales = r.bool()?;
    let mut sc = Scales::default();
    for d in sc.days.iter_mut() {
        *d = get_day(r)?;
    }
    space.scales = have_scales.then_some(sc);
    let at = r.u32()?;
    (r.i == r.b.len()).then_some((space, at))
}

/// Only a record's space weather and when it was fetched, for a caller
/// without the stack for a [`Weather`] (about 7 kB of it on the radio).
/// The record is checked whole by its CRC; the other fields are not read.
pub fn load_space(b: &[u8]) -> Option<(SpaceWx, u32)> {
    let mut r = open(b)?;
    r.i = r.b.len().checked_sub(SPACE_SIZE)?;
    get_space(&mut r)
}

/// Read a record; `None` unless it is whole, this version and every field
/// is sound.
pub fn load(b: &[u8]) -> Option<Weather> {
    let mut r = open(b)?;
    let mut wx = Weather::new();
    let src = r.u8()?;
    let (lat, lon) = (r.i32()?, r.i32()?);
    wx.pos = match src {
        0 => None,
        1 => Some(Pos {
            lat_e6: lat,
            lon_e6: lon,
            src: PosSrc::Gps,
        }),
        2 => Some(Pos {
            lat_e6: lat,
            lon_e6: lon,
            src: PosSrc::Grid,
        }),
        _ => return None,
    };
    let have_point = r.bool()?;
    let pt = Point {
        office: r.text()?,
        grid_x: r.u16()?,
        grid_y: r.u16()?,
        forecast_url: r.text()?,
        hourly_url: r.text()?,
        stations_url: r.text()?,
        city: r.text()?,
        state: r.text()?,
    };
    wx.point = have_point.then_some(pt);
    wx.point_at = r.u32()?;
    wx.forecast.updated = r.u32()?;
    let n = r.u8()?;
    if usize::from(n) > FC_N {
        return None;
    }
    wx.forecast.n = n;
    for slot in wx.forecast.periods.iter_mut() {
        *slot = get_period(&mut r)?;
    }
    wx.forecast_at = r.u32()?;
    wx.station = r.text()?;
    let have_obs = r.bool()?;
    let o = Obs {
        time: r.u32()?,
        station: r.text()?,
        text: r.text()?,
        temp_c10: r.oi16()?,
        dew_c10: r.oi16()?,
        feels_c10: r.oi16()?,
        wind_dir: r.ou16()?,
        wind_kmh10: r.ou16()?,
        gust_kmh10: r.ou16()?,
        press_hpa10: r.ou16()?,
        rh: r.ou8()?,
        vis_m: r.ou32()?,
    };
    wx.obs = have_obs.then_some(o);
    wx.obs_at = r.u32()?;
    let n = r.u8()?;
    if usize::from(n) > AL_N {
        return None;
    }
    wx.alerts.n = n;
    wx.alerts.dropped = r.u16()?;
    for slot in wx.alerts.list.iter_mut() {
        *slot = get_alert(&mut r)?;
    }
    wx.alerts_at = r.u32()?;
    (wx.space, wx.space_at) = get_space(&mut r)?;
    Some(wx)
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Space weather read alone is what the whole record gives, with every
    /// field set and with none; a changed byte anywhere gives neither.
    #[test]
    fn space_alone_is_the_records_own() {
        let mut wx = Weather::new();
        for full in [false, true] {
            if full {
                let at = |v| {
                    Some(At {
                        v,
                        t: 1_797_600_000 + u32::from(v),
                    })
                };
                wx.space.solar.sfi_x10 = at(1420);
                wx.space.solar.ssn = at(96);
                wx.space.solar.a = at(8);
                wx.space.solar.kp_x100 = at(233);
                let v = Xray {
                    letter: b'C',
                    tenths: 12,
                };
                wx.space.solar.xray = Some(At { v, t: 7 });
                let mut sc = Scales::default();
                for (i, d) in sc.days.iter_mut().enumerate() {
                    d.t = 100 + i as u32;
                    d.g = Some(i as u8);
                    d.s_pct = Some(10 * i as u8);
                }
                wx.space.scales = Some(sc);
                wx.space_at = 1_797_600_123;
            }
            let mut b = [0u8; SIZE];
            assert_eq!(save(&wx, &mut b), Some(SIZE));
            let whole = load(&b).unwrap();
            let (space, at) = load_space(&b).unwrap();
            assert_eq!(space, whole.space);
            assert_eq!(space, wx.space);
            assert_eq!(at, wx.space_at);
            for i in 0..SIZE {
                b[i] ^= 0x20;
                assert!(load(&b).is_none() && load_space(&b).is_none(), "byte {i}");
                b[i] ^= 0x20;
            }
            assert!(load_space(&b[..SIZE - 1]).is_none());
        }
    }
}
