//! C interface for satellite tracking (see `include/shackbox_sat.h`).
//!
//! A table of satellites loaded from the card file's text, the station's
//! position, and from those: look angles, Doppler-corrected receive
//! frequency, passes and sky-plot tracks. Receive side only: nothing here
//! keys or tunes the radio.
//!
//! Integers and pointers only (no float or double by value). Times are
//! Unix milliseconds (`int64_t`), angles centidegrees, positions
//! microdegrees. One task only.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};
use sat::look::Observer;
use sat::pass::{find_passes, sky_xy, track, Pass, TrackPoint};
use sat::sgp4::{Error, Sgp4};
use sat::time::{days_to_unix_ms, unix_ms_to_days};
use sat::tle::{CardFile, Entry, Tle, NAME_LEN};

/// Most satellites kept from one card file.
pub const MAX_SATS: usize = 32;
/// Load errors remembered (line and code).
pub const MAX_LOAD_ERRORS: usize = 8;
/// Most passes worked out in one call (the caller's `cap` is also a limit).
const MAX_PASSES: usize = 32;
/// Longest pass search window, seconds (14 days).
const MAX_WINDOW_S: u32 = 14 * 86_400;

pub const E_INDEX: c_int = -1;
pub const E_NO_OBSERVER: c_int = -2;
pub const E_ARG: c_int = -3;
pub const E_TEXT: c_int = -4;
pub const E_ECCENTRICITY: c_int = -11;
pub const E_MEAN_MOTION: c_int = -12;
pub const E_PERTURBED_ECC: c_int = -13;
pub const E_SEMI_LATUS: c_int = -14;
pub const E_DECAYED: c_int = -16;

pub(crate) fn model_err(e: Error) -> c_int {
    match e {
        Error::Eccentricity => E_ECCENTRICITY,
        Error::MeanMotion => E_MEAN_MOTION,
        Error::PerturbedEccentricity => E_PERTURBED_ECC,
        Error::SemiLatusRectum => E_SEMI_LATUS,
        Error::Decayed => E_DECAYED,
    }
}

/// Load error codes (`struct sbx_sat_load_error.code`).
fn tle_err(e: sat::TleError) -> u8 {
    use sat::TleError::*;
    match e {
        TooShort => 1,
        LineNumber => 2,
        Checksum => 3,
        CatalogMismatch => 4,
        BadField => 5,
        OutOfRange => 6,
        NotAscii => 7,
    }
}

#[derive(Clone, Copy)]
struct Slot {
    tle: Tle,
    model: Result<Sgp4, Error>,
}

struct State {
    sats: [Option<Slot>; MAX_SATS],
    n: usize,
    errors: [CLoadError; MAX_LOAD_ERRORS],
    n_errors: u32,
    skipped_full: u32,
    obs: Option<Observer>,
}

struct Global(UnsafeCell<State>);
// One task only (see the module comment).
unsafe impl Sync for Global {}

static S: Global = Global(UnsafeCell::new(State {
    sats: [None; MAX_SATS],
    n: 0,
    errors: [CLoadError {
        line: 0,
        code: 0,
        pad: [0; 3],
    }; MAX_LOAD_ERRORS],
    n_errors: 0,
    skipped_full: 0,
    obs: None,
}));

fn st() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *S.0.get() }
}

/// Same layout as `struct sbx_sat_load_error`.
#[repr(C)]
#[derive(Clone, Copy, Default, Debug, PartialEq)]
pub struct CLoadError {
    pub line: u32,
    pub code: u8,
    pub pad: [u8; 3],
}

/// Same layout as `struct sbx_sat_info`.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct CInfo {
    pub catalog: u32,
    pub pad0: u32,
    pub epoch_ms: i64,
    /// Orbit period, tenths of a second (0 if the set cannot be used).
    pub period_ds: u32,
    pub incl_cdeg: u16,
    /// 0 usable, else the negative error code as a positive number.
    pub status: u8,
    pub pad: u8,
    pub name: [c_char; NAME_LEN + 1],
    pub pad2: [u8; 7],
}

