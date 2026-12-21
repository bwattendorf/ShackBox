//! C interface for the HamClock web page's feed (see
//! `include/shackbox_hamclock.h` and the `hamclock` crate): decoders add
//! the stations they place, the web server asks for the JSON, and solar
//! files fetched by whoever can are handed in to be read. Integers and
//! pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use hamclock::feed::{feed_json, Header, Own, Radio};
use hamclock::solar::{self, Solar};
use hamclock::spots::{Fix, Source, Spot, Spots};

/// Stations kept (about 60 bytes each).
pub const MAX_SPOTS: usize = 96;

struct State {
    spots: Spots<MAX_SPOTS>,
    solar: Solar,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(State {
    spots: Spots::new(),
    solar: Solar::new(),
}));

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
    let Some(src) = Source::from_code(src) else {
        return -1;
    };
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
    let snr = if snr == -128 {
        None
    } else {
        i8::try_from(snr).ok()
    };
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
        let _ = core::fmt::Write::write_fmt(
            &mut w,
            format_args!(
                "{}{}.{}",
                char::from(x.v.letter),
                x.v.tenths / 10,
                x.v.tenths % 10
            ),
        );
        let n = w.len;
        for (d, s) in xray.iter_mut().zip(&b[..n]) {
            *d = *s as c_char;
        }
        xray_t = x.t;
    }
    // SAFETY: checked non-NULL; the caller's struct.
    unsafe {
        *out = SbxHamclockSolar {
            sfi_x10,
            ssn,
            a,
            kp_x100,
            xray,
            sfi_t,
            ssn_t,
            a_t,
            kp_t,
            xray_t,
        };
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
    let (dst, grid, mode) = unsafe {
        (
            core::slice::from_raw_parts_mut(out as *mut u8, cap as usize),
            bytes(grid),
            bytes(mode),
        )
    };
    let st = g();
    let h = Header {
        now,
        utc: (utc != 0).then_some(utc),
        own: (has_own != 0).then_some(Own {
            lat_e6: own_lat_e6,
            lon_e6: own_lon_e6,
            grid,
        }),
        radio: (hz != 0).then_some(Radio { hz, mode }),
        solar: Some(&st.solar),
    };
    c_int::try_from(feed_json(&h, &st.spots, dst)).unwrap_or(0)
}

#[cfg(test)]
mod tests {
    use super::*;
    use core::ffi::c_char;
    use std::sync::Mutex;

    static LOCK: Mutex<()> = Mutex::new(());

    fn json(cap: u32) -> (c_int, String) {
        let mut b = vec![0 as c_char; cap as usize];
        let n = unsafe {
            sbx_hamclock_json(
                1000,
                1_797_600_000,
                1,
                41_500_000,
                -73_000_000,
                core::ptr::null(),
                14_074_000,
                c"USB".as_ptr(),
                b.as_mut_ptr(),
                cap,
            )
        };
        (
            n,
            String::from_utf8(b[..n.max(0) as usize].iter().map(|&c| c as u8).collect()).unwrap(),
        )
    }

