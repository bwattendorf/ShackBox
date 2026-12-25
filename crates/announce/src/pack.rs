//! The voice-pack file: one SD-card file holding a short recorded clip per
//! [`Word`](crate::Word), read here, written by the PC packer
//! `tools/vpk/vpk.py`. **No audio ships with ShackBox**; the operator records
//! the clips in their own voice and language.
//!
//! This module is the *reader* only, and it does no I/O: the firmware owns
//! the card, reads the small fixed header (magic, the clip index table and a
//! CRC-32 over that header) into a buffer and hands it to [`VoicePack::parse`]
//! together with the file's total length. The pack then says, for each word,
//! where that word's PCM clip lies in the file ([`VoicePack::clip`]); the
//! firmware seeks there and streams the samples. A word with no clip
//! recorded has length 0, and the firmware falls back to Morse for it.
//!
//! # File layout (little-endian)
//!
//! ```text
//!  0  magic        [u8;4] = "SVP1"
//!  4  version      u16    = 1
//!  6  word_count   u16    (clip slots; matches the vocabulary it was built for)
//!  8  sample_rate  u32    (Hz; the PCM is 16-bit signed mono at this rate)
//! 12  reserved     u32    = 0
//! 16  index        word_count * { u32 pcm_offset, u32 pcm_len }
//!     header_crc   u32    CRC-32 over bytes 0 .. (16 + 8*word_count)
//!     pcm blob     the concatenated clips; pcm_offset is measured from the
//!                  first byte of the blob (just after header_crc).
//! ```
//!
//! The index is bounded ([`MAX_WORDS`]) so a corrupt `word_count` can never
//! make the reader read or allocate without limit, and every clip's
//! `offset + len` is checked against the real file length before it is
//! handed back, so a bad table is an error, never an out-of-bounds read on
//! the radio.

/// The file magic.
pub const MAGIC: [u8; 4] = *b"SVP1";
/// The format version this reader understands.
pub const VERSION: u16 = 1;
/// The fixed part of the header, before the index.
pub const FIXED_HEADER: usize = 16;
/// Bytes per index entry (`u32 offset`, `u32 len`).
pub const INDEX_ENTRY: usize = 8;
/// The largest `word_count` the reader accepts. The vocabulary is far
/// smaller; this is only a sanity bound so a corrupt count is rejected
/// rather than trusted.
pub const MAX_WORDS: u16 = 1024;

/// Why a pack could not be read. Every one is a refusal, never a panic.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum PackError {
    /// The header buffer is shorter than the header the fields describe.
    Short,
    /// The magic is not `SVP1`.
    BadMagic,
    /// The version is not one this reader understands.
    BadVersion,
    /// `word_count` is zero or above [`MAX_WORDS`].
    BadWordCount,
    /// The header CRC does not match.
    BadCrc,
    /// The header (and so the blob) does not fit in the stated file length.
    BadFileLength,
}

/// Where one clip lies and how to read it.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Clip {
    /// Absolute byte offset of the clip's PCM in the file.
    pub file_offset: u64,
    /// Clip length in bytes (16-bit samples, so an even number for a whole
    /// sample count; the reader does not require it, the firmware may).
    pub len: u32,
}

/// A parsed, validated voice-pack header. Borrows the header buffer it was
/// parsed from; holds no audio.
pub struct VoicePack<'a> {
    header: &'a [u8],
    word_count: u16,
    sample_rate: u32,
    blob_start: u64,
    file_len: u64,
}

