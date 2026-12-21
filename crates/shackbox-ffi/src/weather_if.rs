//! C interface for the WEATHER page (see `include/shackbox_weather.h` and
//! the `weather` crate). No network code: the firmware asks
//! `sbx_wx_next` what to fetch, does the HTTPS request with
//! `sbx_wx_user_agent()` and `sbx_wx_accept()`, and hands the whole answer
//! to `sbx_wx_done`. The page reads what is known with the getters, in the
//! operator's units. Integers and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use weather::nws::{self, Error};
use weather::plan::{Outcome, Planner, Res};
use weather::store::PosSrc;
use weather::swpc::File;
use weather::text::Text;
use weather::units::Units;
use weather::why::{self, Inputs, LastErr};
use weather::{cache, request, Weather};

struct State {
    wx: Weather,
    plan: Planner,
    units: Units,
    wifi_on: bool,
    joined: bool,
    fix: Option<(i32, i32)>,
    grid: Text<8>,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(State {
    wx: Weather::new(),
    plan: Planner::new(),
    units: Units::US,
    wifi_on: false,
    joined: false,
    fix: None,
    grid: Text::new(),
}));

fn g() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// Bytes of RAM the page's state takes (for the memory checks).
#[no_mangle]
pub extern "C" fn sbx_wx_state_size() -> u32 {
    core::mem::size_of::<State>() as u32
}

/// The request's User-Agent: "ShackBox" only (no call sign, no e-mail).
#[no_mangle]
pub extern "C" fn sbx_wx_user_agent() -> *const c_char {
    c"ShackBox".as_ptr()
}

/// The `Accept` header for resource `res`.
#[no_mangle]
pub extern "C" fn sbx_wx_accept(res: c_int) -> *const c_char {
    match Res::from_code(res) {
        Some(r) if r.is_nws() => c"application/geo+json".as_ptr(),
        _ => c"*/*".as_ptr(),
    }
}

/// Forget everything (data, plan, settings stay: units and background).
#[no_mangle]
pub extern "C" fn sbx_wx_reset() {
    let s = g();
    let bg = s.plan.background;
    s.wx = Weather::new();
    s.plan = Planner::new();
    s.plan.background = bg;
    s.plan.set_net(s.wifi_on, s.joined);
}

/// The units settings byte (bit 0 °C, 1 km/h, 2 hPa, 3 km; 0 = US).
#[no_mangle]
pub extern "C" fn sbx_wx_set_units(b: u8) {
    g().units = Units::from_byte(b);
}

#[no_mangle]
pub extern "C" fn sbx_wx_units() -> u8 {
    g().units.to_byte()
}

/// 0 temperature ("F"/"C"), 1 speed ("mph"/"km/h"), 2 pressure
/// ("inHg"/"hPa"), 3 distance ("mi"/"km"); "" otherwise.
#[no_mangle]
pub extern "C" fn sbx_wx_unit_label(quantity: c_int) -> *const c_char {
    let u = g().units;
    let t: &CStr = match quantity {
        0 => if u.temp_label() == "C" { c"C" } else { c"F" },
        1 => if u.speed_label() == "mph" { c"mph" } else { c"km/h" },
        2 => if u.press_label() == "hPa" { c"hPa" } else { c"inHg" },
        3 => if u.dist_label() == "km" { c"km" } else { c"mi" },
        _ => c"",
    };
    t.as_ptr()
}

/// Background fetching (once an hour with the page closed): 0 OFF (the
/// default), 1 ON.
#[no_mangle]
pub extern "C" fn sbx_wx_set_background(on: c_int) {
    g().plan.background = on != 0;
}

/// Wi-Fi state: the "why no data" line, and the planner asks for
/// nothing unless Wi-Fi is on and joined.
#[no_mangle]
pub extern "C" fn sbx_wx_set_net(wifi_on: c_int, joined: c_int) {
    let s = g();
    s.wifi_on = wifi_on != 0;
    s.joined = joined != 0;
    // The planner asks for nothing while Wi-Fi is down.
    s.plan.set_net(s.wifi_on, s.joined);
}

