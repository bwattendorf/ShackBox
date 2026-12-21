//! C interface for one-tap activity presets (see
//! `include/shackbox_presets.h`, the `presets` crate and docs/PRESETS.md):
//! read the preset file a line at a time, edit the list, write it back,
//! check a preset against the radio's band limits, and add the nearest
//! repeaters. A preset only tunes and opens a page: `struct sbx_preset`
//! has no transmit, PTT or power field. Integers and pointers only; one
//! task.
//!
//! The list lives in memory the caller lends (about 3 kB, from its heap
//! while the PRESETS page is open), not in a static:
//! `sbx_preset_work_size`, `sbx_preset_work_init`, the `*_in` calls on that
//! memory, `sbx_preset_work_done` before it is freed.

use core::ffi::{c_char, c_int, c_void};
use presets::{Limit, List, Mode, Page, Preset, HEADER, KEPT_ERRORS, MAX_LINE, NAME_LEN, PATH_LEN};

use crate::work;

pub const SBX_PRESET_MAX: usize = 32;

/// C: `struct sbx_preset`.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct SbxPreset {
    pub freq_hz: u32,
    /// The firmware's RADIO_* code.
    pub mode: i32,
    /// 1..3.
    pub filter: i32,
    /// SBX_PRESET_PAGE_*.
    pub page: i32,
    /// -1 when not set.
    pub ft8_offset_hz: i32,
    pub cw_wpm: i32,
    pub cw_pitch_hz: i32,
    /// 0 when not set.
    pub duplex_hz: i32,
    pub tone_dhz: i32,
    pub dcs: i32,
    /// NUL-terminated.
    pub name: [u8; NAME_LEN + 1],
    /// NUL-terminated, "" when not set.
    pub aprs_path: [u8; PATH_LEN + 1],
}

impl Default for SbxPreset {
    fn default() -> Self {
        SbxPreset {
            freq_hz: 0,
            mode: 0,
            filter: 1,
            page: 0,
            ft8_offset_hz: -1,
            cw_wpm: -1,
            cw_pitch_hz: -1,
            duplex_hz: 0,
            tone_dhz: 0,
            dcs: 0,
            name: [0; NAME_LEN + 1],
            aprs_path: [0; PATH_LEN + 1],
        }
    }
}

type State = List<SBX_PRESET_MAX>;

const TAG: u32 = 0x5052_5331; // "PRS1"

/// What the `*_in` calls returning a value give for a `work` not made by
/// `sbx_preset_work_init` (or after `sbx_preset_work_done`); the calls
/// returning nothing do nothing. Apart from every other answer (-1,
/// -SBX_PRESET_E_*, -SBX_PRESET_R_*, SBX_PRESET_BAD_ARG).
pub const SBX_PRESET_BAD_WORK: c_int = -99;

/// `work`'s list, if `sbx_preset_work_init` made it.
///
/// # Safety
/// `work` is null or an area given to `sbx_preset_work_init` (not freed);
/// one task; the reference is not kept past the call.
unsafe fn g<'a>(work: *mut c_void) -> Option<&'a mut State> {
    // SAFETY: as the caller promises.
    unsafe { work::get::<State>(work, TAG) }
}

/// Bytes `sbx_preset_work_init` needs (about 3 kB).
#[no_mangle]
pub extern "C" fn sbx_preset_work_size() -> u32 {
    work::size::<State>()
}

/// Make an empty list in `mem` (`len` bytes, any alignment; the caller's
/// until `sbx_preset_work_done`). 0, -1 `mem` is NULL, -2 `len` under
/// `sbx_preset_work_size()` (nothing written).
///
/// # Safety
/// `mem` is null or `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_work_init(mem: *mut c_void, len: u32) -> c_int {
    // SAFETY: the caller's memory; the list is written in place.
    unsafe { work::place::<State>(mem, len, TAG, |p| p.write(List::new())) }
}

