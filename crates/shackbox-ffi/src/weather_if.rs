//! C interface for the WEATHER page (see `include/shackbox_weather.h` and
//! the `weather` crate). No network code: the firmware asks
//! `sbx_wx_next_in` what to fetch, gets the request bytes from
//! `sbx_wx_request_in`, sends them over TLS, feeds the answer to
//! `sbx_wx_feed_in` in whatever pieces arrive and ends with
//! `sbx_wx_finish_in` (which follows redirects and reads the answer). A
//! firmware with its own HTTP client may instead hand a whole answer to
//! `sbx_wx_done_in`. The page reads what is known with the getters, in the
//! operator's units. Integers and pointers only; one task.
//!
//! The page's state (the data, the plan, the settings and the request in
//! progress) lives in memory the caller lends (from its heap while the
//! page is open, say), not in a static: `sbx_wx_work_size`,
//! `sbx_wx_work_init`, the `*_in` calls on that memory, `sbx_wx_work_done`
//! before it is freed. The answer is reduced into a second buffer the
//! caller lends for each request (`sbx_wx_fetch_buf_size`, 16 kB).

use core::ffi::{c_char, c_int, c_void, CStr};
use weather::fetch::{self, End, Fetch, Progress, Reply};
use weather::nws::{self, Error};
use weather::openmeteo;
use weather::plan::{Outcome, Planner, Res};
use weather::store::PosSrc;
use weather::swpc::File;
use weather::text::Text;
use weather::units::Units;
use weather::why::{self, Inputs, LastErr};
use weather::{cache, request, Weather};

use crate::work;

/// Days of the world (Open-Meteo) daily forecast kept (today + 3).
const WORLD_D: usize = request::WORLD_DAYS as usize;
/// Hours of the world hour-by-hour forecast kept.
const WORLD_H: usize = request::WORLD_HOURS as usize;

struct State {
    wx: Weather,
    plan: Planner,
    /// The world source's forecast (current + daily) and hourly forecast,
    /// used outside NWS coverage ([`Planner::is_world`]). Not in the cache
    /// record: refetched after a restart.
    world_fc: openmeteo::Forecast<WORLD_D>,
    world_hr: openmeteo::Hourly<WORLD_H>,
    world_at: u32,
    units: Units,
    wifi_on: bool,
    joined: bool,
    fix: Option<(i32, i32)>,
    grid: Text<8>,
    /// The request in progress (`sbx_wx_request_in`/`_feed_in`/`_finish_in`).
    fetch: Fetch,
    /// How the last request ended, for the firmware's log
    /// (`sbx_wx_last_reply_in`).
    last: Last,
}

/// How the last request ended: no URL, no position, no body.
#[derive(Clone, Copy)]
struct Last {
    res: c_int,
    status: u16,
    kept: u32,
    done: c_int,
    why: [u8; WHY_LEN],
}

const WHY_LEN: usize = 24;

impl Last {
    const NONE: Last = Last {
        res: 0,
        status: 0,
        kept: 0,
        done: DONE_BAD_RES,
        why: [0; WHY_LEN],
    };
}

/// `why` as text, cut to fit (one byte kept for the NUL).
fn why_text(args: core::fmt::Arguments) -> [u8; WHY_LEN] {
    struct W {
        b: [u8; WHY_LEN],
        n: usize,
    }
    impl core::fmt::Write for W {
        fn write_str(&mut self, s: &str) -> core::fmt::Result {
            for &c in s.as_bytes() {
                if self.n + 1 >= WHY_LEN {
                    break;
                }
                if let Some(d) = self.b.get_mut(self.n) {
                    *d = c;
                }
                self.n += 1;
            }
            Ok(())
        }
    }
    let mut w = W {
        b: [0; WHY_LEN],
        n: 0,
    };
    let _ = core::fmt::write(&mut w, args);
    w.b
}

const TAG: u32 = 0x5758_5331; // "WXS1"

/// What the `*_in` calls returning a status give for a `work` not made by
/// `sbx_wx_work_init` (or after `sbx_wx_work_done`); `sbx_wx_next_in` gives
/// 0 (nothing to fetch), `sbx_wx_units_in` 0 (US), `sbx_wx_unit_label_in`
/// "", and the calls returning nothing do nothing.
pub const SBX_WX_BAD_WORK: c_int = -9;

/// `work`'s state, if `sbx_wx_work_init` made it.
///
/// # Safety
/// `work` is null or an area given to `sbx_wx_work_init` (not freed); one
/// task; the reference is not kept past the call.
unsafe fn g<'a>(work: *mut c_void) -> Option<&'a mut State> {
    // SAFETY: as the caller promises.
    unsafe { work::get::<State>(work, TAG) }
}

/// Bytes `sbx_wx_work_init` needs (about 4 kB).
#[no_mangle]
pub extern "C" fn sbx_wx_work_size() -> u32 {
    work::size::<State>()
}

/// Make the page's state in `mem` (`len` bytes, any alignment; the caller's
/// until `sbx_wx_work_done`): no data, US units, background OFF, Wi-Fi off,
/// no position. 0, -1 `mem` is NULL, -2 `len` under `sbx_wx_work_size()`
/// (nothing written).
///
/// # Safety
/// `mem` is null or `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_work_init(mem: *mut c_void, len: u32) -> c_int {
    // SAFETY: the caller's memory; each field is written in place.
    unsafe {
        work::place::<State>(mem, len, TAG, |p| {
            core::ptr::addr_of_mut!((*p).wx).write(Weather::new());
            core::ptr::addr_of_mut!((*p).plan).write(Planner::new());
            core::ptr::addr_of_mut!((*p).world_fc).write(openmeteo::Forecast::new());
            core::ptr::addr_of_mut!((*p).world_hr).write(openmeteo::Hourly::new());
            core::ptr::addr_of_mut!((*p).world_at).write(0);
            core::ptr::addr_of_mut!((*p).units).write(Units::US);
            core::ptr::addr_of_mut!((*p).wifi_on).write(false);
            core::ptr::addr_of_mut!((*p).joined).write(false);
            core::ptr::addr_of_mut!((*p).fix).write(None);
            core::ptr::addr_of_mut!((*p).grid).write(Text::new());
            core::ptr::addr_of_mut!((*p).fetch).write(Fetch::new());
            core::ptr::addr_of_mut!((*p).last).write(Last::NONE);
        })
    }
}

