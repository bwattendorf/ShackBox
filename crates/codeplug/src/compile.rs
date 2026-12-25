//! `CODEPLUG.BIN`: a book compiled for the radio (docs/CODEPLUG.md,
//! "The card file").
//!
//! 512-byte blocks. Block 0 is the header; then ten sections, each fixed-
//! size records packed into blocks (a record never crosses a block; the
//! rest of a block is zeros), sorted by a key at the front of the record
//! (big-endian, so keys compare as bytes), followed by a static B-tree
//! index when the section has a key and more than one block: index level 1
//! holds the first key of every data block, level 2 the first key of every
//! level-1 block, and so on up to a single root block; the levels are
//! stored root first, right after the data. Everything else is little-
//! endian. A CRC-32 (IEEE) of the whole file, taken with its own field as
//! zero, sits in the header.
//!
//! The browser builder (web/codeplug.js) writes the same bytes from the
//! same book; web/test/codeplug.test.js checks it against files this module
//! wrote.

use crate::{Book, Code, Kind, Person, Sq, Target};

/// Bytes in a block.
pub const BLOCK: usize = 512;
pub const MAGIC: [u8; 4] = *b"SBCP";
pub const VERSION: u16 = 1;
/// Sections, in file order.
pub const SECTIONS: usize = 10;

pub const S_CHANNELS: usize = 0;
pub const S_ZONES: usize = 1;
pub const S_ZONE_MEMBERS: usize = 2;
pub const S_GROUPS: usize = 3;
pub const S_DESTS: usize = 4;
pub const S_PEOPLE: usize = 5;
pub const S_IDS: usize = 6;
pub const S_SITES: usize = 7;
pub const S_SITE_CHANNELS: usize = 8;
pub const S_NEAR: usize = 9;

/// (record size, key length) of each section.
pub const SHAPES: [(usize, usize); SECTIONS] = [
    (128, 2), // channels by number
    (24, 0),  // zones
    (2, 0),   // zone members (channel numbers)
    (148, 0), // RX group lists
    (64, 6),  // destinations by mode, kind, ID
    (96, 10), // people by callsign
    (8, 4),   // ID index: kind, ID -> person
    (32, 10), // sites by callsign
    (2, 0),   // site members (channel numbers)
    (16, 6),  // position index: 1-degree cell, channel
];

/// Where the section table starts in the header, and its entry size.
pub const TABLE_AT: usize = 32;
pub const TABLE_ENTRY: usize = 16;

/// ID kinds in the ID index.
pub const ID_DMR: u8 = 1;
pub const ID_NXDN: u8 = 2;
pub const ID_P25: u8 = 3;

/// One section's place in the file.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Sect {
    pub first: u32,
    pub count: u32,
    pub rec: u16,
    pub key: u16,
    pub levels: u8,
    /// Records in a block.
    pub per: u16,
}

/// Records of size `rec` in a block.
pub const fn per_block(rec: usize) -> usize {
    BLOCK / rec
}

/// Data blocks for `count` records.
pub fn data_blocks(count: u32, rec: usize) -> u32 {
    let per = per_block(rec.max(1)) as u32;
    count.div_ceil(per.max(1))
}

/// Blocks in each index level, lowest (level 1) first; `n` of them used.
pub fn index_levels(data: u32, key: usize) -> ([u32; 8], usize) {
    let mut out = [0u32; 8];
    let mut n = 0;
    if key == 0 || data <= 1 {
        return (out, 0);
    }
    let per = (BLOCK / key) as u32;
    let mut l = data;
    while l > 1 && n < out.len() {
        l = l.div_ceil(per);
        if let Some(slot) = out.get_mut(n) {
            *slot = l;
        }
        n += 1;
    }
    (out, n)
}

impl Sect {
    pub fn data_blocks(&self) -> u32 {
        data_blocks(self.count, self.rec as usize)
    }

    /// All blocks: data and index.
    pub fn blocks(&self) -> u32 {
        let (lv, n) = index_levels(self.data_blocks(), self.key as usize);
        self.data_blocks() + lv.iter().take(n).sum::<u32>()
    }
}

