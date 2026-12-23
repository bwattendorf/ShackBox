//! C interface for the digital-voice network directory (see
//! `include/shackbox_dvdir.h` and the `dvdir` crate): open a validated
//! DVDIR.BIN the firmware holds, browse and search the entries, find the
//! nearest D-STAR repeaters, and keep favourites. Integers and pointers
//! only (no float across the boundary); one task.
//!
//! Nothing here links a reflector or keys the radio: it only tells the
//! picker which network to fill into NET/SERVER/PORT/MODULE. The password
//! is never in the directory; the operator types it.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};
use dvdir::{Dir, Entry, Favourites, Nearest, Query};

/// Most matches a filtered view keeps.
pub const SBX_DVDIR_MAX_MATCH: usize = 256;
/// Nearest D-STAR repeaters kept.
pub const SBX_DVDIR_MAX_NEAR: usize = 16;
/// Most favourites.
pub const SBX_DVDIR_MAX_FAV: usize = 64;

const NAME_N: usize = dvdir::NAME_LEN + 1;
const HOST_N: usize = dvdir::HOST_LEN + 1;
const LOC_N: usize = dvdir::LOC_LEN + 1;

/// C: `struct sbx_dv_entry`. `module` is the D-STAR repeater module letter
/// (`'A'`..) or 0. `dist_m`/`bearing` are only set by a nearest search.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxDvEntry {
    /// SBX_DV_DMR .. SBX_DV_TG (see the header).
    pub kind: i32,
    /// 1 if ShackBox can link this kind, else 0 (grey it out).
    pub supported: i32,
    pub number: u32,
    pub port: i32,
    /// D-STAR repeater module letter, else 0.
    pub module: i32,
    pub lat_e7: i32,
    pub lon_e7: i32,
    /// Has a position (1/0).
    pub has_pos: i32,
    pub dist_m: u32,
    pub bearing: i32,
    pub name: [u8; NAME_N],
    pub host: [u8; HOST_N],
    pub loc: [u8; LOC_N],
}

impl Default for SbxDvEntry {
    fn default() -> Self {
        SbxDvEntry {
            kind: 0,
            supported: 0,
            number: 0,
            port: 0,
            module: 0,
            lat_e7: 0,
            lon_e7: 0,
            has_pos: 0,
            dist_m: 0,
            bearing: 0,
            name: [0; NAME_N],
            host: [0; HOST_N],
            loc: [0; LOC_N],
        }
    }
}

struct State {
    dir: Option<Dir<'static>>,
    matches: [u32; SBX_DVDIR_MAX_MATCH],
    match_n: usize,
    near: Nearest<SBX_DVDIR_MAX_NEAR>,
    fav: Favourites<SBX_DVDIR_MAX_FAV>,
}

struct Global(UnsafeCell<State>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(State {
    dir: None,
    matches: [0; SBX_DVDIR_MAX_MATCH],
    match_n: 0,
    near: Nearest::new(0, 0),
    fav: Favourites::new(),
}));

fn g() -> &'static mut State {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

fn copy_cstr(dst: &mut [u8], src: &[u8]) {
    for d in dst.iter_mut() {
        *d = 0;
    }
    for (d, &c) in dst.iter_mut().zip(src.iter()) {
        *d = c;
    }
}

fn fill(out: &mut SbxDvEntry, e: &Entry) {
    out.kind = e.kind.code() as i32;
    out.supported = i32::from(e.supported);
    out.number = e.number;
    out.port = i32::from(e.port);
    out.module = e.module().map_or(0, i32::from);
    match e.pos() {
        Some((lat, lon)) => {
            out.lat_e7 = lat;
            out.lon_e7 = lon;
            out.has_pos = 1;
        }
        None => {
            out.lat_e7 = 0;
            out.lon_e7 = 0;
            out.has_pos = 0;
        }
    }
    copy_cstr(&mut out.name, e.name_bytes());
    copy_cstr(&mut out.host, e.host_bytes());
    copy_cstr(&mut out.loc, e.loc_bytes());
}

/// Open a DVDIR.BIN the firmware has loaded into a buffer it keeps alive.
/// Returns the entry count, or -1 if the file is not a valid directory.
/// The filter starts matching everything.
///
/// # Safety
/// `data` points to `n` bytes that stay valid and unchanged until the next
/// `sbx_dvdir_open` or `sbx_dvdir_close`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dvdir_open(data: *const c_char, n: c_int) -> c_int {
    if data.is_null() || n < 0 {
        return -1;
    }
    let bytes = unsafe { core::slice::from_raw_parts(data as *const u8, n as usize) };
    if Dir::open(bytes).is_err() {
        g().dir = None;
        return -1;
    }
    // Keep the buffer as 'static (the firmware owns it).
    let st: &'static [u8] = unsafe { core::slice::from_raw_parts(data as *const u8, n as usize) };
    let dir = Dir::trusting(st);
    g().dir = dir;
    reset_filter();
    g().dir.map_or(-1, |d| d.len() as c_int)
}