    #[test]
    fn stations_and_solar_come_out_through_the_c_calls() {
        let _l = LOCK.lock().unwrap_or_else(|e| e.into_inner());
        sbx_hamclock_clear();
        sbx_hamclock_solar_clear();
        unsafe {
            assert_eq!(
                sbx_hamclock_spot(
                    c"K1ABC".as_ptr(),
                    1,
                    0,
                    c"FN42".as_ptr(),
                    0,
                    0,
                    core::ptr::null(),
                    14_075,
                    -12,
                    970
                ),
                0
            );
            assert_eq!(
                sbx_hamclock_spot(
                    c"N0CALL-9".as_ptr(),
                    4,
                    1,
                    core::ptr::null(),
                    41_250_000,
                    -72_750_000,
                    core::ptr::null(),
                    144_390,
                    -128,
                    990
                ),
                0
            );
            assert_eq!(
                sbx_hamclock_spot(
                    c"K1ABC".as_ptr(),
                    5,
                    2,
                    core::ptr::null(),
                    39_000_000,
                    -98_000_000,
                    c"DMR".as_ptr(),
                    0,
                    -128,
                    950
                ),
                0
            );
            // Refused: bad source, fix, locator, call.
            assert_eq!(
                sbx_hamclock_spot(
                    c"K1ABC".as_ptr(),
                    9,
                    0,
                    c"FN42".as_ptr(),
                    0,
                    0,
                    core::ptr::null(),
                    0,
                    0,
                    1
                ),
                -1
            );
            assert_eq!(
                sbx_hamclock_spot(
                    c"K1ABC".as_ptr(),
                    1,
                    3,
                    c"FN42".as_ptr(),
                    0,
                    0,
                    core::ptr::null(),
                    0,
                    0,
                    1
                ),
                -1
            );
            assert_eq!(
                sbx_hamclock_spot(
                    c"K1ABC".as_ptr(),
                    1,
                    0,
                    core::ptr::null(),
                    0,
                    0,
                    core::ptr::null(),
                    0,
                    0,
                    1
                ),
                -1
            );
            assert_eq!(
                sbx_hamclock_spot(
                    core::ptr::null(),
                    1,
                    0,
                    c"FN42".as_ptr(),
                    0,
                    0,
                    core::ptr::null(),
                    0,
                    0,
                    1
                ),
                -1
            );
        }
        assert_eq!(sbx_hamclock_count(), 3);
        let kp =
            br#"[{"time_tag":"2026-12-17T21:00:00","Kp":1.67,"a_running":6,"station_count":8}]"#;
        assert_eq!(
            unsafe { sbx_hamclock_solar_file(1, kp.as_ptr(), kp.len() as u32) },
            0
        );
        let xr = br#"[{"time_tag":"2026-12-18T11:10:00Z","flux":5.67e-05,"energy":"0.1-0.8nm"}]"#;
        assert_eq!(
            unsafe { sbx_hamclock_solar_file(3, xr.as_ptr(), xr.len() as u32) },
            0
        );
        assert_eq!(
            unsafe { sbx_hamclock_solar_file(4, kp.as_ptr(), kp.len() as u32) },
            -1,
            "the wrong reader"
        );
        assert_eq!(
            unsafe { sbx_hamclock_solar_file(9, kp.as_ptr(), kp.len() as u32) },
            -1
        );
        assert_eq!(
            unsafe { sbx_hamclock_solar_file(1, core::ptr::null(), 0) },
            -1
        );

        let (n, s) = json(2000);
        assert!(n > 0);
        assert!(s.starts_with(r#"{"v":1,"now":1000,"utc":1797600000,"own":{"lat":41.500000,"lon":-73.000000,"grid":"FN31mm"},"radio":{"hz":14074000,"band":"20m","mode":"USB"},"solar":{"kp":1.67,"kp_t":1797541200,"xray":"M5.6","xray_t":1797592200},"stations":[{"call":"N0CALL-9""#), "{s}");
        assert!(s.contains(r#"{"call":"K1ABC","lat":39.000000,"lon":-98.000000,"fix":"prefix","src":"DV","mode":"DMR","age":50}"#), "{s}");
        assert!(s.ends_with("]}"));
        // Small buffers: whole JSON with fewer stations, then nothing.
        let (n2, s2) = json(n as u32 - 1);
        assert!(n2 > 0 && n2 < n && s2.ends_with("]}"));
        assert_eq!(json(10).0, 0);
        assert_eq!(
            unsafe {
                sbx_hamclock_json(
                    0,
                    0,
                    0,
                    0,
                    0,
                    core::ptr::null(),
                    0,
                    core::ptr::null(),
                    core::ptr::null_mut(),
                    10,
                )
            },
            -1
        );

        let mut o = SbxHamclockSolar {
            sfi_x10: 0,
            ssn: 0,
            a: 0,
            kp_x100: 0,
            xray: [0; 8],
            sfi_t: 9,
            ssn_t: 9,
            a_t: 9,
            kp_t: 9,
            xray_t: 9,
        };
        assert_eq!(unsafe { sbx_hamclock_solar_get(&mut o) }, 0);
        assert_eq!((o.sfi_x10, o.ssn, o.a, o.kp_x100), (-1, -1, -1, 167));
        assert_eq!((o.sfi_t, o.kp_t), (0, 1_797_541_200));
        assert_eq!(
            unsafe { CStr::from_ptr(o.xray.as_ptr()) }.to_bytes(),
            b"M5.6"
        );
        assert_eq!(unsafe { sbx_hamclock_solar_get(core::ptr::null_mut()) }, -1);

        sbx_hamclock_expire(1000, 20);
        assert_eq!(sbx_hamclock_count(), 1);
        sbx_hamclock_clear();
        sbx_hamclock_solar_clear();
        assert_eq!(sbx_hamclock_count(), 0);
    }
}
