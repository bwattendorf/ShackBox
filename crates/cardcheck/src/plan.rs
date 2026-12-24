//! The probe plan: a small, bounded set of block offsets to write and read
//! back, chosen so the self-test is quick and paced for a slow start-up yet
//! still catches a wrapping fake-capacity card.
//!
//! Why not an even linear spread: a few evenly spread probes need not land
//! on the same physical block as each other, so on a wrap-fake each could
//! read back its own pattern and the card would look healthy. Counterfeit
//! flash almost always has a real size that is a power of two (an 8, 16 or
//! 32 GB chip behind a 128 GB label). So the plan probes a **power-of-two
//! ladder** of offsets — 0, 1, 2, 4, 8, ... blocks — plus the last block.
//! If the real size is `R = block * 2^m` and the claimed size is larger, the
//! probe at offset `R` wraps onto physical block 0, which probe 0 wrote
//! first; reading probe 0 back then returns probe `R`'s pattern, and the
//! wrap is caught. The ladder is `~log2(size)` probes, so the whole test
//! writes only tens of kilobytes however large the card claims to be.
//!
//! The firmware calls [`Plan::new`] with the size of the scratch file it can
//! make in free space, the block size it writes in, and a cap on the number
//! of probes. It writes the pattern for each [`Plan::offset`] **in index
//! order** (which is increasing offset), reads them all back, and feeds the
//! results to a [`crate::Checker`].

/// Smallest block that can still carry the pattern header (see
/// [`crate::pattern::HEADER_LEN`]). A smaller block is bumped up to this.
pub const MIN_BLOCK: u32 = 32;

/// Largest number of probes a plan holds. The ladder for the biggest card
/// anyone could claim fits well within this, so the cap mostly just bounds
/// work when the firmware asks for fewer.
pub const MAX_PROBES: usize = 64;

/// A bounded spread of block offsets to probe within the scratch file.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Plan {
    block: u64,
    count: u32,
    /// Block offsets (bytes), sorted and unique, `count` of them used.
    offsets: [u64; MAX_PROBES],
}

impl Plan {
    /// Plan up to `max_blocks` probes in a scratch file of `scratch_bytes`,
    /// each `block` bytes (bumped up to [`MIN_BLOCK`] if smaller). The
    /// offsets are a power-of-two ladder plus the file's first and last
    /// block; if the ladder has more entries than `max_blocks` allows, an
    /// evenly spaced subset is kept, always including the first and last. A
    /// span that cannot hold one block, or `max_blocks == 0`, gives an empty
    /// plan ([`Plan::count`] `== 0`).
    pub fn new(scratch_bytes: u64, block: u32, max_blocks: u32) -> Plan {
        let block = u64::from(block.max(MIN_BLOCK));
        let slots = scratch_bytes / block;
        let mut plan = Plan {
            block,
            count: 0,
            offsets: [0; MAX_PROBES],
        };
        if slots == 0 || max_blocks == 0 {
            return plan;
        }
        let cap = (max_blocks as usize).min(MAX_PROBES);
        let last = slots - 1;

        // Candidate block indices: 0, the power-of-two ladder below `last`,
        // and `last` itself.
        let mut cand = [0u64; MAX_PROBES];
        let mut n = 0usize;
        push(&mut cand, &mut n, 0);
        let mut p = 1u64;
        while p < last && n < MAX_PROBES {
            push(&mut cand, &mut n, p);
            p <<= 1;
        }
        push(&mut cand, &mut n, last);
        sort_unique(&mut cand, &mut n);

        // Fit into the budget.
        if n <= cap {
            for (dst, &idx) in plan.offsets.iter_mut().zip(cand.iter()).take(n) {
                *dst = idx * block;
            }
            plan.count = n as u32;
        } else {
            // Keep `cap` entries evenly, always the first and last.
            select_evenly(&cand, n, cap, &mut plan.offsets);
            for o in plan.offsets.iter_mut().take(cap) {
                *o *= block;
            }
            plan.count = cap as u32;
        }
        plan
    }

    /// Block size in bytes.
    pub fn block(&self) -> u64 {
        self.block
    }

    /// Number of probe blocks.
    pub fn count(&self) -> u32 {
        self.count
    }

    /// Total bytes the firmware will write (for pacing: `count * block`).
    pub fn write_bytes(&self) -> u64 {
        u64::from(self.count) * self.block
    }

    /// The byte offset of probe `i` (`0 <= i < count`), block-aligned and
    /// strictly increasing in `i`. `None` if `i` is out of range.
    pub fn offset(&self, i: u32) -> Option<u64> {
        if i >= self.count {
            return None;
        }
        self.offsets.get(i as usize).copied()
    }
}

/// Append `v` to `cand[0..*n]` if there is room.
fn push(cand: &mut [u64; MAX_PROBES], n: &mut usize, v: u64) {
    if let Some(slot) = cand.get_mut(*n) {
        *slot = v;
        *n += 1;
    }
}

