//! What the XARA modem costs: heap high-water mark and processing time,
//! measured on the PC through the C interface's `Link` (two modems joined
//! by their audio, each mode carrying data both ways).
//!
//! The heap is counted by a wrapper round the system allocator that also
//! charges what the radio's arena (`xara_heap`) would add per block: a
//! two-word header and rounding to two words. Each block is charged to
//! the station whose call made it, so each station's own high-water mark
//! is known (the radio runs one); tables built once and shared are
//! charged to the station that made them first, the caller. Sizes here
//! are 64-bit, so for the 32-bit radio the figures are on the high side
//! (pointers and `usize` are half the size there). The test fails if a
//! station's high-water mark reaches its mode's ceiling below, or
//! `HEAP_MIN`, the size the firmware is told to lend.
//!
//! The time is wall time on this PC for the receiving and transmitting
//! station work per second of audio; docs/XARA_PORT.md scales it to the
//! radio.
use shackbox_modes::xara_if::{HEAP_MIN, Link, MODE_FM_NARROW, MODE_FM_WIDE, ST_CONNECTED};
use std::alloc::{GlobalAlloc, Layout, System};
use std::cell::Cell;
use std::sync::atomic::{AtomicUsize, Ordering};
use std::time::Instant;

struct Counting;

/// Charged to: 0 neither station, 1 the caller (A), 2 the answerer (B).
static LIVE: [AtomicUsize; 3] = [AtomicUsize::new(0), AtomicUsize::new(0), AtomicUsize::new(0)];
static PEAK: [AtomicUsize; 3] = [AtomicUsize::new(0), AtomicUsize::new(0), AtomicUsize::new(0)];

thread_local! {
    static OWNER: Cell<usize> = const { Cell::new(0) };
}

/// Bytes in front of each block, holding its owner.
const TAG: usize = 16;

/// What the arena would take for this block (two-word header, two-word
/// grain), on this machine's word size.
fn charge(l: Layout) -> usize {
    let w = 2 * core::mem::size_of::<usize>();
    let pad = l.align().saturating_sub(w);
    w + (l.size().max(1) + pad).div_ceil(w) * w
}

fn tagged(l: Layout) -> Option<Layout> {
    if l.align() > TAG {
        return None;
    }
    Layout::from_size_align(l.size() + TAG, TAG).ok()
}

fn add(owner: usize, n: usize) {
    let now = LIVE[owner].fetch_add(n, Ordering::Relaxed) + n;
    PEAK[owner].fetch_max(now, Ordering::Relaxed);
}

// SAFETY: passes every call to the system allocator, with TAG bytes in
// front of blocks aligned to TAG or less; only counts.
unsafe impl GlobalAlloc for Counting {
    unsafe fn alloc(&self, l: Layout) -> *mut u8 {
        let owner = OWNER.try_with(Cell::get).unwrap_or(0);
        let Some(t) = tagged(l) else {
            // SAFETY: as System.
            let p = unsafe { System.alloc(l) };
            if !p.is_null() {
                add(0, charge(l));
            }
            return p;
        };
        // SAFETY: as System, with the larger layout.
        let p = unsafe { System.alloc(t) };
        if p.is_null() {
            return p;
        }
        // SAFETY: p has TAG bytes before the block we hand out.
        unsafe { p.cast::<usize>().write(owner) };
        add(owner, charge(l));
        // SAFETY: within the block.
        unsafe { p.add(TAG) }
    }

    unsafe fn dealloc(&self, p: *mut u8, l: Layout) {
        let Some(t) = tagged(l) else {
            LIVE[0].fetch_sub(charge(l), Ordering::Relaxed);
            // SAFETY: as System.
            unsafe { System.dealloc(p, l) };
            return;
        };
        // SAFETY: alloc put the tag TAG bytes before p.
        let q = unsafe { p.sub(TAG) };
        // SAFETY: written by alloc.
        let owner = unsafe { q.cast::<usize>().read() };
        LIVE[owner].fetch_sub(charge(l), Ordering::Relaxed);
        // SAFETY: the block alloc got from System.
        unsafe { System.dealloc(q, t) }
    }
}

#[global_allocator]
static A: Counting = Counting;

/// Runs `f` with its allocations charged to `owner`.
fn as_station<R>(owner: usize, f: impl FnOnce() -> R) -> R {
    OWNER.with(|o| o.set(owner));
    let r = f();
    OWNER.with(|o| o.set(0));
    r
}

struct Cost {
    /// Each station's own high-water mark (A, B).
    peak: [usize; 2],
    secs_audio: f64,
    secs_cpu: f64,
    delivered: bool,
}

