//! Progress kept on the card: how each character has gone, the Koch lesson
//! reached, practice time and the high scores. Also the adaptive choice of
//! characters (missed ones come up more often).

use crate::chars::{token_index, Token, N_CHARS, SPACE};
use crate::util::{crc32, Rng};

/// High score slots.
pub mod best {
    pub const FALLING: usize = 0;
    pub const CHAIN: usize = 1;
    pub const PILEUP: usize = 2;
    pub const QSO: usize = 3;
    /// Highest speed reached in the echo trainer, WPM.
    pub const ECHO_WPM: usize = 4;
    /// Best copy test, characters right in a row.
    pub const COPY_RUN: usize = 5;
}
pub const N_BEST: usize = 6;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Progress {
    /// Times each character was tried and missed (by `CHARS` index).
    tries: [u16; N_CHARS],
    misses: [u16; N_CHARS],
    /// Highest Koch lesson passed.
    pub koch_level: u8,
    /// Practice time, minutes.
    pub minutes: u32,
    best: [u32; N_BEST],
}

impl Default for Progress {
    fn default() -> Self {
        Self::new()
    }
}

impl Progress {
    pub const fn new() -> Self {
        Progress {
            tries: [0; N_CHARS],
            misses: [0; N_CHARS],
            koch_level: 0,
            minutes: 0,
            best: [0; N_BEST],
        }
    }

    /// Count one try of character `i`, right or wrong. When a count gets
    /// near full both counts of that character are halved, so recent
    /// practice weighs more and nothing overflows.
    pub fn record(&mut self, i: usize, right: bool) {
        let (Some(t), Some(m)) = (self.tries.get_mut(i), self.misses.get_mut(i)) else {
            return;
        };
        if *t >= 60_000 {
            *t /= 2;
            *m /= 2;
        }
        *t += 1;
        if !right {
            *m += 1;
        }
    }

    /// Count a token (by sound).
    pub fn record_token(&mut self, t: Token, right: bool) {
        if t != SPACE {
            if let Some(i) = token_index(t) {
                self.record(i, right);
            }
        }
    }

    /// (tries, misses) of character `i`.
    pub fn stats(&self, i: usize) -> (u16, u16) {
        (
            self.tries.get(i).copied().unwrap_or(0),
            self.misses.get(i).copied().unwrap_or(0),
        )
    }

    /// Error rate of character `i`, per mille (0 when never tried).
    pub fn error_permille(&self, i: usize) -> u32 {
        let (t, m) = self.stats(i);
        if t == 0 {
            0
        } else {
            m as u32 * 1000 / t as u32
        }
    }

    pub fn best(&self, slot: usize) -> u32 {
        self.best.get(slot).copied().unwrap_or(0)
    }

    /// Offer a score; true when it is a new best.
    pub fn offer(&mut self, slot: usize, score: u32) -> bool {
        match self.best.get_mut(slot) {
            Some(b) if score > *b => {
                *b = score;
                true
            }
            _ => false,
        }
    }

    /// Clear the high scores (the statistics stay).
    pub fn reset_scores(&mut self) {
        self.best = [0; N_BEST];
    }

    /// Clear the per-character statistics.
    pub fn reset_stats(&mut self) {
        self.tries = [0; N_CHARS];
        self.misses = [0; N_CHARS];
    }

    /// Weight for choosing character `i` adaptively: 4 for a character
    /// never tried (so new ones come up), otherwise 1 plus up to 16 by its
    /// error rate. Characters in `boost` (the practice set) are multiplied
    /// by `boost_level + 1`.
    pub fn weight(&self, i: usize, boost: u64, boost_level: u8) -> u32 {
        let (t, _) = self.stats(i);
        let base = if t == 0 {
            4
        } else {
            1 + self.error_permille(i) * 16 / 1000
        };
        if boost >> i & 1 == 1 {
            base * (boost_level as u32 + 1)
        } else {
            base
        }
    }

    /// Pick a character from `mask` by weight.
    pub fn pick(&self, rng: &mut Rng, mask: u64, boost: u64, boost_level: u8) -> Option<usize> {
        let total: u32 = (0..N_CHARS)
            .filter(|&i| mask >> i & 1 == 1)
            .map(|i| self.weight(i, boost, boost_level))
            .sum();
        let mut r = rng.below(total);
        for i in (0..N_CHARS).filter(|&i| mask >> i & 1 == 1) {
            let w = self.weight(i, boost, boost_level);
            if r < w {
                return Some(i);
            }
            r -= w;
        }
        None
    }

    /// Bytes on the card: "MP", version 1, tries and misses (16-bit LE
    /// each), Koch level, minutes (32-bit LE), the bests (32-bit LE), CRC-32.
    pub const BYTES: usize = 3 + N_CHARS * 4 + 1 + 4 + N_BEST * 4 + 4;

