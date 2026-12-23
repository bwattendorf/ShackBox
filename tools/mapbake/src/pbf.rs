//! Reads OpenStreetMap .osm.pbf extracts (the files regional extract
//! services offer) for the baker. A port of our own web/osmpbf.js (MIT),
//! which was written from the OpenStreetMap wiki's "PBF Format" page (see
//! docs/PROVENANCE.md); zlib blocks are inflated with the miniz_oxide crate
//! (MIT / Zlib / Apache-2.0).
//!
//! The file is read twice, block by block, so a whole state need not fit in
//! memory: first the ways the baker keeps (and the node ids they need), then
//! only those nodes' positions, plus the place names. Relations and
//! changesets are skipped. A bad or cut file is an `Err` with a reason.

use crate::{Osm, Way};
use std::collections::HashSet;
use std::io::Read;
use std::path::Path;

const MAX_HEADER: usize = 64 * 1024;
const MAX_BLOB: usize = 32 * 1024 * 1024;
const MAX_BLOB_STORED: usize = MAX_BLOB + 64 * 1024;
const KNOWN: [&str; 2] = ["OsmSchema-V0.6", "DenseNodes"];

fn fail<T>(m: &str) -> Result<T, String> {
    Err(format!("pbf: {m}"))
}

/// A protobuf reader over one message.
struct Cur<'a> {
    b: &'a [u8],
    p: usize,
    field: u64,
    wire: u64,
    val: u64,
    vs: usize,
    ve: usize,
}

impl<'a> Cur<'a> {
    fn new(b: &'a [u8]) -> Self {
        Cur {
            b,
            p: 0,
            field: 0,
            wire: 0,
            val: 0,
            vs: 0,
            ve: 0,
        }
    }
    fn varint(&mut self) -> Result<u64, String> {
        let mut v = 0u64;
        for i in 0..10 {
            let Some(&c) = self.b.get(self.p) else {
                return fail("cut short (varint)");
            };
            self.p += 1;
            v |= u64::from(c & 0x7F) << (7 * i);
            if c < 0x80 {
                return Ok(v);
            }
        }
        fail("varint too long")
    }
    fn skip(&mut self, n: usize) -> Result<(), String> {
        if n > self.b.len().saturating_sub(self.p) {
            return fail("cut short");
        }
        self.p += n;
        Ok(())
    }
    /// The next field, or `false` at the end.
    fn next(&mut self) -> Result<bool, String> {
        if self.p >= self.b.len() {
            return Ok(false);
        }
        let key = self.varint()?;
        self.field = key >> 3;
        self.wire = key & 7;
        if self.field == 0 {
            return fail("field number 0");
        }
        match self.wire {
            0 => self.val = self.varint()?,
            1 => self.skip(8)?,
            2 => {
                let n = self.varint()?;
                let n = usize::try_from(n).map_err(|_| "pbf: length too big".to_string())?;
                if n > self.b.len().saturating_sub(self.p) {
                    return fail(&format!("cut short (field {})", self.field));
                }
                self.vs = self.p;
                self.ve = self.p + n;
                self.p += n;
            }
            5 => self.skip(4)?,
            w => return fail(&format!("wire type {w} not allowed")),
        }
        Ok(true)
    }
    fn bytes(&self) -> &'a [u8] {
        self.b.get(self.vs..self.ve).unwrap_or(&[])
    }
}

fn unzig(n: u64) -> i64 {
    ((n >> 1) as i64) ^ -((n & 1) as i64)
}

fn packed(c: &Cur, signed: bool, out: &mut Vec<i64>) -> Result<(), String> {
    let conv = |v: u64| if signed { unzig(v) } else { v as i64 };
    match c.wire {
        2 => {
            let mut s = Cur::new(c.bytes());
            while s.p < s.b.len() {
                let v = s.varint()?;
                out.push(conv(v));
            }
        }
        0 => out.push(conv(c.val)),
        _ => return fail(&format!("field {} has the wrong wire type", c.field)),
    }
    Ok(())
}

/// Reads file blocks: (type, decoded data).
struct Blocks<R: Read> {
    r: R,
}