/// Mark `work` unused (later calls with it are refused); the caller may
/// then free it. Everything in it is gone (save the cache record first).
///
/// # Safety
/// `work` is null or an area given to `sbx_wx_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_work_done(work: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<State>(work, TAG) }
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
///
/// # Safety
/// `work` as for `sbx_wx_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_reset_in(work: *mut c_void) {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return;
    };
    let bg = s.plan.background;
    s.wx = Weather::new();
    s.plan = Planner::new();
    s.plan.background = bg;
    s.plan.set_net(s.wifi_on, s.joined);
    s.world_fc = openmeteo::Forecast::new();
    s.world_hr = openmeteo::Hourly::new();
    s.world_at = 0;
    s.fetch.cancel();
}

/// The units settings byte (bit 0 °C, 1 km/h, 2 hPa, 3 km; 0 = US).
///
/// # Safety
/// `work` as for `sbx_wx_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_set_units_in(work: *mut c_void, b: u8) {
    // SAFETY: as documented.
    if let Some(s) = unsafe { g(work) } {
        s.units = Units::from_byte(b);
    }
}

/// The units settings byte now (0, US, for a bad work).
///
/// # Safety
/// `work` as for `sbx_wx_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_units_in(work: *mut c_void) -> u8 {
    // SAFETY: as documented.
    unsafe { g(work) }.map_or(0, |s| s.units.to_byte())
}

/// 0 temperature ("F"/"C"), 1 speed ("mph"/"km/h"), 2 pressure
/// ("inHg"/"hPa"), 3 distance ("mi"/"km"); "" otherwise and for a bad work.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_unit_label_in(work: *mut c_void, quantity: c_int) -> *const c_char {
    // SAFETY: as documented.
    let Some(u) = (unsafe { g(work) }).map(|s| s.units) else {
        return c"".as_ptr();
    };
    let t: &CStr = match quantity {
        0 => {
            if u.temp_label() == "C" {
                c"C"
            } else {
                c"F"
            }
        }
        1 => {
            if u.speed_label() == "mph" {
                c"mph"
            } else {
                c"km/h"
            }
        }
        2 => {
            if u.press_label() == "hPa" {
                c"hPa"
            } else {
                c"inHg"
            }
        }
        3 => {
            if u.dist_label() == "km" {
                c"km"
            } else {
                c"mi"
            }
        }
        _ => c"",
    };
    t.as_ptr()
}

/// Background fetching (once an hour with the page closed): 0 OFF (the
/// default), 1 ON.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_set_background_in(work: *mut c_void, on: c_int) {
    // SAFETY: as documented.
    if let Some(s) = unsafe { g(work) } {
        s.plan.background = on != 0;
    }
}

/// Wi-Fi state: the "why no data" line, and the planner asks for
/// nothing unless Wi-Fi is on and joined.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_set_net_in(work: *mut c_void, wifi_on: c_int, joined: c_int) {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return;
    };
    s.wifi_on = wifi_on != 0;
    s.joined = joined != 0;
    s.plan.set_net(s.wifi_on, s.joined);
}

/// Where the radio is: a GPS fix (`have_fix` 1, microdegrees), and the
/// operator's grid square (NULL or "" if none) used when there is no fix.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`; `grid` is NULL or a NUL-terminated
/// string.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_set_position_in(
    work: *mut c_void,
    have_fix: c_int,
    lat_e6: i32,
    lon_e6: i32,
    grid: *const c_char,
) {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return;
    };
    s.fix = (have_fix != 0).then_some((lat_e6, lon_e6));
    s.grid = if grid.is_null() {
        Text::new()
    } else {
        // SAFETY: the caller's NUL-terminated string.
        Text::from_plain(unsafe { CStr::from_ptr(grid) }.to_bytes())
    };
}

fn pos(s: &State) -> Option<weather::store::Pos> {
    why::position(s.fix, s.grid.as_bytes())
}

/// What to fetch now: its `SBX_WX_RES_*` code (the URL written to `url`,
/// NUL-terminated, and the request counted as sent), or 0 for nothing (and
/// for a bad work).
///
/// # Safety
/// `work` as for `sbx_wx_work_done`; `url` points to `url_len` bytes (560
/// is plenty: the world forecast URL is the longest, about 500 bytes; NWS
/// and SWPC URLs are far shorter).
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_next_in(
    work: *mut c_void,
    now: u32,
    page_open: c_int,
    url: *mut c_char,
    url_len: u32,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return 0;
    };
    if url.is_null() || url_len < 2 {
        return 0;
    }
    // SAFETY: the caller's buffer.
    let buf = unsafe { core::slice::from_raw_parts_mut(url.cast::<u8>(), url_len as usize) };
    let p = pos(s);
    let Some(r) = s.plan.next(now, page_open != 0, p.as_ref()) else {
        return 0;
    };
    let room = buf.len() - 1;
    let Some(n) = buf
        .get_mut(..room)
        .and_then(|b| request::url_for(r, &s.wx, p.as_ref(), b))
    else {
        // Cannot be made (should not happen once due): count it as failed.
        s.plan.started(r, now, p.as_ref());
        s.plan.done(r, now, Outcome::Parse);
        return 0;
    };
    if let Some(z) = buf.get_mut(n) {
        *z = 0;
    }
    s.plan.started(r, now, p.as_ref());
    // Ready for sbx_wx_request_in / _feed_in / _finish_in (a URL the fetch
    // would not ask for is never one url_for makes).
    if !s.fetch.begin(r, buf.get(..n).unwrap_or(&[])) {
        s.plan.done(r, now, Outcome::Refused);
        return 0;
    }
    r as c_int
}

pub const DONE_OK: c_int = 0;
pub const DONE_BAD_RES: c_int = -1;
pub const DONE_PARSE: c_int = -2;
pub const DONE_REFUSED: c_int = -3;
pub const DONE_RATE_LIMITED: c_int = -4;
pub const DONE_OUTSIDE: c_int = -5;
pub const DONE_NO_ANSWER: c_int = -6;
/// `sbx_wx_finish_in` only: send `sbx_wx_request_in` again on a new
/// connection.
pub const DONE_REDIRECT: c_int = 1;

