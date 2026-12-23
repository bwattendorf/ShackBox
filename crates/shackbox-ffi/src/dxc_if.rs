//! C interface for the DX cluster library (see `include/shackbox_dxc.h`
//! and the `dxcluster` crate).
//!
//! The firmware owns the telnet socket; this only parses the bytes it
//! reads and keeps the recent spots. Nothing here transmits. The state
//! (the spot store, the worked list for "needed" marks, the filter and a
//! line-assembly buffer) lives in memory the caller lends
//! (`sbx_dxc_work_size`, `sbx_dxc_work_init`, `sbx_dxc_work_done`, see
//! `work.rs`), so it costs nothing while the page is closed. One task.
//!
//! Integers and pointers only: no float or double crosses the interface.

use crate::work;
use core::ffi::{c_int, c_void};
use dxcluster::line::{self, Announce, Line, Solar};
use dxcluster::mode::ModeClass;
use dxcluster::prefix;
use dxcluster::store::{AddResult, SpotStore};
use dxcluster::worked::{self, Needed, WorkedSet};
use dxcluster::Filter;

/// Spots kept.
pub const SBX_DXC_MAX: usize = 64;
/// Worked `(entity, band, mode)` triples kept for "needed" marks.
pub const SBX_DXC_WORKED_MAX: usize = 512;
/// Longest line assembled from the stream (longer lines are truncated).
pub const SBX_DXC_LINE_MAX: usize = 256;

const TAG: u32 = 0x4458_4331; // "DXC1"

struct St {
    store: SpotStore<SBX_DXC_MAX>,
    worked: WorkedSet<SBX_DXC_WORKED_MAX>,
    filter: Filter,
    line: [u8; SBX_DXC_LINE_MAX],
    line_len: usize,
    last_kind: i32,
    last_solar: Solar,
    last_announce: Announce,
}

impl St {
    fn new() -> St {
        St {
            // 15 min dedup window, 1 h age-out by default.
            store: SpotStore::new(900, 3600),
            worked: WorkedSet::new(),
            filter: Filter::all(),
            line: [0; SBX_DXC_LINE_MAX],
            line_len: 0,
            last_kind: KIND_IGNORE,
            last_solar: EMPTY_SOLAR,
            last_announce: Announce {
                from: dxcluster::Buf::new(),
                text: dxcluster::Buf::new(),
            },
        }
    }
}

const EMPTY_SOLAR: Solar = Solar {
    sfi: -1,
    a: -1,
    k: -1,
    r: -1,
    utc_hour: -1,
};

// Line kinds, mirrored in the header.
const KIND_IGNORE: i32 = 0;
const KIND_SPOT: i32 = 1;
const KIND_WWV: i32 = 2;
const KIND_WCY: i32 = 3;
const KIND_ANNOUNCE: i32 = 4;

/// C: one spot with its resolved continent/entity and needed mark.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxDxcSpot {
    pub dx: [u8; 17],
    pub spotter: [u8; 17],
    pub freq_hz: u32,
    pub comment: [u8; 41],
    /// SBX_DXC_MODE_*.
    pub mode: i32,
    /// Band index, or -1 if out of band.
    pub band: i32,
    /// Minutes since 00:00 UTC, or -1.
    pub utc_min: i32,
    pub first: i64,
    pub last: i64,
    pub count: u32,
    /// ADIF DXCC entity code, or 0 if unknown.
    pub dxcc: u32,
    /// Continent code "EU"/"NA"/... NUL-terminated, or "" if unknown.
    pub continent: [u8; 3],
    /// SBX_DXC_NEEDED_*.
    pub needed: i32,
}

/// C: `struct sbx_dxc_solar`.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxDxcSolar {
    pub sfi: i32,
    pub a: i32,
    pub k: i32,
    pub r: i32,
    pub utc_hour: i32,
}

/// C: `struct sbx_dxc_announce`.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxDxcAnnounce {
    pub from: [u8; 17],
    pub text: [u8; 81],
}

fn fill<const N: usize>(dst: &mut [u8; N], src: &[u8]) {
    *dst = [0; N];
    for (d, &s) in dst.iter_mut().zip(src).take(N.saturating_sub(1)) {
        *d = s;
    }
}

fn needed_code(n: Needed) -> i32 {
    match n {
        Needed::Unknown => 0,
        Needed::Worked => 1,
        Needed::NewSlot => 2,
        Needed::NewEntity => 3,
    }
}

