//! C interface for the HamClock web page's feed (see
//! `include/shackbox_hamclock.h` and the `hamclock` crate): decoders add
//! the stations they place, the web server asks for the JSON, and solar
//! files fetched by whoever can are handed in to be read. Integers and
//! pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use hamclock::bands;
use hamclock::feed::{feed_json, Header, Own, Radio};
use hamclock::hotspot::{self, Caller, Callers, Dir, Place, Target};
use hamclock::solar::{self, Solar};
use hamclock::space::{self, NoData, ScaleDay, ScalesNow, Space};
use hamclock::spots::{Fix, Source, Spot, Spots};

/// Stations kept (about 60 bytes each).
pub const MAX_SPOTS: usize = 96;
/// Hotspot callers kept (about 70 bytes each).
pub const MAX_CALLERS: usize = 16;

struct State {
    spots: Spots<MAX_SPOTS>,
    solar: Solar,
    callers: Callers<MAX_CALLERS>,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(State { spots: Spots::new(), solar: Solar::new(), callers: Callers::new() }));

fn g() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// A NUL-terminated string's bytes, or empty for NULL.
///
/// # Safety
/// `p` is NULL or a NUL-terminated string.
unsafe fn bytes<'a>(p: *const c_char) -> &'a [u8] {
    if p.is_null() {
        &[]
    } else {
        // SAFETY: the caller's NUL-terminated string.
        unsafe { CStr::from_ptr(p) }.to_bytes()
    }
}

/// Forget every station.
#[no_mangle]
pub extern "C" fn sbx_hamclock_clear() {
    g().spots.clear();
}

/// How many stations are kept.
#[no_mangle]
pub extern "C" fn sbx_hamclock_count() -> c_int {
    g().spots.len() as c_int
}

/// Forget stations heard more than `max_age` seconds before `now`.
#[no_mangle]
pub extern "C" fn sbx_hamclock_expire(now: u32, max_age: u32) {
    g().spots.expire(now, max_age);
}

/// Add a heard station. `src`: 1 FT8, 2 FT4, 3 WSPR, 4 APRS, 5 DV.
/// `fix`: 0 at the middle of `grid`; 1 at a position it sent
/// (`lat_e6`/`lon_e6`); 2 at its prefix's point (`lat_e6`/`lon_e6`,
/// approximate). `mode` may be NULL (the source's name is used). `khz` 0 =
/// unknown; `snr` -128 = unknown. Returns 0, or -1 if refused (bad call,
/// locator, position, source or fix).
///
/// # Safety
/// `call`, and `grid` and `mode` unless NULL, are NUL-terminated strings.
#[no_mangle]
pub unsafe extern "C" fn sbx_hamclock_spot(
    call: *const c_char,
    src: c_int,
    fix: c_int,
    grid: *const c_char,
    lat_e6: i32,
    lon_e6: i32,
    mode: *const c_char,
    khz: u32,
    snr: c_int,
    now: u32,
) -> c_int {
    let Some(src) = Source::from_code(src) else { return -1 };
    // SAFETY: the caller's strings (see above).
    let (call, grid, mode) = unsafe { (bytes(call), bytes(grid), bytes(mode)) };
    let spot = match fix {
        0 => Spot::at_grid(call, grid, src, now),
        1 => Spot::at_pos(call, lat_e6, lon_e6, Fix::Pos, src, now),
        2 => Spot::at_pos(call, lat_e6, lon_e6, Fix::Prefix, src, now),
        _ => None,
    };
    let Some(mut spot) = spot else { return -1 };
    if !mode.is_empty() {
        spot = spot.with_mode(mode);
    }
    let snr = if snr == -128 { None } else { i8::try_from(snr).ok() };
    g().spots.add(spot.with_signal(khz, snr));
    0
}

