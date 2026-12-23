//! The heap XARA's modem allocates from on the radio (ShackBox).
//!
//! XARA (`crates/xara-phy`, `crates/xara-arq`) uses `alloc`; nothing else
//! in this library does. On the radio (`target_os = "none"`) this file
//! makes [`Heap`] the global allocator, over memory the firmware lends
//! with `sbx_xara_heap()` or `sbx_xara_heap2()` (one span, or two that
//! need not touch: e.g. an upload staging area and an FPGA image buffer):
//! until it does, every allocation fails, and the XARA C interface
//! refuses to start without it. On a PC the system allocator is used and
//! [`Heap`] is only tested.
//!
//! First fit over an address-ordered free list, neighbours merged on free:
//! simple and checked against a model in the tests below. Every block
//! carries a two-word header (where the block starts and how long it is)
//! just before the pointer handed out.
//!
//! **Out of memory:** Rust's `alloc` cannot report a failed allocation to
//! the code that asked; it calls the panic handler, which on the radio
//! stops in a loop. Lend at least `sbx_xara_heap_need(mode)` bytes for
//! the mode to be run (measured high-water plus margin, see `xara_if`).

use core::alloc::Layout;
use core::ptr;

/// Free block: where the next one is and how long this one is.
#[repr(C)]
struct Free {
    size: usize,
    next: *mut Free,
}

const WORD: usize = core::mem::size_of::<usize>();
/// Header before each payload: block start, block size.
const HDR: usize = 2 * WORD;
/// Every block starts and ends on this.
const GRAIN: usize = 2 * WORD;
const MIN_BLOCK: usize = if core::mem::size_of::<Free>() > GRAIN {
    core::mem::size_of::<Free>()
} else {
    GRAIN
};

fn align_up(x: usize, a: usize) -> usize {
    (x + a - 1) & !(a - 1)
}

/// A heap over one span of memory.
pub struct Arena {
    head: *mut Free,
    used: usize,
    peak: usize,
    size: usize,
    /// The span handed out from (`lo..hi`).
    lo: usize,
    hi: usize,
}

impl Arena {
    pub const fn empty() -> Self {
        Self {
            head: ptr::null_mut(),
            used: 0,
            peak: 0,
            size: 0,
            lo: 0,
            hi: 0,
        }
    }

    /// Whether `p` lies in this arena's span.
    pub fn holds(&self, p: *const u8) -> bool {
        (self.lo..self.hi).contains(&(p as usize))
    }

    /// Takes `len` bytes at `base` as the whole heap (anything allocated
    /// before is forgotten).
    ///
    /// # Safety
    /// The span must be valid, writable, unused by anything else for as
    /// long as this arena hands out memory from it.
    pub unsafe fn init(&mut self, base: *mut u8, len: usize) {
        let start = align_up(base as usize, GRAIN);
        let end = (base as usize + len) & !(GRAIN - 1);
        *self = Self::empty();
        if end >= start + MIN_BLOCK {
            let f = start as *mut Free;
            // SAFETY: inside the caller's span, aligned to GRAIN.
            unsafe {
                f.write(Free {
                    size: end - start,
                    next: ptr::null_mut(),
                })
            };
            self.head = f;
            self.size = end - start;
            (self.lo, self.hi) = (start, end);
        }
    }

    pub fn used(&self) -> usize {
        self.used
    }

    pub fn peak(&self) -> usize {
        self.peak
    }

    pub fn size(&self) -> usize {
        self.size
    }

