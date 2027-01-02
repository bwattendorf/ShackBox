//! The gateway list on the SD card (`\SHACKBOX\CONFIG\WLGW.BIN` is the
//! plan): a 32-byte header, then fixed 56-byte records, little-endian.
//! Documented in docs/WINLINK_GATEWAYS.md.
//!
//! ```text
//! header  0  magic "SBXWLGW1"
//!         8  u16 version (2)        10 u16 record size (56)
//!        12  u32 record count       16 u32 fetched, Unix seconds UTC
//!        20  u8 source (1 web API, 2 catalog message, 0 other)
//!        21  3 bytes zero
//!        24  u32 CRC-32 of all the records
//!        28  u32 CRC-32 of header bytes 0..28
//! record  0  call[12] NUL-padded    12 i32 lat_e7   16 i32 lon_e7
//!        20  u32 frequency Hz       24 u32 last seen, Unix s (0 unknown)
//!        28  u16 API mode code      30 u16 param    32 u8 family
//!        33  u8 flags               34 u8[2] hours  36 grid[6]
//!        42  2 bytes zero           44 modem[12] the modem's name, NUL-padded
//! ```
//!
//! Version 1 had 44-byte records without the modem's name; such a file is
//! still read, the name taken from the family.
//!
//! The CRC is the zip/PNG CRC-32. Writing: the firmware writes
//! [`Writer::record`]'s bytes as the list arrives, then the header from
//! [`Writer::header`] at the start (into a temporary file, renamed over
//! the old one only when complete, so a failed fetch leaves the old list).
//! Reading streams too: [`Reader`] hands out records as they arrive, and
//! [`Reader::finish`] says whether the whole file checked; a caller keeps
//! nothing it was handed if it did not.

use crate::{modem, Channel, Family, CALL_LEN};

pub const MAGIC: &[u8; 8] = b"SBXWLGW1";
pub const VERSION: u16 = 2;
pub const HEADER_LEN: usize = 32;
pub const RECORD_LEN: usize = 56;
/// A version 1 record.
pub const RECORD_LEN_V1: usize = 44;
/// Most records a file may claim (more than any real list).
pub const MAX_RECORDS: u32 = 65_535;

