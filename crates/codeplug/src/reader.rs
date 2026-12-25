//! Reading `CODEPLUG.BIN` on the radio a block at a time.
//!
//! A [`Reader`] holds the header's section table and one 512-byte block
//! (about 0.7 kB in all); every lookup reads what it needs through the
//! caller's [`Source`] and counts the reads in [`Reader::reads`]. A lookup
//! by key reads one block per index level and one data block: with 500,000
//! stations, three reads for a callsign and four for an ID (the ID index,
//! then the station). Nothing is allocated, and a damaged file gives errors or
//! no results, never a panic.

use crate::compile::{
    self, crc32, index_levels, Sect, BLOCK, MAGIC, SECTIONS, SHAPES, S_CHANNELS, S_DESTS, S_GROUPS,
    S_IDS, S_NEAR, S_PEOPLE, S_SITES, S_SITE_CHANNELS, S_ZONES, S_ZONE_MEMBERS, TABLE_AT,
    TABLE_ENTRY, VERSION,
};

/// Where the blocks come from (the card file).
pub trait Source {
    /// Read block `n` (512 bytes at n * 512) into `buf`; false on a read
    /// error or past the end.
    fn read(&mut self, n: u32, buf: &mut [u8; BLOCK]) -> bool;
}

/// Why a file was refused. The numbers are the C interface's.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Bad {
    /// A block could not be read.
    Read = 1,
    /// Not a ShackBox code plug.
    Magic = 2,
    /// A format version this firmware does not know.
    Version = 3,
    /// The header's sizes do not add up.
    Geometry = 4,
    /// The CRC does not match: the file is damaged.
    Crc = 5,
}

impl Bad {
    pub fn text(self) -> &'static str {
        match self {
            Bad::Read => "card read error",
            Bad::Magic => "not a code plug file",
            Bad::Version => "code plug from a newer builder",
            Bad::Geometry => "code plug damaged (sizes)",
            Bad::Crc => "code plug damaged (CRC)",
        }
    }
}

/// A channel as stored.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ChanRec {
    pub ch: u16,
    /// RADIO_* (chirp::Mode).
    pub mode: u8,
    /// compile::FLAG_*.
    pub flags: u8,
    pub rx_hz: u32,
    pub tx_hz: u32,
    /// DMR colour code, YSF TX DG-ID, NXDN RAN or M17 CAN.
    pub code_a: u8,
    /// DMR slot or YSF RX DG-ID.
    pub code_b: u8,
    pub nac: u16,
    /// compile::DEST_*.
    pub dest_kind: u8,
    /// RX group index, 0xFF none.
    pub rxgroup: u8,
    /// Reflector module A..=Z, or 0.
    pub module: u8,
    /// TxRule: 0 always (and every file from before it had this byte), 1
    /// channel free, 2 color code free.
    pub tx_rule: u8,
    /// Talk group, private ID or reflector number.
    pub dest_id: u32,
    /// The destination's name, or the UR / M17 call.
    pub dest_text: [u8; 16],
    pub rpt1: [u8; 8],
    pub rpt2: [u8; 8],
    /// kind (0 none, 1 tone, 2 DCS), inverted, value.
    pub tx_sq: (u8, u8, u16),
    pub rx_sq: (u8, u8, u16),
    pub lat: i32,
    pub lon: i32,
    pub name: [u8; 16],
    pub comment: [u8; 24],
    pub site: [u8; 10],
    /// The destination's record in the book order (0xFFFF none): use
    /// [`Reader::dest`] by mode, kind and ID instead.
    pub dest_index: u16,
}

/// A station as stored.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct PersonRec {
    pub call: [u8; 10],
    /// DMR IDs the station has (only the first two are stored here; the
    /// ID index holds all).
    pub n_dmr: u8,
    pub dmr: [u32; 2],
    pub nxdn: u32,
    pub p25: u32,
    pub name: [u8; 24],
    pub city: [u8; 16],
    pub state: [u8; 12],
    pub country: [u8; 16],
}

/// A destination as stored.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct DestRec {
    pub mode: u8,
    /// crate::Kind as u8.
    pub kind: u8,
    pub id: u32,
    pub module: u8,
    pub name: [u8; 16],
    pub network: [u8; 8],
    pub host: [u8; 30],
    pub port: u16,
}

