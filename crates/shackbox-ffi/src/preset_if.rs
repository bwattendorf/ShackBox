//! C interface for one-tap activity presets (see
//! `include/shackbox_presets.h`, the `presets` crate and docs/PRESETS.md):
//! read the preset file a line at a time, edit the list, write it back,
//! check a preset against the radio's band limits, and add the nearest
//! repeaters. A preset only tunes and opens a page: `struct sbx_preset`
//! has no transmit, PTT or power field. Integers and pointers only; one
//! task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int};
use presets::{Limit, List, Mode, Page, Preset, HEADER, KEPT_ERRORS, MAX_LINE, NAME_LEN, PATH_LEN};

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

struct Global(UnsafeCell<List<SBX_PRESET_MAX>>);
// One task only.
unsafe impl Sync for Global {}

static G: Global = Global(UnsafeCell::new(List::new()));

fn g() -> &'static mut List<SBX_PRESET_MAX> {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *G.0.get() }
}

/// Empty the list (and its line count and errors).
#[no_mangle]
pub extern "C" fn sbx_preset_clear() {
    g().clear();
}

/// Replace the list with the shipped defaults; how many.
#[no_mangle]
pub extern "C" fn sbx_preset_defaults() -> c_int {
    g().load_defaults();
    g().len() as c_int
}

/// One line of the file (a trailing CR is fine): 1 added, 0 blank or a
/// comment, or -SBX_PRESET_E_* (the line is skipped; the rest still loads).
///
/// # Safety
/// `line` points to `n` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_line(line: *const c_char, n: c_int) -> c_int {
    if line.is_null() || n < 0 {
        return -(presets::LineError::Fields as c_int);
    }
    let b = unsafe { core::slice::from_raw_parts(line as *const u8, n as usize) };
    match g().load_line(b) {
        Ok(true) => 1,
        Ok(false) => 0,
        Err(e) => -(e as c_int),
    }
}

#[no_mangle]
pub extern "C" fn sbx_preset_count() -> c_int {
    g().len() as c_int
}

/// Lines read and lines refused since the last clear.
///
/// # Safety
/// `lines` and `errors` are NULL or point to an int each.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_stats(lines: *mut c_int, errors: *mut c_int) {
    let l = g();
    if !lines.is_null() {
        unsafe { *lines = l.lines as c_int };
    }
    if !errors.is_null() {
        unsafe { *errors = l.errors as c_int };
    }
}

/// The `k`-th refused line (k < 8): its 1-based line number and
/// SBX_PRESET_E_* code. 0, or -1 when there is no such report.
///
/// # Safety
/// `line` and `code` are NULL or point to an int each.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_report(k: c_int, line: *mut c_int, code: *mut c_int) -> c_int {
    if k < 0 || k as usize >= KEPT_ERRORS {
        return -1;
    }
    let Some(r) = g().reports().nth(k as usize) else {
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

/// Preset `i` into `out`: 0, or -1.
///
/// # Safety
/// `out` points to a `struct sbx_preset`.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_get(i: c_int, out: *mut SbxPreset) -> c_int {
    if out.is_null() || i < 0 {
        return -1;
    }
    let Some(p) = g().get(i as usize) else {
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
/// the file's rules: 0, or -SBX_PRESET_E_* (the list is unchanged).
///
/// # Safety
/// `p` points to a `struct sbx_preset`.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_set(i: c_int, p: *const SbxPreset) -> c_int {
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
    let l = g();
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

/// Remove preset `i`: 0, or -1.
#[no_mangle]
pub extern "C" fn sbx_preset_remove(i: c_int) -> c_int {
    if i >= 0 && g().remove(i as usize) {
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
/// length, or -1 (no such preset, or `cap` too small).
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_write(i: c_int, out: *mut c_char, cap: c_int) -> c_int {
    if i < 0 {
        return -1;
    }
    let Some(p) = g().get(i as usize) else {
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
/// SBX_PRESET_BAD_ARG (-100) for a bad index, NULL `limits` or more than 32.
///
/// # Safety
/// `limits` is NULL (with `n` 0) or points to `2*n` values.
#[no_mangle]
pub unsafe extern "C" fn sbx_preset_check(i: c_int, limits: *const u32, n: c_int) -> c_int {
    const MAX_LIMITS: usize = 32;
    const BAD_ARG: c_int = -100;
    if i < 0 || n < 0 || (n > 0 && limits.is_null()) || n as usize > MAX_LIMITS {
        return BAD_ARG;
    }
    let Some(p) = g().get(i as usize) else {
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
/// preset or whose name is taken). How many were added.
#[no_mangle]
pub extern "C" fn sbx_preset_add_nearest(max: c_int) -> c_int {
    if max <= 0 {
        return 0;
    }
    presets::rpt::add_nearest(crate::rptdir_if::kept(), g(), max as usize) as c_int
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
}