/// Where the radio is: a GPS fix (`have_fix` 1, microdegrees), and the
/// operator's grid square (NULL or "" if none) used when there is no fix.
///
/// # Safety
/// `grid` is NULL or a NUL-terminated string.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_set_position(have_fix: c_int, lat_e6: i32, lon_e6: i32, grid: *const c_char) {
    let s = g();
    s.fix = (have_fix != 0).then_some((lat_e6, lon_e6));
    s.grid = if grid.is_null() {
        Text::new()
    } else {
        // SAFETY: the caller's NUL-terminated string.
        Text::from_plain(unsafe { CStr::from_ptr(grid) }.to_bytes())
    };
}

fn pos() -> Option<weather::store::Pos> {
    let s = g();
    why::position(s.fix, s.grid.as_bytes())
}

/// What to fetch now: its `SBX_WX_RES_*` code (the URL written to `url`,
/// NUL-terminated, and the request counted as sent), or 0 for nothing.
///
/// # Safety
/// `url` points to `url_len` bytes (256 is plenty).
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_next(now: u32, page_open: c_int, url: *mut c_char, url_len: u32) -> c_int {
    if url.is_null() || url_len < 2 {
        return 0;
    }
    // SAFETY: the caller's buffer.
    let buf = unsafe { core::slice::from_raw_parts_mut(url.cast::<u8>(), url_len as usize) };
    let p = pos();
    let s = g();
    let Some(r) = s.plan.next(now, page_open != 0, p.as_ref()) else { return 0 };
    let room = buf.len() - 1;
    let Some(n) = buf.get_mut(..room).and_then(|b| request::url_for(r, &s.wx, p.as_ref(), b)) else {
        // Cannot be made (should not happen once due): count it as failed.
        s.plan.started(r, now, p.as_ref());
        s.plan.done(r, now, Outcome::Parse);
        return 0;
    };
    if let Some(z) = buf.get_mut(n) {
        *z = 0;
    }
    s.plan.started(r, now, p.as_ref());
    r as c_int
}

pub const DONE_OK: c_int = 0;
pub const DONE_BAD_RES: c_int = -1;
pub const DONE_PARSE: c_int = -2;
pub const DONE_REFUSED: c_int = -3;
pub const DONE_RATE_LIMITED: c_int = -4;
pub const DONE_OUTSIDE: c_int = -5;
pub const DONE_NO_ANSWER: c_int = -6;

fn read(r: Res, now: u32, body: &[u8]) -> Result<(), Error> {
    let wx = &mut g().wx;
    match r {
        Res::Points => {
            let p = nws::parse_point(body)?;
            wx.point = Some(p);
            wx.point_at = now;
        }
        Res::Forecast => {
            wx.forecast.parse_into(body)?;
            wx.forecast_at = now;
        }
        Res::Alerts => {
            wx.alerts.parse_into(body)?;
            wx.alerts_at = now;
        }
        Res::Stations => wx.station = nws::parse_stations(body)?,
        Res::Obs => {
            wx.obs = Some(nws::parse_obs(body)?);
            wx.obs_at = now;
        }
        Res::Scales | Res::Kp | Res::F107 | Res::Geomag => {
            let f = match r {
                Res::Scales => File::ScalesJson,
                Res::Kp => File::KpJson,
                Res::F107 => File::F107Json,
                _ => File::GeomagTxt,
            };
            if !wx.space.take(f, body) {
                return Err(Error::Missing);
            }
            wx.space_at = now;
        }
    }
    Ok(())
}