/// Forget the open directory (not the favourites).
#[no_mangle]
pub extern "C" fn sbx_dvdir_close() {
    g().dir = None;
    g().match_n = 0;
}

/// Total entry count, or 0 when nothing is open.
#[no_mangle]
pub extern "C" fn sbx_dvdir_count() -> c_int {
    g().dir.map_or(0, |d| d.len() as c_int)
}

/// The build time (seconds since the Unix epoch), 0 if unknown or none open.
#[no_mangle]
pub extern "C" fn sbx_dvdir_built_unix() -> u32 {
    g().dir.map_or(0, |d| d.built_unix())
}

/// The `i`-th entry (0-based, over the whole directory) into `out`.
///
/// # Safety
/// `out` points to a `struct sbx_dv_entry`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dvdir_get(i: c_int, out: *mut SbxDvEntry) -> c_int {
    if out.is_null() || i < 0 {
        return -1;
    }
    let Some(dir) = g().dir else { return -1 };
    let Some(e) = dir.get(i as usize) else {
        return -1;
    };
    let mut o = SbxDvEntry::default();
    fill(&mut o, &e);
    unsafe { *out = o };
    0
}

fn reset_filter() {
    let st = g();
    st.match_n = 0;
    if let Some(dir) = st.dir {
        for i in 0..dir.len() {
            if st.match_n >= SBX_DVDIR_MAX_MATCH {
                break;
            }
            if let Some(slot) = st.matches.get_mut(st.match_n) {
                *slot = i as u32;
                st.match_n += 1;
            }
        }
    }
}

/// Set the filter and return how many entries match (capped at
/// [`SBX_DVDIR_MAX_MATCH`]). `kind_mask` bits are `1 << SBX_DV_*` (0 = any
/// kind); `name`/`country` are substrings (ASCII case-insensitive; NULL or
/// empty = any); `supported_only` non-zero keeps only linkable kinds.
///
/// # Safety
/// `name`/`country` are NULL or point to `name_n`/`country_n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_dvdir_filter(
    kind_mask: u32,
    name: *const c_char,
    name_n: c_int,
    country: *const c_char,
    country_n: c_int,
    supported_only: c_int,
) -> c_int {
    let st = g();
    let Some(dir) = st.dir else {
        st.match_n = 0;
        return 0;
    };
    let name_s = slice_or_empty(name, name_n);
    let country_s = slice_or_empty(country, country_n);
    let q = Query {
        kinds: kind_mask,
        name: name_s,
        country: country_s,
        supported_only: supported_only != 0,
    };
    st.match_n = 0;
    for i in 0..dir.len() {
        if st.match_n >= SBX_DVDIR_MAX_MATCH {
            break;
        }
        if let Some(e) = dir.get(i) {
            if q.matches(&e) {
                if let Some(slot) = st.matches.get_mut(st.match_n) {
                    *slot = i as u32;
                    st.match_n += 1;
                }
            }
        }
    }
    st.match_n as c_int
}

unsafe fn slice_or_empty<'a>(p: *const c_char, n: c_int) -> &'a [u8] {
    if p.is_null() || n <= 0 {
        &[]
    } else {
        unsafe { core::slice::from_raw_parts(p as *const u8, n as usize) }
    }
}

/// The `j`-th match of the current filter (0-based) into `out`: 0, or -1.
///
/// # Safety
/// `out` points to a `struct sbx_dv_entry`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dvdir_filtered_get(j: c_int, out: *mut SbxDvEntry) -> c_int {
    if out.is_null() || j < 0 {
        return -1;
    }
    let st = g();
    let Some(dir) = st.dir else { return -1 };
    let Some(&idx) = st.matches.get(..st.match_n).and_then(|m| m.get(j as usize)) else {
        return -1;
    };
    let Some(e) = dir.get(idx as usize) else {
        return -1;
    };
    let mut o = SbxDvEntry::default();
    fill(&mut o, &e);
    unsafe { *out = o };
    0
}

/// The whole-directory index of the `j`-th filter match, or -1 (so the
/// picker can star/unstar it by index).
#[no_mangle]
pub extern "C" fn sbx_dvdir_filtered_index(j: c_int) -> c_int {
    if j < 0 {
        return -1;
    }
    let st = g();
    st.matches
        .get(..st.match_n)
        .and_then(|m| m.get(j as usize))
        .map_or(-1, |&i| i as c_int)
}

