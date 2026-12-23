//! Reader for the baked map files (format: docs/MAP_FORMAT.md).
//!
//! A file is read in chunks through a `Source` (the SD card), checked with a
//! CRC-32 once when opened, and drawn by walking its records and handing the
//! visible pieces of each line to a callback, already in screen pixels and
//! clipped to the window. No allocation; the only memory is the `Drawer`.
//! A bad or cut file is an `Error`, never a panic.
#![cfg_attr(not(test), no_std)]

use aprs::map::View;

pub mod tiles;
pub use tiles::{open_map, Level, Map, TileReader};

pub const MAGIC: [u8; 4] = *b"O7MP";
pub const VERSION: u8 = 1;
pub const HEADER_LEN: usize = 36;
pub const TRAILER_LEN: usize = 4;
/// Longest record payload the reader accepts.
pub const MAX_RECORD: usize = 1024;
/// Most points a line record may hold (the baking tool splits longer ones).
pub const MAX_POINTS: usize = 250;
/// Most bytes of text in a label.
pub const MAX_LABEL: usize = 32;

pub const REC_LINE: u8 = 1;
pub const REC_LABEL: u8 = 2;

/// What a line is, which sets how it is drawn.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Kind {
    RoadMinor,
    RoadMajor,
    Highway,
    Water,
    /// Sea coast (OpenStreetMap natural=coastline), land on the left of the
    /// line's direction. Version 2 files only.
    Coastline,
}

impl Kind {
    pub fn from_code(c: u8) -> Option<Kind> {
        match c {
            0 => Some(Kind::RoadMinor),
            1 => Some(Kind::RoadMajor),
            2 => Some(Kind::Highway),
            3 => Some(Kind::Water),
            4 => Some(Kind::Coastline),
            _ => None,
        }
    }
    pub fn code(self) -> u8 {
        match self {
            Kind::RoadMinor => 0,
            Kind::RoadMajor => 1,
            Kind::Highway => 2,
            Kind::Water => 3,
            Kind::Coastline => 4,
        }
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Error {
    /// The file ends before the header, or before its stated length.
    Short,
    /// Not a map file.
    Magic,
    /// A version this reader does not know.
    Version,
    /// A header field that makes no sense.
    Header,
    /// The checksum does not match.
    Crc,
    /// A record that runs past the payload, is too long or is malformed.
    Record,
}

/// Where the bytes come from.
pub trait Source {
    /// Total size in bytes.
    fn len(&self) -> u32;
    fn is_empty(&self) -> bool {
        self.len() == 0
    }
    /// Read up to `buf.len()` bytes at `offset`; the count read (less than
    /// asked only at the end of the file or on an error).
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> usize;
}

/// A file held in memory (tests, and maps linked into the firmware).
pub struct SliceSource<'a>(pub &'a [u8]);

impl Source for SliceSource<'_> {
    fn len(&self) -> u32 {
        self.0.len() as u32
    }
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> usize {
        let Some(rest) = self.0.get(offset as usize..) else {
            return 0;
        };
        let n = rest.len().min(buf.len());
        buf[..n].copy_from_slice(&rest[..n]);
        n
    }
}

/// What the header says.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Info {
    pub min_lat_e6: i32,
    pub min_lon_e6: i32,
    pub max_lat_e6: i32,
    pub max_lon_e6: i32,
    /// Microdegrees per grid unit, both axes.
    pub step_e6: u32,
    pub records: u32,
    pub payload_len: u32,
}

impl Info {
    /// Is the position inside the file's area?
    pub fn covers(&self, lat_e6: i32, lon_e6: i32) -> bool {
        (self.min_lat_e6..=self.max_lat_e6).contains(&lat_e6)
            && (self.min_lon_e6..=self.max_lon_e6).contains(&lon_e6)
    }

    /// Area in square microdegrees (to compare files, not to measure).
    pub fn area(&self) -> u64 {
        (i64::from(self.max_lat_e6) - i64::from(self.min_lat_e6)) as u64
            * (i64::from(self.max_lon_e6) - i64::from(self.min_lon_e6)) as u64
    }
}