/// A repeater site as stored: its channels are `n` entries from `first`
/// of the site-channel section.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct SiteRec {
    pub call: [u8; 10],
    pub has_pos: bool,
    pub lat: i32,
    pub lon: i32,
    pub first: u32,
    pub n: u16,
}

/// A zone as stored.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ZoneRec {
    pub name: [u8; 16],
    pub first: u32,
    pub n: u16,
}

/// An RX group list as stored: members are kind << 24 | ID.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct GroupRec {
    pub name: [u8; 16],
    pub mode: u8,
    pub n: u8,
    pub members: [u32; 32],
}

/// A channel near a position.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Near {
    pub ch: u16,
    /// Kilometres, about (within a percent or two at these distances).
    pub km: u32,
}

/// The reader (see the module docs).
pub struct Reader<S: Source> {
    src: S,
    buf: [u8; BLOCK],
    cur: u32,
    total: u32,
    sects: [Sect; SECTIONS],
    /// Blocks read since open (a cached block is not read again).
    pub reads: u32,
}

fn le16(b: &[u8], at: usize) -> u16 {
    b.get(at..at + 2)
        .and_then(|s| s.try_into().ok())
        .map_or(0, u16::from_le_bytes)
}

fn le32(b: &[u8], at: usize) -> u32 {
    b.get(at..at + 4)
        .and_then(|s| s.try_into().ok())
        .map_or(0, u32::from_le_bytes)
}

fn be32(b: &[u8], at: usize) -> u32 {
    b.get(at..at + 4)
        .and_then(|s| s.try_into().ok())
        .map_or(0, u32::from_be_bytes)
}

fn copy<const N: usize>(b: &[u8], at: usize) -> [u8; N] {
    let mut o = [0u8; N];
    if let Some(s) = b.get(at..at + N) {
        o.copy_from_slice(s);
    }
    o
}

/// The text of a zero-padded field.
pub fn text(b: &[u8]) -> &[u8] {
    let n = b.iter().position(|&c| c == 0).unwrap_or(b.len());
    b.get(..n).unwrap_or(&[])
}

const COS_DEG: [u16; 91] = [
    10000, 9998, 9994, 9986, 9976, 9962, 9945, 9925, 9903, 9877, 9848, 9816, 9781, 9744, 9703,
    9659, 9613, 9563, 9511, 9455, 9397, 9336, 9272, 9205, 9135, 9063, 8988, 8910, 8829, 8746, 8660,
    8572, 8480, 8387, 8290, 8192, 8090, 7986, 7880, 7771, 7660, 7547, 7431, 7314, 7193, 7071, 6947,
    6820, 6691, 6561, 6428, 6293, 6157, 6018, 5878, 5736, 5592, 5446, 5299, 5150, 5000, 4848, 4695,
    4540, 4384, 4226, 4067, 3907, 3746, 3584, 3420, 3256, 3090, 2924, 2756, 2588, 2419, 2250, 2079,
    1908, 1736, 1564, 1392, 1219, 1045, 872, 698, 523, 349, 175, 0,
];

fn isqrt(v: u64) -> u64 {
    if v < 2 {
        return v;
    }
    let mut x = v;
    let mut y = x.div_ceil(2);
    while y < x {
        x = y;
        y = (x + v / x) / 2;
    }
    x
}

/// Distance in km between two positions (millionths of a degree), flat
/// earth scaled by the cosine of the mean latitude: good to a percent or
/// two over the few hundred km a repeater search covers.
pub fn km(lat1: i32, lon1: i32, lat2: i32, lon2: i32) -> u32 {
    let dlat = i64::from(lat2) - i64::from(lat1);
    let mut dlon = i64::from(lon2) - i64::from(lon1);
    if dlon > 180_000_000 {
        dlon -= 360_000_000;
    } else if dlon < -180_000_000 {
        dlon += 360_000_000;
    }
    let mid = ((i64::from(lat1) + i64::from(lat2)) / 2).unsigned_abs() / 1_000_000;
    let c = i64::from(COS_DEG.get(mid as usize).copied().unwrap_or(0));
    let x = dlon * c / 10_000;
    let d = isqrt((x * x + dlat * dlat) as u64);
    // 111.195 km a degree
    (d * 111_195 / 1_000_000_000) as u32
}