/// CRC-32 (IEEE 802.3, reflected, as zip and PNG use).
pub fn crc32(crc: u32, data: &[u8]) -> u32 {
    let mut c = !crc;
    for &b in data {
        c ^= u32::from(b);
        for _ in 0..8 {
            c = if c & 1 != 0 {
                (c >> 1) ^ 0xEDB8_8320
            } else {
                c >> 1
            };
        }
    }
    !c
}

/// Why a book could not be compiled.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// The output buffer is smaller than [`size`].
    Small,
    /// The scratch slice is shorter than [`scratch_len`].
    Scratch,
}

fn id_count(p: &Person) -> u32 {
    u32::from(p.n_dmr) + u32::from(p.nxdn != 0) + u32::from(p.p25 != 0)
}

/// Distinct sites (channels' SITE), counted without storage.
fn site_count(book: &Book) -> u32 {
    let cs = book.channels();
    let mut n = 0;
    for (i, c) in cs.iter().enumerate() {
        if !c.site.is_empty() && !cs.get(..i).unwrap_or(&[]).iter().any(|o| o.site == c.site) {
            n += 1;
        }
    }
    n
}

fn counts(book: &Book) -> [u32; SECTIONS] {
    let members: usize = book.zones().iter().map(|z| z.chans().len()).sum();
    let near = book.channels().iter().filter(|c| c.pos.is_some()).count();
    let sited = book
        .channels()
        .iter()
        .filter(|c| !c.site.is_empty())
        .count();
    [
        book.channels().len() as u32,
        book.zones().len() as u32,
        members as u32,
        book.groups().len() as u32,
        book.dests().len() as u32,
        book.people().len() as u32,
        book.people().iter().map(id_count).sum(),
        site_count(book),
        sited as u32,
        near as u32,
    ]
}

/// The section table for a book, and the file's blocks.
pub fn layout(book: &Book) -> ([Sect; SECTIONS], u32) {
    let c = counts(book);
    let mut s = [Sect::default(); SECTIONS];
    let mut at = 1u32;
    for (i, sect) in s.iter_mut().enumerate() {
        let (rec, key) = SHAPES.get(i).copied().unwrap_or((BLOCK, 0));
        let count = c.get(i).copied().unwrap_or(0);
        let mut x = Sect {
            first: at,
            count,
            rec: rec as u16,
            key: key as u16,
            levels: 0,
            per: per_block(rec) as u16,
        };
        x.levels = index_levels(x.data_blocks(), key).1 as u8;
        at += x.blocks();
        *sect = x;
    }
    (s, at)
}

/// Bytes of the compiled file.
pub fn size(book: &Book) -> usize {
    layout(book).1 as usize * BLOCK
}

/// Scratch entries [`compile`] needs.
pub fn scratch_len(book: &Book) -> usize {
    let ids: u32 = book.people().iter().map(id_count).sum();
    (ids as usize)
        .max(book.channels().len())
        .max(book.dests().len())
}

fn put_text(out: &mut [u8], at: usize, len: usize, s: &[u8]) {
    if let Some(d) = out.get_mut(at..at + len) {
        for (i, slot) in d.iter_mut().enumerate() {
            *slot = s.get(i).copied().unwrap_or(0);
        }
    }
}

fn put8(out: &mut [u8], at: usize, v: u8) {
    if let Some(d) = out.get_mut(at) {
        *d = v;
    }
}

fn put16(out: &mut [u8], at: usize, v: u16) {
    if let Some(d) = out.get_mut(at..at + 2) {
        d.copy_from_slice(&v.to_le_bytes());
    }
}

fn put32(out: &mut [u8], at: usize, v: u32) {
    if let Some(d) = out.get_mut(at..at + 4) {
        d.copy_from_slice(&v.to_le_bytes());
    }
}

fn put16be(out: &mut [u8], at: usize, v: u16) {
    if let Some(d) = out.get_mut(at..at + 2) {
        d.copy_from_slice(&v.to_be_bytes());
    }
}