/// Which SWPC file `sbx_hamclock_solar_file` is given.
const KIND_KP_JSON: c_int = 1;
const KIND_F107_JSON: c_int = 2;
const KIND_XRAY_JSON: c_int = 3;
const KIND_DAILY_SOLAR_TXT: c_int = 4;
const KIND_DAILY_GEOMAG_TXT: c_int = 5;

/// Read one whole SWPC file (`kind`: 1 noaa-planetary-k-index.json, 2
/// f107_cm_flux.json, 3 xrays-6-hour.json (or -1-day / -3-day), 4
/// daily-solar-indices.txt, 5 daily-geomagnetic-indices.txt) and keep its
/// newest values where they are newer than those kept. Returns 0, or -1
/// for a NULL buffer, an unknown kind or a file that does not read.
///
/// # Safety
/// `buf` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_hamclock_solar_file(kind: c_int, buf: *const u8, len: u32) -> c_int {
    if buf.is_null() {
        return -1;
    }
    // SAFETY: the caller's `len` bytes.
    let b = unsafe { core::slice::from_raw_parts(buf, len as usize) };
    let s = match kind {
        KIND_KP_JSON => solar::kp_json(b),
        KIND_F107_JSON => solar::f107_json(b),
        KIND_XRAY_JSON => solar::xray_json(b),
        KIND_DAILY_SOLAR_TXT => solar::daily_solar_txt(b),
        KIND_DAILY_GEOMAG_TXT => solar::daily_geomag_txt(b),
        _ => None,
    };
    match s {
        Some(s) => {
            g().solar.merge(&s);
            0
        }
        None => -1,
    }
}

/// Forget the solar values.
#[no_mangle]
pub extern "C" fn sbx_hamclock_solar_clear() {
    g().solar = Solar::new();
}

/// The solar values for a screen (layout in the header). Each value is -1
/// when unknown, its time 0.
#[repr(C)]
pub struct SbxHamclockSolar {
    pub sfi_x10: i32,
    pub ssn: i32,
    pub a: i32,
    pub kp_x100: i32,
    /// `B1.6`, NUL-terminated; empty when unknown.
    pub xray: [c_char; 8],
    pub sfi_t: u32,
    pub ssn_t: u32,
    pub a_t: u32,
    pub kp_t: u32,
    pub xray_t: u32,
}

/// Fill `out`; returns 0, or -1 for NULL.
///
/// # Safety
/// `out` is NULL or points to a `struct sbx_hamclock_solar`.
#[no_mangle]
pub unsafe extern "C" fn sbx_hamclock_solar_get(out: *mut SbxHamclockSolar) -> c_int {
    if out.is_null() {
        return -1;
    }
    let s = &g().solar;
    let v = |x: Option<solar::At<u16>>| x.map_or((-1, 0), |a| (i32::from(a.v), a.t));
    let (sfi_x10, sfi_t) = v(s.sfi_x10);
    let (ssn, ssn_t) = v(s.ssn);
    let (a, a_t) = v(s.a);
    let (kp_x100, kp_t) = v(s.kp_x100);
    let mut xray = [0 as c_char; 8];
    let mut xray_t = 0;
    if let Some(x) = s.xray {
        let mut b = [0u8; 8];
        let mut w = hamclock::SliceWriter::new(&mut b[..7]);
        let _ = core::fmt::Write::write_fmt(&mut w, format_args!("{}{}.{}", char::from(x.v.letter), x.v.tenths / 10, x.v.tenths % 10));
        let n = w.len;
        for (d, s) in xray.iter_mut().zip(&b[..n]) {
            *d = *s as c_char;
        }
        xray_t = x.t;
    }
    // SAFETY: checked non-NULL; the caller's struct.
    unsafe {
        *out = SbxHamclockSolar { sfi_x10, ssn, a, kp_x100, xray, sfi_t, ssn_t, a_t, kp_t, xray_t };
    }
    0
}