fn read(s: &mut State, r: Res, now: u32, body: &[u8]) -> Result<(), Error> {
    let wx = &mut s.wx;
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
        Res::World => {
            // One Open-Meteo answer carries current, daily and hourly. The
            // forecast must read (a Missing/NotJson/Api leaves the last
            // good data in place); the hourly block is a bonus, so a
            // missing hourly block is not an error.
            s.world_fc.parse_into(body).map_err(|_| Error::Missing)?;
            let _ = s.world_hr.parse_into(body);
            s.world_at = now;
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
/// be NULL when `len` is 0. Returns `SBX_WX_DONE_*`, or `SBX_WX_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`; `body` is NULL or points to `len`
/// bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_done_in(
    work: *mut c_void,
    res: c_int,
    now: u32,
    http_status: c_int,
    body: *const u8,
    len: u32,
    max_age: i32,
    retry_after: i32,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_WX_BAD_WORK;
    };
    let Some(r) = Res::from_code(res) else {
        return DONE_BAD_RES;
    };
    let body: &[u8] = if body.is_null() {
        &[]
    } else {
        // SAFETY: the caller's `len` bytes.
        unsafe { core::slice::from_raw_parts(body, len as usize) }
    };
    s.fetch.cancel();
    answer(
        s,
        r,
        now,
        http_status,
        body,
        u32::try_from(max_age).ok(),
        u32::try_from(retry_after).ok(),
    )
}

/// The planner and the data after an answer (status 0: none at all).
fn answer(
    s: &mut State,
    r: Res,
    now: u32,
    http_status: c_int,
    body: &[u8],
    max_age: Option<u32>,
    ra: Option<u32>,
) -> c_int {
    let (outcome, code) = match http_status {
        0 => (Outcome::NoAnswer, DONE_NO_ANSWER),
        // A bad answer leaves the last good data as it was.
        200 => match read(s, r, now, body) {
            Ok(()) => (Outcome::Ok { max_age }, DONE_OK),
            Err(e) => {
                s.last.why = why_text(format_args!("read {e:?}"));
                match e {
                    Error::Problem(404) if r == Res::Points => (Outcome::Outside, DONE_OUTSIDE),
                    Error::Problem(_) => (Outcome::Refused, DONE_REFUSED),
                    _ => (Outcome::Parse, DONE_PARSE),
                }
            }
        },
        404 if r == Res::Points => (Outcome::Outside, DONE_OUTSIDE),
        429 => (Outcome::RateLimited { retry_after: ra }, DONE_RATE_LIMITED),
        503 if ra.is_some() => (Outcome::RateLimited { retry_after: ra }, DONE_RATE_LIMITED),
        _ => (Outcome::Refused, DONE_REFUSED),
    };
    settle(s, r, now, outcome, code)
}

fn settle(s: &mut State, r: Res, now: u32, outcome: Outcome, code: c_int) -> c_int {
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

/// The size of the buffer lent to `sbx_wx_feed_in` and `sbx_wx_finish_in`
/// for one request (16 kB: every answer seen reduces to well under it).
/// It may be lent from the heap for that request only; the page's state
/// (`sbx_wx_work_size`) is a separate area.
#[no_mangle]
pub extern "C" fn sbx_wx_fetch_buf_size() -> u32 {
    fetch::WORK_SIZE as u32
}

/// The request for the fetch `sbx_wx_next_in` (or a redirect) started: the
/// host to connect to (TLS, port 443, also the TLS server name) into
/// `host` (NUL-terminated; 32 bytes is plenty) and the request bytes into
/// `req` (640 is plenty: the world forecast request is the longest, about
/// 580 bytes). Returns the request's length, or -1 (no
/// request in progress, NULL, or too small), or `SBX_WX_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`; `host` is NULL or points to
/// `host_len` bytes and `req` NULL or to `req_len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_request_in(
    work: *mut c_void,
    host: *mut c_char,
    host_len: u32,
    req: *mut u8,
    req_len: u32,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_WX_BAD_WORK;
    };
    if host.is_null() || req.is_null() {
        return -1;
    }
    // SAFETY: the caller's buffers.
    let (hb, rb) = unsafe {
        (
            core::slice::from_raw_parts_mut(host.cast::<u8>(), host_len as usize),
            core::slice::from_raw_parts_mut(req, req_len as usize),
        )
    };
    let f = &s.fetch;
    let Some(h) = f.host() else { return -1 };
    let Some(d) = hb.get_mut(..=h.len()) else {
        return -1;
    };
    let Some(n) = f.request(rb) else { return -1 };
    if let Some((z, name)) = d.split_last_mut() {
        name.copy_from_slice(h.as_bytes());
        *z = 0;
    }
    c_int::try_from(n).unwrap_or(-1)
}

pub const FEED_MORE: c_int = 0;
pub const FEED_DONE: c_int = 1;
pub const FEED_ERROR: c_int = -1;

/// Bytes received for the request (any piece size). `buf` is the lent
/// answer buffer: the same one, `buf_len` bytes, on every
/// `sbx_wx_feed_in` and the `sbx_wx_finish_in` of this request. Returns 0
/// (keep reading), 1 (the answer is complete: close and call
/// `sbx_wx_finish_in`), -1 (the answer is refused: close and call
/// `sbx_wx_finish_in`; also for a NULL `buf`) or `SBX_WX_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`; `data` is NULL or points to `len`
/// bytes; `buf` is NULL or points to `buf_len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_feed_in(
    work: *mut c_void,
    data: *const u8,
    len: u32,
    buf: *mut u8,
    buf_len: u32,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_WX_BAD_WORK;
    };
    if buf.is_null() {
        return FEED_ERROR;
    }
    let d: &[u8] = if data.is_null() {
        &[]
    } else {
        // SAFETY: the caller's `len` bytes.
        unsafe { core::slice::from_raw_parts(data, len as usize) }
    };
    // SAFETY: the caller's answer buffer.
    let w = unsafe { core::slice::from_raw_parts_mut(buf, buf_len as usize) };
    match s.fetch.feed(d, w) {
        Progress::More => FEED_MORE,
        Progress::Complete => FEED_DONE,
        Progress::Failed => FEED_ERROR,
    }
}

