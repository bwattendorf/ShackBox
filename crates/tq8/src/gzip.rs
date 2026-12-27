//! A gzip wrapper (RFC 1952) that writes only "stored" (uncompressed)
//! DEFLATE blocks. TQSL compresses with zlib level 9; a gzip of stored
//! blocks is still a valid gzip file and needs only a CRC-32, which the
//! radio has, so no compressor is needed (docs/LOGGING_DESIGN.md B4.2).
//! Any gzip reader, including LoTW's server (expected, not confirmed), can
//! read it. Streams to a [`Sink`] a block at a time; no heap.

use crate::{Error, Result, Sink};

const CRC_POLY: u32 = 0xedb8_8320;

const fn build_crc_table() -> [u32; 256] {
    let mut t = [0u32; 256];
    let mut i = 0usize;
    while i < 256 {
        let mut c = i as u32;
        let mut k = 0;
        while k < 8 {
            c = if c & 1 != 0 {
                CRC_POLY ^ (c >> 1)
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
const CRC_TABLE: [u32; 256] = build_crc_table();

/// A running CRC-32 (IEEE, as gzip uses).
#[derive(Clone, Copy)]
pub struct Crc32 {
    state: u32,
}

impl Default for Crc32 {
    fn default() -> Self {
        Self::new()
    }
}

impl Crc32 {
    pub const fn new() -> Self {
        Crc32 { state: 0xffff_ffff }
    }
    pub fn update(&mut self, data: &[u8]) {
        let mut c = self.state;
        for &b in data {
            c = CRC_TABLE[((c ^ b as u32) & 0xff) as usize] ^ (c >> 8);
        }
        self.state = c;
    }
    pub fn finish(self) -> u32 {
        self.state ^ 0xffff_ffff
    }
}

/// The stored-block size this writer uses. A DEFLATE stored block may be
/// up to 65535 bytes, but a smaller buffer keeps the radio's RAM low while
/// signing (docs/LOGGING_DESIGN.md B4.5: under 16 kB); more blocks only
/// cost 5 header bytes each.
const STORE_MAX: usize = 4096;

/// A streaming gzip-of-stored-blocks writer over a [`Sink`].
pub struct GzipStored<'s, S: Sink> {
    sink: &'s mut S,
    buf: [u8; STORE_MAX],
    fill: usize,
    crc: Crc32,
    isize: u32,
    header_done: bool,
}

impl<'s, S: Sink> GzipStored<'s, S> {
    pub fn new(sink: &'s mut S) -> Self {
        GzipStored {
            sink,
            buf: [0u8; STORE_MAX],
            fill: 0,
            crc: Crc32::new(),
            isize: 0,
            header_done: false,
        }
    }

    fn header(&mut self) -> Result<()> {
        if self.header_done {
            return Ok(());
        }
        // ID1 ID2 CM FLG MTIME(4) XFL OS
        self.sink
            .put(&[0x1f, 0x8b, 0x08, 0x00, 0, 0, 0, 0, 0x00, 0xff])?;
        self.header_done = true;
        Ok(())
    }

    /// One non-final stored block of the buffered bytes.
    fn flush_block(&mut self, final_block: bool) -> Result<()> {
        self.header()?;
        let len = self.fill;
        let bfinal = if final_block { 1u8 } else { 0u8 };
        let nlen = !(len as u16);
        let hdr = [
            bfinal, // BFINAL in bit 0, BTYPE=00 → the whole byte is 0 or 1
            (len & 0xff) as u8,
            (len >> 8) as u8,
            (nlen & 0xff) as u8,
            (nlen >> 8) as u8,
        ];
        self.sink.put(&hdr)?;
        self.sink.put(self.buf.get(..len).ok_or(Error::BadInput)?)?;
        self.fill = 0;
        Ok(())
    }

    /// Add `data` to the stream.
    pub fn write(&mut self, data: &[u8]) -> Result<()> {
        self.crc.update(data);
        self.isize = self.isize.wrapping_add(data.len() as u32);
        let mut rest = data;
        while !rest.is_empty() {
            let room = STORE_MAX - self.fill;
            let take = room.min(rest.len());
            let dst = self
                .buf
                .get_mut(self.fill..self.fill + take)
                .ok_or(Error::BadInput)?;
            dst.copy_from_slice(rest.get(..take).ok_or(Error::BadInput)?);
            self.fill += take;
            rest = rest.get(take..).ok_or(Error::BadInput)?;
            if self.fill == STORE_MAX && !rest.is_empty() {
                self.flush_block(false)?;
            }
        }
        Ok(())
    }

    /// Finish: write the final block and the gzip trailer (CRC-32, ISIZE).
    pub fn finish(mut self) -> Result<()> {
        // The remaining buffered bytes are the final block (even if empty).
        self.flush_block(true)?;
        let crc = self.crc.finish();
        let isize = self.isize;
        let mut trailer = [0u8; 8];
        trailer[..4].copy_from_slice(&crc.to_le_bytes());
        trailer[4..].copy_from_slice(&isize.to_le_bytes());
        self.sink.put(&trailer)?;
        Ok(())
    }
}

/// What a [`GzipStored`] wrote, back into `out`; its length. Only such a
/// file: stored blocks, no name in the header, one member and nothing after
/// it, its CRC-32 and length right.
pub fn unstore(file: &[u8], out: &mut [u8]) -> Result<usize> {
    let head = file.get(..10).ok_or(Error::BadInput)?;
    if head.get(..4) != Some(&[0x1f, 0x8b, 0x08, 0x00]) {
        return Err(Error::BadInput);
    }
    let mut p = 10usize;
    let mut n = 0usize;
    loop {
        let (b, rest) = match file.get(p..p + 5) {
            Some([b, l0, l1, n0, n1]) => (*b, [*l0, *l1, *n0, *n1]),
            _ => return Err(Error::BadInput),
        };
        let len = u16::from_le_bytes([rest[0], rest[1]]);
        if b > 1 || len != !u16::from_le_bytes([rest[2], rest[3]]) {
            return Err(Error::BadInput);
        }
        p += 5;
        let len = len as usize;
        let from = file.get(p..p + len).ok_or(Error::BadInput)?;
        out.get_mut(n..n + len)
            .ok_or(Error::OutputTooSmall)?
            .copy_from_slice(from);
        p += len;
        n += len;
        if b == 1 {
            break;
        }
    }
    let mut crc = Crc32::new();
    crc.update(out.get(..n).ok_or(Error::BadInput)?);
    let mut end = [0u8; 8];
    end[..4].copy_from_slice(&crc.finish().to_le_bytes());
    end[4..].copy_from_slice(&(n as u32).to_le_bytes());
    if file.get(p..) != Some(&end) {
        return Err(Error::BadInput);
    }
    Ok(n)
}

#[cfg(test)]
mod tests {
    use super::*;
    extern crate std;
    use std::vec::Vec;

    struct VecSink(Vec<u8>);
    impl Sink for VecSink {
        fn put(&mut self, data: &[u8]) -> Result<()> {
            self.0.extend_from_slice(data);
            Ok(())
        }
    }

    // CRC-32 of "123456789" is 0xCBF43926 (a standard check value).
    #[test]
    fn crc32_check() {
        let mut c = Crc32::new();
        c.update(b"123456789");
        assert_eq!(c.finish(), 0xcbf4_3926);
    }

    fn gz(data: &[u8]) -> Vec<u8> {
        let mut sink = VecSink(Vec::new());
        {
            let mut g = GzipStored::new(&mut sink);
            g.write(data).unwrap();
            g.finish().unwrap();
        }
        sink.0
    }

    #[test]
    fn gzip_header_and_trailer() {
        let out = gz(b"hello world");
        assert_eq!(&out[..3], &[0x1f, 0x8b, 0x08]);
        // trailer ISIZE (last 4 LE) == 11
        let n = out.len();
        let isize = u32::from_le_bytes([out[n - 4], out[n - 3], out[n - 2], out[n - 1]]);
        assert_eq!(isize, 11);
    }

    #[test]
    fn decompresses_with_system_gzip() {
        use std::io::Write;
        use std::process::{Command, Stdio};
        let payload = b"The quick brown fox. ".repeat(5000); // > 64 KiB
        let out = gz(&payload);
        let mut child = Command::new("gzip")
            .arg("-dc")
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .spawn()
            .expect("gzip available");
        child.stdin.take().unwrap().write_all(&out).unwrap();
        let res = child.wait_with_output().unwrap();
        assert!(res.status.success());
        assert_eq!(res.stdout, payload);
    }

    #[test]
    fn unstore_gives_back_what_was_written_and_nothing_else() {
        for payload in [Vec::new(), b"x".to_vec(), b"0123456789".repeat(1000)] {
            let file = gz(&payload);
            let mut out = std::vec![0u8; payload.len()];
            assert_eq!(unstore(&file, &mut out), Ok(payload.len()));
            assert_eq!(out, payload);
            if !payload.is_empty() {
                let mut small = std::vec![0u8; payload.len() - 1];
                assert_eq!(unstore(&file, &mut small), Err(Error::OutputTooSmall));
            }
            // cut anywhere, or one byte more
            for k in 0..file.len().min(300) {
                assert!(unstore(&file[..file.len() - 1 - k], &mut out).is_err());
            }
            let mut more = file.clone();
            more.push(0);
            assert!(unstore(&more, &mut out).is_err());
            // every bit that says something: header (but time, flags, OS), lengths, data, end
            for at in (0..4)
                .chain(10..file.len().min(200))
                .chain(file.len() - 8..file.len())
            {
                let mut bad = file.clone();
                bad[at] ^= 0x04;
                assert!(unstore(&bad, &mut out).is_err(), "{at}");
            }
        }
        // a compressed one is not ours
        assert!(unstore(
            &[0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 3, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0],
            &mut [0; 9]
        )
        .is_err());
    }

    #[test]
    fn empty_input() {
        let out = gz(b"");
        // Still a valid gzip; gzip -dc yields nothing.
        use std::io::Write;
        use std::process::{Command, Stdio};
        let mut child = Command::new("gzip")
            .arg("-dc")
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .spawn()
            .unwrap();
        child.stdin.take().unwrap().write_all(&out).unwrap();
        let res = child.wait_with_output().unwrap();
        assert!(res.status.success());
        assert!(res.stdout.is_empty());
    }
}
