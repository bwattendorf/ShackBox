//! C interface for the repeater directory by GPS (see
//! `include/shackbox_rptdir.h` and the `repeaters` crate): start a search
//! at the radio's position, feed the user's repeater CSV one line at a
//! time, then read the nearest 16. Integers and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};
use repeaters::{Filter, Mode, Nearest, CALL_LEN, NAME_LEN};

pub const SBX_RPT_MAX: usize = 16;

/// C: `struct sbx_rpt`.
#[repr(C)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SbxRpt {
    pub out_khz: u32,
    pub offset_khz: i32,
    /// CTCSS in tenths of a Hz, 0 none.
    pub tone_dhz: i32,
    /// DCS code, 0 none.
    pub dcs: i32,
    /// SBX_RPT_FM .. SBX_RPT_OTHER.
    pub mode: i32,
    pub lat_e7: i32,
    pub lon_e7: i32,
    pub dist_m: u32,
    pub bearing: i32,
    /// NUL-terminated.
    pub call: [u8; CALL_LEN + 1],
    pub name: [u8; NAME_LEN + 1],
}

const NO_FILTER: Filter = Filter {
    lat_e7: 0,
    lon_e7: 0,
    max_km: 0,
    bands: 0,
    modes: 0,
    ahead: None,
};

struct Global(UnsafeCell<Nearest<SBX_RPT_MAX>>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(Nearest::new(NO_FILTER)));

fn g() -> &'static mut Nearest<SBX_RPT_MAX> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// The repeaters kept by the last search (for `sbx_preset_add_nearest`).
pub(crate) fn kept() -> &'static Nearest<SBX_RPT_MAX> {
    g()
}

/// Start a search at `lat_e7`/`lon_e7` (1e-7 degrees). `max_km` 0 = no
/// limit; `band_mask` bits 0..4 = 10 m, 6 m, 2 m, 1.25 m, 70 cm (0 any);
/// `mode_mask` = 1 << SBX_RPT_* (0 any); `course_deg` -1 = any direction,
/// else keep only repeaters within `cone_deg` of it (and any within 5 km).
/// 0, or -1 for a bad position.
#[no_mangle]
pub extern "C" fn sbx_rptdir_begin(
    lat_e7: i32,
    lon_e7: i32,
    max_km: u32,
    band_mask: u32,
    mode_mask: u32,
    course_deg: c_int,
    cone_deg: c_int,
) -> c_int {
    if lat_e7.unsigned_abs() > 900_000_000 || lon_e7.unsigned_abs() > 1_800_000_000 {
        return -1;
    }
    let ahead = match (u16::try_from(course_deg), u16::try_from(cone_deg)) {
        (Ok(c), Ok(w)) if c < 360 && w <= 180 => Some((c, w)),
        _ => None,
    };
    *g() = Nearest::new(Filter {
        lat_e7,
        lon_e7,
        max_km,
        bands: band_mask,
        modes: mode_mask,
        ahead,
    });
    0
}

/// One line of the CSV (without the end of line; a trailing CR is fine).
///
/// # Safety
/// `line` points to `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_rptdir_line(line: *const c_char, n: c_int) {
    if line.is_null() || n < 0 {
        return;
    }
    let b = unsafe { core::slice::from_raw_parts(line as *const u8, n as usize) };
    g().line(b.strip_suffix(b"\r").unwrap_or(b));
}

/// How many were kept (at most 16).
#[no_mangle]
pub extern "C" fn sbx_rptdir_count() -> c_int {
    g().count() as c_int
}

/// Lines read and lines that could not be used.
///
/// # Safety
/// `lines` and `errors` are NULL or point to an int each.
#[no_mangle]
pub unsafe extern "C" fn sbx_rptdir_stats(lines: *mut c_int, errors: *mut c_int) {
    let r = g().reader;
    if !lines.is_null() {
        unsafe { *lines = r.lines as c_int };
    }
    if !errors.is_null() {
        unsafe { *errors = r.errors as c_int };
    }
}

fn mode_code(m: Mode) -> i32 {
    m as i32
}

/// The `i`-th nearest (0 = closest) into `out`: 0, or -1.
///
/// # Safety
/// `out` points to a `struct sbx_rpt`.
#[no_mangle]
pub unsafe extern "C" fn sbx_rptdir_get(i: c_int, out: *mut SbxRpt) -> c_int {
    if out.is_null() || i < 0 {
        return -1;
    }
    let Some(f) = g().get(i as usize) else {
        return -1;
    };
    let r = f.rpt;
    let mut o = SbxRpt {
        out_khz: r.out_khz,
        offset_khz: r.offset_khz,
        tone_dhz: i32::from(r.tone_dhz),
        dcs: i32::from(r.dcs),
        mode: mode_code(r.mode),
        lat_e7: r.lat_e7,
        lon_e7: r.lon_e7,
        dist_m: f.dist_m,
        bearing: i32::from(f.bearing),
        ..Default::default()
    };
    if let Some(d) = o.call.get_mut(..CALL_LEN) {
        d.copy_from_slice(&r.call);
    }
    if let Some(d) = o.name.get_mut(..NAME_LEN) {
        d.copy_from_slice(&r.name);
    }
    unsafe { *out = o };
    0
}

#[cfg(test)]
mod tests {
    #[test]
    fn layout_matches_the_header() {
        assert_eq!(core::mem::size_of::<super::SbxRpt>(), 72);
    }
}