    pub fn to_bytes(&self, out: &mut [u8; Self::BYTES]) {
        let mut at = 0usize;
        let mut put = |b: &[u8]| {
            if let Some(d) = out.get_mut(at..at + b.len()) {
                d.copy_from_slice(b);
            }
            at += b.len();
        };
        put(b"MP\x01");
        for (t, m) in self.tries.iter().zip(&self.misses) {
            put(&t.to_le_bytes());
            put(&m.to_le_bytes());
        }
        put(&[self.koch_level]);
        put(&self.minutes.to_le_bytes());
        for b in self.best {
            put(&b.to_le_bytes());
        }
        let crc = crc32(out.get(..Self::BYTES - 4).unwrap_or(&[]));
        if let Some(d) = out.get_mut(Self::BYTES - 4..) {
            d.copy_from_slice(&crc.to_le_bytes());
        }
    }

    /// Read progress; None when damaged or not this layout (start afresh).
    pub fn from_bytes(b: &[u8]) -> Option<Progress> {
        if b.len() != Self::BYTES || b.get(..3)? != b"MP\x01" {
            return None;
        }
        let crc = u32::from_le_bytes(b.get(Self::BYTES - 4..)?.try_into().ok()?);
        if crc32(b.get(..Self::BYTES - 4)?) != crc {
            return None;
        }
        let mut p = Progress::new();
        let mut at = 3;
        for i in 0..N_CHARS {
            let t = u16::from_le_bytes(b.get(at..at + 2)?.try_into().ok()?);
            let m = u16::from_le_bytes(b.get(at + 2..at + 4)?.try_into().ok()?);
            if m > t {
                return None;
            }
            *p.tries.get_mut(i)? = t;
            *p.misses.get_mut(i)? = m;
            at += 4;
        }
        p.koch_level = *b.get(at)?;
        if p.koch_level as u16 > crate::chars::KOCH_LESSONS {
            return None;
        }
        at += 1;
        p.minutes = u32::from_le_bytes(b.get(at..at + 4)?.try_into().ok()?);
        at += 4;
        for slot in p.best.iter_mut() {
            *slot = u32::from_le_bytes(b.get(at..at + 4)?.try_into().ok()?);
            at += 4;
        }
        Some(p)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn round_trip_and_corruption() {
        let mut p = Progress::new();
        p.record(0, true);
        p.record(0, false);
        p.record(55, false);
        p.koch_level = 12;
        p.minutes = 345;
        assert!(p.offer(best::FALLING, 120));
        assert!(!p.offer(best::FALLING, 100));
        assert!(!p.offer(99, 1));
        let mut b = [0u8; Progress::BYTES];
        p.to_bytes(&mut b);
        assert_eq!(Progress::from_bytes(&b), Some(p));
        for i in 0..b.len() {
            let mut c = b;
            c[i] ^= 0x10;
            assert_eq!(Progress::from_bytes(&c), None, "byte {i}");
        }
        assert_eq!(Progress::from_bytes(&b[..b.len() - 1]), None);
        // Misses above tries under a good CRC: refused.
        let mut c = b;
        c[3] = 0;
        c[4] = 0;
        let crc = crc32(&c[..Progress::BYTES - 4]);
        c[Progress::BYTES - 4..].copy_from_slice(&crc.to_le_bytes());
        assert_eq!(Progress::from_bytes(&c), None);
    }

    #[test]
    fn counts_halve_instead_of_overflowing() {
        let mut p = Progress::new();
        for _ in 0..70_000 {
            p.record(3, false);
        }
        let (t, m) = p.stats(3);
        assert!(t < 60_001 && m == t, "{t} {m}");
        assert_eq!(p.error_permille(3), 1000);
    }

    #[test]
    fn missed_characters_come_up_more_often() {
        let mut p = Progress::new();
        // E always right, T missed half the time.
        for k in 0..100 {
            p.record(4, true);
            p.record(19, k % 2 == 0);
        }
        let mask = 1u64 << 4 | 1u64 << 19;
        let mut r = Rng::new(5);
        let mut t_count = 0;
        for _ in 0..10_000 {
            if p.pick(&mut r, mask, 0, 0) == Some(19) {
                t_count += 1;
            }
        }
        // Weights 1 and 9: T about 90%.
        assert!((8_700..9_300).contains(&t_count), "{t_count}");
        // Boosting E evens it up a bit.
        let mut e_boosted = 0;
        for _ in 0..10_000 {
            if p.pick(&mut r, mask, 1 << 4, 2) == Some(4) {
                e_boosted += 1;
            }
        }
        assert!(e_boosted > 2_000, "{e_boosted}");
        // A character never tried outweighs one always right.
        assert!(p.weight(0, 0, 0) > p.weight(4, 0, 0));
        assert_eq!(p.pick(&mut r, 0, 0, 0), None);
    }
}
