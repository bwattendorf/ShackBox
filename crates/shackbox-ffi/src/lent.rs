//! Objects built in memory the C caller lends (no statics): the pattern
//! of `sideband_if.rs`, shared by the library-only modulators of
//! `g3ruh_if.rs`, `fx25_if.rs` and `il2p_if.rs`.
//!
//! The caller gives `size_of::<Lent<T>>()` bytes, 8-byte aligned; the
//! object is built and moved into it, and the pointer is the handle. The
//! build passes through the calling task's stack once (about the object's
//! size: 1.4 KB for the AFSK line modulator, 2.5 KB for G3RUH's), so call
//! the init from a task with that much stack to spare. A tag word, set last, marks a built object, so an unbuilt
//! or wrong pointer of the right alignment is refused instead of used.

use core::ffi::c_void;

#[repr(C)]
pub struct Lent<T> {
    tag: u32,
    pub obj: T,
}

/// Bytes a `Lent<T>` needs, for the C side's `_bytes()` call.
pub fn bytes<T>() -> u32 {
    u32::try_from(core::mem::size_of::<Lent<T>>()).unwrap_or(u32::MAX)
}

/// Build `make()` in `mem` with `tag`. `None` (and the tag cleared, so
/// the memory is no longer a handle) if `mem` is null, too small or badly
/// aligned, or `make` refused.
///
/// # Safety
/// `mem` must be null or point to `size` writable bytes that nothing else
/// uses while the handle is in use.
pub unsafe fn place<T>(
    mem: *mut c_void,
    size: u32,
    tag: u32,
    make: impl FnOnce() -> Option<T>,
) -> Option<&'static mut T> {
    let need = core::mem::size_of::<Lent<T>>();
    if mem.is_null()
        || (size as usize) < need
        || !(mem as usize).is_multiple_of(core::mem::align_of::<Lent<T>>())
    {
        return None;
    }
    let p = mem.cast::<Lent<T>>();
    // SAFETY: room and alignment checked above. The tag is written first
    // as 0 through a raw pointer (no reference to uninitialised memory).
    unsafe {
        core::ptr::addr_of_mut!((*p).tag).write(0);
    }
    let obj = make()?;
    // SAFETY: as above; `obj` is moved in whole, then the tag marks it.
    unsafe {
        core::ptr::addr_of_mut!((*p).obj).write(obj);
        core::ptr::addr_of_mut!((*p).tag).write(tag);
        Some(&mut (*p).obj)
    }
}

/// The object behind a handle, if it carries `tag`.
///
/// # Safety
/// `h` must be null or a pointer given to `place` whose memory is still
/// the caller's.
pub unsafe fn get<'a, T>(h: *mut c_void, tag: u32) -> Option<&'a mut T> {
    if h.is_null() || !(h as usize).is_multiple_of(core::mem::align_of::<Lent<T>>()) {
        return None;
    }
    let p = h.cast::<Lent<T>>();
    // SAFETY: aligned and non-null; the tag word is read before any use of
    // the object, and only a built object carries the tag.
    unsafe {
        if core::ptr::addr_of!((*p).tag).read() != tag {
            return None;
        }
        Some(&mut (*p).obj)
    }
}
