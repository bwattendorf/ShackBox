//! Version 2 of the map file: the same records, cut into tiles, at up to
//! four zoom levels, with an index and a CRC-32 per tile (docs/MAP_FORMAT.md).
//!
//! A version 1 file must be read whole: its CRC covers the file and every
//! record is walked on every redraw, which is fine for a few kilometres and
//! far too slow for a state. A version 2 file is opened by reading its
//! header and index only; drawing then reads just the tiles the window
//! touches, at the level that suits the window's scale, and checks each
//! tile's CRC before using it.
//!
//! The working memory is lent by the caller ([`TileReader::new`]): at least
//! [`MIN_WORK`] bytes, more is a bigger read-ahead (a tile that fits is read
//! from the card once). [`open_map`] and [`TileReader`] also take version 1
//! files, so a caller needs only this one path.

use crate::{
    crc32, draw_label, draw_line, fetch_into, open, overlaps, Error, Info, Item, Source,
    HEADER_LEN, MAGIC, MAX_RECORD, REC_LABEL, REC_LINE, V1_MAX_KIND, VERSION,
};
use aprs::map::View;

/// The tiled version.
pub const VERSION_TILED: u8 = 2;
/// Header length of a version 2 file.
pub const HEADER2_LEN: usize = 136;
/// Bytes of the header the header CRC covers (all but the CRC itself).
pub const HEADER2_CRC_AT: usize = 132;
/// Most zoom levels in a file.
pub const MAX_LEVELS: usize = 4;
/// Longest credit text.
pub const MAX_CREDIT: usize = 64;
/// Smallest and largest tile size, as a power of two in grid units.
pub const MIN_SHIFT: u8 = 8;
pub const MAX_SHIFT: u8 = 16;
/// Highest line kind in a version 2 file (4: coastline).
pub const V2_MAX_KIND: u8 = 4;
/// Bits allowed in a level's line-kind mask and label-kind mask.
pub const KINDS_MASK: u8 = 0x1F;
pub const LABELS_MASK: u8 = 0x3F;
/// Least working memory for [`TileReader`]: one record and a 256-byte
/// read-ahead.
pub const MIN_WORK: usize = MAX_RECORD + 256;
/// Bytes in one index entry: tile offset u32, tile CRC-32 u32.
pub const ENTRY_LEN: usize = 8;
/// The credit version 1 files are read with: they store none, and the
/// format says their data is OpenStreetMap's.
pub const OSM_CREDIT: &[u8] = b"(c) OpenStreetMap contributors";

/// Label kinds (the `kind` of [`Item::Label`]): 0 a place of no stated size
/// (version 1), 1 reserved (attribution proposal), 2 city, 3 town, 4
/// village, 5 hamlet.
pub const LABEL_PLACE: u8 = 0;
pub const LABEL_CITY: u8 = 2;
pub const LABEL_TOWN: u8 = 3;
pub const LABEL_VILLAGE: u8 = 4;
pub const LABEL_HAMLET: u8 = 5;

/// One zoom level.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Level {
    /// Used for windows of at least this many metres per pixel (level 0: 0).
    pub min_m_per_px: u32,
    /// A tile is `1 << shift` grid units on a side.
    pub shift: u8,
    /// Which line kinds the level holds (bit n = kind n). Information for the
    /// caller; the reader does not enforce it.
    pub kinds: u8,
    /// Which label kinds it holds (bit n = kind n). Information only.
    pub labels: u8,
}

/// An opened file of either version.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Map {
    pub version: u8,
    /// Bounds, grid step; for version 1 also the record count and payload.
    pub info: Info,
    pub levels: [Level; MAX_LEVELS],
    /// Levels in use (1 for version 1).
    pub nlevels: u8,
    /// The credit text (`credit_len` bytes; [`Map::credit`]).
    pub credit: [u8; MAX_CREDIT],
    pub credit_len: u8,
    /// Version 2: bytes of index and of tile data.
    pub index_len: u32,
    pub data_len: u32,
}

impl Map {
    /// The text to show with the map ("(c) OpenStreetMap contributors").
    pub fn credit(&self) -> &[u8] {
        self.credit
            .get(..usize::from(self.credit_len))
            .unwrap_or(&[])
    }