impl<S: Source> Reader<S> {
    /// Read and check the header (not the CRC: see [`Reader::verify`]).
    pub fn open(src: S) -> Result<Self, Bad> {
        let mut r = Reader {
            src,
            buf: [0; BLOCK],
            cur: u32::MAX,
            total: 0,
            sects: [Sect::default(); SECTIONS],
            reads: 0,
        };
        r.block(0)?;
        let h = &r.buf;
        if h.get(0..4) != Some(&MAGIC[..]) {
            return Err(Bad::Magic);
        }
        if le16(h, 4) != VERSION {
            return Err(Bad::Version);
        }
        if le16(h, 6) as usize != BLOCK {
            return Err(Bad::Geometry);
        }
        let total = le32(h, 8);
        let mut at = 1u32;
        let mut sects = [Sect::default(); SECTIONS];
        for (i, s) in sects.iter_mut().enumerate() {
            let o = TABLE_AT + TABLE_ENTRY * i;
            let x = Sect {
                first: le32(h, o),
                count: le32(h, o + 4),
                rec: le16(h, o + 8),
                key: le16(h, o + 10),
                levels: h.get(o + 12).copied().unwrap_or(0),
                per: le16(h, o + 14),
            };
            let (rec, key) = SHAPES.get(i).copied().unwrap_or((0, 0));
            let want_levels = index_levels(x.data_blocks(), key).1 as u8;
            if x.first != at
                || x.rec as usize != rec
                || x.key as usize != key
                || x.per as usize != compile::per_block(rec)
                || x.levels != want_levels
            {
                return Err(Bad::Geometry);
            }
            at = at.checked_add(x.blocks()).ok_or(Bad::Geometry)?;
            *s = x;
        }
        if at != total {
            return Err(Bad::Geometry);
        }
        r.total = total;
        r.sects = sects;
        Ok(r)
    }

    /// Read every block and check the CRC (once after the file changes:
    /// a 10 MB file is 20,000 reads).
    pub fn verify(&mut self) -> Result<(), Bad> {
        let mut crc = 0u32;
        for n in 0..self.total {
            self.block(n)?;
            if n == 0 {
                let mut b = self.buf;
                if let Some(f) = b.get_mut(12..16) {
                    f.fill(0);
                }
                crc = crc32(crc, &b);
            } else {
                crc = crc32(crc, &self.buf);
            }
        }
        self.block(0)?;
        if le32(&self.buf, 12) != crc {
            return Err(Bad::Crc);
        }
        Ok(())
    }

    pub fn into_source(self) -> S {
        self.src
    }

    /// The file's blocks.
    pub fn blocks(&self) -> u32 {
        self.total
    }

    /// Records in section `s` (compile::S_*).
    pub fn count(&self, s: usize) -> u32 {
        self.sects.get(s).map_or(0, |x| x.count)
    }

    fn block(&mut self, n: u32) -> Result<(), Bad> {
        if self.cur == n {
            return Ok(());
        }
        self.cur = u32::MAX;
        self.reads = self.reads.saturating_add(1);
        if !self.src.read(n, &mut self.buf) {
            return Err(Bad::Read);
        }
        self.cur = n;
        Ok(())
    }

    /// Record `i` of section `s`, copied into `out` (record size).
    fn rec(&mut self, s: usize, i: u32, out: &mut [u8]) -> Result<(), Bad> {
        let x = self.sects.get(s).copied().ok_or(Bad::Geometry)?;
        if i >= x.count || x.per == 0 {
            return Err(Bad::Geometry);
        }
        let per = u32::from(x.per);
        self.block(x.first + i / per)?;
        let at = (i % per) as usize * x.rec as usize;
        let src = self.buf.get(at..at + x.rec as usize).ok_or(Bad::Geometry)?;
        out.get_mut(..x.rec as usize)
            .ok_or(Bad::Geometry)?
            .copy_from_slice(src);
        Ok(())
    }