/// Same layout as `struct sbx_sat_look`.
#[repr(C)]
#[derive(Clone, Copy, Default, Debug)]
pub struct CLook {
    pub az_cdeg: u16,
    pub el_cdeg: i16,
    pub range_m: u32,
    /// Negative while approaching.
    pub range_rate_mm_s: i32,
    pub sub_lat_e6: i32,
    pub sub_lon_e6: i32,
    pub alt_m: u32,
}

/// Same layout as `struct sbx_sat_pass`.
#[repr(C)]
#[derive(Clone, Copy, Default, Debug)]
pub struct CPass {
    pub aos_ms: i64,
    pub tca_ms: i64,
    pub los_ms: i64,
    pub max_el_cdeg: i16,
    pub aos_az_cdeg: u16,
    pub tca_az_cdeg: u16,
    pub los_az_cdeg: u16,
    /// 1: already up at the window start; 2: still up at its end.
    pub flags: u8,
    pub pad: [u8; 7],
}

/// Same layout as `struct sbx_sat_point`.
#[repr(C)]
#[derive(Clone, Copy, Default, Debug)]
pub struct CPoint {
    pub t_ms: i64,
    pub az_cdeg: u16,
    pub el_cdeg: i16,
    pub pad: u32,
}

pub(crate) fn cdeg_u(a: f64) -> u16 {
    let c = libm::round(a * 100.0) as i64;
    c.rem_euclid(36_000) as u16
}

pub(crate) fn cdeg_i(a: f64) -> i16 {
    libm::round(a * 100.0).clamp(-9000.0, 9000.0) as i16
}

fn e6(a: f64) -> i32 {
    libm::round(a * 1e6) as i32
}

fn slot(idx: u32) -> Option<&'static Slot> {
    let s = st();
    if (idx as usize) < s.n {
        s.sats[idx as usize].as_ref()
    } else {
        None
    }
}

pub(crate) fn model(idx: u32) -> Result<&'static Sgp4, c_int> {
    match slot(idx) {
        None => Err(E_INDEX),
        Some(Slot { model: Ok(m), .. }) => Ok(m),
        Some(Slot { model: Err(e), .. }) => Err(model_err(*e)),
    }
}

/// Load satellites from the text of a card file (CelesTrak's 3LE form:
/// optional name line, then lines 1 and 2). Replaces the table. Returns
/// how many were kept (sets the model refuses at their epoch included,
/// marked unusable in `sbx_sat_info`), or
/// `E_ARG` / `E_TEXT` (null pointer, not UTF-8). Broken sets are skipped
/// and remembered for `sbx_sat_load_error`.
///
/// # Safety
/// `text` points to `len` readable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_sat_load(text: *const c_char, len: u32) -> c_int {
    if text.is_null() {
        return E_ARG;
    }
    let bytes = unsafe { core::slice::from_raw_parts(text.cast::<u8>(), len as usize) };
    let Ok(text) = core::str::from_utf8(bytes) else {
        return E_TEXT;
    };
    let s = st();
    s.n = 0;
    s.n_errors = 0;
    s.skipped_full = 0;
    s.sats = [None; MAX_SATS];
    for e in CardFile::new(text) {
        match e {
            Entry::Ok(tle) => {
                if s.n == MAX_SATS {
                    s.skipped_full += 1;
                    continue;
                }
                s.sats[s.n] = Some(Slot {
                    tle,
                    model: Sgp4::new(&tle),
                });
                s.n += 1;
            }
            Entry::Err { line, error } => {
                if (s.n_errors as usize) < MAX_LOAD_ERRORS {
                    s.errors[s.n_errors as usize] = CLoadError {
                        line,
                        code: tle_err(error),
                        pad: [0; 3],
                    };
                }
                s.n_errors += 1;
            }
        }
    }
    s.n as c_int
}

/// How many sets the last load skipped as broken (all of them, even
/// beyond those remembered), and how many were left out for lack of room.
///
/// # Safety
/// Each pointer is null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_sat_load_stats(broken: *mut u32, no_room: *mut u32) {
    let s = st();
    if !broken.is_null() {
        unsafe { *broken = s.n_errors };
    }
    if !no_room.is_null() {
        unsafe { *no_room = s.skipped_full };
    }
}