/// Of several files, the one to use at a position: among those that cover
/// it, the smallest (the most local map); the first on a tie.
pub fn pick(files: &[Option<Info>], lat_e6: i32, lon_e6: i32) -> Option<usize> {
    let mut best: Option<(u64, usize)> = None;
    for (i, f) in files.iter().enumerate() {
        if let Some(f) = f {
            if f.covers(lat_e6, lon_e6) && best.is_none_or(|(a, _)| f.area() < a) {
                best = Some((f.area(), i));
            }
        }
    }
    best.map(|(_, i)| i)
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
pub fn crc32(crc: u32, data: &[u8]) -> u32 {
    let mut c = !crc;
    for &b in data {
        c = CRC_TABLE[((c ^ u32::from(b)) & 0xFF) as usize] ^ (c >> 8);
    }
    !c
}

fn le32(b: &[u8], at: usize) -> Option<u32> {
    Some(u32::from_le_bytes(b.get(at..at + 4)?.try_into().ok()?))
}

fn lei32(b: &[u8], at: usize) -> Option<i32> {
    le32(b, at).map(|v| v as i32)
}

/// Check a file and return its header: magic, version, sizes, bounds and
/// the CRC over everything but the last four bytes.
pub fn open<S: Source>(src: &mut S) -> Result<Info, Error> {
    let size = src.len() as usize;
    if size < HEADER_LEN + TRAILER_LEN {
        return Err(Error::Short);
    }
    let mut h = [0u8; HEADER_LEN];
    if src.read(0, &mut h) != HEADER_LEN {
        return Err(Error::Short);
    }
    if h[0..4] != MAGIC {
        return Err(Error::Magic);
    }
    if h[4] != VERSION {
        return Err(Error::Version);
    }
    let bad = || Error::Header;
    let info = Info {
        min_lat_e6: lei32(&h, 8).ok_or_else(bad)?,
        min_lon_e6: lei32(&h, 12).ok_or_else(bad)?,
        max_lat_e6: lei32(&h, 16).ok_or_else(bad)?,
        max_lon_e6: lei32(&h, 20).ok_or_else(bad)?,
        step_e6: le32(&h, 24).ok_or_else(bad)?,
        records: le32(&h, 28).ok_or_else(bad)?,
        payload_len: le32(&h, 32).ok_or_else(bad)?,
    };
    // Reserved bytes are zero in this version.
    if h[5] != 0 || h[6] != 0 || h[7] != 0 {
        return Err(Error::Header);
    }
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
    let want = HEADER_LEN as u64 + u64::from(info.payload_len) + TRAILER_LEN as u64;
    if (size as u64) < want {
        return Err(Error::Short);
    }
    if size as u64 != want {
        return Err(Error::Header);
    }
    let body = size - TRAILER_LEN;
    let mut crc = 0u32;
    let mut buf = [0u8; 256];
    let mut at = 0usize;
    while at < body {
        let n = (body - at).min(buf.len());
        if src.read(at as u32, &mut buf[..n]) != n {
            return Err(Error::Short);
        }
        crc = crc32(crc, &buf[..n]);
        at += n;
    }
    let mut t = [0u8; 4];
    if src.read(body as u32, &mut t) != 4 {
        return Err(Error::Short);
    }
    if u32::from_le_bytes(t) != crc {
        return Err(Error::Crc);
    }
    Ok(info)
}

/// One piece of the picture, in pixels of the window.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Item<'a> {
    /// A line segment, clipped to the window.
    Segment {
        kind: Kind,
        x0: i16,
        y0: i16,
        x1: i16,
        y1: i16,
    },
    /// A text label whose position is inside the window.
    Label {
        kind: u8,
        x: i16,
        y: i16,
        text: &'a [u8],
    },
}

const CHUNK: usize = 256;

/// The working memory for drawing: a read-ahead chunk and one record.
pub struct Drawer {
    chunk: [u8; CHUNK],
    chunk_at: u32,
    chunk_len: usize,
    rec: [u8; MAX_RECORD],
}

impl Default for Drawer {
    fn default() -> Self {
        Self::new()
    }
}

impl Drawer {
    pub const fn new() -> Self {
        Drawer {
            chunk: [0; CHUNK],
            chunk_at: 0,
            chunk_len: 0,
            rec: [0; MAX_RECORD],
        }
    }