fn to_c_spot(
    ent: &dxcluster::store::Entry,
    worked_list: &WorkedSet<SBX_DXC_WORKED_MAX>,
) -> SbxDxcSpot {
    let s = &ent.spot;
    let mut out = SbxDxcSpot {
        dx: [0; 17],
        spotter: [0; 17],
        freq_hz: s.freq_hz,
        comment: [0; 41],
        mode: s.mode as i32,
        band: s.band.map_or(-1, |b| b as i32),
        utc_min: s.utc_min as i32,
        first: ent.first,
        last: ent.last,
        count: ent.count as u32,
        dxcc: 0,
        continent: [0; 3],
        needed: 0,
    };
    fill(&mut out.dx, s.dx.as_bytes());
    fill(&mut out.spotter, s.spotter.as_bytes());
    fill(&mut out.comment, s.comment.as_bytes());
    if let Some(loc) = prefix::lookup(s.dx.as_bytes()) {
        out.dxcc = loc.dxcc as u32;
        let code = loc.continent.code();
        out.continent = [code[0], code[1], 0];
    }
    out.needed = needed_code(worked::mark(s, worked_list));
    out
}

/// # Safety
/// `w` is null or an area from `sbx_dxc_work_init`, used by one task.
unsafe fn on<R>(w: *mut c_void, bad: R, f: impl FnOnce(&mut St) -> R) -> R {
    // SAFETY: as the caller promises.
    match unsafe { work::get::<St>(w, TAG) } {
        Some(st) => f(st),
        None => bad,
    }
}

/// Bytes the caller must lend for the state.
#[no_mangle]
pub extern "C" fn sbx_dxc_work_size() -> u32 {
    work::size::<St>()
}

/// Make an empty DX cluster state in `mem` (`len` bytes, any alignment,
/// the caller's until `sbx_dxc_work_done`). 0, -1 null, -2 too small.
///
/// # Safety
/// `mem` is null or `len` writable bytes the caller owns.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_work_init(mem: *mut c_void, len: u32) -> c_int {
    // SAFETY: the caller's memory; the whole state is written through p.
    unsafe { work::place::<St>(mem, len, TAG, |p| p.write(St::new())) }
}

/// Mark `w` unused; the caller may then free it.
///
/// # Safety
/// `w` is null or an area from `sbx_dxc_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_work_done(w: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<St>(w, TAG) }
}

/// Set the dedup window (s), the maximum age (s, 0 = never) and the dedup
/// frequency tolerance (Hz).
///
/// # Safety
/// `w` is null or an area from `sbx_dxc_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_config(
    w: *mut c_void,
    dedup_window_s: i64,
    max_age_s: i64,
    freq_tol_hz: u32,
) {
    // SAFETY: as the caller promises.
    unsafe {
        on(w, (), |st| {
            st.store.set_dedup_window(dedup_window_s);
            st.store.set_max_age(max_age_s);
            st.store.set_freq_tol(freq_tol_hz);
        })
    }
}

/// Empty the spot store.
///
/// # Safety
/// `w` is null or an area from `sbx_dxc_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_clear(w: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { on(w, (), |st| st.store.clear()) }
}

/// # Safety
/// `p` is null or `len` readable bytes.
unsafe fn bytes<'a>(p: *const u8, len: c_int) -> Option<&'a [u8]> {
    if p.is_null() || len < 0 {
        return None;
    }
    // SAFETY: as the caller promises.
    Some(unsafe { core::slice::from_raw_parts(p, len as usize) })
}

fn record(st: &mut St, line: &Line, now: i64) -> bool {
    match line {
        Line::Spot(s) => {
            st.last_kind = KIND_SPOT;
            matches!(
                st.store.add(*s, now),
                AddResult::Added(_) | AddResult::Replaced(_)
            )
        }
        Line::Wwv(s) => {
            st.last_kind = KIND_WWV;
            st.last_solar = *s;
            false
        }
        Line::Wcy(s) => {
            st.last_kind = KIND_WCY;
            st.last_solar = *s;
            false
        }
        Line::Announce(a) => {
            st.last_kind = KIND_ANNOUNCE;
            st.last_announce = *a;
            false
        }
        Line::Ignore => {
            st.last_kind = KIND_IGNORE;
            false
        }
    }
}

/// Parse one complete line (with or without its CR/LF), storing a spot and
/// recording a WWV/WCY/announcement as the "last" of its kind. Returns the
/// line kind (SBX_DXC_KIND_*), or -1 for a bad pointer.
///
/// # Safety
/// `buf` is null or `len` readable bytes; `w` from `sbx_dxc_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_feed_line(
    w: *mut c_void,
    buf: *const u8,
    len: c_int,
    now: i64,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |st| {
            let b = match bytes(buf, len) {
                Some(b) => b,
                None => return -1,
            };
            let line = line::parse_line(b);
            record(st, &line, now);
            st.last_kind
        })
    }
}

