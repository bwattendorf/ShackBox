//! C interface for the CW keyer memories (see `include/shackbox_kmem.h`).
//!
//! Eight templates; filling one in gives text for `sbx_cw_send`. Text
//! only: nothing here keys the radio. Integers and pointers only; one
//! task.

use core::cell::UnsafeCell;
use core::ffi::{c_char, c_int, CStr};
use kmem::{Context, Cut, Error, Memories};

/// The contact the fields come from (C: `struct sbx_kmem_ctx`). Any
/// string may be NULL (empty).
#[repr(C)]
pub struct SbxKmemCtx {
    pub mycall: *const c_char,
    pub call: *const c_char,
    pub rst: *const c_char,
    pub serial: u32,
    pub exch: *const c_char,
    pub name: *const c_char,
    pub class: *const c_char,
    pub section: *const c_char,
    pub grid: *const c_char,
}

struct Global(UnsafeCell<Memories>);
// One task only.
unsafe impl Sync for Global {}

static ST: Global = Global(UnsafeCell::new(Memories::new()));

fn st() -> &'static mut Memories {
    // SAFETY: single task, no re-entry.
    unsafe { &mut *ST.0.get() }
}

fn err(e: Error) -> c_int {
    match e {
        Error::UnknownField(_) => -1,
        Error::Brace(_) => -2,
        Error::Empty(_) => -3,
        Error::NotSendable(_) => -4,
        Error::TooLong => -5,
    }
}

/// # Safety
/// `p` is NULL or NUL-terminated and lives as long as the result is used.
unsafe fn s<'a>(p: *const c_char) -> &'a str {
    if p.is_null() {
        return "";
    }
    // SAFETY: as documented.
    unsafe { CStr::from_ptr(p) }.to_str().unwrap_or("")
}

/// Load the usual contest set (F1 CQ .. F8 AGN?).
#[no_mangle]
pub extern "C" fn sbx_kmem_defaults() {
    *st() = Memories::contest_defaults();
}

/// Store template `i` (0..7): 0, or -1 unknown field, -2 brace, -5 too
/// long (64 bytes) or no such memory.
///
/// # Safety
/// `text` is NUL-terminated.
#[no_mangle]
pub unsafe extern "C" fn sbx_kmem_set(i: c_int, text: *const c_char) -> c_int {
    let Ok(i) = usize::try_from(i) else { return -5 };
    // SAFETY: NUL-terminated.
    match st().set(i, unsafe { s(text) }) {
        Ok(()) => 0,
        Err(e) => err(e),
    }
}

/// Copy template `i` to `out` (NUL-terminated); its length, or -5.
///
/// # Safety
/// `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_kmem_get(i: c_int, out: *mut c_char, cap: c_int) -> c_int {
    let (Ok(i), false, true) = (usize::try_from(i), out.is_null(), cap > 0) else {
        return -5;
    };
    let t = st().get(i).as_bytes();
    // SAFETY: `out` points to `cap` bytes.
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, cap as usize) };
    let Some(dst) = o.get_mut(..t.len()) else {
        return -5;
    };
    dst.copy_from_slice(t);
    let Some(end) = o.get_mut(t.len()) else {
        return -5;
    };
    *end = 0;
    t.len() as c_int
}

/// Fill in template `i` from `ctx` (`cut` 0 none, 1 0 as T and 9 as N, 2
/// all) into `out`, NUL-terminated: its length, or -1 unknown field, -2
/// brace, -3 a field it uses is empty, -4 a character the keyer cannot
/// send, -5 too long.
///
/// # Safety
/// `ctx` points to one `struct sbx_kmem_ctx` whose strings are NULL or
/// NUL-terminated; `out` points to `cap` bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_kmem_expand(
    i: c_int,
    ctx: *const SbxKmemCtx,
    cut: c_int,
    out: *mut c_char,
    cap: c_int,
) -> c_int {
    let (Ok(i), Some(c), false, true) = (
        usize::try_from(i),
        unsafe { ctx.as_ref() },
        out.is_null(),
        cap > 1,
    ) else {
        return -5;
    };
    // SAFETY: the strings are NULL or NUL-terminated (see above).
    let k = unsafe {
        Context {
            mycall: s(c.mycall),
            call: s(c.call),
            rst: s(c.rst),
            serial: c.serial,
            exch: s(c.exch),
            name: s(c.name),
            class: s(c.class),
            section: s(c.section),
            grid: s(c.grid),
        }
    };
    let how = match cut {
        1 => Cut::ZeroNine,
        2 => Cut::All,
        _ => Cut::None,
    };
    // SAFETY: `out` points to `cap` bytes.
    let o = unsafe { core::slice::from_raw_parts_mut(out as *mut u8, cap as usize) };
    let Some((last, body)) = o.split_last_mut() else {
        return -5;
    };
    *last = 0;
    match st().expand(i, &k, how, body) {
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
            err(e)
        }
    }
}
