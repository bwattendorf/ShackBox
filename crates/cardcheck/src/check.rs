//! The verdict: fold the read-back of every probe into a [`Checker`] and
//! ask it for a [`Verdict`].
//!
//! The firmware writes every probe (in increasing-offset order), reads each
//! back, classifies it with [`crate::read_block`], and calls
//! [`Checker::observe`] once per probe. [`Checker::verdict`] then says
//! whether the card is healthy, a fake, or has bad blocks.

use crate::pattern::Reading;

/// The outcome of a card self-test.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Verdict {
    /// Every probe was written and read back as its own pattern.
    Healthy {
        /// Distinct storage confirmed good (bytes).
        verified_bytes: u64,
    },
    /// At least one probe read back a *different* probe's pattern: the card
    /// wraps high addresses onto low ones, the mark of a fake-capacity card.
    FakeCapacity {
        /// The real capacity divides this value (the greatest common
        /// divisor of the observed aliasing distances), and is usually
        /// equal to it when the probes reach just past the real flash.
        /// Treat it as an estimate, not an exact size.
        estimated_real_bytes: u64,
        /// Distinct storage that still read back correctly (bytes).
        verified_bytes: u64,
    },
    /// No aliasing, but one or more probes did not read back (a dropped
    /// write or a worn/torn block).
    BadBlocks {
        /// How many probes were bad.
        count: u32,
        /// The offset of the first bad probe.
        first_offset: u64,
    },
    /// Not all probes were observed yet (or none were): no verdict.
    Incomplete,
}

/// Accumulates read-backs into a [`Verdict`]. Fixed size, no allocation.
#[derive(Clone, Copy, Debug)]
pub struct Checker {
    expected: u32,
    block: u64,
    seen: u32,
    matched: u32,
    aliased: u32,
    bad: u32,
    first_bad: u64,
    first_bad_set: bool,
    alias_gcd: u64,
}

impl Checker {
    /// Start a check that expects `expected` probes, each `block` bytes.
    /// `expected` and `block` come from the [`crate::Plan`].
    pub fn new(expected: u32, block: u64) -> Checker {
        Checker {
            expected,
            block,
            seen: 0,
            matched: 0,
            aliased: 0,
            bad: 0,
            first_bad: 0,
            first_bad_set: false,
            alias_gcd: 0,
        }
    }

    /// Record one probe's read-back. `offset` is the probe's file offset and
    /// `reading` is what [`crate::read_block`] returned for the bytes read
    /// there. A [`Reading::Foreign`] on a probe that was written means the
    /// write did not take, so it counts as a bad block.
    pub fn observe(&mut self, offset: u64, reading: Reading) {
        self.seen = self.seen.saturating_add(1);
        match reading {
            Reading::Match => self.matched = self.matched.saturating_add(1),
            Reading::Aliased { stored_offset } => {
                self.aliased = self.aliased.saturating_add(1);
                let dist = offset.abs_diff(stored_offset);
                if dist != 0 {
                    self.alias_gcd = gcd(self.alias_gcd, dist);
                }
            }
            Reading::Corrupt | Reading::Foreign => {
                self.bad = self.bad.saturating_add(1);
                if !self.first_bad_set {
                    self.first_bad = offset;
                    self.first_bad_set = true;
                }
            }
        }
    }

    /// How many probes have been observed.
    pub fn seen(&self) -> u32 {
        self.seen
    }

    /// The verdict so far.
    ///
    /// Aliasing wins: one aliased probe is conclusive proof of a fake, so it
    /// is reported even before every probe is seen. Otherwise a bad block is
    /// reported. A healthy verdict needs every expected probe to have read
    /// back as its own pattern.
    pub fn verdict(&self) -> Verdict {
        let verified_bytes = u64::from(self.matched) * self.block;
        if self.aliased > 0 {
            return Verdict::FakeCapacity {
                estimated_real_bytes: self.alias_gcd,
                verified_bytes,
            };
        }
        if self.bad > 0 {
            return Verdict::BadBlocks {
                count: self.bad,
                first_offset: self.first_bad,
            };
        }
        if self.seen > 0 && self.seen == self.expected && self.matched == self.seen {
            return Verdict::Healthy { verified_bytes };
        }
        Verdict::Incomplete
    }
}

/// Greatest common divisor (Euclid). `gcd(0, x) == x`.
fn gcd(mut a: u64, mut b: u64) -> u64 {
    while b != 0 {
        let t = a % b;
        a = b;
        b = t;
    }
    a
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn all_match_is_healthy() {
        let mut c = Checker::new(3, 512);
        c.observe(0, Reading::Match);
        c.observe(512, Reading::Match);
        c.observe(1024, Reading::Match);
        assert_eq!(
            c.verdict(),
            Verdict::Healthy {
                verified_bytes: 1536
            }
        );
    }

    #[test]
    fn missing_probes_stay_incomplete() {
        let mut c = Checker::new(3, 512);
        c.observe(0, Reading::Match);
        assert_eq!(c.verdict(), Verdict::Incomplete);
    }

    #[test]
    fn aliasing_is_a_fake_and_wins_over_bad() {
        let mut c = Checker::new(4, 512);
        c.observe(
            0,
            Reading::Aliased {
                stored_offset: 8192,
            },
        );
        c.observe(512, Reading::Corrupt);
        c.observe(1024, Reading::Match);
        c.observe(8192, Reading::Match);
        match c.verdict() {
            Verdict::FakeCapacity {
                estimated_real_bytes,
                verified_bytes,
            } => {
                assert_eq!(estimated_real_bytes, 8192);
                assert_eq!(verified_bytes, 1024);
            }
            other => panic!("expected fake, got {other:?}"),
        }
    }

    #[test]
    fn gcd_of_distances_estimates_real_size() {
        // Aliasing distances 8192 and 12288 -> gcd 4096.
        let mut c = Checker::new(2, 512);
        c.observe(
            0,
            Reading::Aliased {
                stored_offset: 8192,
            },
        );
        c.observe(
            512,
            Reading::Aliased {
                stored_offset: 12288 + 512,
            },
        );
        match c.verdict() {
            Verdict::FakeCapacity {
                estimated_real_bytes,
                ..
            } => assert_eq!(estimated_real_bytes, 4096),
            other => panic!("expected fake, got {other:?}"),
        }
    }

    #[test]
    fn bad_blocks_without_aliasing() {
        let mut c = Checker::new(3, 512);
        c.observe(0, Reading::Match);
        c.observe(512, Reading::Corrupt);
        c.observe(1024, Reading::Foreign); // dropped write = bad
        assert_eq!(
            c.verdict(),
            Verdict::BadBlocks {
                count: 2,
                first_offset: 512
            }
        );
    }

    #[test]
    fn gcd_basics() {
        assert_eq!(gcd(0, 7), 7);
        assert_eq!(gcd(12, 8), 4);
        assert_eq!(gcd(8192, 12288), 4096);
    }
}
