//! Where XARA's heap goes: a profiling run, not a check (ignored by
//! default; it prints, it asserts nothing). Run one mode with
//!
//! ```text
//! XARA_PROFILE_MODE=2300 cargo test --release -p shackbox-ffi \
//!     --test xara_heap_profile -- --ignored --nocapture
//! ```
//!
//! (`XARA_PROFILE_MODE` = 500, 2300, 2750, `fmn` or `fmw`; default 2300.)
//!
//! The same two-modem link as `xara_cost.rs`. Every block carries a small
//! hidden prefix naming the station that was running when it was made
//! (A, B, or neither), so each station's own high-water mark is known.
//! Blocks of 16 kB and up all have their call stack taken; one in
//! `SAMPLE` smaller blocks does too and stands for `SAMPLE` blocks. At
//! each station's high-water mark the live blocks with a stack are summed
//! by call site, and the report lists the sites, biggest first (the XARA
//! and ShackBox frames of the stack only). Sizes are charged as the
//! radio's arena would on a 32-bit target (8-byte header, 8-byte grain),
//! but the blocks themselves have the PC's sizes (pointers and `usize`
//! are 8 bytes here, 4 on the radio).
use shackbox_modes::xara_if::{Link, MODE_FM_NARROW, MODE_FM_WIDE, ST_CONNECTED};
use std::alloc::{GlobalAlloc, Layout, System};
use std::backtrace::Backtrace;
use std::cell::Cell;
use std::collections::HashMap;
use std::sync::atomic::{AtomicUsize, Ordering};
use std::sync::Mutex;

const PREFIX: usize = 16;
const BIG: usize = 16 * 1024;
const SAMPLE: usize = 61;

/// Who is allocating: 0 neither, 1 station A, 2 station B.
static OWNER: AtomicUsize = AtomicUsize::new(0);
static LIVE: [AtomicUsize; 3] = [
    AtomicUsize::new(0),
    AtomicUsize::new(0),
    AtomicUsize::new(0),
];
static PEAK: [AtomicUsize; 3] = [
    AtomicUsize::new(0),
    AtomicUsize::new(0),
    AtomicUsize::new(0),
];
static COUNT: AtomicUsize = AtomicUsize::new(0);

thread_local! {
    static INSIDE: Cell<bool> = const { Cell::new(false) };
}

struct Block {
    owner: usize,
    bytes: usize,
    site: usize,
}

#[derive(Default)]
struct Book {
    live: HashMap<usize, Block>,
    sites: HashMap<String, usize>,
    names: Vec<String>,
    /// At each owner's peak: live bytes, and bytes by site.
    at_peak: [(usize, Vec<(usize, usize)>); 3],
}

static BOOK: Mutex<Option<Book>> = Mutex::new(None);

fn charge(size: usize) -> usize {
    8 + size.max(1).div_ceil(8) * 8
}

/// The XARA and ShackBox frames of a stack, innermost first.
fn site(s: &str) -> String {
    let mut out = Vec::new();
    let mut lines = s.lines().peekable();
    while let Some(l) = lines.next() {
        let l = l.trim();
        let name = l.split_once(": ").map_or(l, |(_, n)| n);
        let ours = (name.contains("xara_") || name.contains("shackbox_modes"))
            && !name.contains("xara_heap_profile")
            && !name.starts_with("<alloc::")
            && !name.starts_with("alloc::");
        if ours {
            let at = lines
                .peek()
                .map(|n| n.trim())
                .filter(|n| n.starts_with("at "))
                .unwrap_or("");
            let at = at.rsplit(['\\', '/']).next().unwrap_or(at);
            let name: String = name.chars().take(110).collect();
            out.push(format!("    {name} ({at})"));
        }
        if out.len() >= 4 {
            break;
        }
    }
    out.join("\n")
}

fn snapshot(book: &mut Book, owner: usize, live_bytes: usize) {
    let mut by: HashMap<usize, usize> = HashMap::new();
    for b in book.live.values().filter(|b| b.owner == owner) {
        *by.entry(b.site).or_default() += b.bytes;
    }
    let mut v: Vec<(usize, usize)> = by.into_iter().collect();
    v.sort_by_key(|b| std::cmp::Reverse(b.1));
    book.at_peak[owner] = (live_bytes, v);
}

struct Profiler;