    /// Null when nothing fits.
    ///
    /// # Safety
    /// The arena must have been set up with [`Arena::init`] (or be empty).
    pub unsafe fn alloc(&mut self, layout: Layout) -> *mut u8 {
        let align = layout.align().max(GRAIN);
        let need = layout.size().max(1);
        let mut prev: *mut Free = ptr::null_mut();
        let mut cur = self.head;
        while !cur.is_null() {
            let b = cur as usize;
            // SAFETY: every list node is a Free written by this arena.
            let (size, next) = unsafe { ((*cur).size, (*cur).next) };
            let p = align_up(b + HDR, align);
            let end = align_up(p + need, GRAIN);
            if end <= b + size {
                let rest = b + size - end;
                let (taken, link) = if rest >= MIN_BLOCK {
                    let r = end as *mut Free;
                    // SAFETY: the remainder lies inside this free block.
                    unsafe { r.write(Free { size: rest, next }) };
                    (end - b, r)
                } else {
                    (size, next)
                };
                if prev.is_null() {
                    self.head = link;
                } else {
                    // SAFETY: prev is a live list node.
                    unsafe { (*prev).next = link };
                }
                let h = (p - HDR) as *mut usize;
                // SAFETY: the header lies between b and p, inside the block.
                unsafe {
                    h.write(b);
                    h.add(1).write(taken);
                }
                self.used += taken;
                self.peak = self.peak.max(self.used);
                return p as *mut u8;
            }
            prev = cur;
            cur = next;
        }
        ptr::null_mut()
    }

    /// # Safety
    /// `p` must have come from [`Arena::alloc`] on this arena and not been
    /// freed since.
    pub unsafe fn dealloc(&mut self, p: *mut u8) {
        let h = (p as usize - HDR) as *const usize;
        // SAFETY: alloc wrote the header just before p.
        let (start, size) = unsafe { (h.read(), h.add(1).read()) };
        self.used -= size;
        let blk = start as *mut Free;
        let mut prev: *mut Free = ptr::null_mut();
        let mut cur = self.head;
        while !cur.is_null() && (cur as usize) < start {
            prev = cur;
            // SAFETY: cur is a live list node.
            cur = unsafe { (*cur).next };
        }
        // SAFETY: blk is the freed block; prev and cur are live nodes or null.
        unsafe {
            blk.write(Free { size, next: cur });
            if !cur.is_null() && start + size == cur as usize {
                (*blk).size += (*cur).size;
                (*blk).next = (*cur).next;
            }
            if prev.is_null() {
                self.head = blk;
            } else if prev as usize + (*prev).size == start {
                (*prev).size += (*blk).size;
                (*prev).next = (*blk).next;
            } else {
                (*prev).next = blk;
            }
        }
    }

    /// Free bytes in the list, and how many pieces (for tests).
    pub fn free_bytes(&self) -> (usize, usize) {
        let (mut bytes, mut n, mut cur) = (0, 0, self.head);
        while !cur.is_null() {
            // SAFETY: list nodes are live.
            unsafe {
                bytes += (*cur).size;
                cur = (*cur).next;
            }
            n += 1;
        }
        (bytes, n)
    }
}

/// Spans the firmware may lend at once ([`Heap::init`]).
pub const SPANS: usize = 2;
/// Spans the heap may hold in all, after more are added one at a time
/// ([`Heap::add`]; an app such as XARA.BIN lends RAM from several places).
pub const MAX_SPANS: usize = 4;

/// The heap: up to [`MAX_SPANS`] arenas, each over its own span: those
/// lent at once first, then those added. An allocation comes from the
/// first arena it fits in (in the order lent); a block goes back to the
/// arena whose span holds it.
pub struct Heap {
    arenas: [Arena; SPANS],
    more: [Arena; MAX_SPANS - SPANS],
    peak: usize,
}

impl Heap {
    pub const fn empty() -> Self {
        Self {
            arenas: [Arena::empty(), Arena::empty()],
            more: [Arena::empty(), Arena::empty()],
            peak: 0,
        }
    }

    fn all(&self) -> impl Iterator<Item = &Arena> {
        self.arenas.iter().chain(self.more.iter())
    }

    fn all_mut(&mut self) -> impl Iterator<Item = &mut Arena> {
        self.arenas.iter_mut().chain(self.more.iter_mut())
    }