    /// Draw the file as seen through `view`: every visible piece goes to
    /// `out`. The file must have been checked with `open` (its `info`).
    /// A file that does not overlap the window is not read at all.
    pub fn draw<S: Source, F: FnMut(Item)>(
        &mut self,
        src: &mut S,
        info: &Info,
        view: &View,
        mut out: F,
    ) -> Result<(), Error> {
        if !overlaps(info, view) {
            return Ok(());
        }
        let (w, h) = (i64::from(view.width) - 1, i64::from(view.height) - 1);
        let end = HEADER_LEN as u32 + info.payload_len;
        let mut at = HEADER_LEN as u32;
        let mut seen = 0u32;
        while at < end {
            let mut fr = [0u8; 3];
            if end - at < 3 {
                return Err(Error::Record);
            }
            fetch_into(
                &mut self.chunk,
                &mut self.chunk_at,
                &mut self.chunk_len,
                src,
                at,
                &mut fr,
            )?;
            let len = usize::from(u16::from_le_bytes([fr[1], fr[2]]));
            if len > MAX_RECORD || at + 3 + len as u32 > end {
                return Err(Error::Record);
            }
            let head = &mut self.rec[..len];
            fetch_into(
                &mut self.chunk,
                &mut self.chunk_at,
                &mut self.chunk_len,
                src,
                at + 3,
                head,
            )?;
            let p = &self.rec[..len];
            match fr[0] {
                REC_LINE => draw_line(p, info, Some((view, w, h)), V1_MAX_KIND, &mut out)?,
                REC_LABEL => draw_label(p, info, Some(view), &mut out)?,
                // An unknown record type is skipped: the length says how far.
                _ => {}
            }
            at += 3 + len as u32;
            seen += 1;
        }
        if seen != info.records {
            return Err(Error::Record);
        }
        Ok(())
    }
}

/// Highest line kind a version 1 file may hold.
pub(crate) const V1_MAX_KIND: u8 = 3;

/// Fill `dst` from `offset` through the chunk buffer.
pub(crate) fn fetch_into<S: Source>(
    chunk: &mut [u8],
    chunk_at: &mut u32,
    chunk_len: &mut usize,
    src: &mut S,
    offset: u32,
    dst: &mut [u8],
) -> Result<(), Error> {
    let mut done = 0;
    while done < dst.len() {
        let at = offset + done as u32;
        let inside = at >= *chunk_at && ((at - *chunk_at) as usize) < *chunk_len;
        if !inside {
            *chunk_at = at;
            *chunk_len = src.read(at, chunk);
            if *chunk_len == 0 {
                return Err(Error::Short);
            }
        }
        let from = (at - *chunk_at) as usize;
        let n = (*chunk_len - from).min(dst.len() - done);
        dst[done..done + n].copy_from_slice(&chunk[from..from + n]);
        done += n;
    }
    Ok(())
}

/// Does any of the window fall inside the file's area?
pub(crate) fn overlaps(info: &Info, view: &View) -> bool {
    let (lat_a, lon_a) = view.from_screen(0, 0);
    let (lat_b, lon_b) = view.from_screen(
        (view.width as i32 - 1).clamp(0, 32_767) as i16,
        (view.height as i32 - 1).clamp(0, 32_767) as i16,
    );
    let (lat_lo, lat_hi) = (lat_a.min(lat_b), lat_a.max(lat_b));
    let (lon_lo, lon_hi) = (lon_a.min(lon_b), lon_a.max(lon_b));
    // A window that wraps the date line is not rejected early.
    if lon_hi - lon_lo > 180_000_000 {
        return true;
    }
    lat_hi >= info.min_lat_e6
        && lat_lo <= info.max_lat_e6
        && lon_hi >= info.min_lon_e6
        && lon_lo <= info.max_lon_e6
}

/// A variable-length number: 7 bits a byte, low first, top bit means more.
fn varint(p: &[u8], pos: &mut usize) -> Option<u32> {
    let mut v = 0u32;
    for shift in (0..35).step_by(7) {
        let b = *p.get(*pos)?;
        *pos += 1;
        v |= u32::from(b & 0x7F).checked_shl(shift)?;
        if b & 0x80 == 0 {
            return Some(v);
        }
    }
    None
}

fn unzigzag(v: u32) -> i64 {
    i64::from(v >> 1) ^ -i64::from(v & 1)
}

fn to_px(info: &Info, view: &View, x: i64, y: i64) -> Option<(i64, i64)> {
    let lat = i64::from(info.min_lat_e6) + y * i64::from(info.step_e6);
    let lon = i64::from(info.min_lon_e6) + x * i64::from(info.step_e6);
    view.to_screen_unclipped(i32::try_from(lat).ok()?, i32::try_from(lon).ok()?)
}