pub const END_CLOSED: c_int = 0;
pub const END_NO_CONNECTION: c_int = 1;
pub const END_TIMEOUT: c_int = 2;
pub const END_RESET: c_int = 3;

/// The connection ended (`how`: `SBX_WX_END_*`). Returns
/// `SBX_WX_DONE_REDIRECT` (1: call `sbx_wx_request_in` and send again on a
/// new connection), or the request's `SBX_WX_DONE_*` result (the planner
/// and the page's data are updated), or `SBX_WX_DONE_BAD_RES` when no
/// request is in progress, or `SBX_WX_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`; `buf` is NULL or points to `buf_len`
/// bytes (the buffer given to `sbx_wx_feed_in`).
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_finish_in(
    work: *mut c_void,
    now: u32,
    how: c_int,
    buf: *mut u8,
    buf_len: u32,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_WX_BAD_WORK;
    };
    let Some(r) = s.fetch.res() else {
        return DONE_BAD_RES;
    };
    let w: &mut [u8] = if buf.is_null() {
        &mut []
    } else {
        // SAFETY: the caller's answer buffer.
        unsafe { core::slice::from_raw_parts_mut(buf, buf_len as usize) }
    };
    let end = match how {
        END_NO_CONNECTION => End::NoConnection,
        END_TIMEOUT => End::Timeout,
        END_RESET => End::Reset,
        _ => End::Closed,
    };
    let reply = s.fetch.finish(end, now, w);
    if matches!(reply, Reply::Redirect | Reply::Idle) {
        return if reply == Reply::Redirect {
            DONE_REDIRECT
        } else {
            DONE_BAD_RES
        };
    }
    s.last = Last {
        res: r as c_int,
        status: s.fetch.status(),
        kept: 0,
        done: DONE_BAD_RES,
        why: [0; WHY_LEN],
    };
    let done = match reply {
        Reply::Redirect | Reply::Idle => DONE_BAD_RES,
        Reply::Answer {
            status,
            body,
            max_age,
            retry_after,
        } => {
            s.last.kept = u32::try_from(body).unwrap_or(u32::MAX);
            if !(200..=299).contains(&status) {
                s.last.why = why_text(format_args!("status"));
            }
            answer(
                s,
                r,
                now,
                c_int::from(status),
                w.get(..body).unwrap_or(&[]),
                max_age,
                retry_after,
            )
        }
        Reply::NoAnswer => {
            s.last.why = why_text(format_args!("no answer"));
            settle(s, r, now, Outcome::NoAnswer, DONE_NO_ANSWER)
        }
        Reply::Unreadable(e) => {
            s.last.why = why_text(format_args!("{e:?}"));
            settle(s, r, now, Outcome::Parse, DONE_PARSE)
        }
        Reply::BadRedirect => {
            s.last.why = why_text(format_args!("bad redirect"));
            settle(s, r, now, Outcome::Refused, DONE_REFUSED)
        }
    };
    s.last.done = done;
    done
}

/// How the last request (`sbx_wx_finish_in`) ended, for the firmware's log.
#[repr(C)]
pub struct SbxWxReply {
    /// `SBX_WX_RES_*`; 0: none yet.
    pub res: i32,
    /// The HTTP status read; 0: no status line.
    pub status: i32,
    /// Bytes of the reduced body kept in the answer buffer (2xx only).
    pub kept: u32,
    /// `SBX_WX_DONE_*`.
    pub done: i32,
    /// The library's reason, e.g. `Http(BadChunk)`, `read NotJson`,
    /// `no answer`; "" when the answer was taken. No URL or position.
    pub why: [c_char; WHY_LEN],
}

/// The last finished request's end. Returns 0, -1 for NULL `out`,
/// `SBX_WX_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`; `out` is NULL or points to a `struct
/// sbx_wx_reply`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_last_reply_in(work: *mut c_void, out: *mut SbxWxReply) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_WX_BAD_WORK;
    };
    if out.is_null() {
        return -1;
    }
    let l = s.last;
    let mut why = [0 as c_char; WHY_LEN];
    for (d, &c) in why.iter_mut().zip(l.why.iter()) {
        *d = c as c_char;
    }
    // SAFETY: the caller's struct.
    unsafe {
        out.write(SbxWxReply {
            res: l.res,
            status: i32::from(l.status),
            kept: l.kept,
            done: l.done,
            why,
        });
    }
    0
}

#[repr(C)]
pub struct SbxWxStatus {
    /// `SBX_WX_WHY_*` (0 OK).
    pub reason: i32,
    /// Age of the last good forecast in seconds, -1 if none.
    pub age: i32,
    /// 0 no position, 1 GPS, 2 grid square centre.
    pub pos_src: i32,
    /// The forecast source: 0 the NWS (12-hour periods, US), 1 the world
    /// source (daily + hourly, elsewhere).
    pub source: i32,
    /// Forecast rows (NWS periods, or world days), hour-by-hour rows (world
    /// only), active alerts, current conditions (0/1).
    pub periods: i32,
    pub hours: i32,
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

/// When the world forecast was last fetched, if it holds anything.
fn world_last_good(s: &State) -> Option<u32> {
    (s.world_at != 0 && (s.world_fc.current.is_some() || s.world_fc.daily.n > 0))
        .then_some(s.world_at)
}

/// A WMO weather code's plain-English name into `out` (empty for `None`).
fn wmo(code: Option<u16>, out: &mut [c_char]) {
    if let Some(c) = code {
        copy(
            &Text::<33>::from_plain(openmeteo::wmo_text(c).as_bytes()),
            out,
        );
    }
}

/// The page's state line. Returns 0, or -1 for NULL, `SBX_WX_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`; `out` is NULL or points to a `struct
/// sbx_wx_status`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_status_in(
    work: *mut c_void,
    now: u32,
    out: *mut SbxWxStatus,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_WX_BAD_WORK;
    };
    if out.is_null() {
        return -1;
    }
    let p = pos(s);
    let world = s.plan.is_world();
    let last_good = if world {
        world_last_good(s)
    } else {
        s.wx.last_good()
    };
    let st = why::diagnose(&Inputs {
        now,
        wifi_on: s.wifi_on,
        joined: s.joined,
        pos: p,
        last_err: s.plan.last_err,
        last_good,
        stale_after: why::STALE_AFTER,
    });
    // The world source carries no alerts (Open-Meteo has none).
    let active = s.wx.alerts.as_slice().iter().filter(|a| a.active(now));
    let red = active.clone().filter(|a| a.severity.is_red()).count();
    let periods = if world {
        i32::from(s.world_fc.daily.n)
    } else {
        i32::from(s.wx.forecast.n)
    };
    let have_current = if world {
        i32::from(s.world_fc.current.is_some())
    } else {
        i32::from(s.wx.obs.is_some())
    };
    let mut o = SbxWxStatus {
        reason: st.reason as i32,
        age: st.age.map_or(-1, |a| i32::try_from(a).unwrap_or(i32::MAX)),
        pos_src: match st.pos_src {
            None => 0,
            Some(PosSrc::Gps) => 1,
            Some(PosSrc::Grid) => 2,
        },
        source: i32::from(world),
        periods,
        hours: if world { i32::from(s.world_hr.n) } else { 0 },
        alerts: active.count() as i32,
        alerts_red: red as i32,
        have_current,
        alerts_dropped: i32::from(s.wx.alerts.dropped),
        city: [0; 25],
        state: [0; 5],
        station: [0; 9],
    };
    // The world source has no place name: the page shows the position.
    if !world {
        if let Some(pt) = &s.wx.point {
            copy(&pt.city, &mut o.city);
            copy(&pt.state, &mut o.state);
        }
        copy(&s.wx.station, &mut o.station);
    }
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
/// such period, `SBX_WX_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`; `out` is NULL or points to a `struct
/// sbx_wx_period`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_period_in(
    work: *mut c_void,
    i: c_int,
    out: *mut SbxWxPeriod,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_WX_BAD_WORK;
    };
    let Some(p) = usize::try_from(i)
        .ok()
        .and_then(|i| s.wx.forecast.periods().get(i))
    else {
        return -1;
    };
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