/// Find the nearest D-STAR repeaters to a position (1e-7 degrees). Returns
/// the number kept (at most [`SBX_DVDIR_MAX_NEAR`]), or -1 for a bad
/// position or no open directory.
#[no_mangle]
pub extern "C" fn sbx_dvdir_nearest(lat_e7: i32, lon_e7: i32) -> c_int {
    if lat_e7.unsigned_abs() > 900_000_000 || lon_e7.unsigned_abs() > 1_800_000_000 {
        return -1;
    }
    let st = g();
    let Some(dir) = st.dir else { return -1 };
    st.near = Nearest::new(lat_e7, lon_e7);
    st.near.scan(&dir);
    st.near.count() as c_int
}

/// The `i`-th nearest repeater (0 = closest) into `out`, with its distance
/// and bearing: 0, or -1.
///
/// # Safety
/// `out` points to a `struct sbx_dv_entry`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dvdir_nearest_get(i: c_int, out: *mut SbxDvEntry) -> c_int {
    if out.is_null() || i < 0 {
        return -1;
    }
    let Some(f) = g().near.get(i as usize) else {
        return -1;
    };
    let mut o = SbxDvEntry::default();
    fill(&mut o, &f.entry);
    o.dist_m = f.dist_m;
    o.bearing = i32::from(f.bearing);
    unsafe { *out = o };
    0
}

// --- favourites ----------------------------------------------------------

/// Load the favourites file (DVFAV.BIN). Returns the count, or -1 if the
/// file is not valid (the set is then left empty).
///
/// # Safety
/// `data` points to `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_dvfav_load(data: *const c_char, n: c_int) -> c_int {
    if data.is_null() || n < 0 {
        g().fav = Favourites::new();
        return -1;
    }
    let bytes = unsafe { core::slice::from_raw_parts(data as *const u8, n as usize) };
    match Favourites::load(bytes) {
        Ok(f) => {
            g().fav = f;
            g().fav.len() as c_int
        }
        Err(_) => {
            g().fav = Favourites::new();
            -1
        }
    }
}

/// Empty the favourites set.
#[no_mangle]
pub extern "C" fn sbx_dvfav_clear() {
    g().fav = Favourites::new();
}

/// How many favourites.
#[no_mangle]
pub extern "C" fn sbx_dvfav_count() -> c_int {
    g().fav.len() as c_int
}

/// Whether directory entry `i` is starred (1/0), or -1 on a bad index.
#[no_mangle]
pub extern "C" fn sbx_dvfav_contains(i: c_int) -> c_int {
    if i < 0 {
        return -1;
    }
    let st = g();
    let Some(dir) = st.dir else { return -1 };
    let Some(e) = dir.get(i as usize) else {
        return -1;
    };
    i32::from(st.fav.contains(&e))
}

/// Star/unstar directory entry `i`. Returns 1 if starred afterwards, 0 if
/// not, or -1 on a bad index or when the set is full.
#[no_mangle]
pub extern "C" fn sbx_dvfav_toggle(i: c_int) -> c_int {
    if i < 0 {
        return -1;
    }
    let st = g();
    let Some(dir) = st.dir else { return -1 };
    let Some(e) = dir.get(i as usize) else {
        return -1;
    };
    if !st.fav.contains(&e) && st.fav.is_full() {
        return -1;
    }
    i32::from(st.fav.toggle(&e))
}

/// Write the favourites file into `buf` (capacity `cap`). Returns the bytes
/// written, or -1 if `buf` is too small.
///
/// # Safety
/// `buf` points to `cap` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_dvfav_write(buf: *mut c_char, cap: c_int) -> c_int {
    if buf.is_null() || cap < 0 {
        return -1;
    }
    let out = unsafe { core::slice::from_raw_parts_mut(buf as *mut u8, cap as usize) };
    match g().fav.write(out) {
        Some(w) => w.len() as c_int,
        None => -1,
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use dvdir::Kind;

    #[test]
    fn kind_codes_match_the_header() {
        // The header's SBX_DV_* must equal dvdir::Kind codes.
        assert_eq!(Kind::DmrMaster.code(), 0);
        assert_eq!(Kind::TalkGroup.code(), 10);
    }

    #[test]
    fn struct_size_matches_the_header() {
        // Must equal sizeof(struct sbx_dv_entry) in shackbox_dvdir.h.
        assert_eq!(core::mem::size_of::<SbxDvEntry>(), 156);
    }
}