// SAFETY: every block is the system allocator's, with PREFIX bytes in
// front recording the owner; dealloc undoes exactly that.
unsafe impl GlobalAlloc for Profiler {
    unsafe fn alloc(&self, l: Layout) -> *mut u8 {
        let align = l.align().max(PREFIX);
        let Ok(inner) = Layout::from_size_align(l.size() + align, align) else {
            return std::ptr::null_mut();
        };
        // SAFETY: as System.
        let base = unsafe { System.alloc(inner) };
        if base.is_null() {
            return base;
        }
        // SAFETY: the block is `align` bytes longer than asked.
        let p = unsafe { base.add(align) };
        let busy = INSIDE.with(Cell::get);
        let owner = if busy {
            0
        } else {
            OWNER.load(Ordering::Relaxed)
        };
        // SAFETY: the prefix lies inside the block.
        unsafe { (p as *mut usize).sub(1).write(owner) };
        let c = charge(l.size());
        let now = LIVE[owner].fetch_add(c, Ordering::Relaxed) + c;
        let new_peak = now > PEAK[owner].fetch_max(now, Ordering::Relaxed);
        let weight = if l.size() >= BIG {
            1
        } else if COUNT.fetch_add(1, Ordering::Relaxed).is_multiple_of(SAMPLE) {
            SAMPLE
        } else {
            0
        };
        if !busy && owner != 0 && (weight > 0 || new_peak) {
            INSIDE.with(|i| i.set(true));
            if let Ok(mut g) = BOOK.lock() {
                let book = g.get_or_insert_with(Book::default);
                if weight > 0 {
                    let s = site(&Backtrace::force_capture().to_string());
                    let n = book.names.len();
                    let id = *book.sites.entry(s.clone()).or_insert(n);
                    if id == n {
                        book.names.push(s);
                    }
                    book.live.insert(
                        p as usize,
                        Block {
                            owner,
                            bytes: c * weight,
                            site: id,
                        },
                    );
                }
                if new_peak && now > book.at_peak[owner].0 + book.at_peak[owner].0 / 200 {
                    snapshot(book, owner, now);
                }
            }
            INSIDE.with(|i| i.set(false));
        }
        p
    }

    unsafe fn dealloc(&self, p: *mut u8, l: Layout) {
        let align = l.align().max(PREFIX);
        // SAFETY: alloc wrote the owner just before p.
        let owner = unsafe { (p as *const usize).sub(1).read() };
        LIVE[owner].fetch_sub(charge(l.size()), Ordering::Relaxed);
        if !INSIDE.with(Cell::get) {
            INSIDE.with(|i| i.set(true));
            if let Some(b) = BOOK.lock().ok().as_mut().and_then(|g| g.as_mut()) {
                b.live.remove(&(p as usize));
            }
            INSIDE.with(|i| i.set(false));
        }
        // SAFETY: the same block and layout alloc made.
        unsafe {
            System.dealloc(
                p.sub(align),
                Layout::from_size_align_unchecked(l.size() + align, align),
            )
        }
    }
}

#[global_allocator]
static A: Profiler = Profiler;

#[test]
#[ignore = "profiling run: prints where the heap goes, asserts nothing"]
fn where_the_heap_goes() {
    let which = std::env::var("XARA_PROFILE_MODE").unwrap_or_else(|_| "2300".into());
    let mode = match which.as_str() {
        "fmn" => MODE_FM_NARROW,
        "fmw" => MODE_FM_WIDE,
        s => s.parse().expect("mode"),
    };
    let fm = mode == MODE_FM_NARROW || mode == MODE_FM_WIDE;
    let n = 4000;
    OWNER.store(1, Ordering::Relaxed);
    let mut a = Link::new("N0CALL", mode).expect("mode");
    OWNER.store(2, Ordering::Relaxed);
    let mut b = Link::new("K1ABC", mode).expect("mode");
    OWNER.store(0, Ordering::Relaxed);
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
    let msg: Vec<u8> = (0..n as u32).map(|i| (i * 13 + 1) as u8).collect();
    OWNER.store(1, Ordering::Relaxed);
    assert!(a.connect("K1ABC"));
    OWNER.store(0, Ordering::Relaxed);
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
        OWNER.store(1, Ordering::Relaxed);
        if fm {
            a.fm_process(&ra, &mut ab)
        } else {
            a.hf_process(&ra, &mut ab)
        };
        if a.state() == ST_CONNECTED && !sent {
            sent = true;
            a.send(&msg);
        }
        OWNER.store(2, Ordering::Relaxed);
        if fm {
            b.fm_process(&rb, &mut ba)
        } else {
            b.hf_process(&rb, &mut ba)
        };
        let mut buf = [0u8; 512];
        let k = b.read(&mut buf);
        OWNER.store(0, Ordering::Relaxed);
        got.extend_from_slice(&buf[..k]);
        if got.len() >= n {
            break;
        }
    }
    INSIDE.with(|i| i.set(true));
    let g = BOOK.lock().expect("book");
    let book = g.as_ref().expect("book");
    eprintln!("mode {which}: delivered {}", got == msg);
    for (owner, name) in [
        (1, "A (caller, sends 4000 B)"),
        (2, "B (answers, receives)"),
    ] {
        let (live, ref v) = book.at_peak[owner];
        let traced: usize = v.iter().map(|x| x.1).sum();
        eprintln!(
            "station {name}: peak {} kB, of which {} kB traced to a site",
            live / 1024,
            traced / 1024
        );
        for &(id, bytes) in v.iter().filter(|x| x.1 >= 8 * 1024).take(40) {
            eprintln!("  {:>7} kB\n{}", bytes / 1024, book.names[id]);
        }
    }
}