/// Returns 0, or -1 for NULL or no conditions yet, `SBX_WX_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`; `out` is NULL or points to a `struct
/// sbx_wx_current`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_current_in(work: *mut c_void, out: *mut SbxWxCurrent) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_WX_BAD_WORK;
    };
    if out.is_null() {
        return -1;
    }
    // Outside NWS coverage the conditions come from the world source.
    if s.plan.is_world() {
        return world_current(s, out);
    }
    let Some(c) = s.wx.obs else { return -1 };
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

/// Current conditions from the world source (Open-Meteo): no dew point,
/// no visibility, no station.
///
/// # Safety
/// `out` is non-NULL (the caller checked) and points to a `SbxWxCurrent`.
fn world_current(s: &State, out: *mut SbxWxCurrent) -> c_int {
    let Some(c) = s.world_fc.current else {
        return -1;
    };
    let u = s.units;
    let (has_temp, temp_x10) = (
        i32::from(c.temp_c10.is_some()),
        c.temp_c10.map_or(0, |v| u.temp_x10(v)),
    );
    let (has_feels, feels_x10) = (
        i32::from(c.feels_c10.is_some()),
        c.feels_c10.map_or(0, |v| u.temp_x10(v)),
    );
    let (press, press_dec) = c.press_hpa10.map_or((-1, 0), |p| {
        let (v, d) = u.press(p);
        (v, i32::from(d))
    });
    let mut o = SbxWxCurrent {
        time: c.time,
        has_temp,
        temp_x10,
        has_dew: 0,
        dew_x10: 0,
        has_feels,
        feels_x10,
        wind_dir: c.wind_dir.map_or(-1, i32::from),
        wind_x10: c.wind_kmh10.map_or(-1, |w| u.speed_x10(w)),
        gust_x10: c.gust_kmh10.map_or(-1, |w| u.speed_x10(w)),
        press,
        press_dec,
        rh: c.rh.map_or(-1, i32::from),
        vis_x10: -1,
        wind_dir_name: [0; 4],
        text: [0; 33],
        station: [0; 9],
    };
    dir_name(c.wind_dir, &mut o.wind_dir_name);
    wmo(c.code, &mut o.text);
    // SAFETY: the caller checked non-NULL.
    unsafe { *out = o };
    0
}

/// A day of the world (Open-Meteo) daily forecast, in the operator's
/// units; -1 where unknown.
#[repr(C)]
pub struct SbxWxDay {
    /// The day's start, UTC seconds since 1970.
    pub date: u32,
    pub has_hi: i32,
    pub hi_x10: i32,
    pub has_lo: i32,
    pub lo_x10: i32,
    pub pop: i32,
    /// Greatest wind that day, tenths of mph or km/h.
    pub wind_hi_x10: i32,
    pub wind_dir: i32,
    pub wind_dir_name: [c_char; 4],
    pub text: [c_char; 33],
}

/// Day `i` of the world daily forecast (0 is today). Returns 0, or -1 for
/// NULL, no such day, or not on the world source, `SBX_WX_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`; `out` is NULL or points to a `struct
/// sbx_wx_day`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_day_in(work: *mut c_void, i: c_int, out: *mut SbxWxDay) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_WX_BAD_WORK;
    };
    if out.is_null() || !s.plan.is_world() {
        return -1;
    }
    let Some(d) = usize::try_from(i)
        .ok()
        .and_then(|i| s.world_fc.daily.days().get(i))
    else {
        return -1;
    };
    let u = s.units;
    let mut o = SbxWxDay {
        date: d.date,
        has_hi: i32::from(d.hi_c10.is_some()),
        hi_x10: d.hi_c10.map_or(0, |t| u.temp_x10(t)),
        has_lo: i32::from(d.lo_c10.is_some()),
        lo_x10: d.lo_c10.map_or(0, |t| u.temp_x10(t)),
        pop: d.pop.map_or(-1, i32::from),
        wind_hi_x10: d.wind_hi_kmh10.map_or(-1, |w| u.speed_x10(w)),
        wind_dir: d.wind_dir.map_or(-1, i32::from),
        wind_dir_name: [0; 4],
        text: [0; 33],
    };
    dir_name(d.wind_dir, &mut o.wind_dir_name);
    wmo(d.code, &mut o.text);
    // SAFETY: checked non-NULL; the caller's struct.
    unsafe { *out = o };
    0
}