/// Insertion-sort `cand[0..*n]` and drop duplicates in place.
fn sort_unique(cand: &mut [u64; MAX_PROBES], n: &mut usize) {
    let len = *n;
    // Insertion sort (len is tiny).
    for i in 1..len {
        let mut j = i;
        while j > 0 {
            let (a, b) = (cand.get(j - 1).copied(), cand.get(j).copied());
            match (a, b) {
                (Some(a), Some(b)) if a > b => {
                    cand.swap(j - 1, j);
                    j -= 1;
                }
                _ => break,
            }
        }
    }
    // Compact out equal neighbours.
    let mut w = 0usize;
    let mut last: Option<u64> = None;
    for i in 0..len {
        if let Some(&v) = cand.get(i) {
            if last != Some(v) {
                if let Some(slot) = cand.get_mut(w) {
                    *slot = v;
                    w += 1;
                }
                last = Some(v);
            }
        }
    }
    *n = w;
}

/// Pick `cap` entries from the sorted `src[0..n]` evenly, keeping the first
/// and last, into `dst`. Requires `2 <= cap <= n`.
fn select_evenly(src: &[u64; MAX_PROBES], n: usize, cap: usize, dst: &mut [u64; MAX_PROBES]) {
    if cap == 1 {
        if let (Some(d), Some(&s)) = (dst.get_mut(0), src.first()) {
            *d = s;
        }
        return;
    }
    for i in 0..cap {
        // floor(i * (n - 1) / (cap - 1)); strictly increasing for n >= cap.
        let j = (i * (n - 1)) / (cap - 1);
        if let (Some(d), Some(&s)) = (dst.get_mut(i), src.get(j)) {
            *d = s;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn offsets(p: &Plan) -> impl Iterator<Item = u64> + '_ {
        (0..p.count()).map(move |i| p.offset(i).expect("in range"))
    }

    #[test]
    fn empty_when_too_small_or_zero_cap() {
        assert_eq!(Plan::new(0, 512, 8).count(), 0);
        assert_eq!(Plan::new(100, 512, 8).count(), 0); // less than one block
        assert_eq!(Plan::new(1 << 30, 512, 0).count(), 0);
        assert!(Plan::new(0, 512, 8).offset(0).is_none());
    }

    #[test]
    fn probes_are_aligned_increasing_and_in_range() {
        for &span in &[4096u64, 1 << 20, 1 << 30, 100u64 << 30, 123_456_789] {
            for &block in &[32u32, 512, 4096] {
                for &cap in &[1u32, 2, 7, 40, 64, 1000] {
                    let p = Plan::new(span, block, cap);
                    let b = p.block();
                    let mut prev: Option<u64> = None;
                    let mut seen = 0u32;
                    for off in offsets(&p) {
                        assert_eq!(off % b, 0, "aligned");
                        assert!(off + b <= span, "within span");
                        if let Some(pv) = prev {
                            assert!(off > pv, "strictly increasing");
                        }
                        prev = Some(off);
                        seen += 1;
                    }
                    assert_eq!(seen, p.count());
                    assert!(p.count() as usize <= MAX_PROBES);
                    assert!(p.count() <= cap);
                    if p.count() >= 2 {
                        assert_eq!(p.offset(0), Some(0), "first is the start");
                        let last = p.offset(p.count() - 1).expect("last");
                        assert_eq!(last, (span / b - 1) * b, "last is the final block");
                    }
                }
            }
        }
    }

    #[test]
    fn ladder_contains_powers_of_two_when_budget_allows() {
        // span = 1024 blocks: ladder block-indices 0,1,2,4,...,512, and 1023.
        let p = Plan::new(1024 * 512, 512, 64);
        let got: heapless_set::Set = offsets(&p).map(|o| o / 512).collect();
        for k in [0u64, 1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1023] {
            assert!(got.contains(k), "missing block index {k}");
        }
    }

    #[test]
    fn single_probe_sits_at_the_start() {
        let p = Plan::new(4096, 512, 1);
        assert_eq!(p.count(), 1);
        assert_eq!(p.offset(0), Some(0));
        assert_eq!(p.offset(1), None);
    }

    #[test]
    fn small_block_is_bumped_to_min() {
        let p = Plan::new(1024, 8, 4);
        assert_eq!(p.block(), u64::from(MIN_BLOCK));
    }

    #[test]
    fn write_bytes_is_count_times_block() {
        let p = Plan::new(1 << 20, 512, 16);
        assert_eq!(p.write_bytes(), u64::from(p.count()) * 512);
    }

    // A tiny set type for the ladder test, so the test needs no std set.
    mod heapless_set {
        pub struct Set {
            v: [u64; 128],
            n: usize,
        }
        impl FromIterator<u64> for Set {
            fn from_iter<I: IntoIterator<Item = u64>>(it: I) -> Self {
                let mut s = Set { v: [0; 128], n: 0 };
                for x in it {
                    if s.n < s.v.len() {
                        s.v[s.n] = x;
                        s.n += 1;
                    }
                }
                s
            }
        }
        impl Set {
            pub fn contains(&self, x: u64) -> bool {
                self.v[..self.n].contains(&x)
            }
        }
    }
}
