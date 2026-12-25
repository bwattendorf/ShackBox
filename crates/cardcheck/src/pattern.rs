//! The block pattern: fill a probe block with data keyed by its own file
//! offset and a per-run seed, and read a block back to one of four results.
//!
//! Layout of a block of `n >= HEADER_LEN` bytes:
//!
//! | bytes | meaning |
//! |------:|---------|
//! | 0..4  | [`MAGIC`] (little-endian) |
//! | 4..8  | run seed (little-endian `u32`) |
//! | 8..16 | the file offset this block was written for (little-endian `u64`) |
//! | 16..n | a pseudo-random stream keyed by (run seed, offset) |
//!
//! A read-back regenerates the whole block for the offset named in the
//! header and compares every byte, so the stream is a full integrity check;
//! no separate checksum is needed. Because the header names the offset the
//! block was written for, a block that reads back as a valid pattern for a
//! *different* offset is detected as aliasing ([`Reading::Aliased`]), the
//! tell-tale of a wrapping fake-capacity card.
//!
//! A block shorter than [`HEADER_LEN`] cannot carry the header; it is filled
//! from the stream alone and always reads back as [`Reading::Foreign`], so
//! the planner keeps blocks at least [`crate::plan::MIN_BLOCK`] bytes.

/// Header tag at the start of every probe block: ASCII `"CKB1"`.
pub const MAGIC: u32 = 0x3142_4B43;

/// Bytes of header before the pseudo-random stream begins.
pub const HEADER_LEN: usize = 16;

/// What a block read back as.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Reading {
    /// The block holds this run's pattern for the very offset it sits at:
    /// the card stored and returned it correctly.
    Match,
    /// The block holds this run's pattern for a *different* offset: this
    /// physical block aliases `stored_offset`. A wrapping fake-capacity
    /// card does this; a genuine card never should.
    Aliased {
        /// The offset whose pattern was found here.
        stored_offset: u64,
    },
    /// Our header is present but the stream does not match it: a partial
    /// write, a worn block, or torn data.
    Corrupt,
    /// Neither our magic nor our run seed: the block was never written in
    /// this run (a dropped write), or it holds something else.
    Foreign,
}

/// A small, fast, well-mixed stream generator (splitmix64 seed, xorshift64\*
/// stream). It is only for making a hard-to-accidentally-match fill, not for
/// cryptography.
struct Rng(u64);