    /// Takes the spans as the whole heap (anything allocated before is
    /// forgotten). False, with nothing taken, if the spans overlap or any
    /// is too small to hold a block.
    ///
    /// # Safety
    /// As [`Arena::init`], for each span.
    pub unsafe fn init(&mut self, spans: &[(*mut u8, usize)]) -> bool {
        *self = Self::empty();
        if spans.is_empty() || spans.len() > SPANS {
            return false;
        }
        let range = |&(p, n): &(*mut u8, usize)| (p as usize, (p as usize).saturating_add(n));
        for (i, a) in spans.iter().map(range).enumerate() {
            if spans
                .iter()
                .map(range)
                .skip(i + 1)
                .any(|b| a.0 < b.1 && b.0 < a.1)
            {
                return false;
            }
        }
        for (arena, &(p, n)) in self.arenas.iter_mut().zip(spans) {
            // SAFETY: the caller vouches for each span; they do not overlap.
            unsafe { arena.init(p, n) };
            if arena.size() == 0 {
                *self = Self::empty();
                return false;
            }
        }
        true
    }

    /// Adds one more span to a heap already set up by [`Heap::init`]
    /// (what was allocated stays). False, with nothing taken, before
    /// `init`, when [`MAX_SPANS`] are held, if the span overlaps one held,
    /// or if it is too small to hold a block.
    ///
    /// # Safety
    /// As [`Arena::init`].
    pub unsafe fn add(&mut self, p: *mut u8, n: usize) -> bool {
        if self.size() == 0 {
            return false;
        }
        let (lo, hi) = (p as usize, (p as usize).saturating_add(n));
        if self.all().any(|a| a.size() > 0 && lo < a.hi && a.lo < hi) {
            return false;
        }
        let Some(slot) = self.more.iter_mut().find(|a| a.size() == 0) else {
            return false;
        };
        // SAFETY: the caller vouches for the span; it overlaps no span held.
        unsafe { slot.init(p, n) };
        slot.size() > 0
    }

    /// Bytes in use now, and at most since lent (all spans together).
    pub fn used(&self) -> usize {
        self.all().map(Arena::used).sum()
    }

    pub fn peak(&self) -> usize {
        self.peak
    }

    /// Bytes lent, both spans together.
    pub fn size(&self) -> usize {
        self.all().map(Arena::size).sum()
    }

    /// Whether `p` lies in one of the spans lent.
    pub fn holds(&self, p: *const u8) -> bool {
        self.all().any(|a| a.holds(p))
    }

    /// Null when nothing fits in any span.
    ///
    /// # Safety
    /// As [`Arena::alloc`].
    pub unsafe fn alloc(&mut self, layout: Layout) -> *mut u8 {
        let mut got = ptr::null_mut();
        for a in self.all_mut() {
            // SAFETY: each arena was set up by init or add (or is empty).
            got = unsafe { a.alloc(layout) };
            if !got.is_null() {
                break;
            }
        }
        if !got.is_null() {
            self.peak = self.peak.max(self.used());
        }
        got
    }

    /// # Safety
    /// As [`Arena::dealloc`], for whichever arena handed `p` out.
    pub unsafe fn dealloc(&mut self, p: *mut u8) {
        if let Some(a) = self.all_mut().find(|a| a.holds(p)) {
            // SAFETY: p came from this arena's alloc.
            unsafe { a.dealloc(p) };
        }
    }
}

#[cfg(target_os = "none")]
mod global {
    use super::Heap;
    use core::alloc::{GlobalAlloc, Layout};
    use core::cell::UnsafeCell;

    pub struct XaraAlloc(pub UnsafeCell<Heap>);
    // SAFETY: the library runs from one task and never allocates from an
    // interrupt (see lib.rs).
    unsafe impl Sync for XaraAlloc {}

    // SAFETY: Heap hands out non-overlapping blocks of the requested
    // size and alignment, or null.
    unsafe impl GlobalAlloc for XaraAlloc {
        unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
            // SAFETY: single task, no re-entry.
            unsafe { (*self.0.get()).alloc(layout) }
        }

        unsafe fn dealloc(&self, p: *mut u8, _: Layout) {
            // SAFETY: as above; p came from alloc.
            unsafe { (*self.0.get()).dealloc(p) }
        }
    }

    #[global_allocator]
    pub static HEAP: XaraAlloc = XaraAlloc(UnsafeCell::new(Heap::empty()));
}