/// Mark `work` unused (later calls with it are refused); the caller may
/// then free it. The list in it is gone.
///
/// # Safety
/// `work` is null or an area given to `sbx_preset_work_init`.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_work_done(work: *mut c_void) {
    // SAFETY: as the caller promises.
    unsafe { work::done::<State>(work, TAG) }
}

/// Empty the list (and its line count and errors).
///
/// # Safety
/// `work` as for `sbx_preset_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_clear_in(work: *mut c_void) {
    // SAFETY: as the caller promises.
    if let Some(l) = unsafe { g(work) } {
        l.clear();
    }
}

/// Replace the list with the shipped defaults; how many (or
/// `SBX_PRESET_BAD_WORK`).
///
/// # Safety
/// `work` as for `sbx_preset_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_defaults_in(work: *mut c_void) -> c_int {
    // SAFETY: as the caller promises.
    let Some(l) = (unsafe { g(work) }) else {
        return SBX_PRESET_BAD_WORK;
    };
    l.load_defaults();
    l.len() as c_int
}

/// One line of the file (a trailing CR is fine): 1 added, 0 blank or a
/// comment, -SBX_PRESET_E_* (the line is skipped; the rest still loads),
/// or `SBX_PRESET_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_preset_work_done`; `line` is NULL or points to `n`
/// bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_line_in(
    work: *mut c_void,
    line: *const c_char,
    n: c_int,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(l) = (unsafe { g(work) }) else {
        return SBX_PRESET_BAD_WORK;
    };
    if line.is_null() || n < 0 {
        return -(presets::LineError::Fields as c_int);
    }
    // SAFETY: the caller's `n` bytes.
    let b = unsafe { core::slice::from_raw_parts(line as *const u8, n as usize) };
    match l.load_line(b) {
        Ok(true) => 1,
        Ok(false) => 0,
        Err(e) => -(e as c_int),
    }
}

/// How many presets (or `SBX_PRESET_BAD_WORK`).
///
/// # Safety
/// `work` as for `sbx_preset_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_count_in(work: *mut c_void) -> c_int {
    // SAFETY: as the caller promises.
    unsafe { g(work) }.map_or(SBX_PRESET_BAD_WORK, |l| l.len() as c_int)
}

/// Lines read and lines refused since the last clear (0 and 0 for a bad
/// work).
///
/// # Safety
/// `work` as for `sbx_preset_work_done`; `lines` and `errors` are NULL or
/// point to an int each.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_stats_in(
    work: *mut c_void,
    lines: *mut c_int,
    errors: *mut c_int,
) {
    // SAFETY: as the caller promises.
    let (n, e) = unsafe { g(work) }.map_or((0, 0), |l| (l.lines as c_int, l.errors as c_int));
    if !lines.is_null() {
        // SAFETY: the caller's int.
        unsafe { *lines = n };
    }
    if !errors.is_null() {
        // SAFETY: the caller's int.
        unsafe { *errors = e };
    }
}

/// The `k`-th refused line (k < 8): its 1-based line number and
/// SBX_PRESET_E_* code. 0, -1 when there is no such report, or
/// `SBX_PRESET_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_preset_work_done`; `line` and `code` are NULL or
/// point to an int each.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_report_in(
    work: *mut c_void,
    k: c_int,
    line: *mut c_int,
    code: *mut c_int,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(l) = (unsafe { g(work) }) else {
        return SBX_PRESET_BAD_WORK;
    };
    if k < 0 || k as usize >= KEPT_ERRORS {
        return -1;
    }
    let Some(r) = l.reports().nth(k as usize) else {
        return -1;
    };
    if !line.is_null() {
        unsafe { *line = r.line as c_int };
    }
    if !code.is_null() {
        unsafe { *code = r.error as c_int };
    }
    0
}