fn put32be(out: &mut [u8], at: usize, v: u32) {
    if let Some(d) = out.get_mut(at..at + 4) {
        d.copy_from_slice(&v.to_be_bytes());
    }
}

fn sq_bytes(out: &mut [u8], at: usize, s: Sq) {
    let (k, inv, v) = match s {
        Sq::None => (0u8, 0u8, 0u16),
        Sq::Tone(t) => (1, 0, t),
        Sq::Dcs { code, inverted } => (2, u8::from(inverted), code),
    };
    put8(out, at, k);
    put8(out, at + 1, inv);
    put16(out, at + 2, v);
}

/// The position index's cell for a position (1-degree squares).
pub fn cell(lat_e6: i32, lon_e6: i32) -> u32 {
    let la = lat_e6.div_euclid(1_000_000).clamp(-90, 89) + 90;
    let lo = lon_e6.div_euclid(1_000_000).clamp(-180, 179) + 180;
    (la * 360 + lo) as u32
}

pub const DEST_NONE: u8 = 0;
pub const DEST_GROUP: u8 = 1;
pub const DEST_PRIVATE: u8 = 2;
pub const DEST_ALL: u8 = 3;
pub const DEST_REFLECTOR: u8 = 4;
pub const DEST_CALL: u8 = 5;

pub const FLAG_NARROW: u8 = 1;
pub const FLAG_SKIP: u8 = 2;
pub const FLAG_POS: u8 = 4;
pub const FLAG_TX_OFF: u8 = 8;

fn kind_code(k: Kind) -> u8 {
    k as u8
}