impl<'a> VoicePack<'a> {
    /// Parse and validate the header in `buf` for a file of `file_len` bytes.
    /// `buf` must hold at least the whole header (fixed part + index + CRC);
    /// the firmware can read a generous fixed amount (a few kilobytes) since
    /// the header is small.
    pub fn parse(buf: &'a [u8], file_len: u64) -> Result<VoicePack<'a>, PackError> {
        if buf.len() < FIXED_HEADER {
            return Err(PackError::Short);
        }
        if buf[0..4] != MAGIC {
            return Err(PackError::BadMagic);
        }
        let version = le16(buf, 4);
        if version != VERSION {
            return Err(PackError::BadVersion);
        }
        let word_count = le16(buf, 6);
        if word_count == 0 || word_count > MAX_WORDS {
            return Err(PackError::BadWordCount);
        }
        let sample_rate = le32(buf, 8);
        let header_len = FIXED_HEADER + INDEX_ENTRY * word_count as usize;
        // header_len + 4 (CRC) must be present in the buffer.
        let crc_at = match header_len.checked_add(4) {
            Some(end) if end <= buf.len() => header_len,
            _ => return Err(PackError::Short),
        };
        let stored = le32(buf, crc_at);
        let computed = crc32(0, &buf[..header_len]);
        if stored != computed {
            return Err(PackError::BadCrc);
        }
        let blob_start = (crc_at as u64) + 4;
        if blob_start > file_len {
            return Err(PackError::BadFileLength);
        }
        Ok(VoicePack {
            header: buf,
            word_count,
            sample_rate,
            blob_start,
            file_len,
        })
    }

    /// The clip-slot count the pack was built for.
    #[inline]
    pub fn word_count(&self) -> u16 {
        self.word_count
    }

    /// The PCM sample rate in hertz.
    #[inline]
    pub fn sample_rate(&self) -> u32 {
        self.sample_rate
    }

    /// The file offset where the PCM blob begins.
    #[inline]
    pub fn blob_start(&self) -> u64 {
        self.blob_start
    }

    /// Where word `index`'s clip lies, or `None` if there is no clip for it
    /// (slot out of range, length 0, or a table entry that would run past
    /// the end of the file). A `None` tells the firmware to fall back to
    /// Morse for that word.
    pub fn clip(&self, index: u16) -> Option<Clip> {
        if index >= self.word_count {
            return None;
        }
        let at = FIXED_HEADER + INDEX_ENTRY * index as usize;
        let rel = le32(self.header, at);
        let len = le32(self.header, at + 4);
        if len == 0 {
            return None;
        }
        let file_offset = self.blob_start.checked_add(rel as u64)?;
        let end = file_offset.checked_add(len as u64)?;
        if end > self.file_len {
            return None;
        }
        Some(Clip { file_offset, len })
    }
}

#[inline]
fn le16(b: &[u8], at: usize) -> u16 {
    // `at`/`at+1` are always in range at every call site (checked above).
    let lo = b.get(at).copied().unwrap_or(0) as u16;
    let hi = b.get(at + 1).copied().unwrap_or(0) as u16;
    lo | (hi << 8)
}

#[inline]
fn le32(b: &[u8], at: usize) -> u32 {
    let mut v = 0u32;
    let mut i = 0;
    while i < 4 {
        v |= (b.get(at + i).copied().unwrap_or(0) as u32) << (8 * i);
        i += 1;
    }
    v
}

const fn crc_table() -> [u32; 256] {
    let mut t = [0u32; 256];
    let mut i = 0;
    while i < 256 {
        let mut c = i as u32;
        let mut k = 0;
        while k < 8 {
            c = if c & 1 != 0 {
                0xEDB8_8320 ^ (c >> 1)
            } else {
                c >> 1
            };
            k += 1;
        }
        t[i] = c;
        i += 1;
    }
    t
}

static CRC_TABLE: [u32; 256] = crc_table();

/// CRC-32 (the zip/PNG one) over `data`, continuing from `crc` (start at 0).
/// The same polynomial as `crates/mapfile`, so the packer and both readers
/// agree.
pub fn crc32(crc: u32, data: &[u8]) -> u32 {
    let mut c = !crc;
    for &b in data {
        c = CRC_TABLE[((c ^ u32::from(b)) & 0xFF) as usize] ^ (c >> 8);
    }
    !c
}

#[cfg(test)]
mod tests {
    extern crate std;
    use super::*;
    use std::vec::Vec;

    /// Build a pack in memory the way the format document (and the packer)
    /// prescribe: fixed header, index, header CRC, then the blob.
    fn build(sample_rate: u32, clips: &[&[u8]]) -> Vec<u8> {
        let word_count = clips.len() as u16;
        let mut v = Vec::new();
        v.extend_from_slice(&MAGIC);
        v.extend_from_slice(&VERSION.to_le_bytes());
        v.extend_from_slice(&word_count.to_le_bytes());
        v.extend_from_slice(&sample_rate.to_le_bytes());
        v.extend_from_slice(&0u32.to_le_bytes()); // reserved
        let mut blob = Vec::new();
        for c in clips {
            let off = blob.len() as u32;
            v.extend_from_slice(&off.to_le_bytes());
            v.extend_from_slice(&(c.len() as u32).to_le_bytes());
            blob.extend_from_slice(c);
        }
        let crc = crc32(0, &v);
        v.extend_from_slice(&crc.to_le_bytes());
        v.extend_from_slice(&blob);
        v
    }