fn to_c(p: &Preset) -> SbxPreset {
    let s = &p.settings;
    let mut o = SbxPreset {
        freq_hz: p.freq_hz,
        mode: p.mode as i32,
        filter: i32::from(p.filter),
        page: p.page as i32,
        ft8_offset_hz: s.ft8_offset_hz.map_or(-1, i32::from),
        cw_wpm: s.cw_wpm.map_or(-1, i32::from),
        cw_pitch_hz: s.cw_pitch_hz.map_or(-1, i32::from),
        duplex_hz: s.duplex_hz.unwrap_or(0),
        tone_dhz: s.tone_dhz.map_or(0, i32::from),
        dcs: s.dcs.map_or(0, i32::from),
        ..SbxPreset::default()
    };
    for (d, c) in o.name.iter_mut().zip(p.name().iter()) {
        *d = *c;
    }
    if let Some(path) = s.aprs_path {
        for (d, c) in o.aprs_path.iter_mut().zip(path.as_bytes().iter()) {
            *d = *c;
        }
    }
    o
}

/// Preset `i` into `out`: 0, -1, or `SBX_PRESET_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_preset_work_done`; `out` is NULL or points to a
/// `struct sbx_preset`.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_get_in(
    work: *mut c_void,
    i: c_int,
    out: *mut SbxPreset,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(l) = (unsafe { g(work) }) else {
        return SBX_PRESET_BAD_WORK;
    };
    if out.is_null() || i < 0 {
        return -1;
    }
    let Some(p) = l.get(i as usize) else {
        return -1;
    };
    unsafe { *out = to_c(p) };
    0
}

/// Build the file line for a C preset, so it is checked by exactly the
/// rules of the file. The line's length, or `None`.
fn c_to_line(p: &SbxPreset, buf: &mut [u8; MAX_LINE + 64]) -> Option<usize> {
    let mut w = Buf { b: buf, n: 0 };
    let cstr = |s: &[u8]| -> Option<usize> { s.iter().position(|c| *c == 0) };
    let name = p.name.get(..cstr(&p.name)?)?;
    let mode = Mode::from_code(u8::try_from(p.mode).ok()?)?;
    let page = Page::from_code(u8::try_from(p.page).ok()?)?;
    w.s(name)?;
    w.s(b";")?;
    w.n(i64::from(p.freq_hz))?;
    w.s(b";")?;
    w.s(mode.name().as_bytes())?;
    w.s(b";")?;
    w.n(i64::from(p.filter))?;
    w.s(b";")?;
    w.s(page.name().as_bytes())?;
    let opt = |w: &mut Buf, key: &[u8], v: i32, none: i32| -> Option<()> {
        if v != none {
            w.s(key)?;
            w.n(i64::from(v))?;
        }
        Some(())
    };
    opt(&mut w, b";ft8off=", p.ft8_offset_hz, -1)?;
    opt(&mut w, b";wpm=", p.cw_wpm, -1)?;
    opt(&mut w, b";pitch=", p.cw_pitch_hz, -1)?;
    let path = p.aprs_path.get(..cstr(&p.aprs_path)?)?;
    if !path.is_empty() {
        w.s(b";path=")?;
        w.s(path)?;
    }
    opt(&mut w, b";duplex=", p.duplex_hz, 0)?;
    if p.tone_dhz != 0 {
        if p.tone_dhz < 0 {
            return None;
        }
        w.s(b";tone=")?;
        w.n(i64::from(p.tone_dhz / 10))?;
        w.s(b".")?;
        w.n(i64::from(p.tone_dhz % 10))?;
    }
    if p.dcs != 0 {
        if !(0..=999).contains(&p.dcs) {
            return None;
        }
        w.s(b";dcs=")?;
        let d = p.dcs as u32;
        w.s(&[
            b'0' + (d / 100) as u8,
            b'0' + (d / 10 % 10) as u8,
            b'0' + (d % 10) as u8,
        ])?;
    }
    Some(w.n)
}

struct Buf<'a> {
    b: &'a mut [u8; MAX_LINE + 64],
    n: usize,
}