/// Feed a chunk of the raw stream. Complete lines (ending in `\n`) are
/// parsed; an unfinished trailing line is held for the next call. Returns
/// the number of new spots stored in this call, or -1 for a bad pointer.
///
/// # Safety
/// `buf` is null or `len` readable bytes; `w` from `sbx_dxc_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_feed(
    w: *mut c_void,
    buf: *const u8,
    len: c_int,
    now: i64,
) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |st| {
            let b = match bytes(buf, len) {
                Some(b) => b,
                None => return -1,
            };
            let mut added = 0i32;
            for &byte in b {
                if byte == b'\n' {
                    let n = st.line_len.min(SBX_DXC_LINE_MAX);
                    let line = line::parse_line(st.line.get(..n).unwrap_or(&[]));
                    if record(st, &line, now) {
                        added = added.saturating_add(1);
                    }
                    st.line_len = 0;
                } else if st.line_len < SBX_DXC_LINE_MAX {
                    if let Some(slot) = st.line.get_mut(st.line_len) {
                        *slot = byte;
                        st.line_len += 1;
                    }
                }
                // Overflowing bytes before a newline are dropped (the line
                // is parsed truncated), never a panic.
            }
            added
        })
    }
}

/// The kind of the most recently parsed line (SBX_DXC_KIND_*).
///
/// # Safety
/// `w` is null or an area from `sbx_dxc_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_last_kind(w: *mut c_void) -> c_int {
    // SAFETY: as the caller promises.
    unsafe { on(w, -1, |st| st.last_kind) }
}

/// Copy the last WWV/WCY indices into `out`. 1 if the last line was a
/// WWV/WCY line, 0 otherwise, -1 for a bad pointer.
///
/// # Safety
/// `out` is null or points to a `struct sbx_dxc_solar`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_last_solar(w: *mut c_void, out: *mut SbxDxcSolar) -> c_int {
    if out.is_null() {
        return -1;
    }
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |st| {
            let s = st.last_solar;
            out.write(SbxDxcSolar {
                sfi: s.sfi as i32,
                a: s.a as i32,
                k: s.k as i32,
                r: s.r as i32,
                utc_hour: s.utc_hour as i32,
            });
            i32::from(st.last_kind == KIND_WWV || st.last_kind == KIND_WCY)
        })
    }
}

/// Copy the last announcement into `out`. 1 if the last line was an
/// announcement, 0 otherwise, -1 for a bad pointer.
///
/// # Safety
/// `out` is null or points to a `struct sbx_dxc_announce`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_last_announce(w: *mut c_void, out: *mut SbxDxcAnnounce) -> c_int {
    if out.is_null() {
        return -1;
    }
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |st| {
            let mut a = SbxDxcAnnounce {
                from: [0; 17],
                text: [0; 81],
            };
            fill(&mut a.from, st.last_announce.from.as_bytes());
            fill(&mut a.text, st.last_announce.text.as_bytes());
            out.write(a);
            i32::from(st.last_kind == KIND_ANNOUNCE)
        })
    }
}

/// Number of spots held.
///
/// # Safety
/// `w` is null or an area from `sbx_dxc_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_count(w: *mut c_void) -> c_int {
    // SAFETY: as the caller promises.
    unsafe { on(w, -1, |st| st.store.len() as c_int) }
}

/// Copy the `i`-th spot (newest first) into `out`. 1 on success, 0 if `i`
/// is past the end, -1 for a bad pointer.
///
/// # Safety
/// `out` is null or points to a `struct sbx_dxc_spot`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_get(w: *mut c_void, i: c_int, out: *mut SbxDxcSpot) -> c_int {
    if out.is_null() || i < 0 {
        return -1;
    }
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |st| match st.store.get_newest(i as usize) {
            Some(ent) => {
                out.write(to_c_spot(ent, &st.worked));
                1
            }
            None => 0,
        })
    }
}

/// Set the band/mode/continent filter masks (0 = any).
///
/// # Safety
/// `w` is null or an area from `sbx_dxc_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_set_filter(
    w: *mut c_void,
    bands: u32,
    modes: u32,
    continents: u32,
) {
    // SAFETY: as the caller promises.
    unsafe {
        on(w, (), |st| {
            st.filter = Filter {
                bands,
                modes,
                continents: continents as u8,
            };
        })
    }
}

