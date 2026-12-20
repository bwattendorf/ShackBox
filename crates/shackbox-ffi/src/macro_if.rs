//! C interface for the shared text macros (see `include/shackbox_macro.h`).
//!
//! Eight macros a mode for RTTY, PSK, CW, Hell and Olivia, the file they
//! live in, and their expansion to text. Text only: this module calls no
//! mode, keyer or transmit function (a test below keeps it so); the caller
//! hands the text to the mode's own send call, whose transmit switch,
//! power cap and watchdog decide. Integers and pointers only; one task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use macros::store::{Store, FILE_MAX};
use macros::{check, expand, Context, Error, LineError, Mode, Utc};

/// The station and the contact (C: `struct sbx_macro_ctx`). Any string may
/// be NULL (empty); `serial` 0 is none; `year` 0 is no clock.
#[repr(C)]
pub struct SbxMacroCtx {
    pub mycall: *const c_char,
    pub myname: *const c_char,
    pub qth: *const c_char,
    pub grid: *const c_char,
    pub call: *const c_char,
    pub name: *const c_char,
    pub rst: *const c_char,
    pub serial: u32,
    pub year: u16,
    pub month: u8,
    pub day: u8,
    pub hour: u8,
    pub minute: u8,
}

/// One refused line of a macro file (C: `struct sbx_macro_bad`).
#[repr(C)]
#[derive(Clone, Copy)]
pub struct SbxMacroBad {
    pub line: c_int,
    pub code: c_int,
    /// Offset in the line's TEXT for a template error, else -1.
    pub at: c_int,
}

struct Global(UnsafeCell<Store>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(Store::new()));

fn st() -> &'static mut Store {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

/// Bad mode or slot.
const E_RANGE: c_int = -6;

fn err(e: Error) -> (c_int, c_int) {
    match e {
        Error::UnknownToken(a) => (-1, a as c_int),
        Error::Bracket(a) => (-2, a as c_int),
        Error::Empty(a) => (-3, a as c_int),
        Error::NotSendable(a) => (-4, a as c_int),
        Error::TooLong => (-5, -1),
    }
}

fn line_err(e: LineError) -> (c_int, c_int) {
    match e {
        LineError::Template(e) => err(e),
        LineError::TooLong => (-5, -1),
        LineError::Slot => (E_RANGE, -1),
        LineError::Label => (-7, -1),
        LineError::Fields => (-8, -1),
        LineError::Mode => (-9, -1),
        LineError::Duplicate => (-10, -1),
    }
}

fn mode(m: c_int) -> Option<Mode> {
    Mode::from_index(usize::try_from(m).ok()?)
}

/// # Safety
/// `p` is NULL or NUL-terminated and outlives the result.
unsafe fn bytes<'a>(p: *const c_char) -> &'a [u8] {
    if p.is_null() {
        return &[];
    }
    // SAFETY: as documented.
    unsafe { CStr::from_ptr(p) }.to_bytes()
}

/// # Safety
/// `at` is NULL or points to one int.
unsafe fn set_at(at: *mut c_int, v: c_int) {
    // SAFETY: as documented.
    if let Some(a) = unsafe { at.as_mut() } {
        *a = v;
    }
}

/// Copy `src` and a NUL into `out` (`cap` bytes); false when it does not fit.
///
/// # Safety
/// `out` is NULL or points to `cap` bytes.
unsafe fn put_c(src: &[u8], out: *mut c_char, cap: c_int) -> bool {
    if out.is_null() || cap <= 0 {
        return false;
    }
    // SAFETY: as documented.
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, cap as usize) };
    if src.len() >= o.len() {
        if let Some(b) = o.first_mut() {
            *b = 0;
        }
        return false;
    }
    if let Some(d) = o.get_mut(..src.len()) {
        d.copy_from_slice(src);
    }
    if let Some(e) = o.get_mut(src.len()) {
        *e = 0;
    }
    true
}

/// Put the shipped macros (CQ, REPLY, 73 in slots 1..3 of each mode) in
/// place of everything. Call once at start, or use `sbx_macro_load`.
#[no_mangle]
pub extern "C" fn sbx_macro_defaults() {
    *st() = Store::defaults();
}

/// Longest expanded text for `mode`, in its transmit queue's places; -6 for
/// no such mode.
#[no_mangle]
pub extern "C" fn sbx_macro_max_len(m: c_int) -> c_int {
    mode(m).map_or(E_RANGE, |m| m.max_len() as c_int)
}