impl Buf<'_> {
    fn s(&mut self, x: &[u8]) -> Option<()> {
        let end = self.n.checked_add(x.len())?;
        self.b.get_mut(self.n..end)?.copy_from_slice(x);
        self.n = end;
        Some(())
    }
    fn n(&mut self, v: i64) -> Option<()> {
        let mut d = [0u8; 20];
        let mut i = d.len();
        let mut u = v.unsigned_abs();
        loop {
            i -= 1;
            *d.get_mut(i)? = b'0' + (u % 10) as u8;
            u /= 10;
            if u == 0 || i == 0 {
                break;
            }
        }
        if v < 0 {
            self.s(b"-")?;
        }
        let digits = d.get(i..)?;
        self.s(digits)
    }
}

/// Set preset `i` from `p` (the editor); `i` == count appends. Checked by
/// the file's rules: 0, -SBX_PRESET_E_* (the list is unchanged), or
/// `SBX_PRESET_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_preset_work_done`; `p` is NULL or points to a
/// `struct sbx_preset`.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_set_in(
    work: *mut c_void,
    i: c_int,
    p: *const SbxPreset,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(l) = (unsafe { g(work) }) else {
        return SBX_PRESET_BAD_WORK;
    };
    if p.is_null() || i < 0 {
        return -(presets::LineError::Fields as c_int);
    }
    let cp = unsafe { *p };
    let mut buf = [0u8; MAX_LINE + 64];
    let Some(n) = c_to_line(&cp, &mut buf) else {
        return -(presets::LineError::BadValue as c_int);
    };
    let line = buf.get(..n).unwrap_or(&[]);
    let preset = match Preset::parse(line) {
        Ok(Some(x)) => x,
        Ok(None) => return -(presets::LineError::BadName as c_int),
        Err(e) => return -(e as c_int),
    };
    let i = i as usize;
    let r = if i == l.len() {
        l.add(preset)
    } else {
        l.replace(i, preset)
    };
    match r {
        Ok(()) => 0,
        Err(e) => -(e as c_int),
    }
}

/// Remove preset `i`: 0, -1, or `SBX_PRESET_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_preset_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_remove_in(work: *mut c_void, i: c_int) -> c_int {
    // SAFETY: as the caller promises.
    let Some(l) = (unsafe { g(work) }) else {
        return SBX_PRESET_BAD_WORK;
    };
    if i >= 0 && l.remove(i as usize) {
        0
    } else {
        -1
    }
}

fn put_c(out: *mut c_char, cap: c_int, s: &[u8]) -> c_int {
    if out.is_null() || cap <= 0 || s.len() >= cap as usize {
        return -1;
    }
    // SAFETY: the caller gives `cap` bytes at `out`.
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, cap as usize) };
    let Some(d) = o.get_mut(..s.len()) else {
        return -1;
    };
    d.copy_from_slice(s);
    if let Some(z) = o.get_mut(s.len()) {
        *z = 0;
    }
    s.len() as c_int
}

/// Preset `i` as one file line (no end of line), NUL-terminated: its
/// length, -1 (no such preset, or `cap` too small), or
/// `SBX_PRESET_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_preset_work_done`; `out` is NULL or points to `cap`
/// bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_write_in(
    work: *mut c_void,
    i: c_int,
    out: *mut c_char,
    cap: c_int,
) -> c_int {
    // SAFETY: as the caller promises.
    let Some(l) = (unsafe { g(work) }) else {
        return SBX_PRESET_BAD_WORK;
    };
    if i < 0 {
        return -1;
    }
    let Some(p) = l.get(i as usize) else {
        return -1;
    };
    let mut buf = [0u8; MAX_LINE];
    let Some(n) = p.write(&mut buf) else {
        return -1;
    };
    put_c(out, cap, buf.get(..n).unwrap_or(&[]))
}

/// The file's first line (a comment), NUL-terminated: its length, or -1.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_header(out: *mut c_char, cap: c_int) -> c_int {
    put_c(out, cap, HEADER.as_bytes())
}