impl<R: Read> Blocks<R> {
    /// `Ok(None)` at a clean end of file.
    fn next(&mut self) -> Result<Option<(String, Vec<u8>)>, String> {
        let mut len = [0u8; 4];
        let mut got = 0;
        while got < 4 {
            let n = self
                .r
                .read(&mut len[got..])
                .map_err(|e| format!("pbf: {e}"))?;
            if n == 0 {
                return if got == 0 {
                    Ok(None)
                } else {
                    fail("cut short (block length)")
                };
            }
            got += n;
        }
        let hl = u32::from_be_bytes(len) as usize;
        if hl == 0 || hl > MAX_HEADER {
            return fail(&format!("bad block header length {hl}"));
        }
        let mut hb = vec![0u8; hl];
        self.r
            .read_exact(&mut hb)
            .map_err(|_| "pbf: cut short (block header)".to_string())?;
        let (mut ty, mut size) = (None, None);
        let mut c = Cur::new(&hb);
        while c.next()? {
            if c.field == 1 && c.wire == 2 {
                ty = Some(String::from_utf8_lossy(c.bytes()).into_owned());
            } else if c.field == 3 && c.wire == 0 {
                size = Some(c.val);
            }
        }
        let (Some(ty), Some(size)) = (ty, size) else {
            return fail("block header without type or size");
        };
        let size = usize::try_from(size).unwrap_or(usize::MAX);
        if size > MAX_BLOB_STORED {
            return fail(&format!("block of {size} bytes is over the format's limit"));
        }
        let mut bb = vec![0u8; size];
        self.r
            .read_exact(&mut bb)
            .map_err(|_| "pbf: cut short (block)".to_string())?;
        let mut b = Cur::new(&bb);
        let (mut raw, mut z, mut raw_size, mut other) = (None, None, None, 0u64);
        while b.next()? {
            match (b.field, b.wire) {
                (1, 2) => raw = Some((b.vs, b.ve)),
                (2, 0) => raw_size = Some(b.val),
                (3, 2) => z = Some((b.vs, b.ve)),
                (4..=7, _) => other = b.field,
                _ => {}
            }
        }
        let data = if let Some((s, e)) = raw {
            bb.get(s..e).unwrap_or(&[]).to_vec()
        } else if let Some((s, e)) = z {
            let Some(want) = raw_size else {
                return fail("zlib block without its size");
            };
            let want = usize::try_from(want).unwrap_or(usize::MAX);
            if want > MAX_BLOB {
                return fail("block bigger than the format allows");
            }
            let out = miniz_oxide::inflate::decompress_to_vec_zlib_with_limit(
                bb.get(s..e).unwrap_or(&[]),
                want,
            )
            .map_err(|_| "pbf: bad zlib data".to_string())?;
            if out.len() != want {
                return fail("block not the size it says");
            }
            out
        } else if other != 0 {
            let name = ["", "", "", "", "lzma", "bzip2", "lz4", "zstd"]
                .get(other as usize)
                .copied()
                .unwrap_or("?");
            return fail(&format!(
                "block compression {name} is not supported: use a zlib-compressed file"
            ));
        } else {
            return fail("block without data");
        };
        Ok(Some((ty, data)))
    }
}

fn header(data: &[u8]) -> Result<(), String> {
    let mut c = Cur::new(data);
    while c.next()? {
        if c.field == 4 && c.wire == 2 {
            let f = String::from_utf8_lossy(c.bytes()).into_owned();
            if !KNOWN.contains(&f.as_str()) {
                return fail(&format!(
                    "file needs a feature this tool does not handle: {f}"
                ));
            }
        }
    }
    Ok(())
}

type Tags = Vec<(String, String)>;

/// What a pass wants from each block.
trait Want {
    fn nodes(&self) -> bool;
    fn ways(&self) -> bool;
    fn node(&mut self, id: i64, lat_n: i64, lon_n: i64, tags: Option<Tags>);
    fn way(&mut self, tags: Tags, refs: Vec<i64>);
}