/// The page's feed (format in docs/HAMCLOCK_WEB.md) into `out`. `now` is
/// the clock the stations were added on; `utc` seconds since 1970, 0 if
/// unknown. `has_own` 0 leaves the position out; `grid` NULL or empty
/// works it out from the position. `hz` 0 leaves the radio out; `mode`
/// may be NULL. Returns the length written (not NUL-terminated; always
/// whole JSON, the oldest stations left out if they do not fit), 0 if not
/// even an empty list fits, -1 for a NULL buffer.
///
/// # Safety
/// `out` points to `cap` bytes; `grid` and `mode` are NULL or
/// NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_hamclock_json(
    now: u32,
    utc: u32,
    has_own: c_int,
    own_lat_e6: i32,
    own_lon_e6: i32,
    grid: *const c_char,
    hz: u32,
    mode: *const c_char,
    out: *mut c_char,
    cap: u32,
) -> c_int {
    if out.is_null() {
        return -1;
    }
    // SAFETY: the caller's buffer and strings (see above).
    let (dst, grid, mode) = unsafe { (core::slice::from_raw_parts_mut(out as *mut u8, cap as usize), bytes(grid), bytes(mode)) };
    let st = g();
    let h = Header {
        now,
        utc: (utc != 0).then_some(utc),
        own: (has_own != 0).then_some(Own { lat_e6: own_lat_e6, lon_e6: own_lon_e6, grid }),
        radio: (hz != 0).then_some(Radio { hz, mode }),
        solar: Some(&st.solar),
    };
    c_int::try_from(feed_json(&h, &st.spots, dst)).unwrap_or(0)
}

/// Bytes of `.bss` the HamClock state takes (stations, solar values and
/// hotspot callers), for the memory checks.
#[no_mangle]
pub extern "C" fn sbx_hamclock_state_size() -> u32 {
    core::mem::size_of::<State>() as u32
}

/// Forget every hotspot caller.
#[no_mangle]
pub extern "C" fn sbx_hamclock_hotspot_clear() {
    g().callers.clear();
}

/// How many hotspot callers are kept.
#[no_mangle]
pub extern "C" fn sbx_hamclock_hotspot_count() -> c_int {
    g().callers.len() as c_int
}

/// Forget hotspot callers heard more than `max_age` seconds before `now`.
#[no_mangle]
pub extern "C" fn sbx_hamclock_hotspot_expire(now: u32, max_age: u32) {
    g().callers.expire(now, max_age);
}

/// A talk group (`tg` non-zero) or a room name (`room` non-NULL and not
/// empty), or none. `None` for a room name that is not allowed.
fn target(tg: u32, room: &[u8]) -> Option<Target> {
    if tg != 0 {
        Some(Target::Tg(tg))
    } else if room.is_empty() {
        Some(Target::None)
    } else {
        Target::room(room)
    }
}

/// Add or refresh a hotspot caller (an over on the hotspot). `mode`:
/// "DMR", "YSF", "D-STAR", "M17", "P25", "NXDN". `dir` 0 from a radio on
/// RF, 1 from the network. `tg` the talk group or numbered room (0 none),
/// else `room` a name (1-16 of letters, digits, space and `-_./#`; NULL
/// none). `fix`: -1 no place known (listed, not drawn), 0 the middle of
/// `grid`, 1 a position it sent, 2 its prefix's point (approximate).
/// `now` is the clock given to `sbx_hamclock_hotspot_json`. A new over
/// from the same call replaces its entry, keeping a place already known
/// when this one has none. Returns 0, or -1 if refused.
///
/// # Safety
/// `call` and `mode` are NUL-terminated; `room` and `grid` are NULL or
/// NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_hamclock_hotspot_caller(
    call: *const c_char,
    mode: *const c_char,
    dir: c_int,
    tg: u32,
    room: *const c_char,
    fix: c_int,
    grid: *const c_char,
    lat_e6: i32,
    lon_e6: i32,
    now: u32,
) -> c_int {
    // SAFETY: the caller's strings (see above).
    let (call, mode, room, grid) = unsafe { (bytes(call), bytes(mode), bytes(room), bytes(grid)) };
    let dir = match dir {
        0 => Dir::Rf,
        1 => Dir::Net,
        _ => return -1,
    };
    let Some(tgt) = target(tg, room) else { return -1 };
    let place = match fix {
        -1 => None,
        0 => match Place::grid(grid) {
            Some(p) => Some(p),
            None => return -1,
        },
        1 | 2 => match Place::at(lat_e6, lon_e6, if fix == 1 { Fix::Pos } else { Fix::Prefix }) {
            Some(p) => Some(p),
            None => return -1,
        },
        _ => return -1,
    };
    let Some(c) = Caller::new(call, mode, dir, tgt, place, now) else { return -1 };
    g().callers.add(c);
    0
}

