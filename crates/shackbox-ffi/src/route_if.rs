//! C interface for repeaters along a route (see `include/shackbox_route.h`
//! and the `route` crate): build a route from a GPX track, a waypoint list
//! or points added one at a time, then feed the user's repeater CSV one
//! line at a time and read the repeaters near the route, in travel order,
//! each with its distance from the route and its position along it.
//!
//! A repeater can also be written out as a one-tap preset line (it only
//! tunes and opens a page; it never transmits), using the shared `presets`
//! builder.
//!
//! The state lives in memory the caller lends (about 21 kB, from its heap
//! while the route page is open), not in a static:
//! `sbx_route_work_size`, `sbx_route_work_init`, the `*_in` calls on that
//! memory, `sbx_route_work_done` before it is freed. Integers and pointers
//! only; one task.

use core::ffi::{c_char, c_int, c_void};
use repeaters::{CALL_LEN, NAME_LEN};
use route::{gpx, insert_hit, length_m, nearest_approach, waypoints, Hit, Point};

use crate::work;

/// Most route points kept (a GPX track; the caller decimates a longer one).
pub const SBX_ROUTE_MAX_PTS: usize = 2000;
/// Most repeaters kept (the nearest in travel order).
pub const SBX_ROUTE_MAX: usize = 64;

/// A repeater placed on the route. C: `struct sbx_route_rpt`.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SbxRouteRpt {
    pub out_khz: u32,
    pub offset_khz: i32,
    /// CTCSS in tenths of a Hz, 0 none.
    pub tone_dhz: i32,
    /// DCS code, 0 none.
    pub dcs: i32,
    /// SBX_RPT_* (the same codes as the repeater directory).
    pub mode: i32,
    pub lat_e7: i32,
    pub lon_e7: i32,
    /// Shortest distance from the route, metres.
    pub dist_m: u32,
    /// Position along the route of the nearest approach, metres.
    pub along_m: u64,
    /// NUL-terminated.
    pub call: [u8; CALL_LEN + 1],
    pub name: [u8; NAME_LEN + 1],
}

impl Default for SbxRouteRpt {
    fn default() -> Self {
        SbxRouteRpt {
            out_khz: 0,
            offset_khz: 0,
            tone_dhz: 0,
            dcs: 0,
            mode: 0,
            lat_e7: 0,
            lon_e7: 0,
            dist_m: 0,
            along_m: 0,
            call: [0; CALL_LEN + 1],
            name: [0; NAME_LEN + 1],
        }
    }
}

struct State {
    pts: [Point; SBX_ROUTE_MAX_PTS],
    npts: usize,
    hits: [Option<Hit>; SBX_ROUTE_MAX],
    reader: repeaters::Reader,
    matched: u32,
    max_m: u32,
    len_m: u64,
    searching: bool,
}

impl State {
    fn new() -> State {
        State {
            pts: [Point::new(0, 0); SBX_ROUTE_MAX_PTS],
            npts: 0,
            hits: [None; SBX_ROUTE_MAX],
            reader: repeaters::Reader::new(),
            matched: 0,
            max_m: 0,
            len_m: 0,
            searching: false,
        }
    }

    fn route(&self) -> &[Point] {
        self.pts.get(..self.npts).unwrap_or(&[])
    }
}

const TAG: u32 = 0x524F_5554; // "ROUT"

/// A `work` not made by `sbx_route_work_init` (or after done).
pub const SBX_ROUTE_BAD_WORK: c_int = -99;

/// # Safety
/// `work` is null or an area given to `sbx_route_work_init` (not freed);
/// one task; the reference is not kept past the call.
unsafe fn g<'a>(work: *mut c_void) -> Option<&'a mut State> {
    // SAFETY: as the caller promises.
    unsafe { work::get::<State>(work, TAG) }
}

/// Bytes `sbx_route_work_init` needs (about 21 kB).
#[no_mangle]
pub extern "C" fn sbx_route_work_size() -> u32 {
    work::size::<State>()
}

/// Make an empty route in `mem` (`len` bytes, any alignment; the caller's
/// until `sbx_route_work_done`). 0, -1 `mem` NULL, -2 `len` too small.
///
/// # Safety
/// `mem` is null or `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_route_work_init(mem: *mut c_void, len: u32) -> c_int {
    // SAFETY: the caller's memory; the state is written in place.
    unsafe { work::place::<State>(mem, len, TAG, |p| p.write(State::new())) }
}

/// Mark `work` unused (later calls refused); the caller may then free it.
///
/// # Safety
/// `work` is null or an area given to `sbx_route_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_route_work_done(work: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<State>(work, TAG) }
}