/// The i-th remembered load error. 0, or `E_INDEX`.
///
/// # Safety
/// `out` is writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_sat_load_error(i: u32, out: *mut CLoadError) -> c_int {
    let s = st();
    if out.is_null() {
        return E_ARG;
    }
    if i >= s.n_errors.min(MAX_LOAD_ERRORS as u32) {
        return E_INDEX;
    }
    unsafe { *out = s.errors[i as usize] };
    0
}

#[no_mangle]
pub extern "C" fn sbx_sat_count() -> c_int {
    st().n as c_int
}

/// Index of a catalog number, or `E_INDEX`.
#[no_mangle]
pub extern "C" fn sbx_sat_find(catalog: u32) -> c_int {
    let s = st();
    s.sats[..s.n]
        .iter()
        .position(|x| x.as_ref().is_some_and(|x| x.tle.catalog == catalog))
        .map_or(E_INDEX, |i| i as c_int)
}

/// Name, catalog number, epoch and whether it can be used. 0 or `E_INDEX`.
///
/// # Safety
/// `out` is writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_sat_info(idx: u32, out: *mut CInfo) -> c_int {
    if out.is_null() {
        return E_ARG;
    }
    let Some(sl) = slot(idx) else {
        return E_INDEX;
    };
    let mut name = [0 as c_char; NAME_LEN + 1];
    for (d, &c) in name.iter_mut().zip(sl.tle.name_str().as_bytes()) {
        *d = c as c_char;
    }
    let (period_ds, status) = match &sl.model {
        Ok(m) => (libm::round(m.period_min() * 600.0) as u32, 0),
        Err(e) => (0, (-model_err(*e)) as u8),
    };
    unsafe {
        *out = CInfo {
            catalog: sl.tle.catalog,
            pad0: 0,
            epoch_ms: days_to_unix_ms(sl.tle.epoch_unix_days),
            period_ds,
            incl_cdeg: libm::round(sl.tle.incl_deg * 100.0) as u16,
            status,
            pad: 0,
            name,
            pad2: [0; 7],
        };
    }
    0
}

/// The station: GPS latitude and longitude (microdegrees) and height above
/// the ellipsoid (metres). 0, or `E_ARG` if out of range.
#[no_mangle]
pub extern "C" fn sbx_sat_set_observer(lat_e6: i32, lon_e6: i32, height_m: i32) -> c_int {
    match Observer::new(
        f64::from(lat_e6) / 1e6,
        f64::from(lon_e6) / 1e6,
        f64::from(height_m),
    ) {
        Some(o) => {
            st().obs = Some(o);
            0
        }
        None => E_ARG,
    }
}

pub(crate) fn observer() -> Result<&'static Observer, c_int> {
    st().obs.as_ref().ok_or(E_NO_OBSERVER)
}

/// Where satellite `idx` is at `unix_ms` as seen from the station.
/// 0, or a negative error (no such satellite, no observer, a model error).
///
/// # Safety
/// `out` is writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_sat_look(idx: u32, unix_ms: i64, out: *mut CLook) -> c_int {
    if out.is_null() {
        return E_ARG;
    }
    let r = (|| {
        let m = model(idx)?;
        let o = observer()?;
        o.look(m, unix_ms_to_days(unix_ms)).map_err(model_err)
    })();
    match r {
        Ok(l) => {
            unsafe {
                *out = CLook {
                    az_cdeg: cdeg_u(l.az_deg),
                    el_cdeg: cdeg_i(l.el_deg),
                    range_m: libm::round(l.range_km * 1000.0).clamp(0.0, u32::MAX as f64) as u32,
                    range_rate_mm_s: libm::round(l.range_rate_km_s * 1e6) as i32,
                    sub_lat_e6: e6(l.sat_lat_deg),
                    sub_lon_e6: e6(l.sat_lon_deg),
                    alt_m: libm::round(l.sat_alt_km * 1000.0).clamp(0.0, u32::MAX as f64) as u32,
                };
            }
            0
        }
        Err(e) => e,
    }
}

