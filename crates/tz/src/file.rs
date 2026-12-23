//! The baked time-zone table (`TZ.BIN`, docs/TZ_FORMAT.md).
//!
//! Little-endian throughout:
//! - "SBXTZ1", rows u16, cols u16, row size u16 and column size u16 (both
//!   in 1/100 degree), entries u8;
//! - entries x (standard offset i16 minutes, rule u8);
//! - rows + 1 row offsets u32 (from the start of the runs);
//! - runs: for each row from 90 N southwards, (end column u16 exclusive,
//!   entry u8) from 180 W eastwards, the last ending at `cols`;
//! - CRC-32 (IEEE) of everything before it.

use crate::{Rule, Zone};

/// Where the bytes come from (the SD card file, or memory).
pub trait Source {
    /// The file's length in bytes.
    fn len(&self) -> u32;
    /// Read up to `buf.len()` bytes at `offset`; returns how many.
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> usize;
    fn is_empty(&self) -> bool {
        self.len() == 0
    }
}

impl Source for &[u8] {
    fn len(&self) -> u32 {
        <[u8]>::len(self).min(u32::MAX as usize) as u32
    }
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> usize {
        let Some(src) = self.get(offset as usize..) else {
            return 0;
        };
        let n = src.len().min(buf.len());
        if let (Some(d), Some(s)) = (buf.get_mut(..n), src.get(..n)) {
            d.copy_from_slice(s);
        }
        n
    }
}

/// Why a table or a lookup was refused.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// Not a table (magic, sizes).
    Format,
    /// The checksum does not match (a damaged file).
    Crc,
    /// A read came back short.
    Read,
    /// A row's runs do not make sense (damaged after the check).
    Row,
}

const HEAD: u32 = 15;
const MAGIC: &[u8; 6] = b"SBXTZ1";

/// An opened table: its header, checked.
#[derive(Clone, Copy, Debug)]
pub struct Table {
    rows: u16,
    cols: u16,
    row_cdeg: u16,
    col_cdeg: u16,
    entries: u8,
    runs_at: u32,
    runs_len: u32,
}

fn crc32_update(mut crc: u32, data: &[u8]) -> u32 {
    for &b in data {
        crc ^= b as u32;
        for _ in 0..8 {
            crc = if crc & 1 != 0 {
                (crc >> 1) ^ 0xEDB8_8320
            } else {
                crc >> 1
            };
        }
    }
    crc
}

fn read_exact(src: &mut dyn Source, at: u32, buf: &mut [u8]) -> Result<(), Error> {
    if src.read(at, buf) == buf.len() {
        Ok(())
    } else {
        Err(Error::Read)
    }
}

fn u16_at(b: &[u8], i: usize) -> u16 {
    u16::from_le_bytes([
        b.get(i).copied().unwrap_or(0),
        b.get(i + 1).copied().unwrap_or(0),
    ])
}

impl Table {
    /// Check a table (header, sizes, the whole file's CRC: it reads the
    /// file once, in 256-byte pieces).
    pub fn open(src: &mut dyn Source) -> Result<Table, Error> {
        let len = src.len();
        let mut h = [0u8; HEAD as usize];
        if len < HEAD + 4 {
            return Err(Error::Format);
        }
        read_exact(src, 0, &mut h)?;
        if h.get(..6) != Some(&MAGIC[..]) {
            return Err(Error::Format);
        }
        let t = Table {
            rows: u16_at(&h, 6),
            cols: u16_at(&h, 8),
            row_cdeg: u16_at(&h, 10),
            col_cdeg: u16_at(&h, 12),
            entries: h.get(14).copied().unwrap_or(0),
            runs_at: 0,
            runs_len: 0,
        };
        if t.rows == 0
            || t.cols == 0
            || t.entries == 0
            || t.rows as u32 * t.row_cdeg as u32 != 18_000
            || t.cols as u32 * t.col_cdeg as u32 != 36_000
        {
            return Err(Error::Format);
        }
        let runs_at = HEAD + 3 * t.entries as u32 + 4 * (t.rows as u32 + 1);
        if len < runs_at + 4 {
            return Err(Error::Format);
        }
        // The CRC of everything before the last four bytes.
        let body = len - 4;
        let mut crc = 0xFFFF_FFFFu32;
        let mut buf = [0u8; 256];
        let mut at = 0;
        while at < body {
            let n = ((body - at) as usize).min(buf.len());
            let piece = buf.get_mut(..n).ok_or(Error::Read)?;
            read_exact(src, at, piece)?;
            crc = crc32_update(crc, piece);
            at += n as u32;
        }
        let mut c = [0u8; 4];
        read_exact(src, body, &mut c)?;
        if !crc == u32::from_le_bytes(c) {
            Ok(Table {
                runs_at,
                runs_len: body - runs_at,
                ..t
            })
        } else {
            Err(Error::Crc)
        }
    }

    /// The zone at a position (microdegrees, north and east positive).
    pub fn lookup(
        &self,
        src: &mut dyn Source,
        lat_udeg: i32,
        lon_udeg: i32,
    ) -> Result<Zone, Error> {
        let lat = (lat_udeg as i64).clamp(-90_000_000, 90_000_000);
        let lon = (lon_udeg as i64).clamp(-180_000_000, 180_000_000);
        let row = ((90_000_000 - lat) / (self.row_cdeg as i64 * 10_000))
            .clamp(0, self.rows as i64 - 1) as u32;
        let col = ((lon + 180_000_000) / (self.col_cdeg as i64 * 10_000))
            .clamp(0, self.cols as i64 - 1) as u16;
        let mut o = [0u8; 8];
        read_exact(src, HEAD + 3 * self.entries as u32 + 4 * row, &mut o)?;
        let start = u32::from_le_bytes([o[0], o[1], o[2], o[3]]);
        let end = u32::from_le_bytes([o[4], o[5], o[6], o[7]]);
        if start > end || end > self.runs_len || (end - start) % 3 != 0 {
            return Err(Error::Row);
        }
        let mut buf = [0u8; 255];
        let mut at = start;
        let mut last_end = 0u16;
        while at < end {
            let n = ((end - at) as usize).min(buf.len());
            let piece = buf.get_mut(..n).ok_or(Error::Read)?;
            read_exact(src, self.runs_at + at, piece)?;
            for run in piece.chunks_exact(3) {
                let run_end = u16_at(run, 0);
                let e = run.get(2).copied().unwrap_or(0);
                if run_end <= last_end || run_end > self.cols || e >= self.entries {
                    return Err(Error::Row);
                }
                if col < run_end {
                    return self.entry(src, e);
                }
                last_end = run_end;
            }
            at += n as u32;
        }
        Err(Error::Row)
    }

    fn entry(&self, src: &mut dyn Source, e: u8) -> Result<Zone, Error> {
        let mut b = [0u8; 3];
        read_exact(src, HEAD + 3 * e as u32, &mut b)?;
        let std_min = i16::from_le_bytes([b[0], b[1]]);
        let rule = Rule::from_code(b[2]).ok_or(Error::Row)?;
        if !(-12 * 60..=14 * 60).contains(&std_min) {
            return Err(Error::Row);
        }
        Ok(Zone { std_min, rule })
    }
}