/// An hour of the world (Open-Meteo) hour-by-hour forecast, in the
/// operator's units; -1 where unknown.
#[repr(C)]
pub struct SbxWxHour {
    /// The hour's start, UTC seconds since 1970.
    pub time: u32,
    pub has_temp: i32,
    pub temp_x10: i32,
    pub pop: i32,
    /// Wind, tenths of mph or km/h.
    pub wind_x10: i32,
    pub wind_dir: i32,
    pub wind_dir_name: [c_char; 4],
    pub text: [c_char; 33],
}

/// Hour `i` of the world hour-by-hour forecast (0 is the current hour).
/// Returns 0, or -1 for NULL, no such hour, or not on the world source,
/// `SBX_WX_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`; `out` is NULL or points to a `struct
/// sbx_wx_hour`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_hour_in(work: *mut c_void, i: c_int, out: *mut SbxWxHour) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_WX_BAD_WORK;
    };
    if out.is_null() || !s.plan.is_world() {
        return -1;
    }
    let Some(h) = usize::try_from(i)
        .ok()
        .and_then(|i| s.world_hr.hours().get(i))
    else {
        return -1;
    };
    let u = s.units;
    let mut o = SbxWxHour {
        time: h.time,
        has_temp: i32::from(h.temp_c10.is_some()),
        temp_x10: h.temp_c10.map_or(0, |t| u.temp_x10(t)),
        pop: h.pop.map_or(-1, i32::from),
        wind_x10: h.wind_kmh10.map_or(-1, |w| u.speed_x10(w)),
        wind_dir: h.wind_dir.map_or(-1, i32::from),
        wind_dir_name: [0; 4],
        text: [0; 33],
    };
    dir_name(h.wind_dir, &mut o.wind_dir_name);
    wmo(h.code, &mut o.text);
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
/// -1 for NULL or no such alert, `SBX_WX_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`; `out` is NULL or points to a `struct
/// sbx_wx_alert`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_alert_in(
    work: *mut c_void,
    now: u32,
    i: c_int,
    out: *mut SbxWxAlert,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_WX_BAD_WORK;
    };
    let Some(a) = usize::try_from(i)
        .ok()
        .and_then(|i| s.wx.alerts.active(now, i))
    else {
        return -1;
    };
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

/// Returns 0, or -1 for NULL, `SBX_WX_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`; `out` is NULL or points to a `struct
/// sbx_wx_space`.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_space_in(work: *mut c_void, out: *mut SbxWxSpace) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_WX_BAD_WORK;
    };
    if out.is_null() {
        return -1;
    }
    let sp = &s.wx.space;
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
        if let (Some(g_), Some(mi), Some(ma)) = (
            o.g_fc.get_mut(i),
            o.r_minor_pct.get_mut(i),
            o.r_major_pct.get_mut(i),
        ) {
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
/// NULL or too small, `SBX_WX_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`; `buf` is NULL or points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_cache_save_in(work: *mut c_void, buf: *mut u8, len: u32) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_WX_BAD_WORK;
    };
    if buf.is_null() {
        return -1;
    }
    // SAFETY: the caller's `len` bytes.
    let b = unsafe { core::slice::from_raw_parts_mut(buf, len as usize) };
    cache::save(&s.wx, b).map_or(-1, |n| n as c_int)
}