/// Record `i` of section `s` into `out` (its record size, zeroed first).
/// `perm` is the section's order where it is not the book's; `run` the
/// running member count for zones and sites.
fn record(book: &Book, s: usize, i: usize, perm: &[u64], run: u32, out: &mut [u8]) {
    out.fill(0);
    match s {
        S_CHANNELS => {
            let Some(c) = book.channels().get(i) else {
                return;
            };
            put16be(out, 0, c.ch);
            let mut flags = 0;
            if c.narrow {
                flags |= FLAG_NARROW;
            }
            if c.skip {
                flags |= FLAG_SKIP;
            }
            if c.pos.is_some() {
                flags |= FLAG_POS;
            }
            if c.tx_hz == 0 {
                flags |= FLAG_TX_OFF;
            }
            put8(out, 2, c.mode as u8);
            put8(out, 3, flags);
            put32(out, 4, c.rx_hz);
            put32(out, 8, c.tx_hz);
            let (a, b, nac) = match c.code {
                Code::None => (0, 0, 0),
                Code::Dmr { cc, ts } => (cc, ts, 0),
                Code::Ysf { tx, rx } => (tx, rx, 0),
                Code::P25 { nac } => (0, 0, nac),
                Code::Nxdn { ran } => (ran, 0, 0),
                Code::M17 { can } => (can, 0, 0),
            };
            put8(out, 12, a);
            put8(out, 13, b);
            put16(out, 14, nac);
            let mut module = 0u8;
            let mut dest_index = 0xFFFFu16;
            let (kind, id, text): (u8, u32, &[u8]) = match &c.dest {
                Target::None => (DEST_NONE, 0, &[]),
                Target::Number(v) => (DEST_GROUP, *v, &[]),
                Target::Call(t) => (DEST_CALL, 0, t.as_bytes()),
                Target::Dest(k) => match book.dests().get(*k as usize) {
                    Some(d) => {
                        module = d.module;
                        dest_index = *k;
                        (kind_code(d.kind), d.id, d.name.as_bytes())
                    }
                    None => (DEST_NONE, 0, &[]),
                },
            };
            put8(out, 16, kind);
            put8(out, 17, c.rxgroup);
            put8(out, 18, module);
            put8(out, 19, c.tx_rule as u8);
            put32(out, 20, id);
            put_text(out, 24, 16, text);
            put_text(out, 40, 8, c.rpt1.as_bytes());
            put_text(out, 48, 8, c.rpt2.as_bytes());
            sq_bytes(out, 56, c.tx_sq);
            sq_bytes(out, 60, c.rx_sq);
            let (la, lo) = c.pos.unwrap_or((0, 0));
            put32(out, 64, la as u32);
            put32(out, 68, lo as u32);
            put_text(out, 72, 16, c.name.as_bytes());
            put_text(out, 88, 24, c.comment.as_bytes());
            put_text(out, 112, 10, c.site.as_bytes());
            put16(out, 122, dest_index);
        }
        S_ZONES => {
            let Some(z) = book.zones().get(i) else { return };
            put_text(out, 0, 16, z.name.as_bytes());
            put32(out, 16, run);
            put16(out, 20, z.chans().len() as u16);
        }
        S_ZONE_MEMBERS => {
            let mut k = i;
            for z in book.zones() {
                if let Some(&ch) = z.chans().get(k) {
                    put16(out, 0, ch);
                    return;
                }
                k -= z.chans().len();
            }
        }
        S_GROUPS => {
            let Some(g) = book.groups().get(i) else {
                return;
            };
            put_text(out, 0, 16, g.name.as_bytes());
            put8(out, 16, g.mode as u8);
            put8(out, 17, g.n);
            for (j, &m) in g.members().iter().enumerate() {
                let v = book.dests().get(m as usize).map_or(0, |k| {
                    (u32::from(kind_code(k.kind)) << 24) | (k.id & 0xFF_FFFF)
                });
                put32(out, 20 + 4 * j, v);
            }
        }
        S_DESTS => {
            let Some(d) = perm.get(i).and_then(|&p| book.dests().get(p as usize)) else {
                return;
            };
            put8(out, 0, d.mode as u8);
            put8(out, 1, kind_code(d.kind));
            put32be(out, 2, d.id);
            put8(out, 6, d.module);
            put_text(out, 8, 16, d.name.as_bytes());
            put_text(out, 24, 8, d.network.as_bytes());
            put_text(out, 32, 30, d.host.as_bytes());
            put16(out, 62, d.port);
        }
        S_PEOPLE => {
            let Some(p) = book.people().get(i) else {
                return;
            };
            put_text(out, 0, 10, p.call.as_bytes());
            put8(out, 10, p.n_dmr);
            put32(out, 12, p.dmr.first().copied().unwrap_or(0));
            put32(out, 16, p.dmr.get(1).copied().unwrap_or(0));
            put32(out, 20, p.nxdn);
            put32(out, 24, p.p25);
            put_text(out, 28, 24, p.name.as_bytes());
            put_text(out, 52, 16, p.city.as_bytes());
            put_text(out, 68, 12, p.state.as_bytes());
            put_text(out, 80, 16, p.country.as_bytes());
        }
        S_IDS => {
            let Some(&e) = perm.get(i) else { return };
            // e = kind << 56 | id << 32 | person
            put8(out, 0, (e >> 56) as u8);
            if let Some(d) = out.get_mut(1..4) {
                let id = (e >> 32) as u32;
                d.copy_from_slice(&id.to_be_bytes()[1..4]);
            }
            put32be(out, 4, e as u32);
        }
        S_SITES => {
            // perm: channel indexes in (site, number) order; this site's
            // channels start at `run`
            let cs = book.channels();
            let k = run as usize;
            let end = site_end(book, perm, k);
            let Some(c) = perm.get(k).and_then(|&p| cs.get(p as usize)) else {
                return;
            };
            put_text(out, 0, 10, c.site.as_bytes());
            let pos = perm
                .get(k..end)
                .unwrap_or(&[])
                .iter()
                .find_map(|&p| cs.get(p as usize).and_then(|c| c.pos));
            if let Some((la, lo)) = pos {
                put32(out, 12, la as u32);
                put32(out, 16, lo as u32);
                put8(out, 26, 1);
            }
            put32(out, 20, k as u32);
            put16(out, 24, (end - k) as u16);
        }
        S_SITE_CHANNELS => {
            if let Some(c) = perm.get(i).and_then(|&p| book.channels().get(p as usize)) {
                put16(out, 0, c.ch);
            }
        }
        S_NEAR => {
            let Some(c) = perm.get(i).and_then(|&p| book.channels().get(p as usize)) else {
                return;
            };
            let (la, lo) = c.pos.unwrap_or((0, 0));
            put32be(out, 0, cell(la, lo));
            put16be(out, 4, c.ch);
            put32(out, 6, la as u32);
            put32(out, 10, lo as u32);
        }
        _ => {}
    }
}