fn primitive(data: &[u8], want: &mut dyn Want) -> Result<(), String> {
    let mut c = Cur::new(data);
    let (mut st, mut groups, mut gran, mut lat_off, mut lon_off) =
        (None, Vec::new(), 100i64, 0i64, 0i64);
    while c.next()? {
        match (c.field, c.wire) {
            (1, 2) => st = Some(c.bytes()),
            (2, 2) => groups.push(c.bytes()),
            (17, 0) => gran = c.val as i64,
            (19, 0) => lat_off = c.val as i64,
            (20, 0) => lon_off = c.val as i64,
            _ => {}
        }
    }
    if !(1..=1_000_000_000).contains(&gran) {
        return fail("bad granularity");
    }
    let Some(st) = st else {
        return fail("block without a string table");
    };
    let mut strings: Vec<&[u8]> = Vec::new();
    let mut sc = Cur::new(st);
    while sc.next()? {
        if sc.field == 1 && sc.wire == 2 {
            strings.push(sc.bytes());
        }
    }
    let s = |i: i64| -> Result<String, String> {
        let b = usize::try_from(i)
            .ok()
            .and_then(|i| strings.get(i))
            .ok_or_else(|| "pbf: string index out of range".to_string())?;
        Ok(String::from_utf8_lossy(b).into_owned())
    };
    let coord = |off: i64, raw: i64| -> Result<i64, String> {
        let n = gran
            .checked_mul(raw)
            .and_then(|v| v.checked_add(off))
            .ok_or_else(|| "pbf: coordinate out of range".to_string())?;
        if n.abs() > 181_000_000_000 {
            return fail("coordinate out of range");
        }
        Ok(n)
    };
    let tag_list = |keys: &[i64], vals: &[i64]| -> Result<Tags, String> {
        if keys.len() != vals.len() {
            return fail("keys and values differ in number");
        }
        keys.iter()
            .zip(vals)
            .map(|(&k, &v)| Ok((s(k)?, s(v)?)))
            .collect()
    };
    for g in groups {
        let mut gc = Cur::new(g);
        while gc.next()? {
            if gc.wire != 2 {
                continue;
            }
            let mut m = Cur::new(gc.bytes());
            match gc.field {
                2 if want.nodes() => {
                    let (mut ids, mut lats, mut lons, mut kv) =
                        (Vec::new(), Vec::new(), Vec::new(), Vec::new());
                    while m.next()? {
                        match m.field {
                            1 => packed(&m, true, &mut ids)?,
                            8 => packed(&m, true, &mut lats)?,
                            9 => packed(&m, true, &mut lons)?,
                            10 => packed(&m, false, &mut kv)?,
                            _ => {}
                        }
                    }
                    if lats.len() != ids.len() || lons.len() != ids.len() {
                        return fail("dense nodes: lengths differ");
                    }
                    let (mut id, mut la, mut lo, mut k) = (0i64, 0i64, 0i64, 0usize);
                    for ((&di, &dla), &dlo) in ids.iter().zip(&lats).zip(&lons) {
                        id = id.wrapping_add(di);
                        la = la.wrapping_add(dla);
                        lo = lo.wrapping_add(dlo);
                        let mut tags: Option<Tags> = None;
                        if !kv.is_empty() {
                            while let Some(&key) = kv.get(k).filter(|&&v| v != 0) {
                                let Some(&val) = kv.get(k + 1) else {
                                    return fail("dense nodes: odd tag list");
                                };
                                tags.get_or_insert_with(Vec::new).push((s(key)?, s(val)?));
                                k += 2;
                            }
                            k += 1;
                        }
                        want.node(id, coord(lat_off, la)?, coord(lon_off, lo)?, tags);
                    }
                }
                1 if want.nodes() => {
                    let (mut id, mut lat, mut lon, mut keys, mut vals) =
                        (None, None, None, Vec::new(), Vec::new());
                    while m.next()? {
                        match (m.field, m.wire) {
                            (1, 0) => id = Some(unzig(m.val)),
                            (8, 0) => lat = Some(unzig(m.val)),
                            (9, 0) => lon = Some(unzig(m.val)),
                            (2, _) => packed(&m, false, &mut keys)?,
                            (3, _) => packed(&m, false, &mut vals)?,
                            _ => {}
                        }
                    }
                    let (Some(id), Some(lat), Some(lon)) = (id, lat, lon) else {
                        return fail("node without id or position");
                    };
                    let t = tag_list(&keys, &vals)?;
                    want.node(
                        id,
                        coord(lat_off, lat)?,
                        coord(lon_off, lon)?,
                        if t.is_empty() { None } else { Some(t) },
                    );
                }
                3 if want.ways() => {
                    let (mut id, mut keys, mut vals, mut refs) =
                        (None, Vec::new(), Vec::new(), Vec::new());
                    while m.next()? {
                        match m.field {
                            1 if m.wire == 0 => id = Some(m.val),
                            2 => packed(&m, false, &mut keys)?,
                            3 => packed(&m, false, &mut vals)?,
                            8 => {
                                if m.wire != 0 && m.wire != 2 {
                                    return fail("way refs have the wrong wire type");
                                }
                                packed(&m, true, &mut refs)?;
                            }
                            _ => {}
                        }
                    }
                    if id.is_none() {
                        return fail("way without id");
                    }
                    let mut r = 0i64;
                    let refs = refs
                        .into_iter()
                        .map(|d| {
                            r = r.wrapping_add(d);
                            r
                        })
                        .collect();
                    want.way(tag_list(&keys, &vals)?, refs);
                }
                _ => {}
            }
        }
    }
    Ok(())
}

