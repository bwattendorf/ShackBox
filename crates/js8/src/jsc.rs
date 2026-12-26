//! JSC, JS8's dictionary text compression, ported from JS8Core's
//! `src/protocol/jsc.cpp` (MIT; "This file is part of jsc, extracted from
//! JS8Call. Copyright (C) 2018 Jordan Sherer"; see `LICENSE-js8core`).
//!
//! A code is up to seven 4-bit continuation groups (values 7..=15) and a
//! 5-bit terminal (the index's last base-7 digit, then a flag for a
//! following space). Indices are into a dictionary of 262,144 words. The
//! encoder takes the longest dictionary word that starts the remaining text.
//!
//! The dictionary (2.7 MB) is not in this library: it is read from its own
//! file, a few bytes at a time, through [`BlockRead`] ([`Dict`]). `tools/js8jsc`
//! writes that file from JS8Core's table. Layout, all little-endian:
//!
//! | at | what |
//! |---|---|
//! | 0 | magic `JS8JSC` 0 1 |
//! | 8 | `count` (262,144), text bytes, longest word, FNV-1a digest of the entries as JS8Core's `verify_jsc_roundtrip` (0x2c2236ac) |
//! | 24 | 8 bytes zero |
//! | 32 | `count + 1` u32 offsets of each word in the text |
//! | 32 + 4(count+1) | `count` u32 word numbers, sorted by word (then number), for the encoder |
//! | then | the text |

use crate::text::Text;

/// Longest dictionary word this code reads (JS8Core's is 32; checked when
/// the file is opened).
pub const MAX_WORD: usize = 48;
/// Header bytes.
pub const HEADER: usize = 32;
pub const MAGIC: &[u8; 8] = b"JS8JSC\x00\x01";
/// JS8Core's dictionary size and digest.
pub const JS8CORE_COUNT: u32 = 262_144;
pub const JS8CORE_DIGEST: u32 = 0x2c22_36ac;

const TERMINALS: u32 = 7;
const CONTINUATIONS: u32 = 9;
const MAX_GROUPS: u32 = 7;

/// Reads bytes of the dictionary file: `buf.len()` bytes at `offset`.
pub trait BlockRead {
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> bool;
}

/// A file held in memory.
impl BlockRead for &[u8] {
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> bool {
        let o = offset as usize;
        match self.get(o..o + buf.len()) {
            Some(s) => {
                buf.copy_from_slice(s);
                true
            }
            None => false,
        }
    }
}

/// The dictionary, through a reader.
pub struct Dict<R: BlockRead> {
    r: R,
    count: u32,
    text_len: u32,
    max_len: u32,
    digest: u32,
}

fn le(b: &[u8]) -> u32 {
    u32::from_le_bytes([b[0], b[1], b[2], b[3]])
}

impl<R: BlockRead> Dict<R> {
    /// Open a dictionary file; `None` if the header is not one.
    pub fn open(mut r: R) -> Option<Dict<R>> {
        let mut h = [0u8; HEADER];
        if !r.read(0, &mut h) || &h[..8] != MAGIC {
            return None;
        }
        let (count, text_len, max_len, digest) =
            (le(&h[8..]), le(&h[12..]), le(&h[16..]), le(&h[20..]));
        if count == 0 || count > 1 << 24 || max_len == 0 || max_len as usize > MAX_WORD {
            return None;
        }
        let mut d = Dict {
            r,
            count,
            text_len,
            max_len,
            digest,
        };
        // The last offset must be the text's length.
        if d.offset(count)? != text_len {
            return None;
        }
        Some(d)
    }

    pub fn len(&self) -> u32 {
        self.count
    }

    pub fn is_empty(&self) -> bool {
        self.count == 0
    }

    /// The digest the file's header gives.
    pub fn digest(&self) -> u32 {
        self.digest
    }

    pub fn max_len(&self) -> usize {
        self.max_len as usize
    }

    fn offset(&mut self, i: u32) -> Option<u32> {
        let mut b = [0u8; 4];
        self.r.read(HEADER as u32 + 4 * i, &mut b).then(|| le(&b))
    }

    fn text_at(&self) -> u32 {
        HEADER as u32 + 4 * (self.count + 1) + 4 * self.count
    }

    /// Word `i`, written to `buf`; its length. `None` if out of range or
    /// unreadable.
    pub fn word(&mut self, i: u32, buf: &mut [u8; MAX_WORD]) -> Option<usize> {
        if i >= self.count {
            return None;
        }
        let mut b = [0u8; 8];
        if !self.r.read(HEADER as u32 + 4 * i, &mut b) {
            return None;
        }
        let (a, z) = (le(&b), le(&b[4..]));
        if z < a || (z - a) as usize > MAX_WORD || z > self.text_len {
            return None;
        }
        let n = (z - a) as usize;
        let at = self.text_at() + a;
        self.r.read(at, &mut buf[..n]).then_some(n)
    }

    fn sorted(&mut self, pos: u32) -> Option<u32> {
        let mut b = [0u8; 4];
        let at = HEADER as u32 + 4 * (self.count + 1) + 4 * pos;
        self.r.read(at, &mut b).then(|| le(&b))
    }