/// The answer to the request `sbx_wx_next` gave. `http_status` 0 = no
/// answer at all (no route, DNS, TLS, time-out). `max_age` from
/// `Cache-Control` (-1 none), `retry_after` seconds (-1 none). `body` may
/// be NULL when `len` is 0. Returns `SBX_WX_DONE_*`.
///
/// # Safety
/// `body` is NULL or points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_done(res: c_int, now: u32, http_status: c_int, body: *const u8, len: u32, max_age: i32, retry_after: i32) -> c_int {
    let Some(r) = Res::from_code(res) else { return DONE_BAD_RES };
    let body: &[u8] = if body.is_null() {
        &[]
    } else {
        // SAFETY: the caller's `len` bytes.
        unsafe { core::slice::from_raw_parts(body, len as usize) }
    };
    let s = g();
    let ra = u32::try_from(retry_after).ok();
    let (outcome, code) = match http_status {
        0 => (Outcome::NoAnswer, DONE_NO_ANSWER),
        // A bad answer leaves the last good data as it was.
        200 => match read(r, now, body) {
            Ok(()) => (Outcome::Ok { max_age: u32::try_from(max_age).ok() }, DONE_OK),
            Err(Error::Problem(404)) if r == Res::Points => (Outcome::Outside, DONE_OUTSIDE),
            Err(Error::Problem(_)) => (Outcome::Refused, DONE_REFUSED),
            Err(_) => (Outcome::Parse, DONE_PARSE),
        },
        404 if r == Res::Points => (Outcome::Outside, DONE_OUTSIDE),
        429 => (Outcome::RateLimited { retry_after: ra }, DONE_RATE_LIMITED),
        503 if ra.is_some() => (Outcome::RateLimited { retry_after: ra }, DONE_RATE_LIMITED),
        _ => (Outcome::Refused, DONE_REFUSED),
    };
    let changed = s.plan.done(r, now, outcome);
    if r == Res::Points && code == DONE_OK && changed {
        // A new place: the old place's forecast, conditions and alerts go;
        // the new point (just read) stays.
        let pt = s.wx.point;
        let at = s.wx.point_at;
        s.wx.forget_place();
        s.wx.point = pt;
        s.wx.point_at = at;
    }
    if r == Res::Points && (code == DONE_OK || code == DONE_OUTSIDE) {
        s.wx.pos = s.plan.point_pos();
    }
    code
}

#[repr(C)]
pub struct SbxWxStatus {
    /// `SBX_WX_WHY_*` (0 OK).
    pub reason: i32,
    /// Age of the last good forecast in seconds, -1 if none.
    pub age: i32,
    /// 0 no position, 1 GPS, 2 grid square centre.
    pub pos_src: i32,
    /// Forecast periods, active alerts, current conditions (0/1).
    pub periods: i32,
    pub alerts: i32,
    pub alerts_red: i32,
    pub have_current: i32,
    /// Alerts in the answer left out for lack of room.
    pub alerts_dropped: i32,
    pub city: [c_char; 25],
    pub state: [c_char; 5],
    pub station: [c_char; 9],
}

fn copy<const N: usize>(t: &Text<N>, out: &mut [c_char]) {
    // SAFETY: c_char and u8 have the same size and alignment.
    let b = unsafe { core::slice::from_raw_parts_mut(out.as_mut_ptr().cast::<u8>(), out.len()) };
    t.copy_c(b);
}

/// The page's state line. Returns 0, or -1 for NULL.
///
/// # Safety
/// `out` is NULL or points to a `struct sbx_wx_status`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_status(now: u32, out: *mut SbxWxStatus) -> c_int {
    if out.is_null() {
        return -1;
    }
    let p = pos();
    let s = g();
    let st = why::diagnose(&Inputs {
        now,
        wifi_on: s.wifi_on,
        joined: s.joined,
        pos: p,
        last_err: s.plan.last_err,
        last_good: s.wx.last_good(),
        stale_after: why::STALE_AFTER,
    });
    let active = s.wx.alerts.as_slice().iter().filter(|a| a.active(now));
    let red = active.clone().filter(|a| a.severity.is_red()).count();
    let mut o = SbxWxStatus {
        reason: st.reason as i32,
        age: st.age.map_or(-1, |a| i32::try_from(a).unwrap_or(i32::MAX)),
        pos_src: match st.pos_src {
            None => 0,
            Some(PosSrc::Gps) => 1,
            Some(PosSrc::Grid) => 2,
        },
        periods: i32::from(s.wx.forecast.n),
        alerts: active.count() as i32,
        alerts_red: red as i32,
        have_current: i32::from(s.wx.obs.is_some()),
        alerts_dropped: i32::from(s.wx.alerts.dropped),
        city: [0; 25],
        state: [0; 5],
        station: [0; 9],
    };
    if let Some(pt) = &s.wx.point {
        copy(&pt.city, &mut o.city);
        copy(&pt.state, &mut o.state);
    }
    copy(&s.wx.station, &mut o.station);
    // SAFETY: checked non-NULL; the caller's struct.
    unsafe { *out = o };
    0
}