/// Load a cache record (at start): the page shows it with its age, and
/// what it holds is not fetched again until due. Returns 0, or -1 if it
/// is not a sound record (nothing changes then), `SBX_WX_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_wx_work_done`; `buf` is NULL or points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_wx_cache_load_in(
    work: *mut c_void,
    buf: *const u8,
    len: u32,
) -> c_int {
    // SAFETY: as documented.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_WX_BAD_WORK;
    };
    if buf.is_null() {
        return -1;
    }
    // SAFETY: the caller's `len` bytes.
    let b = unsafe { core::slice::from_raw_parts(buf, len as usize) };
    let Some(wx) = cache::load(b) else { return -1 };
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

    /// A work never made, done, NULL or short is refused by every call,
    /// never a panic; one made at an odd address keeps its settings and
    /// round-trips an empty cache record.
    #[test]
    fn lent_state_refused_until_made_and_after_done() {
        let need = sbx_wx_work_size();
        let mut m = vec![0u8; need as usize + 3];
        let p = m[3..].as_mut_ptr().cast::<c_void>();
        assert_eq!(
            unsafe { sbx_wx_work_init(core::ptr::null_mut(), need) },
            work::WORK_NULL
        );
        assert_eq!(unsafe { sbx_wx_work_init(p, need - 1) }, work::WORK_SMALL);
        let mut url = [0u8; 256];
        let mut rec = vec![0u8; sbx_wx_cache_size() as usize];
        for w in [p, core::ptr::null_mut()] {
            unsafe {
                sbx_wx_reset_in(w);
                sbx_wx_set_units_in(w, 0x0F);
                assert_eq!(sbx_wx_units_in(w), 0);
                assert_eq!(CStr::from_ptr(sbx_wx_unit_label_in(w, 0)).to_bytes(), b"");
                sbx_wx_set_background_in(w, 1);
                sbx_wx_set_net_in(w, 1, 1);
                sbx_wx_set_position_in(w, 1, 40_000_000, -75_000_000, c"FN20".as_ptr());
                assert_eq!(
                    sbx_wx_next_in(w, 1_800_000_000, 1, url.as_mut_ptr().cast(), 256),
                    0
                );
                assert_eq!(
                    sbx_wx_done_in(w, 1, 1_800_000_000, 0, core::ptr::null(), 0, -1, -1),
                    SBX_WX_BAD_WORK
                );
                let (mut host, mut req, mut buf) = ([0u8; 32], [0u8; 400], [0u8; 64]);
                assert_eq!(
                    sbx_wx_request_in(w, host.as_mut_ptr().cast(), 32, req.as_mut_ptr(), 400),
                    SBX_WX_BAD_WORK
                );
                assert_eq!(
                    sbx_wx_feed_in(w, b"HTTP/1.1".as_ptr(), 8, buf.as_mut_ptr(), 64),
                    SBX_WX_BAD_WORK
                );
                assert_eq!(
                    sbx_wx_finish_in(w, 1_800_000_000, END_CLOSED, buf.as_mut_ptr(), 64),
                    SBX_WX_BAD_WORK
                );
                let mut st = core::mem::zeroed::<SbxWxStatus>();
                assert_eq!(sbx_wx_status_in(w, 0, &mut st), SBX_WX_BAD_WORK);
                let mut pe = core::mem::zeroed::<SbxWxPeriod>();
                assert_eq!(sbx_wx_period_in(w, 0, &mut pe), SBX_WX_BAD_WORK);
                let mut cu = core::mem::zeroed::<SbxWxCurrent>();
                assert_eq!(sbx_wx_current_in(w, &mut cu), SBX_WX_BAD_WORK);
                let mut al = core::mem::zeroed::<SbxWxAlert>();
                assert_eq!(sbx_wx_alert_in(w, 0, 0, &mut al), SBX_WX_BAD_WORK);
                let mut sp = core::mem::zeroed::<SbxWxSpace>();
                assert_eq!(sbx_wx_space_in(w, &mut sp), SBX_WX_BAD_WORK);
                assert_eq!(
                    sbx_wx_cache_save_in(w, rec.as_mut_ptr(), rec.len() as u32),
                    SBX_WX_BAD_WORK
                );
                assert_eq!(
                    sbx_wx_cache_load_in(w, rec.as_ptr(), rec.len() as u32),
                    SBX_WX_BAD_WORK
                );
            }
        }
        assert_eq!(unsafe { sbx_wx_work_init(p, need) }, 0);
        unsafe {
            assert_eq!(sbx_wx_units_in(p), 0);
            sbx_wx_set_units_in(p, 0x0F);
            assert_eq!(sbx_wx_units_in(p), 0x0F);
            assert_eq!(CStr::from_ptr(sbx_wx_unit_label_in(p, 0)).to_bytes(), b"C");
            let n = sbx_wx_cache_save_in(p, rec.as_mut_ptr(), rec.len() as u32);
            assert_eq!(n, rec.len() as c_int);
            assert_eq!(sbx_wx_cache_load_in(p, rec.as_ptr(), rec.len() as u32), 0);
            sbx_wx_work_done(p);
            assert_eq!(sbx_wx_units_in(p), 0);
        }
    }

    /// The radio's log line for a failed request (#103, 2026-12-23): the
    /// status, the bytes kept and the library's reason, nothing else.
    #[test]
    fn the_last_reply_says_why() {
        let need = sbx_wx_work_size() as usize;
        let mut m = vec![0u8; need];
        let p = m.as_mut_ptr().cast::<c_void>();
        let now = 1_800_000_000;
        let mut url = [0u8; 256];
        let mut buf = vec![0u8; sbx_wx_fetch_buf_size() as usize];
        let mut out = unsafe { core::mem::zeroed::<SbxWxReply>() };
        let why = |o: &SbxWxReply| {
            o.why
                .iter()
                .take_while(|&&c| c != 0)
                .map(|&c| c as u8 as char)
                .collect::<String>()
        };
        unsafe {
            assert_eq!(sbx_wx_work_init(p, need as u32), 0);
            assert_eq!(sbx_wx_last_reply_in(p, &mut out), 0);
            assert_eq!((out.res, out.status, out.kept), (0, 0, 0));
            assert_eq!(sbx_wx_last_reply_in(p, core::ptr::null_mut()), -1);
            sbx_wx_set_net_in(p, 1, 1);
            sbx_wx_set_position_in(p, 1, 40_500_000, -75_500_000, core::ptr::null());
            let feed = |a: &[u8], buf: &mut [u8]| {
                sbx_wx_feed_in(
                    p,
                    a.as_ptr(),
                    a.len() as u32,
                    buf.as_mut_ptr(),
                    buf.len() as u32,
                )
            };
            // A cut chunk size: unreadable, said so.
            let r = sbx_wx_next_in(p, now, 1, url.as_mut_ptr().cast(), 256);
            assert!(r > 0);
            feed(
                b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n",
                &mut buf,
            );
            let d = sbx_wx_finish_in(p, now, END_CLOSED, buf.as_mut_ptr(), buf.len() as u32);
            assert_eq!(d, DONE_PARSE);
            assert_eq!(sbx_wx_last_reply_in(p, &mut out), 0);
            assert_eq!(
                (out.res, out.status, out.kept, out.done),
                (r, 200, 0, DONE_PARSE)
            );
            assert_eq!(why(&out), "Http(BadChunk)");
            // A whole answer the reader cannot use: the bytes kept and the
            // reader's reason.
            sbx_wx_reset_in(p);
            sbx_wx_set_net_in(p, 1, 1);
            sbx_wx_set_position_in(p, 1, 40_500_000, -75_500_000, core::ptr::null());
            let r = sbx_wx_next_in(p, now + 1, 1, url.as_mut_ptr().cast(), 256);
            assert!(r > 0);
            feed(b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}", &mut buf);
            let d = sbx_wx_finish_in(p, now + 1, END_CLOSED, buf.as_mut_ptr(), buf.len() as u32);
            assert_eq!(sbx_wx_last_reply_in(p, &mut out), 0);
            assert_eq!((out.status, out.done), (200, d));
            assert_ne!(d, DONE_OK);
            assert!(out.kept > 0);
            assert!(why(&out).starts_with("read "), "{}", why(&out));
            // A refusal: its status.
            let r = sbx_wx_next_in(p, now + 3600, 1, url.as_mut_ptr().cast(), 256);
            assert!(r > 0);
            feed(b"HTTP/1.1 500 Oops\r\nContent-Length: 0\r\n\r\n", &mut buf);
            sbx_wx_finish_in(
                p,
                now + 3600,
                END_CLOSED,
                buf.as_mut_ptr(),
                buf.len() as u32,
            );
            assert_eq!(sbx_wx_last_reply_in(p, &mut out), 0);
            assert_eq!((out.status, out.kept), (500, 0));
            assert_eq!(why(&out), "status");
            sbx_wx_work_done(p);
        }
    }

    #[test]
    fn user_agent_matches_the_crate() {
        // SAFETY: a static NUL-terminated string.
        let c = unsafe { CStr::from_ptr(sbx_wx_user_agent()) };
        assert_eq!(c.to_bytes(), request::USER_AGENT.as_bytes());
        assert_eq!(c.to_bytes(), b"ShackBox");
    }

    /// The day/hour counts the FFI stores match the request the library
    /// builds, so the answer carries what the page shows.
    #[test]
    fn world_counts_match_the_request() {
        assert_eq!(WORLD_D, request::WORLD_DAYS as usize);
        assert_eq!(WORLD_H, request::WORLD_HOURS as usize);
    }

    const OPEN_METEO_BODY: &[u8] = br#"{"latitude":51.5,"longitude":-0.1,"elevation":25.0,