/// The end of the run of channels in `perm` from `k` with one site.
fn site_end(book: &Book, perm: &[u64], k: usize) -> usize {
    let cs = book.channels();
    let site = perm
        .get(k)
        .and_then(|&p| cs.get(p as usize))
        .map(|c| c.site);
    let mut end = k + 1;
    while perm
        .get(end)
        .and_then(|&p| cs.get(p as usize))
        .is_some_and(|o| Some(o.site) == site)
    {
        end += 1;
    }
    end
}

/// The order of a section's records where it is not the book's, in
/// `perm`; the entries used.
fn order(book: &Book, s: usize, perm: &mut [u64]) -> Result<usize, Error> {
    let cs = book.channels();
    match s {
        S_DESTS => {
            let ds = book.dests();
            let p = perm.get_mut(..ds.len()).ok_or(Error::Scratch)?;
            for (i, slot) in p.iter_mut().enumerate() {
                *slot = i as u64;
            }
            p.sort_unstable_by_key(|&a| {
                ds.get(a as usize)
                    .map_or((0, 0, 0, a), |k| (k.mode as u8, k.kind as u8, k.id, a))
            });
            Ok(ds.len())
        }
        S_IDS => {
            let mut n = 0usize;
            for (pi, p) in book.people().iter().enumerate() {
                let mut push = |kind: u8, id: u32| -> Result<(), Error> {
                    let slot = perm.get_mut(n).ok_or(Error::Scratch)?;
                    *slot = (u64::from(kind) << 56) | (u64::from(id & 0xFF_FFFF) << 32) | pi as u64;
                    n += 1;
                    Ok(())
                };
                for &id in p.dmr_ids() {
                    push(ID_DMR, id)?;
                }
                if p.nxdn != 0 {
                    push(ID_NXDN, p.nxdn)?;
                }
                if p.p25 != 0 {
                    push(ID_P25, p.p25)?;
                }
            }
            perm.get_mut(..n).ok_or(Error::Scratch)?.sort_unstable();
            Ok(n)
        }
        S_SITES | S_SITE_CHANNELS => {
            let mut n = 0;
            for (i, c) in cs.iter().enumerate() {
                if !c.site.is_empty() {
                    let slot = perm.get_mut(n).ok_or(Error::Scratch)?;
                    *slot = i as u64;
                    n += 1;
                }
            }
            let p = perm.get_mut(..n).ok_or(Error::Scratch)?;
            p.sort_unstable_by(|&a, &b| {
                let ka = cs.get(a as usize).map(|c| (c.site.as_bytes(), c.ch));
                let kb = cs.get(b as usize).map(|c| (c.site.as_bytes(), c.ch));
                ka.cmp(&kb)
            });
            Ok(n)
        }
        S_NEAR => {
            let mut n = 0;
            for (i, c) in cs.iter().enumerate() {
                if c.pos.is_some() {
                    let slot = perm.get_mut(n).ok_or(Error::Scratch)?;
                    *slot = i as u64;
                    n += 1;
                }
            }
            let p = perm.get_mut(..n).ok_or(Error::Scratch)?;
            p.sort_unstable_by_key(|&i| {
                cs.get(i as usize).map_or((0, 0), |c| {
                    let (la, lo) = c.pos.unwrap_or((0, 0));
                    (cell(la, lo), c.ch)
                })
            });
            Ok(n)
        }
        _ => Ok(0),
    }
}