/// The line for a `SBX_WX_WHY_*` reason ("" for OK or unknown).
#[no_mangle]
pub extern "C" fn sbx_wx_reason_text(reason: c_int) -> *const c_char {
    let t: &CStr = match reason {
        1 => c"Wi-Fi is off",
        2 => c"Wi-Fi is not joined to a network",
        3 => c"No position: no GPS fix and no grid square set",
        4 => c"No internet through this Wi-Fi",
        5 => c"Weather service busy (rate limit), will retry",
        6 => c"Weather service refused the request",
        7 => c"No NWS forecast for this position (US only)",
        8 => c"Weather answer could not be read",
        9 => c"Forecast is old: open the page on Wi-Fi to refresh",
        10 => c"Getting the forecast",
        _ => c"",
    };
    t.as_ptr()
}

/// A forecast period in the operator's units; -1 where unknown.
#[repr(C)]
pub struct SbxWxPeriod {
    pub start: u32,
    pub end: u32,
    pub is_day: i32,
    pub has_temp: i32,
    /// Tenths of °F or °C.
    pub temp_x10: i32,
    pub pop: i32,
    /// Tenths of mph or km/h.
    pub wind_lo_x10: i32,
    pub wind_hi_x10: i32,
    pub wind_dir: i32,
    /// "NW" (empty if unknown).
    pub wind_dir_name: [c_char; 4],
    pub name: [c_char; 17],
    pub text: [c_char; 65],
}

fn dir_name(d: Option<u16>, out: &mut [c_char; 4]) {
    if let Some(d) = d {
        copy(&Text::<4>::from_plain(nws::compass_name(d).as_bytes()), out);
    }
}

/// Period `i` (0 is the current one). Returns 0, or -1 for NULL or no
/// such period.
///
/// # Safety
/// `out` is NULL or points to a `struct sbx_wx_period`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_period(i: c_int, out: *mut SbxWxPeriod) -> c_int {
    let s = g();
    let Some(p) = usize::try_from(i).ok().and_then(|i| s.wx.forecast.periods().get(i)) else { return -1 };
    if out.is_null() {
        return -1;
    }
    let u = s.units;
    let mut o = SbxWxPeriod {
        start: p.start,
        end: p.end,
        is_day: i32::from(p.is_day),
        has_temp: i32::from(p.temp_c10.is_some()),
        temp_x10: p.temp_c10.map_or(0, |t| u.temp_x10(t)),
        pop: p.pop.map_or(-1, i32::from),
        wind_lo_x10: p.wind_lo.map_or(-1, |w| u.speed_x10(w)),
        wind_hi_x10: p.wind_hi.map_or(-1, |w| u.speed_x10(w)),
        wind_dir: p.wind_dir.map_or(-1, i32::from),
        wind_dir_name: [0; 4],
        name: [0; 17],
        text: [0; 65],
    };
    dir_name(p.wind_dir, &mut o.wind_dir_name);
    copy(&p.name, &mut o.name);
    copy(&p.short, &mut o.text);
    // SAFETY: checked non-NULL; the caller's struct.
    unsafe { *out = o };
    0
}

/// Current conditions in the operator's units; -1 where unknown.
#[repr(C)]
pub struct SbxWxCurrent {
    pub time: u32,
    pub has_temp: i32,
    pub temp_x10: i32,
    pub has_dew: i32,
    pub dew_x10: i32,
    pub has_feels: i32,
    pub feels_x10: i32,
    pub wind_dir: i32,
    pub wind_x10: i32,
    pub gust_x10: i32,
    /// In hundredths of inHg or tenths of hPa (`press_dec` decimals).
    pub press: i32,
    pub press_dec: i32,
    pub rh: i32,
    /// Tenths of miles or km.
    pub vis_x10: i32,
    pub wind_dir_name: [c_char; 4],
    pub text: [c_char; 33],
    pub station: [c_char; 9],
}

