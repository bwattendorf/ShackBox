//! Lending XARA's heap must not allocate: on the radio `sbx_xara_heap`
//! and `sbx_xara_heap2` run before the heap they lend exists, when the
//! global allocator (`xara_heap`) refuses every allocation, and a refused
//! allocation ends in the panic handler's endless loop. This binary counts
//! the allocations made on this thread while each is called.
use shackbox_modes::xara_if::{sbx_xara_heap, sbx_xara_heap2, HEAP_MIN};
use std::alloc::{GlobalAlloc, Layout, System};
use std::cell::Cell;

thread_local! {
    static COUNT: Cell<Option<usize>> = const { Cell::new(None) };
}

struct Counting;

// SAFETY: forwards to the system allocator; only counts.
unsafe impl GlobalAlloc for Counting {
    unsafe fn alloc(&self, l: Layout) -> *mut u8 {
        let _ = COUNT.try_with(|c| c.set(c.get().map(|n| n + 1)));
        unsafe { System.alloc(l) }
    }
    unsafe fn dealloc(&self, p: *mut u8, l: Layout) {
        unsafe { System.dealloc(p, l) }
    }
}

#[global_allocator]
static A: Counting = Counting;

fn allocations(f: impl FnOnce() -> i32) -> (i32, usize) {
    COUNT.with(|c| c.set(Some(0)));
    let r = f();
    let n = COUNT.with(|c| c.replace(None)).unwrap_or(0);
    (r, n)
}

#[test]
fn lending_the_heap_allocates_nothing() {
    let mut a = vec![0u8; HEAP_MIN];
    let mut b = vec![0u8; 64 << 10];
    let (pa, pb) = (a.as_mut_ptr(), b.as_mut_ptr());
    // SAFETY: on a PC the spans are only checked, not used.
    let (r, n) = allocations(|| unsafe { sbx_xara_heap(pa, HEAP_MIN as u32) });
    assert_eq!((r, n), (0, 0), "sbx_xara_heap: result, allocations");
    // SAFETY: as above.
    let (r, n) = allocations(|| unsafe { sbx_xara_heap2(pa, HEAP_MIN as u32, pb, 64 << 10) });
    assert_eq!((r, n), (0, 0), "sbx_xara_heap2: result, allocations");
}