/// The hotspot document (docs/HAMCLOCK_ENDPOINTS.md, `/hamclock/hotspot.json`)
/// into `out`: `on` 1 when the hotspot runs, its `mode` (NULL or "" left
/// out) and where it is linked (`tg`, else `room`). Returns the length
/// (not NUL-terminated; always whole JSON, the oldest callers left out if
/// they do not fit), 0 if not even an empty list fits, -1 for a NULL
/// buffer or a room name that is not allowed.
///
/// # Safety
/// `out` points to `cap` bytes; `mode` and `room` are NULL or
/// NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_hamclock_hotspot_json(now: u32, on: c_int, mode: *const c_char, tg: u32, room: *const c_char, out: *mut c_char, cap: u32) -> c_int {
    if out.is_null() {
        return -1;
    }
    // SAFETY: the caller's buffer and strings (see above).
    let (dst, mode, room) = unsafe { (core::slice::from_raw_parts_mut(out as *mut u8, cap as usize), bytes(mode), bytes(room)) };
    let Some(target) = target(tg, room) else { return -1 };
    let h = hotspot::Head { now, on: on != 0, mode, target };
    c_int::try_from(hotspot::hotspot_json(&h, &g().callers, dst)).unwrap_or(0)
}

/// The panel's space weather from a WEATHER cache record (the bytes
/// `sbx_wx_cache_save` writes, or WEATHER.BIN as read from the card),
/// merged with any SWPC files given to `sbx_hamclock_solar_file` (the
/// newer value wins). A record that is missing or not sound gives none.
fn space_from(rec: Option<&[u8]>, wx_why: c_int) -> Space {
    let mut sp = Space::default();
    if let Some(wx) = rec.and_then(weather::cache::load) {
        let s = wx.space;
        sp.solar = s.solar;
        if let Some(sc) = s.scales {
            let now = sc.now();
            sp.scales = Some(ScalesNow { t: now.t, r: now.r, s: now.s, g: now.g });
            for (d, src) in sp.days.iter_mut().zip(sc.days.iter().skip(1)) {
                // A day the file did not give is all default: leave it out.
                if src.t != 0 {
                    *d = Some(ScaleDay { t: src.t, r_minor_pct: src.r_minor_pct, r_major_pct: src.r_major_pct, s_pct: src.s_pct, g: src.g });
                }
            }
        }
        sp.fetched = (wx.space_at != 0).then_some(wx.space_at);
    }
    sp.solar.merge(&g().solar);
    // The WEATHER page's reason (SBX_WX_WHY_*), where it applies to NOAA:
    // the position and NWS-coverage reasons do not.
    sp.problem = match wx_why {
        1 => Some(NoData::WifiOff),
        2 => Some(NoData::NotJoined),
        4 => Some(NoData::NoInternet),
        5 => Some(NoData::RateLimited),
        6 => Some(NoData::Refused),
        8 => Some(NoData::ParseError),
        10 if sp.fetched.is_none() => Some(NoData::Waiting),
        _ => None,
    };
    sp
}