    /// The first record of section `s` whose key is not less than `key`
    /// (`count` if none). Where one key is held by several records that
    /// cross a block boundary (an ID on two callsigns), the first of them in
    /// the later block.
    pub fn lower_bound(&mut self, s: usize, key: &[u8]) -> Result<u32, Bad> {
        let x = self.sects.get(s).copied().ok_or(Bad::Geometry)?;
        let kl = x.key as usize;
        if x.count == 0 || kl == 0 || key.len() != kl {
            return Ok(x.count);
        }
        let data = x.data_blocks();
        let (lv, nl) = index_levels(data, kl);
        let per_k = (BLOCK / kl) as u32;
        let mut child = 0u32;
        let mut at = x.first + data;
        for lvl in (0..nl).rev() {
            let blocks = lv.get(lvl).copied().unwrap_or(0);
            let entries = if lvl == 0 {
                data
            } else {
                lv.get(lvl - 1).copied().unwrap_or(0)
            };
            self.block(at + child)?;
            let first = child * per_k;
            let n = entries.saturating_sub(first).min(per_k);
            // the last child whose first key is not above `key` (so an
            // exact match is found in the block it starts, with no read
            // of the block before)
            let mut pick = 0u32;
            for e in 1..n {
                let o = (e * x.key as u32) as usize;
                match self.buf.get(o..o + kl) {
                    Some(k) if k <= key => pick = e,
                    _ => break,
                }
            }
            child = first + pick;
            at += blocks;
        }
        // the data block
        let per = u32::from(x.per);
        let d = child;
        self.block(x.first + d)?;
        let n = x.count.saturating_sub(d * per).min(per);
        for r in 0..n {
            let o = (r * u32::from(x.rec)) as usize;
            match self.buf.get(o..o + kl) {
                Some(k) if k >= key => return Ok(d * per + r),
                Some(_) => {}
                None => return Err(Bad::Geometry),
            }
        }
        Ok(((d + 1) * per).min(x.count))
    }

    // ---------------------------------------------------- the lookups

    /// Channel `i` in number order.
    pub fn channel_at(&mut self, i: u32) -> Result<ChanRec, Bad> {
        let mut r = [0u8; 128];
        self.rec(S_CHANNELS, i, &mut r)?;
        Ok(ChanRec {
            ch: u16::from_be_bytes([r[0], r[1]]),
            mode: r[2],
            flags: r[3],
            rx_hz: le32(&r, 4),
            tx_hz: le32(&r, 8),
            code_a: r[12],
            code_b: r[13],
            nac: le16(&r, 14),
            dest_kind: r[16],
            rxgroup: r[17],
            module: r[18],
            tx_rule: r[19],
            dest_id: le32(&r, 20),
            dest_text: copy(&r, 24),
            rpt1: copy(&r, 40),
            rpt2: copy(&r, 48),
            tx_sq: (r[56], r[57], le16(&r, 58)),
            rx_sq: (r[60], r[61], le16(&r, 62)),
            lat: le32(&r, 64) as i32,
            lon: le32(&r, 68) as i32,
            name: copy(&r, 72),
            comment: copy(&r, 88),
            site: copy(&r, 112),
            dest_index: le16(&r, 122),
        })
    }

    /// The channel numbered `ch`.
    pub fn channel(&mut self, ch: u16) -> Result<Option<ChanRec>, Bad> {
        let i = self.lower_bound(S_CHANNELS, &ch.to_be_bytes())?;
        if i >= self.count(S_CHANNELS) {
            return Ok(None);
        }
        let c = self.channel_at(i)?;
        Ok((c.ch == ch).then_some(c))
    }

    pub fn zone(&mut self, i: u32) -> Result<ZoneRec, Bad> {
        let mut r = [0u8; 24];
        self.rec(S_ZONES, i, &mut r)?;
        Ok(ZoneRec {
            name: copy(&r, 0),
            first: le32(&r, 16),
            n: le16(&r, 20),
        })
    }

    /// The `k`th channel number of zone `z`.
    pub fn zone_channel(&mut self, z: &ZoneRec, k: u16) -> Result<u16, Bad> {
        if k >= z.n {
            return Err(Bad::Geometry);
        }
        let mut r = [0u8; 2];
        self.rec(S_ZONE_MEMBERS, z.first + u32::from(k), &mut r)?;
        Ok(u16::from_le_bytes(r))
    }

    pub fn group(&mut self, i: u32) -> Result<GroupRec, Bad> {
        let mut r = [0u8; 148];
        self.rec(S_GROUPS, i, &mut r)?;
        let mut members = [0u32; 32];
        for (j, m) in members.iter_mut().enumerate() {
            *m = le32(&r, 20 + 4 * j);
        }
        Ok(GroupRec {
            name: copy(&r, 0),
            mode: r[16],
            n: r[17],
            members,
        })
    }