/// A line record: checked, and when `view` is given drawn (clipped to
/// 0..=w, 0..=h). Kinds above `max_kind` are refused.
pub(crate) fn draw_line<F: FnMut(Item)>(
    p: &[u8],
    info: &Info,
    view: Option<(&View, i64, i64)>,
    max_kind: u8,
    out: &mut F,
) -> Result<(), Error> {
    let code = *p.first().ok_or(Error::Record)?;
    if code > max_kind {
        return Err(Error::Record);
    }
    let kind = Kind::from_code(code).ok_or(Error::Record)?;
    let n = usize::from(u16::from_le_bytes([
        *p.get(1).ok_or(Error::Record)?,
        *p.get(2).ok_or(Error::Record)?,
    ]));
    if !(2..=MAX_POINTS).contains(&n) {
        return Err(Error::Record);
    }
    let mut pos = 3;
    let (mut gx, mut gy) = (0i64, 0i64);
    let mut prev: Option<(i64, i64)> = None;
    for i in 0..n {
        let a = varint(p, &mut pos).ok_or(Error::Record)?;
        let b = varint(p, &mut pos).ok_or(Error::Record)?;
        if i == 0 {
            gx = i64::from(a);
            gy = i64::from(b);
        } else {
            gx += unzigzag(a);
            gy += unzigzag(b);
        }
        if !(0..=65_535).contains(&gx) || !(0..=65_535).contains(&gy) {
            return Err(Error::Record);
        }
        let Some((view, w, h)) = view else { continue };
        let cur = to_px(info, view, gx, gy).ok_or(Error::Record)?;
        if let Some(q) = prev {
            if let Some((x0, y0, x1, y1)) = clip(q.0, q.1, cur.0, cur.1, w, h) {
                out(Item::Segment {
                    kind,
                    x0: x0 as i16,
                    y0: y0 as i16,
                    x1: x1 as i16,
                    y1: y1 as i16,
                });
            }
        }
        prev = Some(cur);
    }
    if pos != p.len() {
        return Err(Error::Record);
    }
    Ok(())
}

/// A label record: checked, and when `view` is given passed on if inside.
pub(crate) fn draw_label<F: FnMut(Item)>(
    p: &[u8],
    info: &Info,
    view: Option<&View>,
    out: &mut F,
) -> Result<(), Error> {
    // kind, x u16, y u16, len u8, text
    let kind = *p.first().ok_or(Error::Record)?;
    let x = u16::from_le_bytes([
        *p.get(1).ok_or(Error::Record)?,
        *p.get(2).ok_or(Error::Record)?,
    ]);
    let y = u16::from_le_bytes([
        *p.get(3).ok_or(Error::Record)?,
        *p.get(4).ok_or(Error::Record)?,
    ]);
    let len = usize::from(*p.get(5).ok_or(Error::Record)?);
    if len > MAX_LABEL || p.len() != 6 + len {
        return Err(Error::Record);
    }
    let text = p.get(6..6 + len).ok_or(Error::Record)?;
    let Some(view) = view else { return Ok(()) };
    let (px, py) = to_px(info, view, i64::from(x), i64::from(y)).ok_or(Error::Record)?;
    if (0..i64::from(view.width)).contains(&px) && (0..i64::from(view.height)).contains(&py) {
        out(Item::Label {
            kind,
            x: px as i16,
            y: py as i16,
            text,
        });
    }
    Ok(())
}

/// Cohen-Sutherland: the part of the segment inside 0..=w, 0..=h, if any.
pub fn clip(
    mut x0: i64,
    mut y0: i64,
    mut x1: i64,
    mut y1: i64,
    w: i64,
    h: i64,
) -> Option<(i64, i64, i64, i64)> {
    let code = |x: i64, y: i64| -> u8 {
        (x < 0) as u8 | (((x > w) as u8) << 1) | (((y < 0) as u8) << 2) | (((y > h) as u8) << 3)
    };
    let (mut c0, mut c1) = (code(x0, y0), code(x1, y1));
    // Each pass moves one end onto an edge; four edges are enough.
    for _ in 0..8 {
        if c0 | c1 == 0 {
            return Some((x0, y0, x1, y1));
        }
        if c0 & c1 != 0 {
            return None;
        }
        let c = if c0 != 0 { c0 } else { c1 };
        let (x, y);
        if c & 8 != 0 {
            y = h;
            x = x0 + (x1 - x0) * (h - y0) / (y1 - y0);
        } else if c & 4 != 0 {
            y = 0;
            x = x0 + (x1 - x0) * (0 - y0) / (y1 - y0);
        } else if c & 2 != 0 {
            x = w;
            y = y0 + (y1 - y0) * (w - x0) / (x1 - x0);
        } else {
            x = 0;
            y = y0 + (y1 - y0) * (0 - x0) / (x1 - x0);
        }
        if c == c0 {
            (x0, y0) = (x, y);
            c0 = code(x0, y0);
        } else {
            (x1, y1) = (x, y);
            c1 = code(x1, y1);
        }
    }
    None
}