/// The frequency to listen on at `unix_ms` for a downlink of
/// `downlink_hz`, corrected for Doppler, rounded to 1 Hz. 0 or an error.
///
/// # Safety
/// `rx_hz` is writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_sat_rx_freq(
    idx: u32,
    unix_ms: i64,
    downlink_hz: u32,
    rx_hz: *mut u32,
) -> c_int {
    if rx_hz.is_null() {
        return E_ARG;
    }
    let r = (|| {
        let m = model(idx)?;
        let o = observer()?;
        o.look(m, unix_ms_to_days(unix_ms)).map_err(model_err)
    })();
    match r {
        Ok(l) => {
            let f = libm::round(l.rx_freq_hz(f64::from(downlink_hz)));
            unsafe { *rx_hz = f.clamp(0.0, u32::MAX as f64) as u32 };
            0
        }
        Err(e) => e,
    }
}

/// Passes of satellite `idx` above `min_el_cdeg` from `start_ms` for
/// `window_s` seconds (at most 14 days), at most `cap` (and 32) written
/// to `out`, in time order. Returns how many. If the model failed part
/// way (a decay, say) the passes before it are still returned and
/// `*stopped` (if not null) gets the error code, else 0. A negative
/// return is an error before any search.
///
/// # Safety
/// `out` has room for `cap` entries; `stopped` is null or writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_sat_passes(
    idx: u32,
    start_ms: i64,
    window_s: u32,
    min_el_cdeg: i16,
    out: *mut CPass,
    cap: u32,
    stopped: *mut c_int,
) -> c_int {
    if out.is_null()
        || window_s == 0
        || window_s > MAX_WINDOW_S
        || !(-9000..=9000).contains(&min_el_cdeg)
    {
        return E_ARG;
    }
    let m = match model(idx) {
        Ok(m) => m,
        Err(e) => return e,
    };
    let o = match observer() {
        Ok(o) => o,
        Err(e) => return e,
    };
    let mut tmp = [Pass::default(); MAX_PASSES];
    let n = (cap as usize).min(MAX_PASSES);
    let start = unix_ms_to_days(start_ms);
    let s = find_passes(
        m,
        o,
        start,
        start + f64::from(window_s) / 86_400.0,
        f64::from(min_el_cdeg) / 100.0,
        &mut tmp[..n],
    );
    if !stopped.is_null() {
        unsafe { *stopped = s.stopped.map_or(0, model_err) };
    }
    let dst = unsafe { core::slice::from_raw_parts_mut(out, s.found) };
    for (d, p) in dst.iter_mut().zip(tmp.iter()) {
        *d = CPass {
            aos_ms: days_to_unix_ms(p.aos),
            tca_ms: days_to_unix_ms(p.tca),
            los_ms: days_to_unix_ms(p.los),
            max_el_cdeg: cdeg_i(p.max_el_deg),
            aos_az_cdeg: cdeg_u(p.aos_az_deg),
            tca_az_cdeg: cdeg_u(p.tca_az_deg),
            los_az_cdeg: cdeg_u(p.los_az_deg),
            flags: u8::from(p.up_at_start) | (u8::from(p.up_at_end) << 1),
            pad: [0; 7],
        };
    }
    s.found as c_int
}