    /// The word number of the longest dictionary word starting `text` (the
    /// lowest number among equal words), and its length.
    pub fn lookup(&mut self, text: &[u8]) -> Option<(u32, usize)> {
        let mut buf = [0u8; MAX_WORD];
        for size in (1..=text.len().min(self.max_len as usize)).rev() {
            let want = &text[..size];
            // Lower bound of `want` among the sorted words.
            let (mut lo, mut hi) = (0u32, self.count);
            while lo < hi {
                let mid = lo + (hi - lo) / 2;
                let w = self.sorted(mid)?;
                let n = self.word(w, &mut buf)?;
                if &buf[..n] < want {
                    lo = mid + 1;
                } else {
                    hi = mid;
                }
            }
            if lo < self.count {
                let w = self.sorted(lo)?;
                let n = self.word(w, &mut buf)?;
                if &buf[..n] == want {
                    return Some((w, n));
                }
            }
        }
        None
    }
}

/// A code: its bits (right-aligned) and how many.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Code {
    pub bits: u64,
    pub len: u32,
}

/// The code of word `index`, with the space flag (JS8Core `build_code`).
pub fn code(index: u32, space: bool) -> Code {
    let mut groups = [0u32; MAX_GROUPS as usize + 2];
    let mut n = 0;
    let mut rest = index / TERMINALS;
    while rest > 0 && n < groups.len() {
        rest -= 1;
        groups[n] = rest % CONTINUATIONS + TERMINALS;
        n += 1;
        rest /= CONTINUATIONS;
    }
    let mut c = Code { bits: 0, len: 0 };
    for g in groups[..n].iter().rev() {
        c.bits = (c.bits << 4) | *g as u64;
        c.len += 4;
    }
    let term = (index % TERMINALS) * 2 + space as u32;
    c.bits = (c.bits << 5) | term as u64;
    c.len += 5;
    c
}

fn group_base(k: u32) -> u64 {
    let (mut base, mut span) = (0u64, TERMINALS as u64);
    for _ in 0..k {
        base += span;
        span *= CONTINUATIONS as u64;
    }
    base
}

/// Decode JSC bits (`bit(i)` for `i < n`): the words, each followed by a
/// space when its flag says so, through `word(index, space)`. As JS8Core's
/// `decompress`: a malformed stream (too many continuation groups, or
/// continuations with no terminal) is refused whole (`None`); an index past
/// the dictionary ends the text. Returns how many words.
pub fn decode_bits(
    n: usize,
    bit: impl Fn(usize) -> bool,
    count: u32,
    mut word: impl FnMut(u32, bool) -> bool,
) -> Option<usize> {
    // First pass: structure only, so a malformed stream emits nothing.
    let mut words = 0;
    for emit in [false, true] {
        let mut pos = 0;
        let mut cont = 0u64;
        let mut k = 0u32;
        words = 0;
        while pos + 4 <= n {
            let mut g = 0u32;
            for i in 0..4 {
                g = (g << 1) | bit(pos + i) as u32;
            }
            pos += 4;
            if g >= TERMINALS {
                if k >= MAX_GROUPS {
                    return None;
                }
                cont = cont * CONTINUATIONS as u64 + (g - TERMINALS) as u64;
                if cont >= count as u64 {
                    return None;
                }
                k += 1;
                continue;
            }
            let space = pos < n && bit(pos);
            pos += 1;
            let index = cont * TERMINALS as u64 + g as u64 + group_base(k);
            cont = 0;
            k = 0;
            if index >= count as u64 {
                break;
            }
            if emit && !word(index as u32, space) {
                return None;
            }
            words += 1;
        }
        if k > 0 {
            // Continuation groups with no terminal.
            return None;
        }
    }
    Some(words)
}

/// Decode JSC bits into text with a dictionary. `None` if malformed, the
/// dictionary unreadable, or the text longer than `out` holds.
pub fn decompress<R: BlockRead, const T: usize>(
    dict: &mut Dict<R>,
    n: usize,
    bit: impl Fn(usize) -> bool,
    out: &mut Text<T>,
) -> Option<()> {
    let count = dict.len();
    let mut buf = [0u8; MAX_WORD];
    decode_bits(n, bit, count, |i, space| {
        let Some(len) = dict.word(i, &mut buf) else {
            return false;
        };
        out.push_bytes(&buf[..len]) && (!space || out.push(b' '))
    })?;
    Some(())
}

/// Encode `text` (JS8Core `compress`): calls `emit(code, chars)` for each
/// word taken, `chars` the text it covers (with its space); stops early if
/// `emit` returns `false` or a word is not in the dictionary.
pub fn compress<R: BlockRead>(
    dict: &mut Dict<R>,
    text: &[u8],
    mut emit: impl FnMut(Code, usize) -> bool,
) {
    let mut start = 0;
    loop {
        let end = text[start..]
            .iter()
            .position(|&c| c == b' ')
            .map_or(text.len(), |p| start + p);
        let last = end == text.len();
        let mut word: &[u8] = &text[start..end];
        let mut literal = false;
        if word.is_empty() && !last {
            word = b" ";
            literal = true;
        }
        while !word.is_empty() {
            let Some((index, len)) = dict.lookup(word) else {
                break;
            };
            word = &word[len..];
            let space = word.is_empty() && !literal && !last;
            if !emit(code(index, space), len + space as usize) {
                return;
            }
        }
        if last {
            return;
        }
        start = end + 1;
    }
}