/// A calls B, sends `n` bytes, B replies; both run on a shared clock in
/// 10 ms blocks with a little noise.
fn run(mode: i32, n: usize, ms: usize) -> Cost {
    for i in 1..3 {
        PEAK[i].store(LIVE[i].load(Ordering::Relaxed), Ordering::Relaxed);
    }
    let base = [LIVE[1].load(Ordering::Relaxed), LIVE[2].load(Ordering::Relaxed)];
    let mut a = as_station(1, || Link::new("N0CALL", mode).expect("mode"));
    let mut b = as_station(2, || Link::new("K1ABC", mode).expect("mode"));
    let fm = mode == MODE_FM_NARROW || mode == MODE_FM_WIDE;
    let blk = if fm { 240 } else { 120 };
    let rate = if fm { 24_000.0 } else { 12_000.0 };
    let (mut ab, mut ba) = (vec![0i16; blk], vec![0i16; blk]);
    let mut seed = 5u32;
    let mut noise = move || {
        seed = seed.wrapping_mul(1_103_515_245).wrapping_add(12_345);
        ((seed >> 16) as i32 % 64 - 32) as i16
    };
    // FM: frequency out (Q15 of 4000 Hz) becomes the discriminator in (5 a Hz).
    let carry = |v: i16| if fm { (i32::from(v) * 4000 * 5 / 32768) as i16 } else { v };
    let msg: Vec<u8> = (0..n as u32).map(|i| (i * 13 + 1) as u8).collect();
    assert!(as_station(1, || a.connect("K1ABC")));
    let (mut got, mut sent) = (Vec::new(), false);
    let mut cpu = 0.0;
    let mut blocks = 0;
    for _ in 0..ms / 10 {
        let ra: Vec<i16> = ba.iter().map(|&v| carry(v).saturating_add(noise())).collect();
        let rb: Vec<i16> = ab.iter().map(|&v| carry(v).saturating_add(noise())).collect();
        let t = Instant::now();
        if fm {
            as_station(1, || a.fm_process(&ra, &mut ab));
            as_station(2, || b.fm_process(&rb, &mut ba));
        } else {
            as_station(1, || a.hf_process(&ra, &mut ab));
            as_station(2, || b.hf_process(&rb, &mut ba));
        }
        cpu += t.elapsed().as_secs_f64();
        blocks += 1;
        if as_station(1, || a.state()) == ST_CONNECTED && !sent {
            sent = true;
            as_station(1, || a.send(&msg));
        }
        let mut buf = [0u8; 512];
        let k = as_station(2, || b.read(&mut buf));
        got.extend_from_slice(&buf[..k]);
        if got.len() >= n {
            break;
        }
    }
    let peak = [PEAK[1].load(Ordering::Relaxed) - base[0], PEAK[2].load(Ordering::Relaxed) - base[1]];
    as_station(1, || drop(a));
    as_station(2, || drop(b));
    Cost { peak, secs_audio: blocks as f64 * blk as f64 / rate, secs_cpu: cpu / 2.0, delivered: got == msg }
}

// Ceilings for one station (64-bit sizes), from the high-water marks
// measured on 2026-12-18 (docs/XARA_PORT.md) with about 1 MB to spare.
const CEIL_HF500: usize = 9 << 20;
const CEIL_HF2300: usize = 7 << 20;
const CEIL_HF2750: usize = 7 << 20;
const CEIL_FMN: usize = 9 << 20;
const CEIL_FMW: usize = 9 << 20;

#[test]
fn heap_high_water_and_time_per_mode() {
    const KB: usize = 1024;
    let modes = [
        ("HF 500", 500, CEIL_HF500),
        ("HF 2300", 2300, CEIL_HF2300),
        ("HF 2750", 2750, CEIL_HF2750),
        ("FM narrow", MODE_FM_NARROW, CEIL_FMN),
        ("FM wide", MODE_FM_WIDE, CEIL_FMW),
    ];
    let mut worst = 0;
    for (name, mode, ceiling) in modes {
        let c = run(mode, 4000, 600_000);
        let station = c.peak[0].max(c.peak[1]);
        eprintln!(
            "xara cost {name}: heap peak per station A {} kB, B {} kB (ceiling {} kB), {:.1} s audio, {:.3} s PC time per station ({:.1} ms per second of audio), delivered {}",
            c.peak[0] / KB,
            c.peak[1] / KB,
            ceiling / KB,
            c.secs_audio,
            c.secs_cpu,
            1000.0 * c.secs_cpu / c.secs_audio.max(1e-9),
            c.delivered
        );
        assert!(c.delivered, "{name}: 4000 bytes not delivered");
        assert!(station < ceiling, "{name}: a station's heap peak {station} reaches its ceiling {ceiling}");
        assert!(ceiling <= HEAP_MIN, "{name}: ceiling {ceiling} above HEAP_MIN {HEAP_MIN}");
        worst = worst.max(station);
    }
    eprintln!("xara cost: worst station heap peak {} kB of {} kB lent", worst / KB, HEAP_MIN / KB);
    assert!(worst < HEAP_MIN, "heap peak {worst} reaches HEAP_MIN {HEAP_MIN}");
}