    /// Destination `i` in (mode, kind, ID) order.
    pub fn dest_at(&mut self, i: u32) -> Result<DestRec, Bad> {
        let mut r = [0u8; 64];
        self.rec(S_DESTS, i, &mut r)?;
        Ok(DestRec {
            mode: r[0],
            kind: r[1],
            id: be32(&r, 2),
            module: r[6],
            name: copy(&r, 8),
            network: copy(&r, 24),
            host: copy(&r, 32),
            port: le16(&r, 62),
        })
    }

    /// A destination by mode (RADIO_*), kind (1 group, 2 private, 3 all,
    /// 4 reflector) and ID: the name to show for a heard talk group.
    pub fn dest(&mut self, mode: u8, kind: u8, id: u32) -> Result<Option<DestRec>, Bad> {
        let mut key = [mode, kind, 0, 0, 0, 0];
        if let Some(k) = key.get_mut(2..6) {
            k.copy_from_slice(&id.to_be_bytes());
        }
        let i = self.lower_bound(S_DESTS, &key)?;
        if i >= self.count(S_DESTS) {
            return Ok(None);
        }
        let d = self.dest_at(i)?;
        Ok((d.mode == mode && d.kind == kind && d.id == id).then_some(d))
    }

    /// Station `i` in callsign order.
    pub fn person_at(&mut self, i: u32) -> Result<PersonRec, Bad> {
        let mut r = [0u8; 96];
        self.rec(S_PEOPLE, i, &mut r)?;
        Ok(PersonRec {
            call: copy(&r, 0),
            n_dmr: r[10],
            dmr: [le32(&r, 12), le32(&r, 16)],
            nxdn: le32(&r, 20),
            p25: le32(&r, 24),
            name: copy(&r, 28),
            city: copy(&r, 52),
            state: copy(&r, 68),
            country: copy(&r, 80),
        })
    }

    /// The station heard with ID `id` of `kind` (compile::ID_DMR, ID_NXDN,
    /// ID_P25): the caller's callsign and name.
    pub fn person_by_id(&mut self, kind: u8, id: u32) -> Result<Option<PersonRec>, Bad> {
        if id == 0 || id > 0xFF_FFFF {
            return Ok(None);
        }
        let b = id.to_be_bytes();
        let key = [kind, b[1], b[2], b[3]];
        let i = self.lower_bound(S_IDS, &key)?;
        if i >= self.count(S_IDS) {
            return Ok(None);
        }
        let mut r = [0u8; 8];
        self.rec(S_IDS, i, &mut r)?;
        if r.get(..4) != Some(&key[..]) {
            return Ok(None);
        }
        self.person_at(be32(&r, 4)).map(Some)
    }

    /// The station with callsign `call` exactly (upper case).
    pub fn person_by_call(&mut self, call: &[u8]) -> Result<Option<PersonRec>, Bad> {
        if call.is_empty() || call.len() > 10 {
            return Ok(None);
        }
        let mut key = [0u8; 10];
        if let Some(k) = key.get_mut(..call.len()) {
            k.copy_from_slice(call);
        }
        let i = self.lower_bound(S_PEOPLE, &key)?;
        if i >= self.count(S_PEOPLE) {
            return Ok(None);
        }
        let p = self.person_at(i)?;
        Ok((p.call == key).then_some(p))
    }

    /// Stations whose callsign starts with `prefix` (upper case), in
    /// callsign order, skipping the first `skip`: as many as fit in `out`.
    /// The number written.
    pub fn people_by_call(
        &mut self,
        prefix: &[u8],
        skip: u32,
        out: &mut [PersonRec],
    ) -> Result<usize, Bad> {
        if prefix.len() > 10 {
            return Ok(0);
        }
        let mut key = [0u8; 10];
        if let Some(k) = key.get_mut(..prefix.len()) {
            k.copy_from_slice(prefix);
        }
        let mut i = self.lower_bound(S_PEOPLE, &key)?.saturating_add(skip);
        let n = self.count(S_PEOPLE);
        let mut got = 0usize;
        while got < out.len() && i < n {
            let p = self.person_at(i)?;
            if p.call.get(..prefix.len()) != Some(prefix) {
                break;
            }
            if let Some(slot) = out.get_mut(got) {
                *slot = p;
            }
            got += 1;
            i += 1;
        }
        Ok(got)
    }

