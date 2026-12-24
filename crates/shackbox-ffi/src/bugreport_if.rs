//! C interface for the one-file bug report (see `include/shackbox_bugreport.h`
//! and the `bugreport` crate): build one redacted text file for the SD card,
//! a line at a time, into a caller-owned buffer. Integers and pointers only.
//!
//! The firmware fills a `struct sbx_bug_secrets` with the radio's own secret
//! values (the Wi-Fi name and password, the console password, the Winlink
//! key, the serial, the EEPROM tag) and its grid, then:
//!
//! ```c
//! struct sbx_bug b;
//! sbx_bug_begin(&b, buf, sizeof buf, &sec);   // writes the magic line
//! sbx_bug_section(&b, "VERSION", 7);
//! sbx_bug_info(&b, line, len);                // version/info lines
//! sbx_bug_section(&b, "SETTINGS", 8);
//! sbx_bug_setting(&b, "Transmit", 8, "OFF", 3);
//! ...
//! int n = sbx_bug_finish(&b);                 // bytes, or -1 if it overflowed
//! ```
//!
//! Every value is redacted as it is written: a secret value becomes `***`
//! anywhere it appears, a secret-keyed line is dropped whole, and the grid
//! is cut to four characters. Nothing here keys the radio or touches a
//! setting; it only reads what the caller passes and writes the file.

use bugreport::{
    append_info, append_log, append_section, append_setting, Append, Secrets, MAGIC,
};
use core::ffi::c_int;
use core::slice;

/// Most secret values a bundle's redactor carries.
pub const SBX_BUG_MAX_SECRETS: usize = 16;

/// C: `struct sbx_bug_secrets`. Parallel arrays of pointer and length; a
/// null pointer or a length <= 0 is an empty (ignored) entry. The pointers
/// must stay valid for the whole build.
#[repr(C)]
pub struct SbxBugSecrets {
    pub values: [*const u8; SBX_BUG_MAX_SECRETS],
    pub value_len: [i32; SBX_BUG_MAX_SECRETS],
    pub n_values: i32,
    /// The station grid, cut to four characters wherever it appears; null
    /// (with any length) leaves grids to the by-key rule.
    pub grid: *const u8,
    pub grid_len: i32,
}

/// C: `struct sbx_bug`. The caller's output buffer and the running offset.
/// `ok` is 1 while the build is fine and 0 once the buffer overflowed.
#[repr(C)]
pub struct SbxBug {
    pub buf: *mut u8,
    pub cap: i32,
    pub n: i32,
    pub ok: i32,
    /// The redactor's secrets, borrowed for the whole build (may be null).
    pub sec: *const SbxBugSecrets,
}

/// Build a byte slice from a pointer and a signed length (empty if null or
/// non-positive).
///
/// # Safety
/// `p` is null or points to at least `len` bytes that live long enough.
unsafe fn bytes<'a>(p: *const u8, len: i32) -> &'a [u8] {
    if p.is_null() || len <= 0 {
        &[]
    } else {
        unsafe { slice::from_raw_parts(p, len as usize) }
    }
}

/// Run `f` with the build's secrets and the unused tail of the buffer, then
/// fold the outcome back into `b.n`/`b.ok`.
///
/// # Safety
/// `b` is null or a valid `SbxBug`; its `buf`/`sec` pointers are valid.
unsafe fn with_tail(b: *mut SbxBug, f: impl FnOnce(&Secrets, &mut [u8]) -> Append) {
    if b.is_null() {
        return;
    }
    let bb = unsafe { &mut *b };
    if bb.ok == 0 || bb.buf.is_null() {
        bb.ok = 0;
        return;
    }
    let cap = bb.cap.max(0) as usize;
    let n = bb.n.max(0) as usize;
    if n > cap {
        bb.ok = 0;
        return;
    }

    // Gather the secret values (clamped) into a local store the Secrets
    // borrows for this call.
    let mut store: [&[u8]; SBX_BUG_MAX_SECRETS] = [&[]; SBX_BUG_MAX_SECRETS];
    let mut nn = 0usize;
    let mut grid: Option<&[u8]> = None;
    if !bb.sec.is_null() {
        let sec = unsafe { &*bb.sec };
        let count = sec.n_values.clamp(0, SBX_BUG_MAX_SECRETS as i32) as usize;
        for (slot, (p, l)) in store
            .iter_mut()
            .zip(sec.values.iter().zip(sec.value_len.iter()))
            .take(count)
        {
            *slot = unsafe { bytes(*p, *l) };
            nn += 1;
        }
        let g = unsafe { bytes(sec.grid, sec.grid_len) };
        if !g.is_empty() {
            grid = Some(g);
        }
    }
    let secrets = Secrets {
        values: store.get(..nn).unwrap_or(&[]),
        grid,
    };

    let tail = unsafe { slice::from_raw_parts_mut(bb.buf.add(n), cap - n) };
    match f(&secrets, tail) {
        Append::Wrote(w) => bb.n = n.saturating_add(w).min(cap) as i32,
        Append::Dropped => {}
        Append::NoRoom => bb.ok = 0,
    }
}