/// Check preset `i` against `n` limits given as `lo, hi` pairs of hertz
/// (`limits` has 2*n values, each range inclusive): 0 when it may be
/// applied, else -SBX_PRESET_R_* (refused; never clamped), or
/// SBX_PRESET_BAD_ARG (-100) for a bad index, NULL `limits` or more than 32,
/// or `SBX_PRESET_BAD_WORK`.
///
/// # Safety
/// `work` as for `sbx_preset_work_done`; `limits` is NULL (with `n` 0) or
/// points to `2*n` values.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_check_in(
    work: *mut c_void,
    i: c_int,
    limits: *const u32,
    n: c_int,
) -> c_int {
    const MAX_LIMITS: usize = 32;
    const BAD_ARG: c_int = -100;
    // SAFETY: as the caller promises.
    let Some(l) = (unsafe { g(work) }) else {
        return SBX_PRESET_BAD_WORK;
    };
    if i < 0 || n < 0 || (n > 0 && limits.is_null()) || n as usize > MAX_LIMITS {
        return BAD_ARG;
    }
    let Some(p) = l.get(i as usize) else {
        return BAD_ARG;
    };
    let raw: &[u32] = if n == 0 {
        &[]
    } else {
        unsafe { core::slice::from_raw_parts(limits, 2 * n as usize) }
    };
    let mut ls = [Limit { lo_hz: 0, hi_hz: 0 }; MAX_LIMITS];
    let mut k = 0;
    for (pair, slot) in raw.chunks_exact(2).zip(ls.iter_mut()) {
        let (Some(lo), Some(hi)) = (pair.first(), pair.get(1)) else {
            continue;
        };
        *slot = Limit {
            lo_hz: *lo,
            hi_hz: *hi,
        };
        k += 1;
    }
    match p.check(ls.get(..k).unwrap_or(&[])) {
        Ok(()) => 0,
        Err(e) => -(e as c_int),
    }
}