/// The solar and propagation panel (`/hamclock/space.json`) into `out`:
/// SFI, Kp, A, sunspot number, X-ray class, NOAA R/S/G now and the next
/// days, their ages and source, the reason when there is no (fresh) data,
/// and the band-condition estimate by day and night with the stations the
/// decoders heard on each band group in the last 30 min (from the
/// stations given to `sbx_hamclock_spot`, on the clock `now`). `rec` is a
/// WEATHER cache record (`sbx_wx_cache_save`; NULL or 0 bytes: none);
/// `utc` seconds since 1970 (0 unknown: ages not judged); `wx_why` the
/// WEATHER page's `SBX_WX_WHY_*` reason (`sbx_wx_status`), 0 if none.
/// Returns the length (not NUL-terminated, always whole JSON; 1536 bytes
/// are always enough), 0 if it does not fit, -1 for a NULL buffer.
///
/// About 4 KB of stack while the record is read.
///
/// # Safety
/// `rec` is NULL or points to `rec_len` bytes; `out` points to `cap`
/// bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_hamclock_space_json(rec: *const u8, rec_len: u32, utc: u32, now: u32, wx_why: c_int, out: *mut c_char, cap: u32) -> c_int {
    if out.is_null() {
        return -1;
    }
    // SAFETY: the caller's bytes (see above).
    let (rec, dst) = unsafe {
        (
            (!rec.is_null() && rec_len != 0).then(|| core::slice::from_raw_parts(rec, rec_len as usize)),
            core::slice::from_raw_parts_mut(out as *mut u8, cap as usize),
        )
    };
    let sp = space_from(rec, wx_why);
    let heard = bands::heard(&g().spots, now);
    c_int::try_from(space::space_json(&sp, &heard, utc, dst)).unwrap_or(0)
}

#[cfg(test)]
mod tests {
    use super::*;
    use core::ffi::c_char;
    use std::sync::Mutex;

    static LOCK: Mutex<()> = Mutex::new(());

    fn json(cap: u32) -> (c_int, String) {
        let mut b = vec![0 as c_char; cap as usize];
        let n = unsafe { sbx_hamclock_json(1000, 1_797_600_000, 1, 41_500_000, -73_000_000, core::ptr::null(), 14_074_000, c"USB".as_ptr(), b.as_mut_ptr(), cap) };
        (n, String::from_utf8(b[..n.max(0) as usize].iter().map(|&c| c as u8).collect()).unwrap())
    }