/// Start a bundle in `buf` (capacity `cap`), writing the magic first line.
/// `sec` may be null (the by-key net still applies).
///
/// # Safety
/// `b` points to a `struct sbx_bug`; `buf` has `cap` bytes; `sec` is null or
/// a valid `struct sbx_bug_secrets` whose pointers outlive the build.
#[no_mangle]
pub unsafe extern "C" fn sbx_bug_begin(
    b: *mut SbxBug,
    buf: *mut u8,
    cap: c_int,
    sec: *const SbxBugSecrets,
) {
    if b.is_null() {
        return;
    }
    let bb = unsafe { &mut *b };
    bb.buf = buf;
    bb.cap = cap;
    bb.n = 0;
    bb.ok = if buf.is_null() || cap <= 0 { 0 } else { 1 };
    bb.sec = sec;
    unsafe {
        with_tail(b, |_s, out| match out.get_mut(..MAGIC.len() + 1) {
            Some(d) => {
                if let Some(h) = d.get_mut(..MAGIC.len()) {
                    h.copy_from_slice(MAGIC);
                }
                if let Some(nl) = d.get_mut(MAGIC.len()) {
                    *nl = b'\n';
                }
                Append::Wrote(MAGIC.len() + 1)
            }
            None => Append::NoRoom,
        });
    }
}

/// Append a `[name]\n` section header.
///
/// # Safety
/// `b` is a valid `sbx_bug`; `name` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_bug_section(b: *mut SbxBug, name: *const u8, len: c_int) {
    unsafe {
        let name = bytes(name, len);
        with_tail(b, |_s, out| append_section(name, out));
    }
}

/// Append a redacted version/info line (with its newline).
///
/// # Safety
/// `b` is a valid `sbx_bug`; `line` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_bug_info(b: *mut SbxBug, line: *const u8, len: c_int) {
    unsafe {
        let line = bytes(line, len);
        with_tail(b, |s, out| append_info(line, s, out));
    }
}

/// Append a redacted `key: value` setting line (with its newline).
///
/// # Safety
/// `b` is a valid `sbx_bug`; `key`/`value` point to `klen`/`vlen` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_bug_setting(
    b: *mut SbxBug,
    key: *const u8,
    klen: c_int,
    value: *const u8,
    vlen: c_int,
) {
    unsafe {
        let key = bytes(key, klen);
        let value = bytes(value, vlen);
        with_tail(b, |s, out| append_setting(key, value, s, out));
    }
}

/// Append a redacted free-text log line (with its newline).
///
/// # Safety
/// `b` is a valid `sbx_bug`; `line` points to `len` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_bug_log(b: *mut SbxBug, line: *const u8, len: c_int) {
    unsafe {
        let line = bytes(line, len);
        with_tail(b, |s, out| append_log(line, s, out));
    }
}

/// The bundle's length in bytes, or -1 if the buffer overflowed (then the
/// contents are not usable: build again into a bigger buffer).
///
/// # Safety
/// `b` is null or a valid `sbx_bug`.
#[no_mangle]
pub unsafe extern "C" fn sbx_bug_finish(b: *const SbxBug) -> c_int {
    if b.is_null() {
        return -1;
    }
    let bb = unsafe { &*b };
    if bb.ok == 0 {
        -1
    } else {
        bb.n
    }
}