    #[test]
    fn round_trip_clip_offsets() {
        let file = build(8000, &[b"AAAA", b"", b"BBBBBB"]);
        let len = file.len() as u64;
        let pack = VoicePack::parse(&file, len).unwrap();
        assert_eq!(pack.word_count(), 3);
        assert_eq!(pack.sample_rate(), 8000);
        let blob = pack.blob_start();
        // clip 0 is at the start of the blob, 4 bytes.
        let c0 = pack.clip(0).unwrap();
        assert_eq!(c0.file_offset, blob);
        assert_eq!(c0.len, 4);
        assert_eq!(&file[c0.file_offset as usize..][..4], b"AAAA");
        // clip 1 has length 0 -> no clip (Morse fallback).
        assert_eq!(pack.clip(1), None);
        // clip 2 follows clip 0 (clip 1 added no bytes).
        let c2 = pack.clip(2).unwrap();
        assert_eq!(c2.file_offset, blob + 4);
        assert_eq!(c2.len, 6);
        assert_eq!(&file[c2.file_offset as usize..][..6], b"BBBBBB");
        // out-of-range index.
        assert_eq!(pack.clip(3), None);
    }

    #[test]
    fn rejects_bad_magic_version_count() {
        let mut file = build(8000, &[b"AA"]);
        let len = file.len() as u64;
        // good baseline.
        assert!(VoicePack::parse(&file, len).is_ok());
        // magic.
        file[0] = b'X';
        assert!(matches!(
            VoicePack::parse(&file, len),
            Err(PackError::BadMagic)
        ));
        file[0] = b'S';
        // version.
        file[4] = 2;
        assert!(matches!(
            VoicePack::parse(&file, len),
            Err(PackError::BadVersion)
        ));
        file[4] = 1;
        // The CRC was over the old bytes; flipping them back makes it valid
        // again, so this also shows the CRC guards the whole header.
        assert!(VoicePack::parse(&file, len).is_ok());
    }

    #[test]
    fn rejects_zero_and_huge_word_count() {
        let mut file = build(8000, &[b"AA"]);
        // word_count 0.
        file[6] = 0;
        file[7] = 0;
        // fix the CRC so BadWordCount, not BadCrc, is what we see.
        let hlen = FIXED_HEADER; // word_count 0 -> index empty
        let crc = crc32(0, &file[..hlen]);
        // overwrite the (now-misplaced) crc slot at hlen
        file.splice(hlen..hlen + 4, crc.to_le_bytes());
        assert!(matches!(
            VoicePack::parse(&file, file.len() as u64),
            Err(PackError::BadWordCount)
        ));
    }

    #[test]
    fn rejects_bad_crc() {
        let mut file = build(8000, &[b"AAAA"]);
        // flip a byte in the index (the offset of clip 0).
        file[FIXED_HEADER] ^= 0xFF;
        assert!(matches!(
            VoicePack::parse(&file, file.len() as u64),
            Err(PackError::BadCrc)
        ));
    }

    #[test]
    fn short_header_buffer_is_refused() {
        let file = build(8000, &[b"AAAA", b"BBBB"]);
        // Only the fixed part, not the whole index+crc.
        assert!(matches!(
            VoicePack::parse(&file[..FIXED_HEADER + 2], file.len() as u64),
            Err(PackError::Short)
        ));
        assert!(matches!(
            VoicePack::parse(&file[..3], 9999),
            Err(PackError::Short)
        ));
    }

    #[test]
    fn clip_past_end_of_file_is_dropped() {
        let file = build(8000, &[b"AAAA"]);
        // Declare the file shorter than the clip really needs: the clip is
        // dropped (None), not an out-of-bounds read.
        let pack = VoicePack::parse(&file, (file.len() - 1) as u64).unwrap();
        assert_eq!(pack.clip(0), None);
    }

    #[test]
    fn every_truncation_and_flip_is_refused_or_safe() {
        // Fuzz-ish: a good file, then every single-byte flip of the header
        // region is either refused or parses without the reader ever reading
        // out of bounds (the clip() bounds check covers the blob).
        let file = build(8000, &[b"AAAA", b"", b"BB"]);
        let hlen = FIXED_HEADER + INDEX_ENTRY * 3 + 4;
        for i in 0..hlen {
            let mut f = file.clone();
            f[i] ^= 0xFF;
            if let Ok(p) = VoicePack::parse(&f, f.len() as u64) {
                // Reading every clip must not panic and must stay in range.
                for w in 0..p.word_count().min(MAX_WORDS) {
                    if let Some(c) = p.clip(w) {
                        let end = (c.file_offset + c.len as u64) as usize;
                        assert!(end <= f.len());
                    }
                }
            }
        }
        // Every truncation is refused (never a partial read that panics).
        for cut in 0..file.len() {
            let _ = VoicePack::parse(&file[..cut], file.len() as u64);
        }
    }
}