pub const SOURCE_OTHER: u8 = 0;
pub const SOURCE_API: u8 = 1;
pub const SOURCE_CATALOG: u8 = 2;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Header {
    pub count: u32,
    pub fetched: u32,
    pub source: u8,
    pub crc: u32,
    /// Bytes of a record: [`RECORD_LEN`], or [`RECORD_LEN_V1`].
    pub record_len: usize,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum FileError {
    /// Not our file, another version or record size, or a damaged header.
    BadHeader,
    /// Shorter than its header says.
    Truncated,
    /// Longer than its header says.
    TooLong,
    /// The records' CRC does not match.
    BadCrc,
}

pub use mapfile::crc32;

/// Builds the file: records as they come, the header at the end.
#[derive(Clone, Copy, Debug, Default)]
pub struct Writer {
    count: u32,
    crc: u32,
}

impl Writer {
    pub const fn new() -> Writer {
        Writer { count: 0, crc: 0 }
    }

    /// The bytes of the next record; `None` once [`MAX_RECORDS`] are in.
    pub fn record(&mut self, c: &Channel) -> Option<[u8; RECORD_LEN]> {
        if self.count >= MAX_RECORDS {
            return None;
        }
        let r = encode(c);
        self.crc = crc32(self.crc, &r);
        self.count += 1;
        Some(r)
    }

    pub fn count(&self) -> u32 {
        self.count
    }

    /// The header for what was written.
    pub fn header(&self, fetched: u32, source: u8) -> [u8; HEADER_LEN] {
        let mut h = [0u8; HEADER_LEN];
        h[..8].copy_from_slice(MAGIC);
        h[8..10].copy_from_slice(&VERSION.to_le_bytes());
        h[10..12].copy_from_slice(&(RECORD_LEN as u16).to_le_bytes());
        h[12..16].copy_from_slice(&self.count.to_le_bytes());
        h[16..20].copy_from_slice(&fetched.to_le_bytes());
        h[20] = source;
        h[24..28].copy_from_slice(&self.crc.to_le_bytes());
        let hc = crc32(0, &h[..28]);
        h[28..32].copy_from_slice(&hc.to_le_bytes());
        h
    }
}

pub fn encode(c: &Channel) -> [u8; RECORD_LEN] {
    let mut r = [0u8; RECORD_LEN];
    r[..CALL_LEN].copy_from_slice(&c.call);
    r[12..16].copy_from_slice(&c.lat_e7.to_le_bytes());
    r[16..20].copy_from_slice(&c.lon_e7.to_le_bytes());
    r[20..24].copy_from_slice(&c.freq_hz.to_le_bytes());
    r[24..28].copy_from_slice(&c.last_seen.to_le_bytes());
    r[28..30].copy_from_slice(&c.mode_code.to_le_bytes());
    r[30..32].copy_from_slice(&c.param.to_le_bytes());
    r[32] = c.family as u8;
    r[33] = c.flags;
    r[34..36].copy_from_slice(&c.hours);
    r[36..42].copy_from_slice(&c.grid);
    r[44..56].copy_from_slice(&c.modem);
    r
}

fn u16_at(b: &[u8], i: usize) -> u16 {
    u16::from_le_bytes([
        b.get(i).copied().unwrap_or(0),
        b.get(i + 1).copied().unwrap_or(0),
    ])
}

fn u32_at(b: &[u8], i: usize) -> u32 {
    u32::from_le_bytes([
        b.get(i).copied().unwrap_or(0),
        b.get(i + 1).copied().unwrap_or(0),
        b.get(i + 2).copied().unwrap_or(0),
        b.get(i + 3).copied().unwrap_or(0),
    ])
}

/// A record (a version 1 one in the first [`RECORD_LEN_V1`] bytes, the
/// rest zero, gets its family's name).
pub fn decode(r: &[u8; RECORD_LEN]) -> Channel {
    let mut c = Channel::EMPTY;
    c.call.copy_from_slice(&r[..CALL_LEN]);
    c.lat_e7 = u32_at(r, 12) as i32;
    c.lon_e7 = u32_at(r, 16) as i32;
    c.freq_hz = u32_at(r, 20);
    c.last_seen = u32_at(r, 24);
    c.mode_code = u16_at(r, 28);
    c.param = u16_at(r, 30);
    c.family = Family::from_u8(r[32]);
    c.flags = r[33];
    c.hours.copy_from_slice(&r[34..36]);
    c.grid.copy_from_slice(&r[36..42]);
    c.modem = if r[44] == 0 {
        modem(c.family.name())
    } else {
        modem(&r[44..56])
    };
    c
}

/// Check a header.
pub fn parse_header(h: &[u8; HEADER_LEN]) -> Result<Header, FileError> {
    let record_len = match u16_at(h, 8) {
        1 => RECORD_LEN_V1,
        VERSION => RECORD_LEN,
        _ => 0,
    };
    let ok = &h[..8] == MAGIC
        && record_len != 0
        && u16_at(h, 10) as usize == record_len
        && h[21..24] == [0, 0, 0]
        && u32_at(h, 28) == crc32(0, &h[..28])
        && u32_at(h, 12) <= MAX_RECORDS;
    if !ok {
        return Err(FileError::BadHeader);
    }
    Ok(Header {
        count: u32_at(h, 12),
        fetched: u32_at(h, 16),
        source: h[20],
        crc: u32_at(h, 24),
        record_len,
    })
}

/// Reads a file in pieces of any size.
pub struct Reader {
    hbuf: [u8; HEADER_LEN],
    hgot: usize,
    header: Option<Header>,
    rbuf: [u8; RECORD_LEN],
    rgot: usize,
    read: u32,
    crc: u32,
    err: Option<FileError>,
}

impl Default for Reader {
    fn default() -> Self {
        Reader::new()
    }
}

impl Reader {
    pub const fn new() -> Reader {
        Reader {
            hbuf: [0; HEADER_LEN],
            hgot: 0,
            header: None,
            rbuf: [0; RECORD_LEN],
            rgot: 0,
            read: 0,
            crc: 0,
            err: None,
        }
    }

    /// The header, once read and checked.
    pub fn header(&self) -> Option<Header> {
        self.header
    }

    /// More of the file; `out` gets each record (not yet known to be
    /// good: wait for [`Reader::finish`]).
    pub fn feed<F: FnMut(&Channel)>(
        &mut self,
        mut data: &[u8],
        out: &mut F,
    ) -> Result<(), FileError> {
        if let Some(e) = self.err {
            return Err(e);
        }
        while !data.is_empty() {
            let Some(h) = self.header else {
                let n = (HEADER_LEN - self.hgot).min(data.len());
                if let (Some(d), Some(s)) =
                    (self.hbuf.get_mut(self.hgot..self.hgot + n), data.get(..n))
                {
                    d.copy_from_slice(s);
                }
                self.hgot += n;
                data = data.get(n..).unwrap_or(&[]);
                if self.hgot == HEADER_LEN {
                    match parse_header(&self.hbuf) {
                        Ok(h) => self.header = Some(h),
                        Err(e) => {
                            self.err = Some(e);
                            return Err(e);
                        }
                    }
                }
                continue;
            };
            if self.read >= h.count {
                self.err = Some(FileError::TooLong);
                return Err(FileError::TooLong);
            }
            let n = h.record_len.saturating_sub(self.rgot).min(data.len());
            if let (Some(d), Some(s)) = (self.rbuf.get_mut(self.rgot..self.rgot + n), data.get(..n))
            {
                d.copy_from_slice(s);
            }
            self.rgot += n;
            data = data.get(n..).unwrap_or(&[]);
            if self.rgot == h.record_len {
                self.rgot = 0;
                self.read += 1;
                self.crc = crc32(self.crc, self.rbuf.get(..h.record_len).unwrap_or(&[]));
                out(&decode(&self.rbuf));
            }
        }
        Ok(())
    }

    /// The file is over: its header if every record arrived and checked.
    pub fn finish(&self) -> Result<Header, FileError> {
        if let Some(e) = self.err {
            return Err(e);
        }
        let h = self.header.ok_or(FileError::Truncated)?;
        if self.read != h.count || self.rgot != 0 {
            return Err(FileError::Truncated);
        }
        if self.crc != h.crc {
            return Err(FileError::BadCrc);
        }
        Ok(h)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::vec::Vec;

    fn sample(i: u32) -> Channel {
        let mut c = Channel::EMPTY;
        c.call[..9].copy_from_slice(b"N0GATE-10");
        c.call[8] = b'0' + (i % 10) as u8;
        c.lat_e7 = -330_000_000 + i as i32;
        c.lon_e7 = 1_510_000_000 - i as i32;
        c.freq_hz = 145_050_000 + i * 12_500;
        c.last_seen = 1_796_000_000 + i;
        c.mode_code = (i % 60) as u16;
        c.param = 1200;
        c.family = Family::from_u8((i % 8) as u8);
        c.flags = (i % 16) as u8;
        c.hours = [0, 23];
        c.grid.copy_from_slice(b"QF56od");
        c.modem = modem(match c.family {
            Family::Other => b"Mercury",
            f => f.name(),
        });
        c
    }

    fn build(n: u32) -> Vec<u8> {
        let mut w = Writer::new();
        let mut body = Vec::new();
        for i in 0..n {
            body.extend_from_slice(&w.record(&sample(i)).unwrap());
        }
        let mut f = w.header(1_797_000_000, SOURCE_API).to_vec();
        f.extend(body);
        f
    }

    fn read(f: &[u8], piece: usize) -> (Vec<Channel>, Result<Header, FileError>) {
        let mut r = Reader::new();
        let mut v = Vec::new();
        for p in f.chunks(piece.max(1)) {
            if r.feed(p, &mut |c| v.push(*c)).is_err() {
                break;
            }
        }
        (v, r.finish())
    }

    #[test]
    fn round_trip_in_any_pieces() {
        let f = build(25);
        assert_eq!(f.len(), HEADER_LEN + 25 * RECORD_LEN);
        for piece in [1, 3, 31, 32, 33, 44, 45, 1000] {
            let (v, h) = read(&f, piece);
            let h = h.unwrap();
            assert_eq!(
                (h.count, h.fetched, h.source),
                (25, 1_797_000_000, SOURCE_API)
            );
            assert_eq!(v.len(), 25);
            for (i, c) in v.iter().enumerate() {
                assert_eq!(*c, sample(i as u32));
            }
        }
        let (v, h) = read(&build(0), 7);
        assert!(v.is_empty());
        assert_eq!(h.unwrap().count, 0);
    }

    #[test]
    fn written_layout_matches_the_document() {
        let f = build(1);
        assert_eq!(&f[..8], b"SBXWLGW1");
        assert_eq!(&f[8..12], &[2, 0, 56, 0]);
        assert_eq!(&f[12..16], &[1, 0, 0, 0]);
        let rec = &f[32..];
        assert_eq!(&rec[..12], b"N0GATE-10\0\0\0");
        assert_eq!(&rec[20..24], &145_050_000u32.to_le_bytes());
        assert_eq!(&rec[36..42], b"QF56od");
        assert_eq!(&rec[42..44], &[0, 0]);
        assert_eq!(&rec[44..56], b"PACKET\0\0\0\0\0\0");
        assert_eq!(
            u32::from_le_bytes(f[24..28].try_into().unwrap()),
            crc32(0, rec)
        );
    }

    /// A card written by an earlier release: 44-byte records, no names.
    #[test]
    fn a_version_1_file_is_still_read() {
        let mut body = Vec::new();
        for i in 0..9 {
            body.extend_from_slice(&encode(&sample(i))[..RECORD_LEN_V1]);
        }
        let mut f = Writer::new().header(1_797_000_000, SOURCE_API).to_vec();
        f[8..12].copy_from_slice(&[1, 0, 44, 0]);
        f[12] = 9;
        f[24..28].copy_from_slice(&crc32(0, &body).to_le_bytes());
        let hc = crc32(0, &f[..28]);
        f[28..32].copy_from_slice(&hc.to_le_bytes());
        f.extend(body);
        for piece in [1, 43, 44, 56, 1000] {
            let (v, h) = read(&f, piece);
            assert_eq!(h.unwrap().count, 9);
            for (i, c) in v.iter().enumerate() {
                let mut want = sample(i as u32);
                want.modem = modem(want.family.name());
                assert_eq!(*c, want);
            }
        }
        let (_, h) = read(&f[..f.len() - 1], 100);
        assert_eq!(h, Err(FileError::Truncated));
        // a version 1 header that claims the new size is not one
        f[10] = 56;
        let hc = crc32(0, &f[..28]);
        f[28..32].copy_from_slice(&hc.to_le_bytes());
        assert_eq!(read(&f, 100).1, Err(FileError::BadHeader));
    }

    #[test]
    fn every_flipped_bit_and_every_cut_is_refused() {
        let f = build(3);
        for i in 0..f.len() {
            for bit in 0..8 {
                let mut g = f.clone();
                g[i] ^= 1 << bit;
                let (_, h) = read(&g, 17);
                assert!(h.is_err(), "byte {i} bit {bit}");
            }
        }
        for cut in 0..f.len() {
            let (_, h) = read(&f[..cut], 9);
            assert!(h.is_err(), "cut {cut}");
        }
        let mut longer = f.clone();
        longer.push(0);
        assert_eq!(read(&longer, 5).1, Err(FileError::TooLong));
    }

    #[test]
    fn crc_is_the_zip_one() {
        assert_eq!(crc32(0, b"123456789"), 0xCBF4_3926);
    }

    #[test]
    fn writer_stops_at_the_limit() {
        let mut w = Writer::new();
        for _ in 0..MAX_RECORDS {
            assert!(w.record(&Channel::EMPTY).is_some());
        }
        assert!(w.record(&Channel::EMPTY).is_none());
        assert_eq!(w.count(), MAX_RECORDS);
    }
}