/// Load a macro file (`len` bytes, need not be NUL-terminated) over the
/// defaults. Up to `cap` refused lines go to `bad`; `*n_bad` (if not NULL)
/// gets how many there were in all. Returns the lines applied.
///
/// # Safety
/// `file` points to `len` bytes; `bad` is NULL or points to `cap` entries;
/// `n_bad` is NULL or points to one int.
#[no_mangle]
pub unsafe extern "C" fn sbx_macro_load(
    file: *const c_char,
    len: c_int,
    bad: *mut SbxMacroBad,
    cap: c_int,
    n_bad: *mut c_int,
) -> c_int {
    let s = st();
    *s = Store::defaults();
    let f: &[u8] = if file.is_null() || len <= 0 {
        &[]
    } else {
        // SAFETY: `file` points to `len` bytes.
        unsafe { core::slice::from_raw_parts(file as *const u8, len as usize) }
    };
    let list: &mut [SbxMacroBad] = if bad.is_null() || cap <= 0 {
        &mut []
    } else {
        // SAFETY: `bad` points to `cap` entries.
        unsafe { core::slice::from_raw_parts_mut(bad, cap as usize) }
    };
    let mut count: c_int = 0;
    let applied = s.load(f, &mut |line, e| {
        let (code, at) = line_err(e);
        if let Some(b) = list.get_mut(count as usize) {
            *b = SbxMacroBad { line: line.min(i32::MAX as u32) as c_int, code, at };
        }
        count = count.saturating_add(1);
    });
    // SAFETY: NULL or one int.
    unsafe { set_at(n_bad, count) };
    applied.min(i32::MAX as usize) as c_int
}

/// Write every macro as a file into `out` (`cap` bytes, NUL-terminated):
/// its length, or -5 when `cap` is too small (`sbx_macro_file_max()` + 1
/// always fits).
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_macro_save(out: *mut c_char, cap: c_int) -> c_int {
    if out.is_null() || cap <= 1 {
        return -5;
    }
    // SAFETY: `out` points to `cap` bytes.
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, cap as usize) };
    let Some((last, body)) = o.split_last_mut() else { return -5 };
    *last = 0;
    match st().write(body) {
        Some(n) => {
            if let Some(e) = o.get_mut(n) {
                *e = 0;
            }
            n as c_int
        }
        None => {
            if let Some(b) = o.first_mut() {
                *b = 0;
            }
            -5
        }
    }
}

/// Bytes `sbx_macro_save` may need, not counting the NUL.
#[no_mangle]
pub extern "C" fn sbx_macro_file_max() -> c_int {
    FILE_MAX as c_int
}

/// Copy the label and template of `slot` (0..7) of `mode` (each
/// NUL-terminated; either buffer may be NULL): the template's length, -5
/// when a buffer is too small, -6 for no such mode or slot.
///
/// # Safety
/// `label` is NULL or points to `label_cap` bytes; `text` likewise.
#[no_mangle]
pub unsafe extern "C" fn sbx_macro_get(
    m: c_int,
    slot: c_int,
    label: *mut c_char,
    label_cap: c_int,
    text: *mut c_char,
    text_cap: c_int,
) -> c_int {
    let (Some(m), Ok(slot)) = (mode(m), usize::try_from(slot)) else { return E_RANGE };
    let Some((l, t)) = st().get(m, slot) else { return E_RANGE };
    // SAFETY: as documented.
    let ok_l = label.is_null() || unsafe { put_c(l, label, label_cap) };
    // SAFETY: as documented.
    let ok_t = text.is_null() || unsafe { put_c(t, text, text_cap) };
    if ok_l && ok_t {
        t.len() as c_int
    } else {
        -5
    }
}

/// Store a macro in `slot` (0..7) of `mode`; an empty or NULL `text` clears
/// it. 0, or -1 unknown token, -2 bracket, -4 a character the mode cannot
/// send, -5 too long, -6 no such mode or slot, -7 bad label; `*at` (if not
/// NULL) gets the offset in `text`, or -1.
///
/// # Safety
/// `label` and `text` are NULL or NUL-terminated; `at` is NULL or points to
/// one int.
#[no_mangle]
pub unsafe extern "C" fn sbx_macro_set(m: c_int, slot: c_int, label: *const c_char, text: *const c_char, at: *mut c_int) -> c_int {
    // SAFETY: NULL or one int.
    unsafe { set_at(at, -1) };
    let (Some(m), Ok(slot)) = (mode(m), usize::try_from(slot)) else { return E_RANGE };
    // SAFETY: NULL or NUL-terminated.
    let (l, t) = unsafe { (bytes(label), bytes(text)) };
    match st().set(m, slot, l, t) {
        Ok(()) => 0,
        Err(e) => {
            let (code, a) = line_err(e);
            // SAFETY: NULL or one int.
            unsafe { set_at(at, a) };
            code
        }
    }
}