"current":{"time":1766577600,"temperature_2m":5.3,"apparent_temperature":2.1,"relative_humidity_2m":82,"weather_code":3,"surface_pressure":1012.4,"wind_speed_10m":14.8,"wind_direction_10m":230,"wind_gusts_10m":31.0},
"daily":{"time":[1766534400,1766620800,1766707200,1766793600],"weather_code":[3,61,71,0],"temperature_2m_max":[7.1,6.0,1.5,3.2],"temperature_2m_min":[2.0,1.1,-3.4,-1.0],"precipitation_probability_max":[20,85,60,5],"wind_speed_10m_max":[22.0,35.5,18.0,9.0],"wind_direction_10m_dominant":[230,250,300,10]},
"hourly":{"time":[1766577600,1766581200,1766584800],"temperature_2m":[5.3,5.0,4.6],"precipitation_probability":[20,30,45],"weather_code":[3,61,63],"wind_speed_10m":[14.8,16.0,18.5],"wind_direction_10m":[230,235,240]}}"#;

    /// Outside NWS coverage the page's forecast comes from the world
    /// source: `/points` 404 switches to it, the Open-Meteo answer fills
    /// the current conditions, the daily days and the hour-by-hour rows,
    /// and the status says the source is the world one.
    #[test]
    fn outside_coverage_the_world_source_fills_the_page() {
        let need = sbx_wx_work_size();
        let mut m = vec![0u8; need as usize];
        let w = m.as_mut_ptr().cast::<c_void>();
        assert_eq!(unsafe { sbx_wx_work_init(w, need) }, 0);
        let now = 1_800_000_000u32;
        unsafe {
            sbx_wx_set_net_in(w, 1, 1);
            sbx_wx_set_position_in(w, 1, 51_500_000, -100_000, core::ptr::null());
            // /points first.
            let mut url = [0u8; 560];
            let r = sbx_wx_next_in(w, now, 1, url.as_mut_ptr().cast(), 560);
            assert_eq!(r, Res::Points as c_int);
            // It is 404: outside NWS coverage, switch to the world source.
            assert_eq!(
                sbx_wx_done_in(w, r, now, 404, core::ptr::null(), 0, -1, -1),
                DONE_OUTSIDE
            );
            // Now the world forecast is fetched.
            let r = sbx_wx_next_in(w, now + 3, 1, url.as_mut_ptr().cast(), 560);
            assert_eq!(r, Res::World as c_int);
            let u = CStr::from_ptr(url.as_ptr().cast()).to_bytes();
            assert!(
                u.starts_with(b"https://api.open-meteo.com/v1/forecast?"),
                "{:?}",
                u
            );
            assert!(u.windows(7).any(|w| w == b"hourly="));
            assert_eq!(
                sbx_wx_done_in(
                    w,
                    r,
                    now + 3,
                    200,
                    OPEN_METEO_BODY.as_ptr(),
                    OPEN_METEO_BODY.len() as u32,
                    3600,
                    -1
                ),
                DONE_OK
            );
            // Status: on the world source, with days and hours.
            let mut st = core::mem::zeroed::<SbxWxStatus>();
            assert_eq!(sbx_wx_status_in(w, now + 4, &mut st), 0);
            assert_eq!(st.source, 1);
            assert_eq!(st.periods, 4);
            assert_eq!(st.hours, 3);
            assert_eq!(st.have_current, 1);
            assert_eq!(st.reason, Reason::Ok as i32);
            // Current conditions from Open-Meteo (default units, °F etc.).
            let mut cu = core::mem::zeroed::<SbxWxCurrent>();
            assert_eq!(sbx_wx_current_in(w, &mut cu), 0);
            assert_eq!(cu.has_temp, 1);
            assert_eq!(CStr::from_ptr(cu.text.as_ptr()).to_bytes(), b"Overcast");
            // No NWS periods on the world source.
            let mut pe = core::mem::zeroed::<SbxWxPeriod>();
            assert_eq!(sbx_wx_period_in(w, 0, &mut pe), -1);
            // Day 0 and hour 0 are there.
            let mut d0 = core::mem::zeroed::<SbxWxDay>();
            assert_eq!(sbx_wx_day_in(w, 0, &mut d0), 0);
            assert_eq!(d0.date, 1_766_534_400);
            assert_eq!(d0.has_hi, 1);
            assert_eq!(d0.pop, 20);
            let mut h0 = core::mem::zeroed::<SbxWxHour>();
            assert_eq!(sbx_wx_hour_in(w, 0, &mut h0), 0);
            assert_eq!(h0.time, 1_766_577_600);
            assert_eq!(h0.pop, 20);
            assert_eq!(CStr::from_ptr(h0.text.as_ptr()).to_bytes(), b"Overcast");
            // No such hour: -1, never a panic.
            assert_eq!(sbx_wx_hour_in(w, 99, &mut h0), -1);
            // Driving far enough to re-check coverage: /points is asked
            // again (the RV may be back in the US).
            sbx_wx_set_position_in(w, 1, 40_000_000, -75_000_000, core::ptr::null());
            let r = sbx_wx_next_in(w, now + 100, 1, url.as_mut_ptr().cast(), 560);
            assert_eq!(r, Res::Points as c_int);
            sbx_wx_work_done(w);
        }
    }

    #[test]
    fn reason_lines_match_the_crate() {
        for r in [
            Reason::Ok,
            Reason::WifiOff,
            Reason::NotJoined,
            Reason::NoPosition,
            Reason::NoInternet,
            Reason::RateLimited,
            Reason::Refused,
            Reason::OutsideCoverage,
            Reason::ParseError,
            Reason::Stale,
            Reason::Waiting,
        ] {
            // SAFETY: a static NUL-terminated string.
            let c = unsafe { CStr::from_ptr(sbx_wx_reason_text(r as c_int)) };
            assert_eq!(c.to_bytes(), r.text().as_bytes());
        }
    }
}
