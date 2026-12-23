//! Each XARA station run inside the radio's own heap code (`xara_heap`),
//! lent the bytes its mode needs (`heap_need`) as two separate spans, the
//! way the firmware lends them (a large one and 512 KiB elsewhere, as the
//! upload staging area and the FPGA image buffer). Unlike
//! `tests/xara_cost.rs`, which counts bytes, this finds out whether the
//! arena's blocks fit with its own splitting and gaps: a link that cannot
//! get a block from its station's heap fails the test.
use shackbox_modes::xara_heap::Heap;
use shackbox_modes::xara_if::{
    heap_need, Link, HEAP_MIN, MODE_FM_NARROW, MODE_FM_WIDE, ST_CONNECTED,
};
use std::alloc::{GlobalAlloc, Layout, System};
use std::cell::{Cell, UnsafeCell};
use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};

thread_local! {
    static OWNER: Cell<usize> = const { Cell::new(0) };
}

/// The second span: what the FPGA image buffer would give.
const SECOND: usize = 512 << 10;

struct Stations {
    lock: AtomicBool,
    heaps: UnsafeCell<[Heap; 3]>,
    /// Blocks a station's heap could not give, and the largest of them.
    refused: [AtomicUsize; 3],
    largest: [AtomicUsize; 3],
}

// SAFETY: the heaps are only touched under `lock`.
unsafe impl Sync for Stations {}

impl Stations {
    fn with<R>(&self, f: impl FnOnce(&mut [Heap; 3]) -> R) -> R {
        while self
            .lock
            .compare_exchange(false, true, Ordering::Acquire, Ordering::Relaxed)
            .is_err()
        {
            core::hint::spin_loop();
        }
        // SAFETY: held under the lock.
        let r = f(unsafe { &mut *self.heaps.get() });
        self.lock.store(false, Ordering::Release);
        r
    }
}

static S: Stations = Stations {
    lock: AtomicBool::new(false),
    heaps: UnsafeCell::new([Heap::empty(), Heap::empty(), Heap::empty()]),
    refused: [
        AtomicUsize::new(0),
        AtomicUsize::new(0),
        AtomicUsize::new(0),
    ],
    largest: [
        AtomicUsize::new(0),
        AtomicUsize::new(0),
        AtomicUsize::new(0),
    ],
};

struct ByStation;

// SAFETY: a station's blocks come from its own heap (over spans this test
// got from System and keeps for good), everything else from System; a
// block goes back to whichever holds it.
unsafe impl GlobalAlloc for ByStation {
    unsafe fn alloc(&self, l: Layout) -> *mut u8 {
        let owner = OWNER.try_with(Cell::get).unwrap_or(0);
        if owner != 0 {
            // SAFETY: the heaps' spans are valid (see run).
            let p = S.with(|h| unsafe { h[owner].alloc(l) });
            if !p.is_null() {
                return p;
            }
            S.refused[owner].fetch_add(1, Ordering::Relaxed);
            S.largest[owner].fetch_max(l.size(), Ordering::Relaxed);
        }
        // SAFETY: as System.
        unsafe { System.alloc(l) }
    }

    unsafe fn dealloc(&self, p: *mut u8, l: Layout) {
        let mine = S.with(|h| {
            for heap in h.iter_mut().skip(1) {
                if heap.holds(p) {
                    // SAFETY: this heap handed p out.
                    unsafe { heap.dealloc(p) };
                    return true;
                }
            }
            false
        });
        if !mine {
            // SAFETY: as System.
            unsafe { System.dealloc(p, l) }
        }
    }
}

#[global_allocator]
static A: ByStation = ByStation;

fn as_station<R>(owner: usize, f: impl FnOnce() -> R) -> R {
    OWNER.with(|o| o.set(owner));
    let r = f();
    OWNER.with(|o| o.set(0));
    r
}