    /// Grid units across the area (east, north), at most 65535.
    pub fn units(&self) -> (u32, u32) {
        units(&self.info)
    }

    /// Tiles across and up at a level (1 x 1 for version 1).
    pub fn tiles(&self, level: usize) -> (u32, u32) {
        if self.version != VERSION_TILED {
            return (1, 1);
        }
        let shift = self.levels.get(level).map_or(MAX_SHIFT, |l| l.shift);
        let (ux, uy) = self.units();
        ((ux >> shift) + 1, (uy >> shift) + 1)
    }

    /// The level for a window of `m_per_px`: the coarsest whose threshold
    /// it reaches.
    pub fn level_for(&self, m_per_px: u32) -> usize {
        let n = usize::from(self.nlevels).min(MAX_LEVELS);
        self.levels
            .iter()
            .take(n)
            .rposition(|l| l.min_m_per_px <= m_per_px)
            .unwrap_or(0)
    }

    fn index_at(&self, level: usize) -> u32 {
        let mut at = HEADER2_LEN as u32;
        for l in 0..level {
            let (nx, ny) = self.tiles(l);
            at += (nx * ny + 1) * ENTRY_LEN as u32;
        }
        at
    }

    fn data_at(&self) -> u32 {
        HEADER2_LEN as u32 + self.index_len
    }
}

/// Grid units across the area for its bounds and step.
fn units(info: &Info) -> (u32, u32) {
    let step = i64::from(info.step_e6.max(1));
    let span = |lo: i32, hi: i32| -> u32 {
        let s = (i64::from(hi) - i64::from(lo)).max(0);
        ((s + step - 1) / step).min(65_535) as u32
    };
    (
        span(info.min_lon_e6, info.max_lon_e6),
        span(info.min_lat_e6, info.max_lat_e6),
    )
}

fn le32(b: &[u8], at: usize) -> Result<u32, Error> {
    let s = b.get(at..at + 4).ok_or(Error::Header)?;
    Ok(u32::from_le_bytes([s[0], s[1], s[2], s[3]]))
}