impl Rng {
    fn seeded(run_seed: u32, offset: u64) -> Self {
        // splitmix64 finaliser over an odd mix of the two inputs, so every
        // (run_seed, offset) gets a well-separated starting state and an
        // all-zero input is not an all-zero state.
        let mut x = offset.wrapping_mul(0x9E37_79B9_7F4A_7C15) ^ (((run_seed as u64) << 1) | 1);
        x = (x ^ (x >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
        x = (x ^ (x >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
        x ^= x >> 31;
        // Never hand xorshift a zero state.
        Rng(if x == 0 { 0x1234_5678_9ABC_DEF1 } else { x })
    }

    fn next_u64(&mut self) -> u64 {
        let mut x = self.0;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        self.0 = x;
        x.wrapping_mul(0x2545_F491_4F6C_DD1D)
    }
}

/// Fill `buf` with the probe pattern for `offset` in run `run_seed`.
///
/// `offset` should be the block's own byte offset in the scratch file. The
/// firmware writes `buf` to that offset. A block of at least [`HEADER_LEN`]
/// bytes carries the header that makes aliasing detectable; a shorter block
/// is filled from the stream alone.
pub fn fill_block(offset: u64, run_seed: u32, buf: &mut [u8]) {
    let mut rng = Rng::seeded(run_seed, offset);
    if buf.len() >= HEADER_LEN {
        write_u32(buf, 0, MAGIC);
        write_u32(buf, 4, run_seed);
        write_u64(buf, 8, offset);
        fill_stream(&mut rng, buf, HEADER_LEN);
    } else {
        fill_stream(&mut rng, buf, 0);
    }
}

/// Classify a block read back from `offset` in run `run_seed`.
///
/// `buf` is the bytes the firmware read at `offset`.
pub fn read_block(offset: u64, run_seed: u32, buf: &[u8]) -> Reading {
    if buf.len() < HEADER_LEN {
        return Reading::Foreign;
    }
    if read_u32(buf, 0) != Some(MAGIC) || read_u32(buf, 4) != Some(run_seed) {
        return Reading::Foreign;
    }
    let Some(stored) = read_u64(buf, 8) else {
        return Reading::Foreign;
    };
    // Regenerate the block that *should* be here for `stored` and compare.
    if !stream_matches(stored, run_seed, buf) {
        return Reading::Corrupt;
    }
    if stored == offset {
        Reading::Match
    } else {
        Reading::Aliased {
            stored_offset: stored,
        }
    }
}

/// True if `buf`'s stream (bytes `HEADER_LEN..`) equals the stream for
/// `(run_seed, stored)`. The header was already matched by the caller.
fn stream_matches(stored: u64, run_seed: u32, buf: &[u8]) -> bool {
    let mut rng = Rng::seeded(run_seed, stored);
    let mut word = 0u64;
    let mut have = 0u8;
    for (i, &b) in buf.iter().enumerate() {
        if i < HEADER_LEN {
            continue;
        }
        if have == 0 {
            word = rng.next_u64();
            have = 8;
        }
        if (word & 0xFF) as u8 != b {
            return false;
        }
        word >>= 8;
        have -= 1;
    }
    true
}

/// Write the pseudo-random stream into `buf[from..]`, a byte at a time so no
/// slice indexing or panics are possible for any buffer length.
fn fill_stream(rng: &mut Rng, buf: &mut [u8], from: usize) {
    let mut word = 0u64;
    let mut have = 0u8;
    for (i, b) in buf.iter_mut().enumerate() {
        if i < from {
            continue;
        }
        if have == 0 {
            word = rng.next_u64();
            have = 8;
        }
        *b = (word & 0xFF) as u8;
        word >>= 8;
        have -= 1;
    }
}

fn write_u32(buf: &mut [u8], at: usize, v: u32) {
    if let Some(dst) = buf.get_mut(at..at + 4) {
        dst.copy_from_slice(&v.to_le_bytes());
    }
}

fn write_u64(buf: &mut [u8], at: usize, v: u64) {
    if let Some(dst) = buf.get_mut(at..at + 8) {
        dst.copy_from_slice(&v.to_le_bytes());
    }
}

fn read_u32(buf: &[u8], at: usize) -> Option<u32> {
    let s = buf.get(at..at + 4)?;
    let mut a = [0u8; 4];
    a.copy_from_slice(s);
    Some(u32::from_le_bytes(a))
}

fn read_u64(buf: &[u8], at: usize) -> Option<u64> {
    let s = buf.get(at..at + 8)?;
    let mut a = [0u8; 8];
    a.copy_from_slice(s);
    Some(u64::from_le_bytes(a))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn round_trips_as_match() {
        let mut b = [0u8; 512];
        fill_block(4096, 0xABCD_1234, &mut b);
        assert_eq!(read_block(4096, 0xABCD_1234, &b), Reading::Match);
    }

    #[test]
    fn header_names_the_offset() {
        let mut b = [0u8; 64];
        fill_block(0x2000, 7, &mut b);
        assert_eq!(read_u32(&b, 0), Some(MAGIC));
        assert_eq!(read_u32(&b, 4), Some(7));
        assert_eq!(read_u64(&b, 8), Some(0x2000));
    }

    #[test]
    fn same_data_at_a_different_offset_is_aliased() {
        // A block written for offset A, then read at offset B: this is what
        // a wrapping fake card shows when B's physical block holds A's data.
        let mut b = [0u8; 256];
        fill_block(0x8000, 9, &mut b);
        assert_eq!(
            read_block(0x1000, 9, &b),
            Reading::Aliased {
                stored_offset: 0x8000
            }
        );
    }

    #[test]
    fn a_flipped_body_byte_is_corrupt() {
        let mut b = [0u8; 128];
        fill_block(512, 3, &mut b);
        if let Some(x) = b.get_mut(100) {
            *x ^= 0xFF;
        }
        assert_eq!(read_block(512, 3, &b), Reading::Corrupt);
    }

    #[test]
    fn zeros_and_wrong_run_are_foreign() {
        let zeros = [0u8; 128];
        assert_eq!(read_block(512, 3, &zeros), Reading::Foreign);
        let mut b = [0u8; 128];
        fill_block(512, 3, &mut b);
        // A block from a different run must not look like ours.
        assert_eq!(read_block(512, 4, &b), Reading::Foreign);
    }

    #[test]
    fn distinct_offsets_give_distinct_bytes() {
        let mut a = [0u8; 64];
        let mut b = [0u8; 64];
        fill_block(0, 1, &mut a);
        fill_block(512, 1, &mut b);
        assert_ne!(a, b);
    }

    #[test]
    fn short_block_has_no_header_and_reads_foreign() {
        let mut b = [0u8; 8];
        fill_block(0, 1, &mut b);
        assert_eq!(read_block(0, 1, &b), Reading::Foreign);
    }
}