/// Two spans from System, kept for good: `need - SECOND` and `SECOND`.
fn lend(owner: usize, need: usize) {
    let span = |n: usize| {
        let l = Layout::from_size_align(n, 4096).expect("layout");
        // SAFETY: a fresh block, never freed.
        let p = unsafe { System.alloc(l) };
        assert!(!p.is_null());
        (p, n)
    };
    let spans = [span(need - SECOND), span(SECOND)];
    // SAFETY: the spans are fresh, separate and kept.
    assert!(S.with(|h| unsafe { h[owner].init(&spans) }));
    S.refused[owner].store(0, Ordering::Relaxed);
    S.largest[owner].store(0, Ordering::Relaxed);
}

/// A calls B, sends 4000 bytes, B replies; true if they arrive.
fn link(mode: i32) -> bool {
    let mut a = as_station(1, || Link::new("N0CALL", mode).expect("mode"));
    let mut b = as_station(2, || Link::new("K1ABC", mode).expect("mode"));
    let fm = mode == MODE_FM_NARROW || mode == MODE_FM_WIDE;
    let blk = if fm { 240 } else { 120 };
    let (mut ab, mut ba) = (vec![0i16; blk], vec![0i16; blk]);
    let mut seed = 5u32;
    let mut noise = move || {
        seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12_345);
        ((seed >> 16) as i32 % 64 - 32) as i16
    };
    let carry = |v: i16| {
        if fm {
            (i32::from(v) * 4000 * 5 / 32768) as i16
        } else {
            v
        }
    };
    let msg: Vec<u8> = (0..4000u32).map(|i| (i * 13 + 1) as u8).collect();
    assert!(as_station(1, || a.connect("K1ABC")));
    let (mut got, mut sent) = (Vec::new(), false);
    for _ in 0..60_000 {
        let ra: Vec<i16> = ba
            .iter()
            .map(|&v| carry(v).saturating_add(noise()))
            .collect();
        let rb: Vec<i16> = ab
            .iter()
            .map(|&v| carry(v).saturating_add(noise()))
            .collect();
        if fm {
            as_station(1, || a.fm_process(&ra, &mut ab));
            as_station(2, || b.fm_process(&rb, &mut ba));
        } else {
            as_station(1, || a.hf_process(&ra, &mut ab));
            as_station(2, || b.hf_process(&rb, &mut ba));
        }
        if as_station(1, || a.state()) == ST_CONNECTED && !sent {
            sent = true;
            as_station(1, || a.send(&msg));
        }
        let mut buf = [0u8; 512];
        let k = as_station(2, || b.read(&mut buf));
        got.extend_from_slice(&buf[..k]);
        if got.len() >= msg.len() {
            break;
        }
    }
    as_station(1, || drop(a));
    as_station(2, || drop(b));
    got == msg
}

#[test]
fn each_mode_runs_in_two_lent_spans_of_what_it_needs() {
    for (name, mode) in [
        ("HF 2300", 2300),
        ("HF 2750", 2750),
        ("HF 500", 500),
        ("FM narrow", MODE_FM_NARROW),
        ("FM wide", MODE_FM_WIDE),
    ] {
        let need = heap_need(mode).expect("a mode");
        assert!(need >= HEAP_MIN, "{name}");
        lend(1, need);
        lend(2, need);
        let delivered = link(mode);
        let refused = [
            S.refused[1].load(Ordering::Relaxed),
            S.refused[2].load(Ordering::Relaxed),
        ];
        let peak = S.with(|h| [h[1].peak(), h[2].peak()]);
        let largest = [
            S.largest[1].load(Ordering::Relaxed),
            S.largest[2].load(Ordering::Relaxed),
        ];
        eprintln!(
            "xara arena {name}: lent {} kB as {} + {} kB; peak A {} kB, B {} kB; blocks refused A {}, B {} (largest {} / {} B); delivered {delivered}",
            need >> 10,
            (need - SECOND) >> 10,
            SECOND >> 10,
            peak[0] >> 10,
            peak[1] >> 10,
            refused[0],
            refused[1],
            largest[0],
            largest[1]
        );
        assert!(delivered, "{name}: 4000 bytes not delivered");
        assert_eq!(refused, [0, 0], "{name}: a station's heap ran out");
    }
}