/// Open a map file of either version. Version 1 is checked as [`open`]
/// does (CRC over the whole file). Version 2: the header (its own CRC) and
/// the whole index (CRC, offsets in order and inside the data) are
/// checked; the tiles are checked as they are read.
pub fn open_map<S: Source>(src: &mut S) -> Result<Map, Error> {
    let mut h = [0u8; HEADER2_LEN];
    let size = src.len();
    if (size as usize) < 5 {
        return Err(Error::Short);
    }
    if src.read(0, &mut h[..5]) != 5 {
        return Err(Error::Short);
    }
    if h[0..4] != MAGIC {
        return Err(Error::Magic);
    }
    if h[4] == VERSION {
        let info = open(src)?;
        let mut credit = [0u8; MAX_CREDIT];
        credit[..OSM_CREDIT.len()].copy_from_slice(OSM_CREDIT);
        let level = Level {
            min_m_per_px: 0,
            shift: MAX_SHIFT,
            kinds: 0x0F,
            labels: 0x01,
        };
        return Ok(Map {
            version: VERSION,
            info,
            levels: [level, Level::default(), Level::default(), Level::default()],
            nlevels: 1,
            credit,
            credit_len: OSM_CREDIT.len() as u8,
            index_len: 0,
            data_len: 0,
        });
    }
    if h[4] != VERSION_TILED {
        return Err(Error::Version);
    }
    if (size as usize) < HEADER2_LEN {
        return Err(Error::Short);
    }
    if src.read(0, &mut h) != HEADER2_LEN {
        return Err(Error::Short);
    }
    if le32(&h, HEADER2_CRC_AT)? != crc32(0, h.get(..HEADER2_CRC_AT).ok_or(Error::Header)?) {
        return Err(Error::Crc);
    }
    let nlevels = h[5];
    let credit_len = h[6];
    if !(1..=MAX_LEVELS as u8).contains(&nlevels)
        || credit_len == 0
        || usize::from(credit_len) > MAX_CREDIT
        || h[7] != 0
    {
        return Err(Error::Header);
    }
    let info = Info {
        min_lat_e6: le32(&h, 8)? as i32,
        min_lon_e6: le32(&h, 12)? as i32,
        max_lat_e6: le32(&h, 16)? as i32,
        max_lon_e6: le32(&h, 20)? as i32,
        step_e6: le32(&h, 24)?,
        records: 0,
        payload_len: 0,
    };
    let data_len = le32(&h, 28)?;
    let ok_lat = |v: i32| v.unsigned_abs() <= 90_000_000;
    let ok_lon = |v: i32| v.unsigned_abs() <= 180_000_000;
    if !ok_lat(info.min_lat_e6)
        || !ok_lat(info.max_lat_e6)
        || !ok_lon(info.min_lon_e6)
        || !ok_lon(info.max_lon_e6)
        || info.min_lat_e6 >= info.max_lat_e6
        || info.min_lon_e6 >= info.max_lon_e6
        || !(1..=100_000).contains(&info.step_e6)
    {
        return Err(Error::Header);
    }
    let mut levels = [Level::default(); MAX_LEVELS];
    for (i, l) in levels.iter_mut().enumerate() {
        let at = 32 + i * 8;
        let e = h.get(at..at + 8).ok_or(Error::Header)?;
        let lv = Level {
            min_m_per_px: le32(e, 0)?,
            shift: e[4],
            kinds: e[5],
            labels: e[6],
        };
        if i >= usize::from(nlevels) {
            if e.iter().any(|&b| b != 0) {
                return Err(Error::Header);
            }
            continue;
        }
        if e[7] != 0
            || !(MIN_SHIFT..=MAX_SHIFT).contains(&lv.shift)
            || lv.kinds & !KINDS_MASK != 0
            || lv.labels & !LABELS_MASK != 0
        {
            return Err(Error::Header);
        }
        *l = lv;
    }
    if levels[0].min_m_per_px != 0 {
        return Err(Error::Header);
    }
    for w in levels.windows(2).take(usize::from(nlevels) - 1) {
        if w[1].min_m_per_px <= w[0].min_m_per_px || w[1].shift < w[0].shift {
            return Err(Error::Header);
        }
    }
    let mut credit = [0u8; MAX_CREDIT];
    credit.copy_from_slice(h.get(64..64 + MAX_CREDIT).ok_or(Error::Header)?);
    let (text, pad) = credit.split_at(usize::from(credit_len));
    if text.iter().any(|b| !(0x20..0x7F).contains(b)) || pad.iter().any(|&b| b != 0) {
        return Err(Error::Header);
    }
    let index_crc = le32(&h, 128)?;
    let mut map = Map {
        version: VERSION_TILED,
        info,
        levels,
        nlevels,
        credit,
        credit_len,
        index_len: 0,
        data_len,
    };
    let mut index_len = 0u64;
    for l in 0..usize::from(nlevels) {
        let (nx, ny) = map.tiles(l);
        index_len += (u64::from(nx) * u64::from(ny) + 1) * ENTRY_LEN as u64;
    }
    let want = HEADER2_LEN as u64 + index_len + u64::from(data_len);
    if u64::from(size) < want {
        return Err(Error::Short);
    }
    if u64::from(size) != want {
        return Err(Error::Header);
    }
    map.index_len = index_len as u32;
    // The index: its CRC, and offsets that start at 0, never go back, end
    // at the data's length at the last sentinel; each level's first entry
    // continues from the level before; an empty tile and every sentinel
    // have CRC 0.
    let mut crc = 0u32;
    let mut buf = [0u8; 256];
    let mut at = HEADER2_LEN as u32;
    let mut prev_off = 0u32;
    let mut pending: Option<u32> = None; // the CRC of the entry before
    for l in 0..usize::from(nlevels) {
        let (nx, ny) = map.tiles(l);
        let n = nx * ny + 1;
        let mut i = 0u32;
        while i < n {
            let k = (n - i).min((buf.len() / ENTRY_LEN) as u32);
            let bytes = k as usize * ENTRY_LEN;
            let chunk = buf.get_mut(..bytes).ok_or(Error::Header)?;
            if src.read(at, chunk) != bytes {
                return Err(Error::Short);
            }
            crc = crc32(crc, chunk);
            for e in chunk.chunks_exact(ENTRY_LEN) {
                let off = le32(e, 0)?;
                let c = le32(e, 4)?;
                if off < prev_off || off > data_len {
                    return Err(Error::Header);
                }
                if let Some(pc) = pending {
                    if off == prev_off && pc != 0 {
                        return Err(Error::Header);
                    }
                }
                prev_off = off;
                pending = Some(c);
            }
            i += k;
            at += bytes as u32;
        }
        if pending != Some(0) {
            return Err(Error::Header);
        }
        // The level's sentinel carries CRC 0. The next level's first entry
        // is compared with it for order only (a sentinel is not a tile).
        pending = None;
    }
    if prev_off != data_len {
        return Err(Error::Header);
    }
    if crc != index_crc {
        return Err(Error::Crc);
    }
    // Each level must start where the one before ended (no gap or overlap):
    // with offsets never going back, that means every level's first entry
    // equals the previous sentinel, and the first level starts at 0.
    let mut e = [0u8; ENTRY_LEN];
    let mut expect = 0u32;
    for l in 0..usize::from(nlevels) {
        let first = map.index_at(l);
        if src.read(first, &mut e) != ENTRY_LEN {
            return Err(Error::Short);
        }
        if le32(&e, 0)? != expect {
            return Err(Error::Header);
        }
        let (nx, ny) = map.tiles(l);
        if src.read(first + nx * ny * ENTRY_LEN as u32, &mut e) != ENTRY_LEN {
            return Err(Error::Short);
        }
        expect = le32(&e, 0)?;
    }
    Ok(map)
}