    #[test]
    fn stations_and_solar_come_out_through_the_c_calls() {
        let _l = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        sbx_hamclock_clear();
        sbx_hamclock_solar_clear();
        unsafe {
            assert_eq!(sbx_hamclock_spot(c"K1ABC".as_ptr(), 1, 0, c"FN42".as_ptr(), 0, 0, core::ptr::null(), 14_075, -12, 970), 0);
            assert_eq!(sbx_hamclock_spot(c"N0CALL-9".as_ptr(), 4, 1, core::ptr::null(), 41_250_000, -72_750_000, core::ptr::null(), 144_390, -128, 990), 0);
            assert_eq!(sbx_hamclock_spot(c"K1ABC".as_ptr(), 5, 2, core::ptr::null(), 39_000_000, -98_000_000, c"DMR".as_ptr(), 0, -128, 950), 0);
            // Refused: bad source, fix, locator, call.
            assert_eq!(sbx_hamclock_spot(c"K1ABC".as_ptr(), 9, 0, c"FN42".as_ptr(), 0, 0, core::ptr::null(), 0, 0, 1), -1);
            assert_eq!(sbx_hamclock_spot(c"K1ABC".as_ptr(), 1, 3, c"FN42".as_ptr(), 0, 0, core::ptr::null(), 0, 0, 1), -1);
            assert_eq!(sbx_hamclock_spot(c"K1ABC".as_ptr(), 1, 0, core::ptr::null(), 0, 0, core::ptr::null(), 0, 0, 1), -1);
            assert_eq!(sbx_hamclock_spot(core::ptr::null(), 1, 0, c"FN42".as_ptr(), 0, 0, core::ptr::null(), 0, 0, 1), -1);
        }
        assert_eq!(sbx_hamclock_count(), 3);
        let kp = br#"[{"time_tag":"2026-12-17T21:00:00","Kp":1.67,"a_running":6,"station_count":8}]"#;
        assert_eq!(unsafe { sbx_hamclock_solar_file(1, kp.as_ptr(), kp.len() as u32) }, 0);
        let xr = br#"[{"time_tag":"2026-12-18T11:10:00Z","flux":5.67e-05,"energy":"0.1-0.8nm"}]"#;
        assert_eq!(unsafe { sbx_hamclock_solar_file(3, xr.as_ptr(), xr.len() as u32) }, 0);
        assert_eq!(unsafe { sbx_hamclock_solar_file(4, kp.as_ptr(), kp.len() as u32) }, -1, "the wrong reader");
        assert_eq!(unsafe { sbx_hamclock_solar_file(9, kp.as_ptr(), kp.len() as u32) }, -1);
        assert_eq!(unsafe { sbx_hamclock_solar_file(1, core::ptr::null(), 0) }, -1);

        let (n, s) = json(2000);
        assert!(n > 0);
        assert!(s.starts_with(r#"{"v":1,"now":1000,"utc":1797600000,"own":{"lat":41.500000,"lon":-73.000000,"grid":"FN31mm"},"radio":{"hz":14074000,"band":"20m","mode":"USB"},"solar":{"kp":1.67,"kp_t":1797541200,"xray":"M5.6","xray_t":1797592200},"stations":[{"call":"N0CALL-9""#), "{s}");
        assert!(s.contains(r#"{"call":"K1ABC","lat":39.000000,"lon":-98.000000,"fix":"prefix","src":"DV","mode":"DMR","age":50,"fade":100}"#), "{s}");
        assert!(s.ends_with("]}"));
        // Small buffers: whole JSON with fewer stations, then nothing.
        let (n2, s2) = json(n as u32 - 1);
        assert!(n2 > 0 && n2 < n && s2.ends_with("]}"));
        assert_eq!(json(10).0, 0);
        assert_eq!(unsafe { sbx_hamclock_json(0, 0, 0, 0, 0, core::ptr::null(), 0, core::ptr::null(), core::ptr::null_mut(), 10) }, -1);

        let mut o = SbxHamclockSolar { sfi_x10: 0, ssn: 0, a: 0, kp_x100: 0, xray: [0; 8], sfi_t: 9, ssn_t: 9, a_t: 9, kp_t: 9, xray_t: 9 };
        assert_eq!(unsafe { sbx_hamclock_solar_get(&mut o) }, 0);
        assert_eq!((o.sfi_x10, o.ssn, o.a, o.kp_x100), (-1, -1, -1, 167));
        assert_eq!((o.sfi_t, o.kp_t), (0, 1_797_541_200));
        assert_eq!(unsafe { CStr::from_ptr(o.xray.as_ptr()) }.to_bytes(), b"M5.6");
        assert_eq!(unsafe { sbx_hamclock_solar_get(core::ptr::null_mut()) }, -1);

        sbx_hamclock_expire(1000, 20);
        assert_eq!(sbx_hamclock_count(), 1);
        sbx_hamclock_clear();
        sbx_hamclock_solar_clear();
        assert_eq!(sbx_hamclock_count(), 0);
    }

    fn space(rec: Option<&[u8]>, utc: u32, now: u32, why: c_int) -> String {
        let mut b = vec![0 as c_char; 1536];
        let (p, l) = rec.map_or((core::ptr::null(), 0), |r| (r.as_ptr(), r.len() as u32));
        let n = unsafe { sbx_hamclock_space_json(p, l, utc, now, why, b.as_mut_ptr(), 1536) };
        assert!(n > 0, "{n}");
        String::from_utf8(b[..n as usize].iter().map(|&c| c as u8).collect()).unwrap()
    }

    #[test]
    fn space_panel_from_a_weather_record() {
        use weather::swpc::{Day, Scales};
        let _l = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        sbx_hamclock_clear();
        sbx_hamclock_solar_clear();
        const UTC: u32 = 1_797_600_000;
        let mut wx = weather::Weather::new();
        wx.space.solar.sfi_x10 = Some(solar::At { v: 1500, t: UTC - 3600 });
        wx.space.solar.kp_x100 = Some(solar::At { v: 567, t: UTC - 3600 });
        wx.space.solar.a = Some(solar::At { v: 12, t: UTC - 43_200 });
        let d = |t, g| Day { t, r: None, s: None, g, r_minor_pct: Some(20), r_major_pct: Some(1), s_pct: Some(1) };
        wx.space.scales = Some(Scales { days: [Day { t: UTC - 600, r: Some(0), s: Some(0), g: Some(1), ..Day::default() }, d(UTC, Some(1)), d(UTC + 86_400, Some(0)), Day::default()] });
        wx.space_at = UTC - 300;
        let mut rec = vec![0u8; weather::cache::SIZE];
        assert!(weather::cache::save(&wx, &mut rec).is_some());
        // A 20 m decode a minute ago.
        unsafe { assert_eq!(sbx_hamclock_spot(c"K1ABC".as_ptr(), 1, 0, c"FN42".as_ptr(), 0, 0, core::ptr::null(), 14_075, -5, 940), 0) };
        let s = space(Some(&rec), UTC, 1000, 0);
        assert!(s.starts_with(r#"{"v":1,"utc":1797600000,"src":"NOAA SWPC","ok":true,"fetched":1797599700,"age":300,"sfi":150.0,"#), "{s}");
        assert!(s.contains(r#""kp":5.67,"#) && s.contains(r#""a":12,"#), "{s}");
        assert!(s.contains(r#""scales":{"t":1797599400,"r":0,"s":0,"g":1,"days":[{"t":1797600000,"r_minor":20,"r_major":1,"s":1,"g":1},{"t":1797686400,"#), "{s}");
        assert!(!s.contains("1797772800") && !s.contains(r#""t":0"#), "the missing fourth day is left out: {s}");
        // G1: every row one level down from the quiet values at SFI 150.
        assert!(s.contains(r#"{"band":"30-20m","day":"fair","night":"poor","heard":1,"heard_age":60}"#), "{s}");
        assert!(s.contains(r#"{"band":"160-80m","day":"poor","night":"fair","heard":0}"#), "{s}");
        // A broken record: nothing from it, the reason says why.
        rec[100] ^= 1;
        let s = space(Some(&rec), UTC, 1000, 4);
        assert!(s.contains(r#""ok":false,"why":4,"why_text":"No internet through this Wi-Fi""#), "{s}");
        // No record: SWPC files given directly still show.
        let kp = br#"[{"time_tag":"2026-12-18T09:00:00","Kp":2.0,"a_running":6,"station_count":8}]"#;
        assert_eq!(unsafe { sbx_hamclock_solar_file(1, kp.as_ptr(), kp.len() as u32) }, 0);
        let s = space(None, UTC, 1000, 7);
        assert!(s.contains(r#""ok":true"#) && s.contains(r#""kp":2.00"#) && !s.contains("why"), "position/NWS reasons do not apply: {s}");
        sbx_hamclock_solar_clear();
        assert!(space(None, 0, 0, 10).contains(r#""why":9,"#), "first fetch due");
        assert!(space(None, 0, 0, 3).contains(r#""why":1,"#), "never fetched");
        assert_eq!(unsafe { sbx_hamclock_space_json(core::ptr::null(), 0, 0, 0, 0, core::ptr::null_mut(), 10) }, -1);
        let mut small = [0 as c_char; 50];
        assert_eq!(unsafe { sbx_hamclock_space_json(core::ptr::null(), 0, 0, 0, 0, small.as_mut_ptr(), 50) }, 0);
        sbx_hamclock_clear();
    }

    #[test]
    fn hotspot_callers_through_the_c_calls() {
        let _l = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        sbx_hamclock_hotspot_clear();
        let n = core::ptr::null();
        unsafe {
            assert_eq!(sbx_hamclock_hotspot_caller(c"K1ABC".as_ptr(), c"DMR".as_ptr(), 1, 3100, n, 0, c"FN42".as_ptr(), 0, 0, 90), 0);
            assert_eq!(sbx_hamclock_hotspot_caller(c"N0CALL".as_ptr(), c"YSF".as_ptr(), 0, 0, c"America-Link".as_ptr(), -1, n, 0, 0, 95), 0);
            assert_eq!(sbx_hamclock_hotspot_caller(c"N0CALL-7".as_ptr(), c"M17".as_ptr(), 1, 0, n, 2, n, 45_000_000, -79_000_000, 80), 0);
            // Refused: direction, room, fix, grid, position, call, mode.
            assert_eq!(sbx_hamclock_hotspot_caller(c"K1ABC".as_ptr(), c"DMR".as_ptr(), 2, 0, n, -1, n, 0, 0, 1), -1);
            assert_eq!(sbx_hamclock_hotspot_caller(c"K1ABC".as_ptr(), c"DMR".as_ptr(), 0, 0, c"a\"b".as_ptr(), -1, n, 0, 0, 1), -1);
            assert_eq!(sbx_hamclock_hotspot_caller(c"K1ABC".as_ptr(), c"DMR".as_ptr(), 0, 0, n, 3, n, 0, 0, 1), -1);
            assert_eq!(sbx_hamclock_hotspot_caller(c"K1ABC".as_ptr(), c"DMR".as_ptr(), 0, 0, n, 0, n, 0, 0, 1), -1);
            assert_eq!(sbx_hamclock_hotspot_caller(c"K1ABC".as_ptr(), c"DMR".as_ptr(), 0, 0, n, 1, n, 91_000_000, 0, 1), -1);
            assert_eq!(sbx_hamclock_hotspot_caller(n, c"DMR".as_ptr(), 0, 0, n, -1, n, 0, 0, 1), -1);
            assert_eq!(sbx_hamclock_hotspot_caller(c"K1ABC".as_ptr(), n, 0, 0, n, -1, n, 0, 0, 1), -1);
        }
        assert_eq!(sbx_hamclock_hotspot_count(), 3);
        let mut b = [0 as c_char; 1024];
        let len = unsafe { sbx_hamclock_hotspot_json(100, 1, c"DMR".as_ptr(), 3100, n, b.as_mut_ptr(), 1024) };
        let s = String::from_utf8(b[..len as usize].iter().map(|&c| c as u8).collect()).unwrap();
        assert!(s.starts_with(r#"{"v":1,"now":100,"on":true,"mode":"DMR","tg":3100,"callers":[{"call":"N0CALL","mode":"YSF","dir":"rf","room":"America-Link","age":5,"fade":100},{"call":"K1ABC""#), "{s}");
        assert!(s.contains(r#""fix":"prefix","approx":true,"age":20"#) && s.ends_with("]}"), "{s}");
        assert_eq!(unsafe { sbx_hamclock_hotspot_json(100, 0, n, 0, c"bad\"".as_ptr(), b.as_mut_ptr(), 1024) }, -1);
        assert_eq!(unsafe { sbx_hamclock_hotspot_json(100, 0, n, 0, n, core::ptr::null_mut(), 1024) }, -1);
        assert_eq!(unsafe { sbx_hamclock_hotspot_json(100, 0, n, 0, n, b.as_mut_ptr(), 10) }, 0);
        sbx_hamclock_hotspot_expire(100, 12);
        assert_eq!(sbx_hamclock_hotspot_count(), 2);
        sbx_hamclock_hotspot_clear();
        assert_eq!(sbx_hamclock_hotspot_count(), 0);
        assert!(sbx_hamclock_state_size() > 0);
    }
}