    /// Site `i` in callsign order.
    pub fn site_at(&mut self, i: u32) -> Result<SiteRec, Bad> {
        let mut r = [0u8; 32];
        self.rec(S_SITES, i, &mut r)?;
        Ok(SiteRec {
            call: copy(&r, 0),
            lat: le32(&r, 12) as i32,
            lon: le32(&r, 16) as i32,
            first: le32(&r, 20),
            n: le16(&r, 24),
            has_pos: r[26] != 0,
        })
    }

    /// The site with callsign `call` (upper case): every mode it carries
    /// is one of its channels.
    pub fn site(&mut self, call: &[u8]) -> Result<Option<SiteRec>, Bad> {
        if call.len() > 10 {
            return Ok(None);
        }
        let mut key = [0u8; 10];
        if let Some(k) = key.get_mut(..call.len()) {
            k.copy_from_slice(call);
        }
        let i = self.lower_bound(S_SITES, &key)?;
        if i >= self.count(S_SITES) {
            return Ok(None);
        }
        let s = self.site_at(i)?;
        Ok((s.call == key).then_some(s))
    }

    /// The `k`th channel number of site `s` (in channel order).
    pub fn site_channel(&mut self, s: &SiteRec, k: u16) -> Result<u16, Bad> {
        if k >= s.n {
            return Err(Bad::Geometry);
        }
        let mut r = [0u8; 2];
        self.rec(S_SITE_CHANNELS, s.first + u32::from(k), &mut r)?;
        Ok(u16::from_le_bytes(r))
    }

    /// The channels with a position nearest (`lat`, `lon`), searching the
    /// 1-degree squares within `ring` squares of it (1: the 3 x 3 around,
    /// about 100 to 300 km): nearest first, as many as fit in `out`. The
    /// number written.
    pub fn near(&mut self, lat: i32, lon: i32, ring: i32, out: &mut [Near]) -> Result<usize, Bad> {
        let mut got = 0usize;
        let la0 = lat.div_euclid(1_000_000);
        let lo0 = lon.div_euclid(1_000_000);
        let ring = ring.clamp(0, 3);
        let n = self.count(S_NEAR);
        for dla in -ring..=ring {
            let la = la0 + dla;
            if !(-90..=89).contains(&la) {
                continue;
            }
            for dlo in -ring..=ring {
                let lo = (lo0 + dlo + 180).rem_euclid(360) - 180;
                let c = compile::cell(la * 1_000_000, lo * 1_000_000);
                let mut key = [0u8; 6];
                if let Some(k) = key.get_mut(..4) {
                    k.copy_from_slice(&c.to_be_bytes());
                }
                let mut i = self.lower_bound(S_NEAR, &key)?;
                while i < n {
                    let mut r = [0u8; 16];
                    self.rec(S_NEAR, i, &mut r)?;
                    if be32(&r, 0) != c {
                        break;
                    }
                    let nr = Near {
                        ch: u16::from_be_bytes([r[4], r[5]]),
                        km: km(lat, lon, le32(&r, 6) as i32, le32(&r, 10) as i32),
                    };
                    // insert, nearest first
                    let mut at = got;
                    while at > 0 && out.get(at - 1).is_some_and(|p| p.km > nr.km) {
                        at -= 1;
                    }
                    if at < out.len() {
                        let end = got.min(out.len() - 1);
                        if let Some(sl) = out.get_mut(at..=end) {
                            sl.rotate_right(1);
                        }
                        if let Some(slot) = out.get_mut(at) {
                            *slot = nr;
                        }
                        got = (got + 1).min(out.len());
                    }
                    i += 1;
                }
            }
        }
        Ok(got)
    }
}

/// A [`Source`] over a file held in memory (tests, the PC tools).
pub struct Mem<'a>(pub &'a [u8]);

impl Source for Mem<'_> {
    fn read(&mut self, n: u32, buf: &mut [u8; BLOCK]) -> bool {
        let at = n as usize * BLOCK;
        match self.0.get(at..at + BLOCK) {
            Some(s) => {
                buf.copy_from_slice(s);
                true
            }
            None => false,
        }
    }
}

/// Section numbers again, for callers that only use the reader.
pub use crate::compile::{
    S_CHANNELS as CHANNELS, S_DESTS as DESTS, S_GROUPS as GROUPS, S_IDS as IDS,
    S_NEAR as NEAR_SECT, S_PEOPLE as PEOPLE, S_SITES as SITES, S_ZONES as ZONES,
};