/// Clear the route and any search, ready for new points.
///
/// # Safety
/// `work` as for `sbx_route_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_route_clear_in(work: *mut c_void) {
    // SAFETY: as the caller promises.
    if let Some(s) = unsafe { g(work) } {
        s.npts = 0;
        s.searching = false;
        s.hits = [None; SBX_ROUTE_MAX];
        s.reader = repeaters::Reader::new();
        s.matched = 0;
    }
}

fn add_point(s: &mut State, lat_e7: i32, lon_e7: i32) -> bool {
    let p = Point::new(lat_e7, lon_e7);
    if !p.valid() {
        return false;
    }
    match s.pts.get_mut(s.npts) {
        Some(slot) => {
            *slot = p;
            s.npts += 1;
            s.searching = false;
            true
        }
        None => false,
    }
}

/// Add one route point (1e-7 degrees). 0, -1 bad work, -2 full, -3 bad
/// coordinate.
///
/// # Safety
/// `work` as for `sbx_route_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_route_point_in(work: *mut c_void, lat_e7: i32, lon_e7: i32) -> c_int {
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_ROUTE_BAD_WORK;
    };
    if s.npts >= SBX_ROUTE_MAX_PTS {
        return -2;
    }
    if add_point(s, lat_e7, lon_e7) {
        0
    } else {
        -3
    }
}

/// Parse a GPX document and append its track/route/waypoint points to the
/// route. How many points were added, or `SBX_ROUTE_BAD_WORK`.
///
/// # Safety
/// `work` as above; `bytes` points to `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_route_gpx_in(
    work: *mut c_void,
    bytes: *const c_char,
    n: c_int,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_ROUTE_BAD_WORK;
    };
    if bytes.is_null() || n < 0 {
        return 0;
    }
    // SAFETY: n bytes at bytes.
    let b = unsafe { core::slice::from_raw_parts(bytes as *const u8, n as usize) };
    append(s, |pts| gpx::parse(b, pts))
}

/// Parse a waypoint list (`lat,lon` a line) and append its points. How many
/// were added, or `SBX_ROUTE_BAD_WORK`.
///
/// # Safety
/// `work` as above; `bytes` points to `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_route_waypoints_in(
    work: *mut c_void,
    bytes: *const c_char,
    n: c_int,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_ROUTE_BAD_WORK;
    };
    if bytes.is_null() || n < 0 {
        return 0;
    }
    // SAFETY: n bytes at bytes.
    let b = unsafe { core::slice::from_raw_parts(bytes as *const u8, n as usize) };
    append(s, |pts| waypoints(b, pts))
}

/// Parse into the free tail of the point buffer, then count the new points.
fn append(s: &mut State, parse: impl FnOnce(&mut [Point]) -> (usize, usize)) -> c_int {
    s.searching = false;
    let start = s.npts;
    let Some(tail) = s.pts.get_mut(start..) else {
        return 0;
    };
    let (n, _) = parse(tail);
    s.npts = start + n;
    n as c_int
}

/// Finish the route and start a search keeping repeaters within `max_m`
/// metres of it (0 = no limit). Clears any earlier results. The number of
/// route points, or -1 if the route is empty, or `SBX_ROUTE_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_route_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_route_begin_in(work: *mut c_void, max_m: u32) -> c_int {
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_ROUTE_BAD_WORK;
    };
    if s.npts == 0 {
        return -1;
    }
    s.len_m = length_m(s.route());
    s.max_m = max_m;
    s.hits = [None; SBX_ROUTE_MAX];
    s.reader = repeaters::Reader::new();
    s.matched = 0;
    s.searching = true;
    s.npts as c_int
}

/// One line of the repeater CSV (without the end of line; a trailing CR is
/// fine). Does nothing until `sbx_route_begin_in`.
///
/// # Safety
/// `work` as above; `line` points to `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_route_line_in(work: *mut c_void, line: *const c_char, n: c_int) {
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { g(work) }) else {
        return;
    };
    if !s.searching || line.is_null() || n < 0 {
        return;
    }
    // SAFETY: n bytes at line.
    let b = unsafe { core::slice::from_raw_parts(line as *const u8, n as usize) };
    let b = b.strip_suffix(b"\r").unwrap_or(b);
    let Ok(Some(r)) = s.reader.line(b) else {
        return;
    };
    let Some(ap) = nearest_approach(s.route(), r.lat_e7, r.lon_e7) else {
        return;
    };
    if s.max_m != 0 && ap.dist_m > s.max_m {
        return;
    }
    s.matched = s.matched.wrapping_add(1);
    insert_hit(
        &mut s.hits,
        Hit {
            rpt: r,
            dist_m: ap.dist_m,
            along_m: ap.along_m,
        },
    );
}

/// How many repeaters are kept (at most `SBX_ROUTE_MAX`).
///
/// # Safety
/// `work` as above.
#[no_mangle]
pub unsafe extern "C" fn sbx_route_count_in(work: *mut c_void) -> c_int {
    // SAFETY: as the caller promises.
    match unsafe { g(work) } {
        Some(s) => s.hits.iter().take_while(|h| h.is_some()).count() as c_int,
        None => SBX_ROUTE_BAD_WORK,
    }
}