/// Lends the spans to the global heap (radio only). Everything allocated
/// before is forgotten, so call it once, before the XARA session starts.
///
/// # Safety
/// As [`Heap::init`].
#[cfg(target_os = "none")]
pub(crate) unsafe fn lend(spans: &[(*mut u8, usize)]) -> bool {
    // SAFETY: single task; the caller vouches for the spans.
    unsafe { (*global::HEAP.0.get()).init(spans) }
}

/// Adds one more span to the global heap (radio only); false as
/// [`Heap::add`].
///
/// # Safety
/// As [`Heap::add`].
#[cfg(target_os = "none")]
pub(crate) unsafe fn lend_more(p: *mut u8, n: usize) -> bool {
    // SAFETY: single task; the caller vouches for the span.
    unsafe { (*global::HEAP.0.get()).add(p, n) }
}

/// Bytes used now and at most, and the heap's size (radio only; zeros on a
/// PC).
pub(crate) fn stats() -> (usize, usize, usize) {
    #[cfg(target_os = "none")]
    {
        // SAFETY: single task.
        let a = unsafe { &*global::HEAP.0.get() };
        (a.used(), a.peak(), a.size())
    }
    #[cfg(not(target_os = "none"))]
    {
        (0, 0, 0)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    struct Rng(u64);
    impl Rng {
        fn next(&mut self) -> u64 {
            self.0 ^= self.0 << 13;
            self.0 ^= self.0 >> 7;
            self.0 ^= self.0 << 17;
            self.0
        }
    }

    fn arena(buf: &mut [u64]) -> Arena {
        let mut a = Arena::empty();
        // SAFETY: the buffer outlives the arena in each test.
        unsafe { a.init(buf.as_mut_ptr().cast(), core::mem::size_of_val(buf)) };
        a
    }

    #[test]
    fn random_allocations_never_overlap_and_all_memory_comes_back() {
        let mut buf = vec![0u64; 1 << 15];
        let lo = buf.as_ptr() as usize;
        let hi = lo + buf.len() * 8;
        let mut a = arena(&mut buf);
        let whole = a.free_bytes();
        assert_eq!(whole.1, 1);
        let mut live: Vec<(usize, usize, u8)> = Vec::new();
        let mut rng = Rng(7);
        for step in 0..20_000u32 {
            if live.len() < 40 && !rng.next().is_multiple_of(3) {
                let size = (rng.next() % 3000) as usize + 1;
                let align = 1usize << (rng.next() % 7);
                let layout = Layout::from_size_align(size, align).unwrap();
                // SAFETY: arena set up above.
                let p = unsafe { a.alloc(layout) } as usize;
                if p == 0 {
                    continue;
                }
                assert_eq!(p % align, 0);
                assert!(p >= lo && p + size <= hi);
                for &(q, n, _) in &live {
                    assert!(p + size <= q || q + n <= p, "step {step}: overlap");
                }
                let tag = (step % 251) as u8;
                // SAFETY: just allocated, inside the buffer.
                unsafe { core::ptr::write_bytes(p as *mut u8, tag, size) };
                live.push((p, size, tag));
            } else if !live.is_empty() {
                let i = (rng.next() as usize) % live.len();
                let (p, n, tag) = live.swap_remove(i);
                // SAFETY: still allocated.
                let s = unsafe { core::slice::from_raw_parts(p as *const u8, n) };
                assert!(
                    s.iter().all(|&b| b == tag),
                    "step {step}: block overwritten"
                );
                // SAFETY: came from alloc.
                unsafe { a.dealloc(p as *mut u8) };
            }
        }
        for (p, _, _) in live.drain(..) {
            // SAFETY: came from alloc.
            unsafe { a.dealloc(p as *mut u8) };
        }
        assert_eq!(a.used(), 0);
        assert_eq!(
            a.free_bytes(),
            whole,
            "all freed memory merges back into one block"
        );
        assert!(a.peak() > 0 && a.peak() <= a.size());
    }

    #[test]
    fn full_heap_returns_null_then_recovers() {
        // Room for three 1000-byte blocks with their headers, not four.
        let mut buf = vec![0u64; 448];
        let mut a = arena(&mut buf);
        let big = Layout::from_size_align(8 * 448, 8).unwrap();
        // SAFETY: arena set up above.
        assert!(unsafe { a.alloc(big) }.is_null());
        let l = Layout::from_size_align(1000, 8).unwrap();
        // SAFETY: as above.
        let p = unsafe { a.alloc(l) };
        let q = unsafe { a.alloc(l) };
        let r = unsafe { a.alloc(l) };
        assert!(!p.is_null() && !q.is_null() && !r.is_null());
        assert!(unsafe { a.alloc(l) }.is_null());
        // SAFETY: came from alloc.
        unsafe { a.dealloc(q) };
        assert!(!unsafe { a.alloc(l) }.is_null(), "a freed hole is reused");
    }

    #[test]
    fn two_spans_share_the_load_and_each_block_goes_home() {
        // Two spans with a gap between them (the middle of one buffer is
        // not lent), as an upload area and an FPGA buffer would be.
        let mut buf = vec![0u64; 3 << 12];
        let base = buf.as_mut_ptr().cast::<u8>();
        let (n1, gap, n2) = (16 << 10, 8 << 10, 8 << 10);
        let (gap_lo, gap_hi) = (base as usize + n1, base as usize + n1 + gap);
        let mut h = Heap::empty();
        // SAFETY: both spans lie in buf, which outlives the heap.
        assert!(unsafe { h.init(&[(base, n1), (base.wrapping_add(n1 + gap), n2)]) });
        assert_eq!(h.size(), n1 + n2);
        let mut live: Vec<(usize, usize, u8)> = Vec::new();
        let (mut rng, mut in2) = (Rng(11), 0);
        for step in 0..20_000u32 {
            if live.len() < 30 && !rng.next().is_multiple_of(3) {
                let size = (rng.next() % 2500) as usize + 1;
                let layout = Layout::from_size_align(size, 8).unwrap();
                // SAFETY: heap set up above.
                let p = unsafe { h.alloc(layout) } as usize;
                if p == 0 {
                    continue;
                }
                assert!(
                    p + size <= gap_lo || p >= gap_hi,
                    "step {step}: block in the gap"
                );
                in2 += usize::from(p >= gap_hi);
                for &(q, n, _) in &live {
                    assert!(p + size <= q || q + n <= p, "step {step}: overlap");
                }
                let tag = (step % 251) as u8;
                // SAFETY: just allocated.
                unsafe { core::ptr::write_bytes(p as *mut u8, tag, size) };
                live.push((p, size, tag));
                assert!(h.used() <= h.peak() && h.peak() <= h.size());
            } else if !live.is_empty() {
                let (p, n, tag) = live.swap_remove((rng.next() as usize) % live.len());
                // SAFETY: still allocated.
                let s = unsafe { core::slice::from_raw_parts(p as *const u8, n) };
                assert!(
                    s.iter().all(|&b| b == tag),
                    "step {step}: block overwritten"
                );
                // SAFETY: came from alloc.
                unsafe { h.dealloc(p as *mut u8) };
            }
        }
        assert!(in2 > 100, "the second span was used ({in2} blocks)");
        for (p, _, _) in live.drain(..) {
            // SAFETY: came from alloc.
            unsafe { h.dealloc(p as *mut u8) };
        }
        assert_eq!(h.used(), 0);
        for a in &h.arenas {
            assert_eq!(
                a.free_bytes(),
                (a.size(), 1),
                "each span merges back into one block"
            );
        }
        // A block bigger than the second span but not the first still fits;
        // one bigger than either does not, though the two together would.
        let l = |n| Layout::from_size_align(n, 8).unwrap();
        // SAFETY: heap set up above.
        let p = unsafe { h.alloc(l(n2 + 1024)) };
        assert!(!p.is_null() && (p as usize) < gap_lo);
        // SAFETY: as above.
        unsafe { h.dealloc(p) };
        assert!(unsafe { h.alloc(l(n1)) }.is_null());
    }

    #[test]
    fn overlapping_or_too_many_spans_are_refused() {
        let mut buf = vec![0u64; 4096];
        let base = buf.as_mut_ptr().cast::<u8>();
        let mut h = Heap::empty();
        // SAFETY: every span lies in buf; refused ones take nothing.
        unsafe {
            assert!(!h.init(&[(base, 16_000), (base.wrapping_add(8000), 16_000)]));
            assert!(!h.init(&[(base.wrapping_add(8000), 16_000), (base, 16_000)]));
            assert!(!h.init(&[]));
            assert!(!h.init(&[
                (base, 4000),
                (base.wrapping_add(4000), 4000),
                (base.wrapping_add(8000), 4000)
            ]));
            assert!(!h.init(&[(base, 16_000), (base.wrapping_add(20_000), 4)]));
        }
        assert_eq!(h.size(), 0);
        // SAFETY: refused, so empty.
        assert!(unsafe { h.alloc(Layout::from_size_align(8, 8).unwrap()) }.is_null());
        // Touching spans are fine.
        // SAFETY: as above.
        assert!(unsafe { h.init(&[(base, 16_000), (base.wrapping_add(16_000), 16_000)]) });
        assert!(h.size() > 30_000);
    }

    #[test]
    fn spans_added_after_init_are_used_and_each_block_goes_home() {
        // Four spans with gaps between them, as XARA.BIN lends: two at
        // init, two added (the app's own RAM after BOOT.BIN and up high).
        let mut buf = vec![0u64; 1 << 13];
        let base = buf.as_mut_ptr().cast::<u8>();
        let span = 12 << 10;
        let at = |i: usize| base.wrapping_add(i * (16 << 10));
        let mut h = Heap::empty();
        // SAFETY: every span lies in buf, which outlives the heap.
        unsafe {
            assert!(!h.add(at(0), span), "nothing is added before init");
            assert!(h.init(&[(at(0), span), (at(1), span)]));
            assert!(
                !h.add(at(1).wrapping_add(4096), span),
                "overlapping a span held"
            );
            assert!(!h.add(at(2), 4), "too small for a block");
            assert!(h.add(at(2), span));
            assert!(h.add(at(3), span));
            assert!(
                !h.add(base.wrapping_add(4 * (16 << 10) + 1024), 4096),
                "more than MAX_SPANS"
            );
        }
        assert_eq!(h.size(), 4 * span);
        let l = Layout::from_size_align(4000, 8).unwrap();
        let mut got = Vec::new();
        loop {
            // SAFETY: heap set up above.
            let p = unsafe { h.alloc(l) };
            if p.is_null() {
                break;
            }
            got.push(p as usize);
        }
        let in_span = |p: usize, i: usize| p >= at(i) as usize && p + 4000 <= at(i) as usize + span;
        for i in 0..4 {
            assert!(got.iter().any(|&p| in_span(p, i)), "span {i} was used");
        }
        assert!(
            got.iter().all(|&p| (0..4).any(|i| in_span(p, i))),
            "every block inside a span lent"
        );
        for p in got {
            // SAFETY: came from alloc.
            unsafe { h.dealloc(p as *mut u8) };
        }
        assert_eq!(h.used(), 0);
        for a in h.all() {
            assert_eq!(
                a.free_bytes(),
                (a.size(), 1),
                "each span merges back into one block"
            );
        }
        // init again forgets the added spans.
        // SAFETY: as above.
        assert!(unsafe { h.init(&[(at(0), span)]) });
        assert_eq!(h.size(), span);
    }

    #[test]
    fn an_empty_arena_gives_nothing() {
        let mut a = Arena::empty();
        // SAFETY: empty arena.
        assert!(unsafe { a.alloc(Layout::from_size_align(1, 1).unwrap()) }.is_null());
        let mut tiny = [0u64; 1];
        let a = arena(&mut tiny);
        assert_eq!(a.size(), 0);
    }
}
