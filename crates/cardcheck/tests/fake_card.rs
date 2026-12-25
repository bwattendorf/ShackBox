//! End-to-end: run the probe plan, pattern and checker against simulated
//! cards — a genuine card, a wrapping fake, a card that drops high writes,
//! and a card with worn blocks — exactly as the firmware would.

use cardcheck::{fill_block, read_block, Checker, Plan, Verdict};

/// A simulated card the test can write to and read back from.
trait Card {
    fn write(&mut self, off: u64, buf: &[u8]);
    fn read(&self, off: u64, out: &mut [u8]);
}

/// A genuine card of `size` bytes (never wraps in the probed range),
/// optionally with a set of worn physical blocks that corrupt on read and a
/// set that silently drop writes.
struct Genuine {
    store: Vec<u8>,
    corrupt_on_read: Vec<u64>, // offsets whose read flips a byte
    drop_write: Vec<u64>,      // offsets whose write is ignored
}

impl Genuine {
    fn new(size: u64) -> Self {
        Genuine {
            store: vec![0u8; size as usize],
            corrupt_on_read: Vec::new(),
            drop_write: Vec::new(),
        }
    }
}

impl Card for Genuine {
    fn write(&mut self, off: u64, buf: &[u8]) {
        if self.drop_write.contains(&off) {
            return;
        }
        let p = off as usize;
        self.store[p..p + buf.len()].copy_from_slice(buf);
    }
    fn read(&self, off: u64, out: &mut [u8]) {
        let p = off as usize;
        out.copy_from_slice(&self.store[p..p + out.len()]);
        if self.corrupt_on_read.contains(&off) {
            out[out.len() / 2] ^= 0xFF;
        }
    }
}

/// A fake card: `real` bytes of flash behind a larger label. A write to
/// offset L lands physically at `L % real`, so high writes wrap onto low
/// blocks. `real` is a multiple of the block, so a block never straddles the
/// wrap.
struct WrapFake {
    store: Vec<u8>,
    real: u64,
}

impl WrapFake {
    fn new(real: u64) -> Self {
        WrapFake {
            store: vec![0u8; real as usize],
            real,
        }
    }
}

impl Card for WrapFake {
    fn write(&mut self, off: u64, buf: &[u8]) {
        let p = (off % self.real) as usize;
        self.store[p..p + buf.len()].copy_from_slice(buf);
    }
    fn read(&self, off: u64, out: &mut [u8]) {
        let p = (off % self.real) as usize;
        out.copy_from_slice(&self.store[p..p + out.len()]);
    }
}

/// A fake that silently discards writes past `real` and returns zeros there.
struct DropHighFake {
    store: Vec<u8>,
    real: u64,
}

impl DropHighFake {
    fn new(real: u64) -> Self {
        DropHighFake {
            store: vec![0u8; real as usize],
            real,
        }
    }
}

impl Card for DropHighFake {
    fn write(&mut self, off: u64, buf: &[u8]) {
        if off + buf.len() as u64 > self.real {
            return; // dropped
        }
        let p = off as usize;
        self.store[p..p + buf.len()].copy_from_slice(buf);
    }
    fn read(&self, off: u64, out: &mut [u8]) {
        if off + out.len() as u64 > self.real {
            out.iter_mut().for_each(|b| *b = 0);
            return;
        }
        let p = off as usize;
        out.copy_from_slice(&self.store[p..p + out.len()]);
    }
}

/// Run the whole self-test against a card: write every probe in index order
/// (increasing offset), read them all back, return the verdict.
fn run(card: &mut dyn Card, span: u64, block: u32, max_blocks: u32, seed: u32) -> (Verdict, Plan) {
    let plan = Plan::new(span, block, max_blocks);
    let mut buf = vec![0u8; plan.block() as usize];

    for i in 0..plan.count() {
        let off = plan.offset(i).expect("in range");
        fill_block(off, seed, &mut buf);
        card.write(off, &buf);
    }

    let mut ck = Checker::new(plan.count(), plan.block());
    for i in 0..plan.count() {
        let off = plan.offset(i).expect("in range");
        card.read(off, &mut buf);
        ck.observe(off, read_block(off, seed, &buf));
    }
    (ck.verdict(), plan)
}

#[test]
fn genuine_card_is_healthy() {
    let span = 64u64 << 20; // 64 MiB claimed
    let mut card = Genuine::new(span); // and really that big
    let (v, plan) = run(&mut card, span, 512, 64, 0xDEAD_BEEF);
    match v {
        Verdict::Healthy { verified_bytes } => {
            assert_eq!(verified_bytes, u64::from(plan.count()) * 512);
        }
        other => panic!("expected healthy, got {other:?}"),
    }
}