/// IDs held by more than one callsign (each reported once, with the later
/// station's line): uses `scratch` as [`compile`] does.
pub fn shared_ids(
    book: &Book,
    scratch: &mut [u64],
    each: &mut dyn FnMut(u32),
) -> Result<u32, Error> {
    let n = order(book, S_IDS, scratch)?;
    let mut shared = 0;
    let ps = book.people();
    for w in scratch.get(..n).unwrap_or(&[]).windows(2) {
        if let [a, b] = w {
            if a >> 32 == b >> 32 {
                shared += 1;
                let la = ps.get(*a as u32 as usize).map_or(0, |p| p.line);
                let lb = ps.get(*b as u32 as usize).map_or(0, |p| p.line);
                each(la.max(lb));
            }
        }
    }
    Ok(shared)
}

/// Compile `book` into `out` (at least [`size`] bytes) with `scratch`
/// (at least [`scratch_len`] entries). Bytes written.
pub fn compile(book: &Book, scratch: &mut [u64], out: &mut [u8]) -> Result<usize, Error> {
    let (sects, total) = layout(book);
    let len = total as usize * BLOCK;
    let out = out.get_mut(..len).ok_or(Error::Small)?;
    if scratch.len() < scratch_len(book) {
        return Err(Error::Scratch);
    }
    out.fill(0);
    put_text(out, 0, 4, &MAGIC);
    put16(out, 4, VERSION);
    put16(out, 6, BLOCK as u16);
    put32(out, 8, total);
    for (i, s) in sects.iter().enumerate() {
        let at = TABLE_AT + TABLE_ENTRY * i;
        put32(out, at, s.first);
        put32(out, at + 4, s.count);
        put16(out, at + 8, s.rec);
        put16(out, at + 10, s.key);
        put8(out, at + 12, s.levels);
        put16(out, at + 14, s.per);
    }
    let mut rec = [0u8; BLOCK];
    for (si, s) in sects.iter().enumerate() {
        let n = order(book, si, scratch)?;
        let perm = scratch.get(..n).unwrap_or(&[]);
        let rs = s.rec as usize;
        let per = s.per as usize;
        let mut run = 0u32;
        for i in 0..s.count as usize {
            let r = rec.get_mut(..rs).unwrap_or(&mut []);
            record(book, si, i, perm, run, r);
            if si == S_ZONES {
                run += book.zones().get(i).map_or(0, |z| z.chans().len() as u32);
            } else if si == S_SITES {
                run = site_end(book, perm, run as usize) as u32;
            }
            let at = (s.first as usize + i / per) * BLOCK + (i % per) * rs;
            if let (Some(d), Some(src)) = (out.get_mut(at..at + rs), rec.get(..rs)) {
                d.copy_from_slice(src);
            }
        }
        // the index, root first
        let data = s.data_blocks();
        let (lv, nl) = index_levels(data, s.key as usize);
        let key = s.key as usize;
        let per_k = BLOCK / key.max(1);
        let mut at_block = s.first + data;
        for lvl in (0..nl).rev() {
            // entry j of level lvl+1 is data block j * per_k^lvl
            let blocks = lv.get(lvl).copied().unwrap_or(0);
            let entries = if lvl == 0 {
                data
            } else {
                lv.get(lvl - 1).copied().unwrap_or(0)
            };
            let stride = (per_k as u32).pow(lvl as u32);
            for j in 0..entries {
                let off = (s.first as usize + (j * stride) as usize) * BLOCK;
                let mut k = [0u8; 16];
                if let (Some(d), Some(src)) = (k.get_mut(..key), out.get(off..off + key)) {
                    d.copy_from_slice(src);
                }
                let dst =
                    (at_block as usize + j as usize / per_k) * BLOCK + (j as usize % per_k) * key;
                if let (Some(d), Some(src)) = (out.get_mut(dst..dst + key), k.get(..key)) {
                    d.copy_from_slice(src);
                }
            }
            at_block += blocks;
        }
    }
    let crc = crc32(0, out);
    put32(out, 12, crc);
    Ok(len)
}