fn pass<R: Read>(r: R, want: &mut dyn Want) -> Result<(), String> {
    let mut b = Blocks { r };
    let mut seen_header = false;
    while let Some((ty, data)) = b.next()? {
        match ty.as_str() {
            "OSMHeader" => {
                header(&data)?;
                seen_header = true;
            }
            "OSMData" => {
                if !seen_header {
                    return fail("data before the header");
                }
                primitive(&data, want)?;
            }
            _ => {}
        }
    }
    if !seen_header {
        return fail("no header block");
    }
    Ok(())
}

struct WaysPass<'o> {
    osm: &'o mut Osm,
    need: HashSet<i64>,
}

impl Want for WaysPass<'_> {
    fn nodes(&self) -> bool {
        false
    }
    fn ways(&self) -> bool {
        true
    }
    fn node(&mut self, _: i64, _: i64, _: i64, _: Option<Tags>) {}
    fn way(&mut self, tags: Tags, refs: Vec<i64>) {
        if crate::tiled::keeps(&tags) {
            self.need.extend(refs.iter().copied());
            self.osm.ways.push(Way { nodes: refs, tags });
        }
    }
}

struct NodesPass<'o> {
    osm: &'o mut Osm,
    need: HashSet<i64>,
}

impl Want for NodesPass<'_> {
    fn nodes(&self) -> bool {
        true
    }
    fn ways(&self) -> bool {
        false
    }
    fn node(&mut self, id: i64, lat_n: i64, lon_n: i64, tags: Option<Tags>) {
        let (lat, lon) = (lat_n as f64 / 1e9, lon_n as f64 / 1e9);
        if self.need.contains(&id) {
            self.osm.nodes.insert(id, (lat, lon));
        }
        if let Some(t) = tags {
            self.osm.finish_node(lat, lon, &t);
        }
    }
    fn way(&mut self, _: Tags, _: Vec<i64>) {}
}

impl Osm {
    /// Read an .osm.pbf from two readers over the same bytes (the file is
    /// read twice). Only the ways the baker keeps and their nodes are held.
    pub fn from_pbf_readers<A: Read, B: Read>(first: A, second: B) -> Result<Osm, String> {
        let mut osm = Osm::default();
        let mut w = WaysPass {
            osm: &mut osm,
            need: HashSet::new(),
        };
        pass(first, &mut w)?;
        let need = w.need;
        let mut n = NodesPass {
            osm: &mut osm,
            need,
        };
        pass(second, &mut n)?;
        Ok(osm)
    }

    /// Read an .osm.pbf held in memory.
    pub fn from_pbf(bytes: &[u8]) -> Result<Osm, String> {
        Osm::from_pbf_readers(bytes, bytes)
    }

    /// Read an .osm.pbf file (opened twice, read block by block).
    pub fn from_pbf_file(path: &Path) -> Result<Osm, String> {
        let open = || {
            std::fs::File::open(path)
                .map(std::io::BufReader::new)
                .map_err(|e| format!("{}: {e}", path.display()))
        };
        Osm::from_pbf_readers(open()?, open()?)
    }
}