/// Returns 0, or -1 for NULL or no conditions yet.
///
/// # Safety
/// `out` is NULL or points to a `struct sbx_wx_current`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_current(out: *mut SbxWxCurrent) -> c_int {
    let s = g();
    let Some(c) = s.wx.obs else { return -1 };
    if out.is_null() {
        return -1;
    }
    let u = s.units;
    let t = |v: Option<i16>| (i32::from(v.is_some()), v.map_or(0, |v| u.temp_x10(v)));
    let (has_temp, temp_x10) = t(c.temp_c10);
    let (has_dew, dew_x10) = t(c.dew_c10);
    let (has_feels, feels_x10) = t(c.feels_c10);
    let (press, press_dec) = c.press_hpa10.map_or((-1, 0), |p| {
        let (v, d) = u.press(p);
        (v, i32::from(d))
    });
    let mut o = SbxWxCurrent {
        time: c.time,
        has_temp,
        temp_x10,
        has_dew,
        dew_x10,
        has_feels,
        feels_x10,
        wind_dir: c.wind_dir.map_or(-1, i32::from),
        wind_x10: c.wind_kmh10.map_or(-1, |w| u.speed_x10(w)),
        gust_x10: c.gust_kmh10.map_or(-1, |w| u.speed_x10(w)),
        press,
        press_dec,
        rh: c.rh.map_or(-1, i32::from),
        vis_x10: c.vis_m.map_or(-1, |m| u.dist_x10(m)),
        wind_dir_name: [0; 4],
        text: [0; 33],
        station: [0; 9],
    };
    dir_name(c.wind_dir, &mut o.wind_dir_name);
    copy(&c.text, &mut o.text);
    copy(&c.station, &mut o.station);
    // SAFETY: checked non-NULL; the caller's struct.
    unsafe { *out = o };
    0
}

#[repr(C)]
pub struct SbxWxAlert {
    /// 0 Extreme, 1 Severe, 2 Moderate, 3 Minor, 4 Unknown.
    pub severity: i32,
    /// 1: show in red (Moderate and above).
    pub red: i32,
    pub onset: u32,
    pub ends: u32,
    pub event: [c_char; 41],
    pub headline: [c_char; 97],
}

/// The `i`th alert in force at `now`, most important first. Returns 0, or
/// -1 for NULL or no such alert.
///
/// # Safety
/// `out` is NULL or points to a `struct sbx_wx_alert`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_alert(now: u32, i: c_int, out: *mut SbxWxAlert) -> c_int {
    let s = g();
    let Some(a) = usize::try_from(i).ok().and_then(|i| s.wx.alerts.active(now, i)) else { return -1 };
    if out.is_null() {
        return -1;
    }
    let mut o = SbxWxAlert {
        severity: a.severity as i32,
        red: i32::from(a.severity.is_red()),
        onset: a.onset,
        ends: if a.ends != 0 { a.ends } else { a.expires },
        event: [0; 41],
        headline: [0; 97],
    };
    copy(&a.event, &mut o.event);
    copy(&a.headline, &mut o.headline);
    // SAFETY: checked non-NULL; the caller's struct.
    unsafe { *out = o };
    0
}

/// Space weather; -1 where unknown, times 0.
#[repr(C)]
pub struct SbxWxSpace {
    pub sfi_x10: i32,
    pub sfi_t: u32,
    pub kp_x100: i32,
    pub kp_t: u32,
    pub a: i32,
    pub a_t: u32,
    /// NOAA scales now (0..5).
    pub r: i32,
    pub s: i32,
    pub g: i32,
    pub scales_t: u32,
    /// Today, tomorrow, the day after: G forecast, R1-R2 and R3+ chance %.
    pub g_fc: [i32; 3],
    pub r_minor_pct: [i32; 3],
    pub r_major_pct: [i32; 3],
}

