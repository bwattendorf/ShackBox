//! States kept in memory the caller gives (a "work area"), not in a static.
//!
//! A static costs its RAM for as long as the program runs, whether the page
//! that uses it is open or not. The `*w_*` / `*_in` functions of a module
//! take a pointer to memory the caller owns instead (from its heap while the
//! page is open, say): `*_size` says how many bytes, `*_init` makes the
//! state there, every other call names the same pointer, and `*_done` marks
//! it unused before the caller frees it. A module whose program calls only
//! these functions links none of its static state.
//!
//! The memory need not be aligned: the state starts at the first suitably
//! aligned address in it, which `size` allows for. A tag in front says what
//! the memory holds; a pointer whose tag does not match (never initialised,
//! done, or another module's area) is refused, every function doing nothing
//! and returning its "bad" value. That is a check against mistakes, not a
//! guard against a caller who writes over the area.

use core::ffi::{c_int, c_void};
use core::mem::{align_of, size_of};

/// The memory pointer was null.
pub const WORK_NULL: c_int = -1;
/// The memory is smaller than the state needs (`size`).
pub const WORK_SMALL: c_int = -2;

/// The tag and the state, as laid out in the caller's memory.
#[repr(C)]
pub(crate) struct Slot<T> {
    tag: u32,
    val: T,
}

/// Bytes the caller must give for a `T`: the state and its tag, plus room to
/// align them anywhere in the memory.
pub(crate) const fn size<T>() -> u32 {
    (size_of::<Slot<T>>() + align_of::<Slot<T>>() - 1) as u32
}

/// The first address in `mem` aligned for a `Slot<T>`.
fn aligned<T>(mem: *mut c_void) -> *mut Slot<T> {
    let pad = (mem as usize).wrapping_neg() & (align_of::<Slot<T>>() - 1);
    mem.cast::<u8>().wrapping_add(pad).cast()
}

/// Make a `T` in `mem` (`len` bytes) with `make`, which must write the whole
/// state through the pointer it is given (built in place, never on the
/// stack: the states are tens of kB, the firmware's task stacks not much
/// more). 0, `WORK_NULL` or `WORK_SMALL` (nothing written).
///
/// # Safety
/// `mem` is null or `len` writable bytes the caller owns until `done`.
pub(crate) unsafe fn place<T>(
    mem: *mut c_void,
    len: u32,
    tag: u32,
    make: impl FnOnce(*mut T),
) -> c_int {
    if mem.is_null() {
        return WORK_NULL;
    }
    if len < size::<T>() {
        return WORK_SMALL;
    }
    let p = aligned::<T>(mem);
    // SAFETY: p and the Slot after it lie within the caller's len bytes
    // (size allows for the alignment), and p is aligned for a Slot<T>.
    unsafe {
        core::ptr::addr_of_mut!((*p).tag).write(0);
        make(core::ptr::addr_of_mut!((*p).val));
        core::ptr::addr_of_mut!((*p).tag).write(tag);
    }
    0
}

/// True if `mem` holds a state tagged `tag`.
///
/// # Safety
/// `mem` is null or memory given to `place` (and not yet freed).
pub(crate) unsafe fn has<T>(mem: *mut c_void, tag: u32) -> bool {
    // SAFETY: as the caller promises, the aligned tag lies in their memory.
    !mem.is_null() && unsafe { core::ptr::addr_of!((*aligned::<T>(mem)).tag).read() } == tag
}

/// The `T` in `mem`, if its tag is `tag`.
///
/// # Safety
/// `mem` is null or memory given to `place` (and not yet freed), used by one
/// task, and the reference is not kept past the call that asked for it.
pub(crate) unsafe fn get<'a, T>(mem: *mut c_void, tag: u32) -> Option<&'a mut T> {
    // SAFETY: as the caller promises.
    if unsafe { has::<T>(mem, tag) } {
        // SAFETY: the tag says place made a T here.
        Some(unsafe { &mut (*aligned::<T>(mem)).val })
    } else {
        None
    }
}

/// Mark `mem` unused if it holds a state tagged `tag` (its tag cleared, so
/// later calls with it are refused). The state needs no other clean-up.
///
/// # Safety
/// As for `get`.
pub(crate) unsafe fn done<T>(mem: *mut c_void, tag: u32) {
    // SAFETY: as the caller promises.
    if unsafe { has::<T>(mem, tag) } {
        // SAFETY: the tag lies in the caller's memory.
        unsafe { core::ptr::addr_of_mut!((*aligned::<T>(mem)).tag).write(0) };
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    struct Big {
        a: u64,
        b: [u8; 100],
    }

    #[test]
    fn placed_anywhere_in_memory_of_the_size_asked() {
        let n = size::<Big>() as usize;
        let mut mem = vec![0u8; n + 16];
        for off in 0..8 {
            let m = mem[off..].as_mut_ptr().cast::<c_void>();
            // One byte short is refused and nothing is written.
            let r =
                unsafe { place::<Big>(m, n as u32 - 1, 7, |p| p.write(Big { a: 1, b: [2; 100] })) };
            assert_eq!(r, WORK_SMALL);
            assert!(unsafe { get::<Big>(m, 7) }.is_none());
            let r = unsafe { place::<Big>(m, n as u32, 7, |p| p.write(Big { a: 1, b: [2; 100] })) };
            assert_eq!(r, 0);
            let b = unsafe { get::<Big>(m, 7) }.map(|b| (b.a, b.b[99]));
            assert_eq!(b, Some((1, 2)));
            // Another tag is refused; done makes it refused too.
            assert!(unsafe { get::<Big>(m, 8) }.is_none());
            unsafe { done::<Big>(m, 7) };
            assert!(unsafe { get::<Big>(m, 7) }.is_none());
            // The state stayed inside the memory given.
            let p = aligned::<Big>(m) as usize;
            let start = mem[off..].as_ptr() as usize;
            assert!(p >= start && p + size_of::<Slot<Big>>() <= start + n);
        }
        let r = unsafe { place::<Big>(core::ptr::null_mut(), 1000, 7, |_| ()) };
        assert_eq!(r, WORK_NULL);
        assert!(unsafe { get::<Big>(core::ptr::null_mut(), 7) }.is_none());
    }
}