/// Sky-plot points from `from_ms` to `to_ms` every `step_s` seconds (the
/// last at `to_ms`), at most `cap`. Returns how many, or an error.
///
/// # Safety
/// `out` has room for `cap` entries.
#[no_mangle]
pub unsafe extern "C" fn sbx_sat_track(
    idx: u32,
    from_ms: i64,
    to_ms: i64,
    step_s: u32,
    out: *mut CPoint,
    cap: u32,
) -> c_int {
    if out.is_null() || step_s == 0 || to_ms < from_ms {
        return E_ARG;
    }
    let m = match model(idx) {
        Ok(m) => m,
        Err(e) => return e,
    };
    let o = match observer() {
        Ok(o) => o,
        Err(e) => return e,
    };
    let dst = unsafe { core::slice::from_raw_parts_mut(out, cap as usize) };
    let mut buf = [TrackPoint::default(); 16];
    let mut written = 0usize;
    // In chunks, so no big buffer is needed on the stack.
    let to = unix_ms_to_days(to_ms);
    let step_days = f64::from(step_s) / 86_400.0;
    let mut from = unix_ms_to_days(from_ms);
    while written < dst.len() {
        let room = (dst.len() - written).min(buf.len());
        let n = match track(m, o, from, to, f64::from(step_s), &mut buf[..room]) {
            Ok(n) => n,
            Err(e) => return model_err(e),
        };
        for (d, p) in dst[written..].iter_mut().zip(buf[..n].iter()) {
            *d = CPoint {
                t_ms: days_to_unix_ms(p.t),
                az_cdeg: cdeg_u(p.az_deg),
                el_cdeg: cdeg_i(p.el_deg),
                pad: 0,
            };
        }
        written += n;
        if n < room || buf[n - 1].t >= to {
            break;
        }
        from = buf[n - 1].t + step_days;
    }
    written as c_int
}