/// Returns 0, or -1 for NULL.
///
/// # Safety
/// `out` is NULL or points to a `struct sbx_wx_space`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_space(out: *mut SbxWxSpace) -> c_int {
    if out.is_null() {
        return -1;
    }
    let sp = &g().wx.space;
    let v = |x: Option<weather::swpc::At<u16>>| x.map_or((-1, 0), |a| (i32::from(a.v), a.t));
    let o8 = |x: Option<u8>| x.map_or(-1, i32::from);
    let (sfi_x10, sfi_t) = v(sp.solar.sfi_x10);
    let (kp_x100, kp_t) = v(sp.solar.kp_x100);
    let (a, a_t) = v(sp.solar.a);
    let sc = sp.scales;
    let day = |i: usize| sc.and_then(|s| s.days.get(i).copied());
    let mut o = SbxWxSpace {
        sfi_x10,
        sfi_t,
        kp_x100,
        kp_t,
        a,
        a_t,
        r: o8(day(0).and_then(|d| d.r)),
        s: o8(day(0).and_then(|d| d.s)),
        g: o8(day(0).and_then(|d| d.g)),
        scales_t: sc.map_or(0, |s| s.t()),
        g_fc: [-1; 3],
        r_minor_pct: [-1; 3],
        r_major_pct: [-1; 3],
    };
    for i in 0..3 {
        let d = day(i + 1);
        if let (Some(g_), Some(mi), Some(ma)) = (o.g_fc.get_mut(i), o.r_minor_pct.get_mut(i), o.r_major_pct.get_mut(i)) {
            *g_ = o8(d.and_then(|d| d.g));
            *mi = o8(d.and_then(|d| d.r_minor_pct));
            *ma = o8(d.and_then(|d| d.r_major_pct));
        }
    }
    // SAFETY: checked non-NULL; the caller's struct.
    unsafe { *out = o };
    0
}

/// The cache record's size in bytes.
#[no_mangle]
pub extern "C" fn sbx_wx_cache_size() -> u32 {
    cache::SIZE as u32
}

/// Write the cache record into `buf`. Returns its size, or -1 if `buf` is
/// NULL or too small.
///
/// # Safety
/// `buf` is NULL or points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_cache_save(buf: *mut u8, len: u32) -> c_int {
    if buf.is_null() {
        return -1;
    }
    // SAFETY: the caller's `len` bytes.
    let b = unsafe { core::slice::from_raw_parts_mut(buf, len as usize) };
    cache::save(&g().wx, b).map_or(-1, |n| n as c_int)
}

/// Load a cache record (at start): the page shows it with its age, and
/// what it holds is not fetched again until due. Returns 0, or -1 if it
/// is not a sound record (nothing changes then).
///
/// # Safety
/// `buf` is NULL or points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_cache_load(buf: *const u8, len: u32) -> c_int {
    if buf.is_null() {
        return -1;
    }
    // SAFETY: the caller's `len` bytes.
    let b = unsafe { core::slice::from_raw_parts(buf, len as usize) };
    let Some(wx) = cache::load(b) else { return -1 };
    let s = g();
    let bg = s.plan.background;
    s.wx = wx;
    s.plan = Planner::from_weather(&s.wx);
    s.plan.background = bg;
    s.plan.set_net(s.wifi_on, s.joined);
    s.plan.last_err = LastErr::None;
    0
}

#[cfg(test)]
mod tests {
    use super::*;
    use weather::why::Reason;

    #[test]
    fn reason_lines_match_the_crate() {
        for r in [Reason::Ok, Reason::WifiOff, Reason::NotJoined, Reason::NoPosition, Reason::NoInternet, Reason::RateLimited, Reason::Refused, Reason::OutsideCoverage, Reason::ParseError, Reason::Stale, Reason::Waiting] {
            // SAFETY: a static NUL-terminated string.
            let c = unsafe { CStr::from_ptr(sbx_wx_reason_text(r as c_int)) };
            assert_eq!(c.to_bytes(), r.text().as_bytes());
        }
    }
}