/// Check a template for `mode` without filling it in (what the editor
/// calls on each change): 0, or a code as for `sbx_macro_set`.
///
/// # Safety
/// `text` is NULL or NUL-terminated; `at` is NULL or points to one int.
#[no_mangle]
pub unsafe extern "C" fn sbx_macro_check(m: c_int, text: *const c_char, at: *mut c_int) -> c_int {
    // SAFETY: NULL or one int.
    unsafe { set_at(at, -1) };
    let Some(m) = mode(m) else { return E_RANGE };
    // SAFETY: NULL or NUL-terminated.
    match check(m, unsafe { bytes(text) }) {
        Ok(()) => 0,
        Err(e) => {
            let (code, a) = err(e);
            // SAFETY: NULL or one int.
            unsafe { set_at(at, a) };
            code
        }
    }
}

/// # Safety
/// `c`'s strings are NULL or NUL-terminated and outlive the result.
unsafe fn context<'a>(c: &SbxMacroCtx) -> Context<'a> {
    let utc = (c.year != 0).then_some(Utc { year: c.year, month: c.month, day: c.day, hour: c.hour, minute: c.minute });
    // SAFETY: as documented.
    unsafe {
        Context {
            mycall: bytes(c.mycall),
            myname: bytes(c.myname),
            qth: bytes(c.qth),
            grid: bytes(c.grid),
            call: bytes(c.call),
            name: bytes(c.name),
            rst: bytes(c.rst),
            serial: c.serial,
            utc,
        }
    }
}

/// # Safety
/// As `sbx_macro_expand_text`.
unsafe fn expand_into(m: Mode, t: &[u8], ctx: *const SbxMacroCtx, out: *mut c_char, cap: c_int, at: *mut c_int) -> c_int {
    // SAFETY: NULL or one int.
    unsafe { set_at(at, -1) };
    // SAFETY: NULL or one struct.
    let (Some(c), false, true) = (unsafe { ctx.as_ref() }, out.is_null(), cap > 1) else { return -5 };
    // SAFETY: `out` points to `cap` bytes.
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, cap as usize) };
    let Some((last, body)) = o.split_last_mut() else { return -5 };
    *last = 0;
    // SAFETY: the context's strings are NULL or NUL-terminated.
    let k = unsafe { context(c) };
    match expand(m, t, &k, body) {
        Ok(n) => {
            if let Some(e) = o.get_mut(n) {
                *e = 0;
            }
            n as c_int
        }
        Err(e) => {
            if let Some(b) = o.first_mut() {
                *b = 0;
            }
            let (code, a) = err(e);
            // SAFETY: NULL or one int.
            unsafe { set_at(at, a) };
            code
        }
    }
}

/// Fill in `slot` (0..7) of `mode` from `ctx` into `out` (NUL-terminated):
/// the text's length, or -1 unknown token, -2 bracket, -3 a token it uses
/// has no value, -4 a character the mode cannot send, -5 too long (the
/// mode's limit or `cap`), -6 no such mode or slot, -11 the slot is empty.
/// `*at` gets the template offset of the error, or -1. On an error `out` is
/// "". This only makes text; nothing is sent.
///
/// # Safety
/// `ctx` points to one `struct sbx_macro_ctx` whose strings are NULL or
/// NUL-terminated; `out` points to `cap` bytes; `at` is NULL or one int.
#[no_mangle]
pub unsafe extern "C" fn sbx_macro_expand(
    m: c_int,
    slot: c_int,
    ctx: *const SbxMacroCtx,
    out: *mut c_char,
    cap: c_int,
    at: *mut c_int,
) -> c_int {
    // SAFETY: NULL or one int.
    unsafe { set_at(at, -1) };
    let (Some(m), Ok(slot)) = (mode(m), usize::try_from(slot)) else { return E_RANGE };
    let Some((_, t)) = st().get(m, slot) else { return E_RANGE };
    if t.is_empty() {
        return -11;
    }
    // SAFETY: as documented.
    unsafe { expand_into(m, t, ctx, out, cap, at) }
}

