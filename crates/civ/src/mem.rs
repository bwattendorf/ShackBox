//! `1A 00` memory contents, the IC-705 layout (68 bytes after `1A 00`):
//!
//! | bytes | field |
//! |---|---|
//! | 1-2 | memory group, BCD (0000-0099; 0100 call channels) |
//! | 3-4 | channel, BCD |
//! | 5 | split / select setting (`FF` here alone = blank / clear) |
//! | 6-10 | frequency, 5 BCD bytes |
//! | 11-12 | mode, filter |
//! | 13 | data mode (00/01) |
//! | 14 | duplex and tone |
//! | 15 | digital squelch |
//! | 16-18 | repeater tone |
//! | 19-21 | TSQL tone |
//! | 22-24 | DTCS code and polarity |
//! | 25 | DV code squelch |
//! | 26-28 | duplex offset |
//! | 29-36, 37-44, 45-52 | UR, R1, R2 call signs (8 ASCII each) |
//! | 53-68 | name (16 ASCII) |
//!
//! Only frequency, mode, filter, data mode and name are interpreted; the
//! tone, DTCS, offset and D-STAR fields are carried as the bytes received
//! so a read-modify-write keeps them. The positions come from an extracted
//! copy of the reference guide whose text was partly garbled: check them
//! against the PDF before relying on them with a real program.

use crate::bcd;
use crate::command::Mode;

/// Bytes of memory contents after the group and channel.
pub const BODY_LEN: usize = 64;
/// Bytes after `1A 00` for a full record.
pub const RECORD_LEN: usize = 68;
/// Byte 5 value that marks a blank channel (and, alone, clears one).
pub const BLANK: u8 = 0xFF;

/// One memory channel.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct MemRec {
    pub group: u16,
    pub channel: u16,
    pub select: u8,
    pub freq_hz: u64,
    pub mode: Mode,
    pub filter: u8,
    pub data: bool,
    pub duplex_tone: u8,
    pub dsql: u8,
    pub rtone: [u8; 3],
    pub tsql: [u8; 3],
    pub dtcs: [u8; 3],
    pub dv_csql: u8,
    pub offset: [u8; 3],
    pub ur: [u8; 8],
    pub r1: [u8; 8],
    pub r2: [u8; 8],
    pub name: [u8; 16],
}

impl MemRec {
    /// An empty FM channel at `freq_hz` (spaces in the text fields).
    pub const fn simple(group: u16, channel: u16, freq_hz: u64, mode: Mode) -> Self {
        MemRec {
            group,
            channel,
            select: 0,
            freq_hz,
            mode,
            filter: 1,
            data: false,
            duplex_tone: 0,
            dsql: 0,
            rtone: [0x00, 0x08, 0x85],
            tsql: [0x00, 0x08, 0x85],
            dtcs: [0x00, 0x00, 0x23],
            dv_csql: 0,
            offset: [0; 3],
            ur: [b' '; 8],
            r1: [b' '; 8],
            r2: [b' '; 8],
            name: [b' '; 16],
        }
    }

    /// Set the name (printable ASCII only, padded with spaces, cut at 16).
    pub fn set_name(&mut self, s: &[u8]) {
        self.name = [b' '; 16];
        for (d, &c) in self.name.iter_mut().zip(s.iter()) {
            *d = if (0x20..0x7F).contains(&c) { c } else { b' ' };
        }
    }

    /// Encode the 68 bytes that follow `1A 00`.
    pub fn encode(&self, out: &mut [u8; RECORD_LEN]) -> Option<()> {
        let mut w = W { out, n: 0 };
        w.put(&bcd::u16_to_bcd2(self.group)?);
        w.put(&bcd::u16_to_bcd2(self.channel)?);
        w.put(&[self.select]);
        w.put(&bcd::freq_to_bcd(self.freq_hz)?);
        w.put(&[
            self.mode.code(),
            bcd::to_bcd1(self.filter)?,
            u8::from(self.data),
        ]);
        w.put(&[self.duplex_tone, self.dsql]);
        w.put(&self.rtone);
        w.put(&self.tsql);
        w.put(&self.dtcs);
        w.put(&[self.dv_csql]);
        w.put(&self.offset);
        w.put(&self.ur);
        w.put(&self.r1);
        w.put(&self.r2);
        w.put(&self.name);
        (w.n == RECORD_LEN).then_some(())
    }

    /// Decode the 68 bytes after `1A 00`. `None` if malformed (wrong
    /// length, bad BCD, unknown mode, a text byte that is not printable).
    pub fn decode(b: &[u8]) -> Option<Self> {
        if b.len() != RECORD_LEN {
            return None;
        }
        let mut r = R { b, n: 0 };
        let group = bcd::bcd2_to_u16(r.take(2)?)?;
        let channel = bcd::bcd2_to_u16(r.take(2)?)?;
        let select = r.byte()?;
        if select == BLANK {
            return None;
        }
        let freq_hz = bcd::bcd_to_freq(r.take(5)?)?;
        let mode = Mode::from_code(r.byte()?)?;
        let filter = bcd::bcd1(r.byte()?)?;
        let data = match r.byte()? {
            0 => false,
            1 => true,
            _ => return None,
        };
        let mut m = MemRec::simple(group, channel, freq_hz, mode);
        m.select = select;
        m.filter = filter;
        m.data = data;
        m.duplex_tone = r.byte()?;
        m.dsql = r.byte()?;
        m.rtone.copy_from_slice(r.take(3)?);
        m.tsql.copy_from_slice(r.take(3)?);
        m.dtcs.copy_from_slice(r.take(3)?);
        m.dv_csql = r.byte()?;
        m.offset.copy_from_slice(r.take(3)?);
        m.ur.copy_from_slice(r.take(8)?);
        m.r1.copy_from_slice(r.take(8)?);
        m.r2.copy_from_slice(r.take(8)?);
        m.name.copy_from_slice(r.take(16)?);
        let text_ok = |t: &[u8]| t.iter().all(|c| (0x20..0x7F).contains(c));
        if !(text_ok(&m.ur) && text_ok(&m.r1) && text_ok(&m.r2) && text_ok(&m.name)) {
            return None;
        }
        Some(m)
    }
}

struct W<'a> {
    out: &'a mut [u8; RECORD_LEN],
    n: usize,
}

impl W<'_> {
    fn put(&mut self, s: &[u8]) {
        if let Some(d) = self.out.get_mut(self.n..self.n + s.len()) {
            d.copy_from_slice(s);
            self.n += s.len();
        }
    }
}

struct R<'a> {
    b: &'a [u8],
    n: usize,
}

impl<'a> R<'a> {
    fn take(&mut self, k: usize) -> Option<&'a [u8]> {
        let s = self.b.get(self.n..self.n + k)?;
        self.n += k;
        Some(s)
    }
    fn byte(&mut self) -> Option<u8> {
        self.take(1).and_then(|s| s.first().copied())
    }
}