/// What one draw did.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Stats {
    /// The level drawn.
    pub level: u8,
    /// Tiles that had data and were read.
    pub tiles: u32,
    /// Bytes of tile data checked and walked.
    pub bytes: u32,
    /// Calls to the source's `read`.
    pub reads: u32,
}

/// A run of records: where, and the highest line kind allowed.
#[derive(Clone, Copy)]
struct Span {
    start: u32,
    end: u32,
    max_kind: u8,
}

/// Reads and draws map files with memory the caller lends.
pub struct TileReader<'a> {
    rec: &'a mut [u8],
    chunk: &'a mut [u8],
    chunk_at: u32,
    chunk_len: usize,
}

struct Counting<'s, S: Source> {
    src: &'s mut S,
    reads: u32,
}

impl<S: Source> Source for Counting<'_, S> {
    fn len(&self) -> u32 {
        self.src.len()
    }
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> usize {
        self.reads = self.reads.saturating_add(1);
        self.src.read(offset, buf)
    }
}

impl<'a> TileReader<'a> {
    /// Use `work` (at least [`MIN_WORK`] bytes; `None` if smaller). The
    /// first 1024 bytes hold one record, the rest is the read-ahead.
    pub fn new(work: &'a mut [u8]) -> Option<TileReader<'a>> {
        if work.len() < MIN_WORK {
            return None;
        }
        let (rec, chunk) = work.split_at_mut(MAX_RECORD);
        Some(TileReader {
            rec,
            chunk,
            chunk_at: 0,
            chunk_len: 0,
        })
    }

    fn fetch<S: Source>(&mut self, src: &mut S, at: u32, len: usize) -> Result<(), Error> {
        let dst = self.rec.get_mut(..len).ok_or(Error::Record)?;
        fetch_into(
            self.chunk,
            &mut self.chunk_at,
            &mut self.chunk_len,
            src,
            at,
            dst,
        )
    }

    /// CRC-32 of `len` bytes at `at`, read through the read-ahead (so a tile
    /// that fits is still there for the walk that follows).
    fn crc_of<S: Source>(&mut self, src: &mut S, at: u32, len: u32) -> Result<u32, Error> {
        let mut crc = 0u32;
        let mut done = 0u32;
        while done < len {
            let pos = at.checked_add(done).ok_or(Error::Record)?;
            let inside = pos >= self.chunk_at && ((pos - self.chunk_at) as usize) < self.chunk_len;
            if !inside {
                self.chunk_at = pos;
                self.chunk_len = src.read(pos, self.chunk).min(self.chunk.len());
                if self.chunk_len == 0 {
                    return Err(Error::Short);
                }
            }
            let from = (pos - self.chunk_at) as usize;
            let n = (self.chunk_len - from).min((len - done) as usize);
            crc = crc32(crc, self.chunk.get(from..from + n).ok_or(Error::Short)?);
            done += n as u32;
        }
        Ok(crc)
    }

    /// Walk the records in `span`; with a view, draw them. The number of
    /// records.
    fn walk<S: Source, F: FnMut(Item)>(
        &mut self,
        src: &mut S,
        info: &Info,
        span: Span,
        view: Option<&View>,
        out: &mut F,
    ) -> Result<u32, Error> {
        let Span {
            start,
            end,
            max_kind,
        } = span;
        let wh = view.map(|v| (v, i64::from(v.width) - 1, i64::from(v.height) - 1));
        let mut at = start;
        let mut seen = 0u32;
        while at < end {
            if end - at < 3 {
                return Err(Error::Record);
            }
            self.fetch(src, at, 3)?;
            let (ty, len) = (
                self.rec[0],
                usize::from(u16::from_le_bytes([self.rec[1], self.rec[2]])),
            );
            if len > MAX_RECORD || u64::from(at) + 3 + len as u64 > u64::from(end) {
                return Err(Error::Record);
            }
            self.fetch(src, at + 3, len)?;
            let p = self.rec.get(..len).ok_or(Error::Record)?;
            match ty {
                REC_LINE => draw_line(p, info, wh, max_kind, out)?,
                REC_LABEL => draw_label(p, info, view, out)?,
                _ => {}
            }
            at += 3 + len as u32;
            seen += 1;
        }
        Ok(seen)
    }

    /// The (offset, end) of tile `idx` at `level`, relative to the data.
    fn tile_span<S: Source>(
        &mut self,
        src: &mut S,
        map: &Map,
        level: usize,
        idx: u32,
    ) -> Result<(u32, u32, u32), Error> {
        let at = map.index_at(level) + idx * ENTRY_LEN as u32;
        self.fetch(src, at, 2 * ENTRY_LEN)?;
        let e = self.rec.get(..2 * ENTRY_LEN).ok_or(Error::Record)?;
        let (off, crc, end) = (le32(e, 0)?, le32(e, 4)?, le32(e, 8)?);
        if off > end || end > map.data_len {
            return Err(Error::Record);
        }
        Ok((off, end, crc))
    }

    /// Check one tile's CRC, then walk (and with a view draw) it.
    fn tile<S: Source, F: FnMut(Item)>(
        &mut self,
        src: &mut S,
        map: &Map,
        (level, idx): (usize, u32),
        view: Option<&View>,
        stats: &mut Stats,
        out: &mut F,
    ) -> Result<(), Error> {
        let (off, end, want) = self.tile_span(src, map, level, idx)?;
        if off == end {
            return Ok(());
        }
        let base = map.data_at();
        let (a, b) = (
            base.checked_add(off).ok_or(Error::Record)?,
            base.checked_add(end).ok_or(Error::Record)?,
        );
        if self.crc_of(src, a, b - a)? != want {
            return Err(Error::Crc);
        }
        self.walk(
            src,
            &map.info,
            Span {
                start: a,
                end: b,
                max_kind: V2_MAX_KIND,
            },
            view,
            out,
        )?;
        stats.tiles += 1;
        stats.bytes += b - a;
        Ok(())
    }

    /// Draw `map` through `view`: each visible line piece and label goes to
    /// `out`, as [`crate::Drawer::draw`] does. Version 2 reads only the
    /// tiles of the level for the window's scale that the window touches,
    /// and refuses a tile whose CRC does not match ([`Error::Crc`]).
    pub fn draw<S: Source, F: FnMut(Item)>(
        &mut self,
        src: &mut S,
        map: &Map,
        view: &View,
        mut out: F,
    ) -> Result<Stats, Error> {
        // The read-ahead belongs to this call's source only.
        self.chunk_len = 0;
        let mut src = Counting { src, reads: 0 };
        let mut stats = Stats::default();
        if !overlaps(&map.info, view) {
            return Ok(stats);
        }
        if map.version != VERSION_TILED {
            let end = HEADER_LEN as u32 + map.info.payload_len;
            let n = self.walk(
                &mut src,
                &map.info,
                Span {
                    start: HEADER_LEN as u32,
                    end,
                    max_kind: V1_MAX_KIND,
                },
                Some(view),
                &mut out,
            )?;
            if n != map.info.records {
                return Err(Error::Record);
            }
            stats.tiles = 1;
            stats.bytes = map.info.payload_len;
            stats.reads = src.reads;
            return Ok(stats);
        }
        let level = map.level_for(view.m_per_px);
        stats.level = level as u8;
        let shift = map.levels.get(level).map_or(MAX_SHIFT, |l| l.shift);
        let (nx, ny) = map.tiles(level);
        let (x0, y0, x1, y1) = grid_window(map, view);
        let (tx0, tx1) = ((x0 >> shift).min(nx - 1), (x1 >> shift).min(nx - 1));
        let (ty0, ty1) = ((y0 >> shift).min(ny - 1), (y1 >> shift).min(ny - 1));
        for ty in ty0..=ty1 {
            for tx in tx0..=tx1 {
                self.tile(
                    &mut src,
                    map,
                    (level, ty * nx + tx),
                    Some(view),
                    &mut stats,
                    &mut out,
                )?;
            }
        }
        stats.reads = src.reads;
        Ok(stats)
    }

    /// Check every tile of a version 2 file (CRC and every record), as a
    /// first-time check of a new card file; version 1 files were checked
    /// whole by [`open_map`]. Reads the whole file.
    pub fn verify<S: Source>(&mut self, src: &mut S, map: &Map) -> Result<Stats, Error> {
        self.chunk_len = 0;
        let mut stats = Stats::default();
        let mut none = |_: Item| {};
        if map.version != VERSION_TILED {
            let end = HEADER_LEN as u32 + map.info.payload_len;
            let n = self.walk(
                src,
                &map.info,
                Span {
                    start: HEADER_LEN as u32,
                    end,
                    max_kind: V1_MAX_KIND,
                },
                None,
                &mut none,
            )?;
            if n != map.info.records {
                return Err(Error::Record);
            }
            return Ok(stats);
        }
        for level in 0..usize::from(map.nlevels) {
            let (nx, ny) = map.tiles(level);
            for idx in 0..nx * ny {
                self.tile(src, map, (level, idx), None, &mut stats, &mut none)?;
            }
        }
        Ok(stats)
    }
}

/// The window as grid units (x0, y0, x1, y1), widened by one unit and
/// clamped to the area. A window across the date line gets the whole area.
fn grid_window(map: &Map, view: &View) -> (u32, u32, u32, u32) {
    let (ux, uy) = map.units();
    let (lat_a, lon_a) = view.from_screen(0, 0);
    let (lat_b, lon_b) = view.from_screen(
        (view.width as i32 - 1).clamp(0, 32_767) as i16,
        (view.height as i32 - 1).clamp(0, 32_767) as i16,
    );
    let (lon_lo, lon_hi) = (i64::from(lon_a.min(lon_b)), i64::from(lon_a.max(lon_b)));
    let (lat_lo, lat_hi) = (i64::from(lat_a.min(lat_b)), i64::from(lat_a.max(lat_b)));
    if lon_hi - lon_lo > 180_000_000 {
        return (0, 0, ux, uy);
    }
    let step = i64::from(map.info.step_e6.max(1));
    let g = |v: i64, min: i32, max: u32, up: bool| -> u32 {
        let d = v - i64::from(min);
        let q = if up {
            d.div_euclid(step) + 2
        } else {
            d.div_euclid(step) - 1
        };
        q.clamp(0, i64::from(max)) as u32
    };
    (
        g(lon_lo, map.info.min_lon_e6, ux, false),
        g(lat_lo, map.info.min_lat_e6, uy, false),
        g(lon_hi, map.info.min_lon_e6, ux, true),
        g(lat_hi, map.info.min_lat_e6, uy, true),
    )
}