/// As `sbx_macro_expand` for a template typed in place of a stored one
/// (tokens work in the send box too). An empty template gives "".
///
/// # Safety
/// `text` is NULL or NUL-terminated; the rest as `sbx_macro_expand`.
#[no_mangle]
pub unsafe extern "C" fn sbx_macro_expand_text(
    m: c_int,
    text: *const c_char,
    ctx: *const SbxMacroCtx,
    out: *mut c_char,
    cap: c_int,
    at: *mut c_int,
) -> c_int {
    let Some(m) = mode(m) else {
        // SAFETY: NULL or one int.
        unsafe { set_at(at, -1) };
        return E_RANGE;
    };
    // SAFETY: as documented.
    unsafe { expand_into(m, bytes(text), ctx, out, cap, at) }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::Mutex;
    static LOCK: Mutex<()> = Mutex::new(());

    fn ctx() -> SbxMacroCtx {
        SbxMacroCtx {
            mycall: c"n0call".as_ptr(),
            myname: c"Al".as_ptr(),
            qth: c"Springfield".as_ptr(),
            grid: c"JJ00".as_ptr(),
            call: c"k1abc".as_ptr(),
            name: core::ptr::null(),
            rst: c"599".as_ptr(),
            serial: 12,
            year: 2026,
            month: 12,
            day: 20,
            hour: 14,
            minute: 5,
        }
    }

    fn text(b: &[u8]) -> &str {
        CStr::from_bytes_until_nul(b).unwrap().to_str().unwrap()
    }

    #[test]
    fn defaults_expand_and_errors_come_with_their_place() {
        let _g = LOCK.lock().unwrap();
        sbx_macro_defaults();
        let c = ctx();
        let mut out = [0u8; 300];
        let mut at = 99;
        let n = unsafe { sbx_macro_expand(2, 2, &c, out.as_mut_ptr().cast(), 300, &mut at) };
        assert_eq!(text(&out), "K1ABC TNX FER QSO 73 DE N0CALL <SK>");
        assert_eq!((n as usize, at), (text(&out).len(), -1));
        let n = unsafe { sbx_macro_expand_text(1, c"<UTC>z <DATE> nr <SERIAL>".as_ptr(), &c, out.as_mut_ptr().cast(), 300, &mut at) };
        assert_eq!((text(&out), n), ("1405z 2026-12-20 nr 012", 23));
        let n = unsafe { sbx_macro_expand_text(1, c"hi <NAME>".as_ptr(), &c, out.as_mut_ptr().cast(), 300, &mut at) };
        assert_eq!((n, at, text(&out)), (-3, 3, ""));
        assert_eq!(unsafe { sbx_macro_check(0, c"A % B".as_ptr(), &mut at) }, -4);
        assert_eq!(at, 2);
        assert_eq!(unsafe { sbx_macro_check(3, c"<NL>".as_ptr(), &mut at) }, -4);
        assert_eq!(unsafe { sbx_macro_check(5, c"x".as_ptr(), &mut at) }, E_RANGE);
        assert_eq!(unsafe { sbx_macro_expand(0, 3, &c, out.as_mut_ptr().cast(), 300, &mut at) }, -11);
        assert_eq!(unsafe { sbx_macro_expand(0, 8, &c, out.as_mut_ptr().cast(), 300, &mut at) }, E_RANGE);
        // A buffer too small for the text is refused, never cut.
        assert_eq!(unsafe { sbx_macro_expand(2, 0, &c, out.as_mut_ptr().cast(), 10, &mut at) }, -5);
        assert_eq!(text(&out), "");
        // No clock: the time tokens have no value.
        let nc = SbxMacroCtx { year: 0, ..ctx() };
        assert_eq!(unsafe { sbx_macro_expand_text(1, c"<UTC>".as_ptr(), &nc, out.as_mut_ptr().cast(), 300, &mut at) }, -3);
        assert_eq!(sbx_macro_max_len(3), 120);
        assert_eq!(sbx_macro_max_len(-1), E_RANGE);
    }

    #[test]
    fn set_get_save_load_round_trip_and_bad_lines_by_number() {
        let _g = LOCK.lock().unwrap();
        sbx_macro_defaults();
        let mut at = 0;
        assert_eq!(unsafe { sbx_macro_set(4, 7, c"SKED".as_ptr(), c"QRV <UTC>z".as_ptr(), &mut at) }, 0);
        assert_eq!(unsafe { sbx_macro_set(0, 7, c"X".as_ptr(), c"<CALL".as_ptr(), &mut at) }, -2);
        assert_eq!(at, 0);
        assert_eq!(unsafe { sbx_macro_set(0, 7, c"TOOLONGLABEL".as_ptr(), c"x".as_ptr(), &mut at) }, -7);
        let mut file = vec![0u8; sbx_macro_file_max() as usize + 1];
        let n = unsafe { sbx_macro_save(file.as_mut_ptr().cast(), file.len() as c_int) };
        assert!(n > 0);
        assert_eq!(unsafe { sbx_macro_save(file.as_mut_ptr().cast(), 10) }, -5);
        let n = unsafe { sbx_macro_save(file.as_mut_ptr().cast(), file.len() as c_int) };
        sbx_macro_defaults();
        let mut bad = [SbxMacroBad { line: 0, code: 0, at: 0 }; 2];
        let mut nb = -1;
        let applied = unsafe { sbx_macro_load(file.as_ptr().cast(), n, bad.as_mut_ptr(), 2, &mut nb) };
        assert_eq!((applied, nb), (40, 0));
        let (mut l, mut t) = ([0u8; 9], [0u8; 161]);
        let len = unsafe { sbx_macro_get(4, 7, l.as_mut_ptr().cast(), 9, t.as_mut_ptr().cast(), 161) };
        assert_eq!((text(&l), text(&t), len), ("SKED", "QRV <UTC>z", 10));
        assert_eq!(unsafe { sbx_macro_get(4, 7, l.as_mut_ptr().cast(), 4, core::ptr::null_mut(), 0) }, -5);
        // Three bad lines, room for two: the count says three.
        let f = b"FT8;1;A;B\nCW;1;A;B\n# x\nCW;9;A;B\nRTTY;1;A;<FOO>\n";
        let applied = unsafe { sbx_macro_load(f.as_ptr().cast(), f.len() as c_int, bad.as_mut_ptr(), 2, &mut nb) };
        assert_eq!((applied, nb), (1, 3));
        assert_eq!((bad[0].line, bad[0].code, bad[0].at), (1, -9, -1));
        assert_eq!((bad[1].line, bad[1].code), (4, E_RANGE));
        // Loading starts from the defaults: slot 8 of Olivia is empty again.
        assert_eq!(unsafe { sbx_macro_get(4, 7, core::ptr::null_mut(), 0, t.as_mut_ptr().cast(), 161) }, 0);
    }

    #[test]
    fn null_pointers_are_safe() {
        let _g = LOCK.lock().unwrap();
        sbx_macro_defaults();
        unsafe {
            assert_eq!(sbx_macro_load(core::ptr::null(), 5, core::ptr::null_mut(), 0, core::ptr::null_mut()), 0);
            assert_eq!(sbx_macro_save(core::ptr::null_mut(), 100), -5);
            assert_eq!(sbx_macro_expand(0, 0, core::ptr::null(), core::ptr::null_mut(), 0, core::ptr::null_mut()), -5);
            assert_eq!(sbx_macro_check(0, core::ptr::null(), core::ptr::null_mut()), 0);
            assert_eq!(sbx_macro_set(0, 0, core::ptr::null(), core::ptr::null(), core::ptr::null_mut()), 0);
            // Both buffers NULL: the length only.
            assert!(sbx_macro_get(0, 1, core::ptr::null_mut(), 0, core::ptr::null_mut(), 0) > 0);
        }
    }

    /// Text only: the module's code names no other C call, no transmit
    /// request and no mode crate.
    #[test]
    fn this_module_has_no_way_to_the_transmitter() {
        let src = include_str!("macro_if.rs");
        let code = src.split("#[cfg(test)]").next().unwrap();
        for line in code.lines().filter(|l| !l.trim_start().starts_with("//")) {
            let low = line.to_ascii_lowercase();
            for word in ["radio_tx", "ptt", "keyer", "modulator", "crate::", "rtty", "psk::", "cw::", "hell::", "olivia::"] {
                assert!(!low.contains(word), "{word:?} in: {line}");
            }
            let mut rest = line;
            while let Some(i) = rest.find("sbx_") {
                assert!(rest[i..].starts_with("sbx_macro_"), "foreign C call in: {line}");
                rest = &rest[i + 4..];
            }
            assert!(!line.contains("extern \"C\" {"), "C import in: {line}");
        }
    }
}