#[test]
fn larger_genuine_card_is_healthy() {
    // Card bigger than the scratch file: still healthy.
    let span = 16u64 << 20;
    let mut card = Genuine::new(span * 4);
    let (v, _) = run(&mut card, span, 512, 64, 1);
    assert!(matches!(v, Verdict::Healthy { .. }), "got {v:?}");
}

#[test]
fn wrapping_fake_is_caught_with_exact_estimate() {
    let block = 512u32;
    let b = u64::from(block);
    // Claimed 1 GiB; try several real power-of-two sizes below it.
    let span = 1u64 << 30;
    for m in 10..=28 {
        let real = b << m; // b * 2^m, a multiple of the block, < span
        if real >= span {
            break;
        }
        for &seed in &[1u32, 0x1234_5678, 0xFFFF_0000] {
            let mut card = WrapFake::new(real);
            let (v, _) = run(&mut card, span, block, 64, seed);
            match v {
                Verdict::FakeCapacity {
                    estimated_real_bytes,
                    ..
                } => assert_eq!(
                    estimated_real_bytes, real,
                    "real=2^{} blocks, seed={seed:#x}",
                    m
                ),
                other => panic!("real={real}: expected fake, got {other:?}"),
            }
        }
    }
}

#[test]
fn small_wrapping_fake_is_caught() {
    // 8 MiB claimed, really 1 MiB.
    let span = 8u64 << 20;
    let real = 1u64 << 20;
    let mut card = WrapFake::new(real);
    let (v, _) = run(&mut card, span, 512, 64, 42);
    match v {
        Verdict::FakeCapacity {
            estimated_real_bytes,
            ..
        } => assert_eq!(estimated_real_bytes, real),
        other => panic!("expected fake, got {other:?}"),
    }
}

#[test]
fn card_that_drops_high_writes_is_not_healthy() {
    // Claims 16 MiB, really 4 MiB, discards writes past that and returns
    // zeros there. No aliasing, but the high probes do not read back, so it
    // is reported as bad blocks (still: do not trust this card).
    let span = 16u64 << 20;
    let real = 4u64 << 20;
    let mut card = DropHighFake::new(real);
    let (v, _) = run(&mut card, span, 512, 64, 7);
    match v {
        Verdict::BadBlocks { count, .. } => assert!(count > 0),
        other => panic!("expected bad blocks, got {other:?}"),
    }
}

#[test]
fn worn_blocks_report_bad() {
    let span = 32u64 << 20;
    let plan = Plan::new(span, 512, 64);
    // Corrupt the read of the second and fourth probe.
    let bad: Vec<u64> = [1u32, 3].iter().filter_map(|&i| plan.offset(i)).collect();
    let first_bad = *bad.first().expect("have probes");
    let mut card = Genuine::new(span);
    card.corrupt_on_read = bad.clone();
    let (v, _) = run(&mut card, span, 512, 64, 9);
    match v {
        Verdict::BadBlocks {
            count,
            first_offset,
        } => {
            assert_eq!(count, bad.len() as u32);
            assert_eq!(first_offset, first_bad);
        }
        other => panic!("expected bad blocks, got {other:?}"),
    }
}

#[test]
fn dropped_write_reports_bad() {
    let span = 8u64 << 20;
    let plan = Plan::new(span, 512, 64);
    let dropped = plan.offset(2).expect("have probes");
    let mut card = Genuine::new(span);
    card.drop_write = vec![dropped];
    let (v, _) = run(&mut card, span, 512, 64, 11);
    match v {
        Verdict::BadBlocks {
            count,
            first_offset,
        } => {
            assert_eq!(count, 1);
            assert_eq!(first_offset, dropped);
        }
        other => panic!("expected bad blocks, got {other:?}"),
    }
}

#[test]
fn fake_wins_over_a_coincident_bad_block() {
    // A fake that also has a worn block still reports as a fake.
    let span = 64u64 << 20;
    let real = 8u64 << 20;
    let plan = Plan::new(span, 512, 64);
    struct Both {
        wrap: WrapFake,
        bad: u64,
    }
    impl Card for Both {
        fn write(&mut self, off: u64, buf: &[u8]) {
            self.wrap.write(off, buf);
        }
        fn read(&self, off: u64, out: &mut [u8]) {
            self.wrap.read(off, out);
            if off == self.bad {
                out[0] ^= 0xFF;
            }
        }
    }
    let bad = plan.offset(5).expect("probe");
    let mut card = Both {
        wrap: WrapFake::new(real),
        bad,
    };
    let (v, _) = run(&mut card, span, 512, 64, 3);
    assert!(matches!(v, Verdict::FakeCapacity { .. }), "got {v:?}");
}