/// Polar sky-plot position: zenith in the middle, horizon at `radius_px`,
/// north up, east right; x right and y down from the centre. Below the
/// horizon is drawn on the rim.
///
/// # Safety
/// `x` and `y` are writable.
#[no_mangle]
pub unsafe extern "C" fn sbx_sat_sky_xy(
    az_cdeg: u16,
    el_cdeg: i16,
    radius_px: u16,
    x: *mut i16,
    y: *mut i16,
) {
    if x.is_null() || y.is_null() {
        return;
    }
    let (fx, fy) = sky_xy(
        f64::from(az_cdeg) / 100.0,
        f64::from(el_cdeg) / 100.0,
        f64::from(radius_px),
    );
    unsafe {
        *x = libm::round(fx) as i16;
        *y = libm::round(fy) as i16;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const ISS: &str = "ISS (ZARYA)\n1 25544U 98067A   08264.51782528 -.00002182  00000-0 -11606-4 0  2927\n2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.72125391563537\n";

    fn load(text: &str) -> c_int {
        unsafe { sbx_sat_load(text.as_ptr().cast(), text.len() as u32) }
    }

    #[test]
    fn whole_flow() {
        let _g = crate::SHARED.lock();
        // A broken set and a deep-space one alongside.
        let geo = "1 26900U 01039A   06106.74503247  .00000045  00000-0  10000-3 0  8290\n2 26900   0.0164 266.5378 0003319  86.1794 182.2590  1.00273847 16981\n";
        let text = format!("{ISS}JUNK\n1 2\n{geo}");
        let n = load(&text);
        assert_eq!(n, 2);
        let (mut broken, mut no_room) = (9, 9);
        unsafe { sbx_sat_load_stats(&mut broken, &mut no_room) };
        assert_eq!((broken, no_room), (1, 0));
        let mut le = CLoadError::default();
        assert_eq!(unsafe { sbx_sat_load_error(0, &mut le) }, 0);
        assert_eq!(le.line, 5);
        assert_eq!(unsafe { sbx_sat_load_error(1, &mut le) }, E_INDEX);

        assert_eq!(sbx_sat_find(25544), 0);
        assert_eq!(sbx_sat_find(26900), 1);
        assert_eq!(sbx_sat_find(1), E_INDEX);
        let mut info = unsafe { core::mem::zeroed::<CInfo>() };
        assert_eq!(unsafe { sbx_sat_info(0, &mut info) }, 0);
        assert_eq!(info.catalog, 25544);
        assert_eq!(info.status, 0);
        let name: Vec<u8> = info
            .name
            .iter()
            .take_while(|&&c| c != 0)
            .map(|&c| c as u8)
            .collect();
        assert_eq!(name, b"ISS (ZARYA)");
        // 15.72 rev/day: about 91.6 minutes.
        assert!(
            (info.period_ds as i32 - 54_960).abs() < 50,
            "{}",
            info.period_ds
        );
        // The geostationary set: deep space, about one day.
        assert_eq!(unsafe { sbx_sat_info(1, &mut info) }, 0);
        assert_eq!(info.status, 0);
        assert!(
            (info.period_ds as i32 - 861_600).abs() < 1000,
            "{}",
            info.period_ds
        );
        assert_eq!(unsafe { sbx_sat_info(2, &mut info) }, E_INDEX);

        let t = info_epoch(0);
        let mut lk = CLook::default();
        st().obs = None; // as at power-on (other tests share the global)
        assert_eq!(unsafe { sbx_sat_look(0, t, &mut lk) }, E_NO_OBSERVER);
        assert_eq!(sbx_sat_set_observer(91_000_000, 0, 0), E_ARG);
        assert_eq!(sbx_sat_set_observer(42_360_000, -71_060_000, 20), 0);
        assert_eq!(unsafe { sbx_sat_look(1, t, &mut lk) }, 0);
        // Geostationary: 35,786 km straight up to about 48,500 km at the
        // far edge of the disc.
        assert!(
            lk.range_m > 35_000_000 && lk.range_m < 48_600_000,
            "{}",
            lk.range_m
        );
        assert!(
            (lk.alt_m as i64 - 35_786_000).abs() < 100_000,
            "{}",
            lk.alt_m
        );
        assert_eq!(unsafe { sbx_sat_look(5, t, &mut lk) }, E_INDEX);
        assert_eq!(unsafe { sbx_sat_look(0, t, &mut lk) }, 0);

        // The same numbers as the library, scaled.
        let obs = Observer::new(42.36, -71.06, 20.0).unwrap();
        let s = slot(0).unwrap().model.unwrap();
        let l = obs.look(&s, unix_ms_to_days(t)).unwrap();
        assert_eq!(lk.az_cdeg, cdeg_u(l.az_deg));
        assert_eq!(lk.el_cdeg, cdeg_i(l.el_deg));
        assert!((f64::from(lk.range_m) - l.range_km * 1000.0).abs() <= 0.5);
        assert!((f64::from(lk.range_rate_mm_s) - l.range_rate_km_s * 1e6).abs() <= 0.5);

        // Passes and Doppler through one.
        let mut ps = [CPass::default(); 8];
        let mut stopped = 99;
        let n = unsafe { sbx_sat_passes(0, t, 86_400, 0, ps.as_mut_ptr(), 8, &mut stopped) };
        assert!(n >= 3, "{n}");
        assert_eq!(stopped, 0);
        let p = ps[0];
        assert!(p.aos_ms < p.tca_ms && p.tca_ms < p.los_ms && p.max_el_cdeg >= 0);
        let (mut early, mut late) = (0u32, 0u32);
        unsafe {
            assert_eq!(
                sbx_sat_rx_freq(0, p.aos_ms + 5000, 145_800_000, &mut early),
                0
            );
            assert_eq!(
                sbx_sat_rx_freq(0, p.los_ms - 5000, 145_800_000, &mut late),
                0
            );
        }
        assert!(early > 145_800_000 && late < 145_800_000, "{early} {late}");

        // Track through the pass, more points than one internal chunk.
        let mut pts = [CPoint::default(); 100];
        let k = unsafe { sbx_sat_track(0, p.aos_ms, p.los_ms, 10, pts.as_mut_ptr(), 100) };
        let expect = ((p.los_ms - p.aos_ms) as f64 / 10_000.0).ceil() as c_int + 1;
        assert!((k - expect).abs() <= 1, "{k} vs {expect}");
        assert!(k > 16);
        assert_eq!(pts[0].t_ms, p.aos_ms);
        assert_eq!(pts[k as usize - 1].t_ms, p.los_ms);
        for w in pts[..k as usize].windows(2) {
            assert!(w[1].t_ms > w[0].t_ms && w[1].t_ms - w[0].t_ms <= 10_000);
        }
        let k3 = unsafe { sbx_sat_track(0, p.aos_ms, p.los_ms, 10, pts.as_mut_ptr(), 3) };
        assert_eq!(k3, 3);

        // Bad arguments.
        unsafe {
            assert_eq!(
                sbx_sat_passes(0, t, 0, 0, ps.as_mut_ptr(), 8, core::ptr::null_mut()),
                E_ARG
            );
            assert_eq!(
                sbx_sat_passes(
                    0,
                    t,
                    15 * 86_400,
                    0,
                    ps.as_mut_ptr(),
                    8,
                    core::ptr::null_mut()
                ),
                E_ARG
            );
            assert_eq!(
                sbx_sat_passes(0, t, 3600, 9001, ps.as_mut_ptr(), 8, core::ptr::null_mut()),
                E_ARG
            );
            assert_eq!(sbx_sat_track(0, t, t - 1, 10, pts.as_mut_ptr(), 3), E_ARG);
            assert_eq!(sbx_sat_load(core::ptr::null(), 0), E_ARG);
            let bad = [0xffu8, 0xfe];
            assert_eq!(sbx_sat_load(bad.as_ptr().cast(), 2), E_TEXT);
        }

        // Sky plot.
        let (mut x, mut y) = (0i16, 0i16);
        unsafe { sbx_sat_sky_xy(9000, 0, 100, &mut x, &mut y) };
        assert_eq!((x, y), (100, 0));
        unsafe { sbx_sat_sky_xy(0, 4500, 100, &mut x, &mut y) };
        assert_eq!((x, y), (0, -50));
    }

    fn info_epoch(i: u32) -> i64 {
        let mut info = unsafe { core::mem::zeroed::<CInfo>() };
        unsafe { sbx_sat_info(i, &mut info) };
        info.epoch_ms
    }

    #[test]
    fn a_set_refused_at_its_epoch() {
        let _g = crate::SHARED.lock();
        // Published case 33334 (error 3 at the epoch): it loads, is marked
        // unusable, and gives its error when asked. (The published line 1
        // carries a wrong check digit; corrected here to 6.)
        let bad = "1 33334U 78066F   06174.85818871  .00000620  00000-0  10000-3 0  6806\n2 33334  68.4714 236.1303 5602877 123.7484 302.5767  0.00001000 67521\n";
        assert_eq!(load(bad), 1);
        let mut info = unsafe { core::mem::zeroed::<CInfo>() };
        assert_eq!(unsafe { sbx_sat_info(0, &mut info) }, 0);
        assert_eq!(info.status as c_int, -E_PERTURBED_ECC);
        assert_eq!(info.period_ds, 0);
        assert_eq!(sbx_sat_set_observer(0, 0, 0), 0);
        let mut lk = CLook::default();
        assert_eq!(
            unsafe { sbx_sat_look(0, info.epoch_ms, &mut lk) },
            E_PERTURBED_ECC
        );
        let mut ps = [CPass::default(); 2];
        assert_eq!(
            unsafe {
                sbx_sat_passes(
                    0,
                    info.epoch_ms,
                    3600,
                    0,
                    ps.as_mut_ptr(),
                    2,
                    core::ptr::null_mut(),
                )
            },
            E_PERTURBED_ECC
        );
    }

    #[test]
    fn table_full() {
        let _g = crate::SHARED.lock();
        let text = ISS.repeat(MAX_SATS + 3);
        assert_eq!(load(&text), MAX_SATS as c_int);
        let (mut broken, mut no_room) = (9, 9);
        unsafe { sbx_sat_load_stats(&mut broken, &mut no_room) };
        assert_eq!((broken, no_room), (0, 3));
        // Loading again replaces the table.
        assert_eq!(load(ISS), 1);
        assert_eq!(sbx_sat_count(), 1);
    }

    #[test]
    fn layout_matches_the_header() {
        assert_eq!(core::mem::size_of::<CLook>(), 24);
        assert_eq!(core::mem::size_of::<CPass>(), 40);
        assert_eq!(core::mem::size_of::<CPoint>(), 16);
        assert_eq!(core::mem::size_of::<CLoadError>(), 8);
        assert_eq!(core::mem::size_of::<CInfo>(), 56);
        println!("satellite table: {} bytes", core::mem::size_of::<State>());
    }
}