/// The route's total length, metres (0 before `sbx_route_begin_in`).
///
/// # Safety
/// `work` as above.
#[no_mangle]
pub unsafe extern "C" fn sbx_route_len_m_in(work: *mut c_void) -> u64 {
    // SAFETY: as the caller promises.
    unsafe { g(work) }.map_or(0, |s| s.len_m)
}

/// Lines read, lines that could not be used, and repeaters that passed the
/// distance filter (before the keep bound).
///
/// # Safety
/// `work` as above; each out pointer is NULL or points to an int.
#[no_mangle]
pub unsafe extern "C" fn sbx_route_stats_in(
    work: *mut c_void,
    lines: *mut c_int,
    errors: *mut c_int,
    matched: *mut c_int,
) {
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { g(work) }) else {
        return;
    };
    if !lines.is_null() {
        unsafe { *lines = s.reader.lines as c_int };
    }
    if !errors.is_null() {
        unsafe { *errors = s.reader.errors as c_int };
    }
    if !matched.is_null() {
        unsafe { *matched = s.matched as c_int };
    }
}

fn get_hit(s: &State, i: c_int) -> Option<&Hit> {
    if i < 0 {
        return None;
    }
    s.hits.get(i as usize).and_then(|h| h.as_ref())
}

/// The `i`-th kept repeater (0 = first in travel order) into `out`: 0, -1 a
/// bad index or NULL out, `SBX_ROUTE_BAD_WORK`.
///
/// # Safety
/// `work` as above; `out` points to a `struct sbx_route_rpt`.
#[no_mangle]
pub unsafe extern "C" fn sbx_route_get_in(
    work: *mut c_void,
    i: c_int,
    out: *mut SbxRouteRpt,
) -> c_int {
    if out.is_null() {
        return -1;
    }
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_ROUTE_BAD_WORK;
    };
    let Some(h) = get_hit(s, i) else { return -1 };
    let r = h.rpt;
    let mut o = SbxRouteRpt {
        out_khz: r.out_khz,
        offset_khz: r.offset_khz,
        tone_dhz: i32::from(r.tone_dhz),
        dcs: i32::from(r.dcs),
        mode: r.mode as i32,
        lat_e7: r.lat_e7,
        lon_e7: r.lon_e7,
        dist_m: h.dist_m,
        along_m: h.along_m,
        ..Default::default()
    };
    if let Some(d) = o.call.get_mut(..CALL_LEN) {
        d.copy_from_slice(&r.call);
    }
    if let Some(d) = o.name.get_mut(..NAME_LEN) {
        d.copy_from_slice(&r.name);
    }
    // SAFETY: out points to a writable struct.
    unsafe { *out = o };
    0
}

/// Write the `i`-th kept repeater as a one-tap preset line (the preset-file
/// format; it only tunes and opens a page, never transmits) into `out`
/// (`cap` bytes). The line length, 0 if the repeater cannot become a preset
/// (unknown mode or no call) or does not fit, -1 a bad index, or
/// `SBX_ROUTE_BAD_WORK`.
///
/// # Safety
/// `work` as above; `out` points to `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_route_preset_line_in(
    work: *mut c_void,
    i: c_int,
    out: *mut c_char,
    cap: c_int,
) -> c_int {
    if out.is_null() || cap <= 0 {
        return 0;
    }
    // SAFETY: as the caller promises.
    let Some(s) = (unsafe { g(work) }) else {
        return SBX_ROUTE_BAD_WORK;
    };
    let Some(h) = get_hit(s, i) else { return -1 };
    let found = repeaters::Found {
        rpt: h.rpt,
        dist_m: h.dist_m,
        bearing: 0,
    };
    let Some(p) = presets::rpt::from_found(&found) else {
        return 0;
    };
    // SAFETY: cap bytes at out.
    let buf = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, cap as usize) };
    match p.write(buf) {
        Some(n) => n as c_int,
        None => 0,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn layout_matches_the_header() {
        // u32 + 4*i32 + 2*i32 + u32 + u64 + (CALL_LEN+1) + (NAME_LEN+1),
        // padded to 8 for the u64. Keep in step with shackbox_route.h.
        assert_eq!(core::mem::size_of::<SbxRouteRpt>(), 80);
    }

    #[test]
    fn caps_match_the_header() {
        // shackbox_route.h #defines SBX_ROUTE_MAX_PTS and SBX_ROUTE_MAX to
        // these; change both together.
        assert_eq!(SBX_ROUTE_MAX_PTS, 2000);
        assert_eq!(SBX_ROUTE_MAX, 64);
    }
}