/// Add up to `max` of the repeaters kept by the last `sbx_rptdir_*`
/// search as presets, nearest first (skipping ones that cannot be a
/// preset or whose name is taken). How many were added (or
/// `SBX_PRESET_BAD_WORK`).
///
/// # Safety
/// `work` as for `sbx_preset_work_done`.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_add_nearest_in(work: *mut c_void, max: c_int) -> c_int {
    // SAFETY: as the caller promises.
    let Some(l) = (unsafe { g(work) }) else {
        return SBX_PRESET_BAD_WORK;
    };
    if max <= 0 {
        return 0;
    }
    presets::rpt::add_nearest(crate::rptdir_if::kept(), l, max as usize) as c_int
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn layout_matches_the_header() {
        assert_eq!(core::mem::size_of::<SbxPreset>(), 108);
        assert_eq!(core::mem::offset_of!(SbxPreset, name), 40);
        assert_eq!(core::mem::offset_of!(SbxPreset, aprs_path), 65);
    }

    #[test]
    fn c_struct_round_trips_through_the_file_rules() {
        let mut l: List<8> = List::new();
        l.load_defaults();
        l.load_line(b"All;446000000;FM;3;MAIN;ft8off=1200;wpm=35;pitch=700;path=WIDE1-1;duplex=-5000000;tone=88.5;dcs=023")
            .ok();
        for p in l.iter() {
            let c = to_c(p);
            let mut buf = [0u8; MAX_LINE + 64];
            let n = c_to_line(&c, &mut buf).expect("line");
            assert_eq!(Preset::parse(&buf[..n]), Ok(Some(*p)));
        }
    }

    #[test]
    fn the_list_lives_in_the_work_it_is_given() {
        let need = sbx_preset_work_size() as usize;
        assert!(need >= core::mem::size_of::<State>());
        // Two lists, unaligned, apart from each other.
        let mut m = vec![0u8; 2 * need + 1];
        let (a, b): (*mut c_void, *mut c_void) = (
            m[1..].as_mut_ptr().cast(),
            m[need + 1..].as_mut_ptr().cast(),
        );
        unsafe {
            assert_eq!(
                sbx_preset_work_init(core::ptr::null_mut(), need as u32),
                work::WORK_NULL
            );
            assert_eq!(sbx_preset_work_init(a, need as u32 - 1), work::WORK_SMALL);
            assert_eq!(sbx_preset_work_init(a, need as u32), 0);
            assert_eq!(sbx_preset_work_init(b, need as u32), 0);
            assert_eq!(sbx_preset_count_in(a), 0);
            assert_eq!(sbx_preset_defaults_in(a), 5);
            let line = b"Off;14400000;USB;1;FT8";
            assert_eq!(
                sbx_preset_line_in(b, line.as_ptr().cast(), line.len() as c_int),
                1
            );
            assert_eq!(
                sbx_preset_line_in(b, line.as_ptr().cast(), 3),
                -(presets::LineError::Fields as c_int)
            );
            assert_eq!((sbx_preset_count_in(a), sbx_preset_count_in(b)), (5, 1));
            let (mut lines, mut errors) = (-1, -1);
            sbx_preset_stats_in(b, &mut lines, &mut errors);
            assert_eq!((lines, errors), (2, 1));
            let mut o = SbxPreset::default();
            assert_eq!(sbx_preset_get_in(b, 0, &mut o), 0);
            assert_eq!(&o.name[..4], b"Off\0");
            sbx_preset_clear_in(a);
            assert_eq!((sbx_preset_count_in(a), sbx_preset_count_in(b)), (0, 1));
            sbx_preset_work_done(a);
            sbx_preset_work_done(b);
            sbx_preset_work_done(b);
        }
    }

    #[test]
    fn a_work_never_made_or_done_is_refused() {
        let need = sbx_preset_work_size() as usize;
        let mut m = vec![0u8; need];
        let p: *mut c_void = m.as_mut_ptr().cast();
        let refused = |w: *mut c_void| unsafe {
            let mut o = SbxPreset::default();
            let mut buf = [0 as c_char; 128];
            let (mut a, mut b) = (7, 7);
            let line = b"Off;14400000;USB;1;FT8";
            let lim = [0u32, 500_000_000];
            sbx_preset_clear_in(w);
            assert_eq!(sbx_preset_defaults_in(w), SBX_PRESET_BAD_WORK);
            assert_eq!(
                sbx_preset_line_in(w, line.as_ptr().cast(), line.len() as c_int),
                SBX_PRESET_BAD_WORK
            );
            assert_eq!(sbx_preset_count_in(w), SBX_PRESET_BAD_WORK);
            sbx_preset_stats_in(w, &mut a, &mut b);
            assert_eq!((a, b), (0, 0));
            assert_eq!(
                sbx_preset_report_in(w, 0, &mut a, &mut b),
                SBX_PRESET_BAD_WORK
            );
            assert_eq!(sbx_preset_get_in(w, 0, &mut o), SBX_PRESET_BAD_WORK);
            assert_eq!(sbx_preset_set_in(w, 0, &o), SBX_PRESET_BAD_WORK);
            assert_eq!(sbx_preset_remove_in(w, 0), SBX_PRESET_BAD_WORK);
            assert_eq!(
                sbx_preset_write_in(w, 0, buf.as_mut_ptr(), 128),
                SBX_PRESET_BAD_WORK
            );
            assert_eq!(
                sbx_preset_check_in(w, 0, lim.as_ptr(), 1),
                SBX_PRESET_BAD_WORK
            );
            assert_eq!(sbx_preset_add_nearest_in(w, 5), SBX_PRESET_BAD_WORK);
        };
        refused(p);
        refused(core::ptr::null_mut());
        unsafe {
            assert_eq!(sbx_preset_work_init(p, need as u32), 0);
            assert_eq!(sbx_preset_defaults_in(p), 5);
            sbx_preset_work_done(p);
        }
        refused(p);
        unsafe {
            assert_eq!(sbx_preset_work_init(p, need as u32), 0);
            assert_eq!(sbx_preset_count_in(p), 0);
            sbx_preset_work_done(p);
        }
    }
}
