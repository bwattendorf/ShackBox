//! C interface for the GPS track logger (see `include/shackbox_track.h`
//! and the `track` crate): offer each GPS fix, get back the text to append
//! to the track file (CSV or GPX) when the fix is worth keeping.
//! Integers and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use track::{csv_point, gpx_begin, gpx_end, gpx_point, Decimator, Fix, Keep, Policy, CSV_HEADER};

struct Global(UnsafeCell<Decimator>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(Decimator::new(Policy::DEFAULT)));

fn g() -> &'static mut Decimator {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// Start a track. Each value below 0 takes the default (25 m, 300 s,
/// 20 degrees, new segment after 600 s).
#[no_mangle]
pub extern "C" fn sbx_track_init(
    min_dist_m: c_int,
    max_gap_s: c_int,
    turn_deg: c_int,
    segment_gap_s: c_int,
) {
    let d = Policy::DEFAULT;
    let pick = |v: c_int, def: u32| u32::try_from(v).unwrap_or(def);
    let p = Policy {
        min_dist_m: pick(min_dist_m, d.min_dist_m),
        max_gap_s: pick(max_gap_s, d.max_gap_s),
        turn_deg: u16::try_from(turn_deg)
            .ok()
            .filter(|t| *t <= 180)
            .unwrap_or(d.turn_deg),
        segment_gap_s: pick(segment_gap_s, d.segment_gap_s),
        ..d
    };
    *g() = Decimator::new(p);
}

fn out_slice<'a>(out: *mut u8, cap: c_int) -> Option<&'a mut [u8]> {
    if out.is_null() || cap <= 0 {
        return None;
    }
    // SAFETY: the caller's buffer of `cap` bytes (see each function).
    Some(unsafe { core::slice::from_raw_parts_mut(out, cap as usize) })
}

/// Offer one fix. `alt_dm` is used only when `has_alt` is 1; `course_cdeg`
/// -1 = unknown. When the fix is kept, its line (`gpx` 0: CSV, 1: GPX
/// track point, with a segment break when one is due) is written to `out`
/// and its length returned; 0 = not kept; -1 = `out` too small (the fix is
/// then still counted as kept).
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_track_offer(
    t: u32,
    lat_e7: i32,
    lon_e7: i32,
    has_alt: c_int,
    alt_dm: i32,
    speed_cms: u32,
    course_cdeg: c_int,
    gpx: c_int,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    let f = Fix {
        t,
        lat_e7,
        lon_e7,
        alt_dm: (has_alt != 0).then_some(alt_dm),
        speed_cms,
        course_cdeg: u16::try_from(course_cdeg).ok().filter(|c| *c < 36_000),
    };
    let d = g();
    if d.offer(&f) == Keep::Drop {
        return 0;
    }
    let Some(o) = out_slice(out, cap) else {
        return -1;
    };
    let n = if gpx != 0 {
        gpx_point(&f, d.new_segment && d.kept > 1, o)
    } else {
        csv_point(&f, o)
    };
    n.map_or(-1, |n| n as c_int)
}

/// Start of a GPX file with the track's `name`; or, with `gpx` 0, the CSV
/// header. Length, or -1.
///
/// # Safety
/// `name` is NULL or NUL-terminated; `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_track_begin(
    gpx: c_int,
    name: *const c_char,
    out: *mut u8,
    cap: c_int,
) -> c_int {
    let Some(o) = out_slice(out, cap) else {
        return -1;
    };
    if gpx == 0 {
        let Some(d) = o.get_mut(..CSV_HEADER.len()) else {
            return -1;
        };
        d.copy_from_slice(CSV_HEADER);
        return CSV_HEADER.len() as c_int;
    }
    let nm = if name.is_null() {
        &b"ShackBox track"[..]
    } else {
        unsafe { CStr::from_ptr(name) }.to_bytes()
    };
    gpx_begin(nm, o).map_or(-1, |n| n as c_int)
}

/// End of a GPX file (nothing for CSV). Length, or -1.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_track_end(gpx: c_int, out: *mut u8, cap: c_int) -> c_int {
    if gpx == 0 {
        return 0;
    }
    let Some(o) = out_slice(out, cap) else {
        return -1;
    };
    gpx_end(o).map_or(-1, |n| n as c_int)
}

/// Fixes offered and kept since `init`.
///
/// # Safety
/// Each pointer is NULL or points to an unsigned int.
#[no_mangle]
pub unsafe extern "C" fn sbx_track_counts(offered: *mut u32, kept: *mut u32) {
    let d = g();
    if !offered.is_null() {
        unsafe { *offered = d.offered };
    }
    if !kept.is_null() {
        unsafe { *kept = d.kept };
    }
}