/// Number of held spots that pass the filter.
///
/// # Safety
/// `w` is null or an area from `sbx_dxc_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_count_filtered(w: *mut c_void) -> c_int {
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |st| {
            st.store
                .iter()
                .filter(|e| st.filter.passes(&e.spot))
                .count() as c_int
        })
    }
}

/// Copy the `i`-th spot that passes the filter (newest first) into `out`.
/// 1 on success, 0 past the end, -1 for a bad pointer.
///
/// # Safety
/// `out` is null or points to a `struct sbx_dxc_spot`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_get_filtered(
    w: *mut c_void,
    i: c_int,
    out: *mut SbxDxcSpot,
) -> c_int {
    if out.is_null() || i < 0 {
        return -1;
    }
    // SAFETY: as the caller promises.
    unsafe {
        on(w, -1, |st| {
            let mut seen = 0i32;
            let mut k = 0usize;
            while let Some(ent) = st.store.get_newest(k) {
                if st.filter.passes(&ent.spot) {
                    if seen == i {
                        out.write(to_c_spot(ent, &st.worked));
                        return 1;
                    }
                    seen += 1;
                }
                k += 1;
            }
            0
        })
    }
}

/// Drop spots last seen more than the maximum age before `now`.
///
/// # Safety
/// `w` is null or an area from `sbx_dxc_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_prune(w: *mut c_void, now: i64) {
    // SAFETY: as the caller promises.
    unsafe { on(w, (), |st| st.store.prune(now)) }
}

/// Forget the worked list.
///
/// # Safety
/// `w` is null or an area from `sbx_dxc_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_worked_clear(w: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { on(w, (), |st| st.worked.clear()) }
}

/// Record `(dxcc, band, mode)` as worked (band 0xFF = any band, mode 0 =
/// any mode). 1 added, 0 not added (full, duplicate or entity 0), -1 bad
/// handle.
///
/// # Safety
/// `w` is null or an area from `sbx_dxc_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_worked_add(
    w: *mut c_void,
    dxcc: u16,
    band: u8,
    mode: i32,
) -> c_int {
    let m = mode_from_i32(mode);
    // SAFETY: as the caller promises.
    unsafe { on(w, -1, |st| i32::from(st.worked.insert(dxcc, band, m))) }
}

fn mode_from_i32(m: i32) -> ModeClass {
    match m {
        1 => ModeClass::Cw,
        2 => ModeClass::Phone,
        3 => ModeClass::Ft8,
        4 => ModeClass::Ft4,
        5 => ModeClass::Rtty,
        6 => ModeClass::Psk,
        7 => ModeClass::Digi,
        _ => ModeClass::Unknown,
    }
}

/// Resolve a callsign to its DXCC entity and continent, with no state.
/// `out_dxcc` gets the ADIF code (0 if unknown), `out_cont` a 3-byte
/// NUL-terminated continent code (""). Returns 1 if resolved, 0 if not,
/// -1 for a bad pointer.
///
/// # Safety
/// `call` is null or `len` bytes; `out_dxcc`/`out_cont` null or valid.
#[no_mangle]
pub unsafe extern "C" fn sbx_dxc_resolve(
    call: *const u8,
    len: c_int,
    out_dxcc: *mut u16,
    out_cont: *mut u8,
) -> c_int {
    // SAFETY: as the caller promises.
    let b = match unsafe { bytes(call, len) } {
        Some(b) => b,
        None => return -1,
    };
    let (dxcc, cont) = match prefix::lookup(b) {
        Some(loc) => (loc.dxcc, *loc.continent.code()),
        None => (0u16, [0u8, 0u8]),
    };
    if !out_dxcc.is_null() {
        // SAFETY: as the caller promises.
        unsafe { out_dxcc.write(dxcc) };
    }
    if !out_cont.is_null() {
        // SAFETY: a 3-byte buffer.
        unsafe {
            out_cont.write(cont[0]);
            out_cont.add(1).write(cont[1]);
            out_cont.add(2).write(0);
        }
    }
    i32::from(prefix::lookup(b).is_some())
}

/// Build a band-index bit for a filter mask (ignored if out of range).
#[no_mangle]
pub extern "C" fn sbx_dxc_band_bit(idx: u8) -> u32 {
    dxcluster::band::bit(idx)
}

/// The band index of a frequency (Hz), or -1 if out of band.
#[no_mangle]
pub extern "C" fn sbx_dxc_band_of(hz: u32) -> c_int {
    dxcluster::band::index(hz).map_or(-1, |b| b as c_int)
}
