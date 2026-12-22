//! A DMR/P25 contact picker over the on-card `IDS.BIN` database.
//!
//! `IDS.BIN` is OpenDMR's "ODID" format (`\IC-705\IDS.BIN`, built on the PC
//! by OpenDMR `tools/ids/id_db.py` from RadioID's user list): for a DMR or
//! P25 ID, the callsign, operator name and place. The firmware
//! (`firmware/src/app/ids.c`, a port of OpenDMR's MIT `dmr_ids.c`) already
//! reads it to look one ID up; this crate adds the other direction a *picker*
//! needs — searching the same file by ID prefix, callsign prefix or name,
//! returning sorted pages of matches.
//!
//! Format (re-derived from the firmware reader and the documented layout, no
//! other-vendor source read): the first 4 KB hold an 80-byte header; the
//! database body follows at offset 4096, and every header offset counts from
//! there. The body holds, in order the header points at: a *block index* (the
//! first ID of each 4 KB block, one `u32` each), the ID blocks themselves
//! (records sorted by ID, bit-packed), a *prefix map* (one country byte per
//! 10000 IDs), a per-country *directory* (callsign-prefix, state and place
//! lists), the country-name list, the operator-name list and an "other
//! places" table. Text lists are front-coded with an offset every 16th entry.
//!
//! Only that on-file block index is used, so an **ID-prefix** search is fast
//! on a large file: it binary-searches the index for the few contiguous ID
//! ranges a decimal prefix covers and scans just those. A **callsign** or
//! **name** search has no on-file index, so it streams every record in ID
//! order (the file's natural, stable order) and tests the one field it needs,
//! resolving the rest only for the records that match. Nothing is built in
//! RAM: the only working memory is the [`Reader`] (one 512-byte file-cache
//! sector plus the header, about 0.6 KB) and the caller's [`Page`].
//!
//! Every read is bounds-checked against the header's sizes and every decode
//! loop is bounded, so a truncated, corrupt or hostile file yields fewer (or
//! no) results, never a panic or a runaway loop. The firmware does not verify
//! the header CRC when it opens the file, and neither does this reader, so it
//! accepts exactly the files the firmware accepts.

#![cfg_attr(not(test), no_std)]
#![forbid(unsafe_code)]

mod text;
pub use text::Text;

// ---- format constants (OpenDMR ODID, as the firmware reads it) ----

/// File magic at offset 0.
pub const MAGIC: [u8; 4] = *b"ODID";
/// The only format version this reader knows.
pub const VERSION: u8 = 1;
/// An ID block is this many bytes, and blocks are aligned to it.
const BLOCK: u32 = 4096;
/// The first byte of every ID block.
const BLOCK_MARK: u8 = 0xD1;
/// A front-coded list stores the offset of every `CHUNK`th entry.
const CHUNK: u32 = 16;
/// IDs are below this (the firmware's cap; 7 decimal digits).
pub const MAX_IDS: u32 = 10_000_000;
/// The longest list entry the format holds (2 state bytes + up to 60 more).
const TEXT_MAX: usize = 80;
/// The header occupies this much; the database body starts here.
const BODY_AT: u32 = 4096;
/// The header is exactly this many bytes.
const HEADER_LEN: usize = 80;

/// Bit-packed number fields, each with its own class widths.
const FIELD_DELTA: usize = 0;
const FIELD_CALL: usize = 1;
const FIELD_NAME: usize = 2;
const FIELD_PLACE: usize = 3;
const FIELD_OTHER: usize = 4;
const FIELDS: usize = 5;

/// A prefix-coded callsign's suffix length (0..=4) picks how many bits its
/// letters were packed into; longer suffixes are stored as text instead.
const SUFFIX_BITS: [i32; 5] = [0, 5, 10, 15, 19];

/// How many matches fill one page.
pub const PAGE: usize = 8;

/// Where the bytes of the file come from (the SD card on the radio; a slice
/// in tests). Mirrors the `Source` other file readers in this workspace use.
pub trait Source {
    /// The file's total size in bytes.
    fn len(&self) -> u32;
    fn is_empty(&self) -> bool {
        self.len() == 0
    }
    /// Read up to `buf.len()` bytes at `offset`; return how many were read
    /// (fewer than asked only at end of file or on an error).
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> usize;
}

/// A byte slice as a [`Source`] (handy in tests and for an in-RAM file).
impl Source for &[u8] {
    fn len(&self) -> u32 {
        (**self).len().min(u32::MAX as usize) as u32
    }
    fn read(&mut self, offset: u32, buf: &mut [u8]) -> usize {
        let off = offset as usize;
        if off >= (**self).len() {
            return 0;
        }
        let n = buf.len().min((**self).len() - off);
        buf[..n].copy_from_slice(&(**self)[off..off + n]);
        n
    }
}

/// Why opening a file failed.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum OpenError {
    /// The file is too short to hold the header.
    Short,
    /// The first four bytes are not `ODID`.
    Magic,
    /// A format version this reader does not know.
    Version,
    /// A header field is impossible (no records, body past the file, a
    /// bit-field class wider than 24, ...).
    Header,
}

/// One contact, as a search returns it. Field sizes match the firmware's
/// `struct ids_info`.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Info {
    pub id: u32,
    pub callsign: Text<16>,
    pub name: Text<48>,
    pub city: Text<40>,
    pub state: Text<32>,
    pub country: Text<32>,
}

/// What to search for. All three are case-insensitive over ASCII.
#[derive(Clone, Copy, Debug)]
pub enum Query<'a> {
    /// IDs whose decimal text starts with these digits (e.g. `"3109"`).
    Id(&'a str),
    /// Callsigns that start with this text (e.g. `"W1"`).
    Call(&'a str),
    /// Operators whose name contains this text (e.g. `"smith"`).
    Name(&'a str),
}

/// One page of results, provided by the caller and filled by [`Reader::search`].
#[derive(Clone, Copy)]
pub struct Page {
    /// The matches on this page, `items[..count]`, sorted by ID ascending.
    pub items: [Info; PAGE],
    /// How many of `items` are filled (0..=`PAGE`).
    pub count: usize,
    /// Whether at least one more match exists after this page.
    pub more: bool,
    /// How many matches were skipped to reach this page (`page * PAGE`, or
    /// the total number of matches when that is smaller).
    pub skipped: u32,
}

impl Default for Page {
    fn default() -> Page {
        Page {
            items: [Info::default(); PAGE],
            count: 0,
            more: false,
            skipped: 0,
        }
    }
}

impl Page {
    /// The matches on this page.
    pub fn results(&self) -> &[Info] {
        &self.items[..self.count]
    }
}

/// The 80-byte ODID header, decoded.
#[derive(Clone, Copy, Default)]
struct Header {
    records: u32,
    blocks: u32,
    countries: u32,
    size: u32,
    // offsets from the body (BODY_AT)
    index: u32,
    prefix: u32,
    country_names: u32,
    directory: u32,
    names: u32,
    other: u32,
    classes: [[u8; 4]; FIELDS],
}

fn rd_u32(b: &[u8], at: usize) -> u32 {
    u32::from_le_bytes([b[at], b[at + 1], b[at + 2], b[at + 3]])
}

impl Header {
    fn parse(b: &[u8; HEADER_LEN]) -> Result<Header, OpenError> {
        if b[0..4] != MAGIC {
            return Err(OpenError::Magic);
        }
        if b[4] != VERSION {
            return Err(OpenError::Version);
        }
        let mut h = Header {
            records: rd_u32(b, 8),
            blocks: rd_u32(b, 12),
            countries: rd_u32(b, 16),
            // b[20] = base (offsets count from BODY_AT, as the firmware reads),
            // b[24] = size, b[28] = reserved
            size: rd_u32(b, 24),
            index: rd_u32(b, 32),
            prefix: rd_u32(b, 36),
            country_names: rd_u32(b, 40),
            directory: rd_u32(b, 44),
            names: rd_u32(b, 48),
            other: rd_u32(b, 52),
            classes: [[0; 4]; FIELDS],
        };
        for (f, cls) in h.classes.iter_mut().enumerate() {
            for (k, c) in cls.iter_mut().enumerate() {
                *c = b[56 + f * 4 + k];
            }
        }
        // b[76] = crc (not verified: the firmware does not verify it either)
        Ok(h)
    }
}

/// An open `IDS.BIN`. Holds one 512-byte file-cache sector; searching needs
/// only this and the caller's [`Page`].
pub struct Reader<S: Source> {
    src: S,
    hdr: Header,
    file_size: u32,
    cache: [u8; 512],
    cache_sector: u32,
    cache_len: u16,
    cache_has: bool,
}

/// A 32-byte window into the bit-packed records of one block.
struct Bits {
    at: u32, // the block's bits begin here (offset from the body)
    bit: u32,
    buffer: [u8; 32],
    buffer_at: u32,
    has: bool,
    failed: bool,
}

impl Bits {
    fn new(at: u32) -> Bits {
        Bits {
            at,
            bit: 0,
            buffer: [0; 32],
            buffer_at: 0,
            has: false,
            failed: false,
        }
    }
}

/// What a record says about its callsign and place, carried across the
/// records of a block (a record may repeat the previous one's).
#[derive(Clone, Copy)]
struct Cur {
    id: u32,
    call_prefix: u32, // 0: `call_text` is the whole callsign
    call_id: u32,     // the ID whose country gives the prefix
    call_text: Text<16>,
    name_no: u32, // 0: `name_inline` holds it
    name_inline: Text<48>,
    place_country: u8, // 0xFF: no place
    place_no: u32,
}

impl Cur {
    /// A record's carried state at the start of a block: no callsign and no
    /// place carried.
    fn fresh() -> Cur {
        Cur {
            id: 0,
            call_prefix: 0,
            call_id: 0,
            call_text: Text::default(),
            name_no: 0,
            name_inline: Text::default(),
            place_country: 0xFF,
            place_no: 0,
        }
    }
}

/// How a block scan continues.
enum Flow {
    /// Stop everything (the page is full and a further match was found).
    Stop,
    /// This ID range is finished; move to the next range.
    RangeDone,
    /// This block is done; move to the next block.
    BlockDone,
}

/// Gathers matches into the caller's page and tracks paging.
struct Collector<'a> {
    page: &'a mut Page,
    skip: u64,
    seen: u64,
}

impl Collector<'_> {
    /// Offer one match (in ascending-ID order). Returns `false` once a match
    /// beyond the page is found, which stops the scan.
    fn offer(&mut self, info: &Info) -> bool {
        if self.seen < self.skip {
            self.seen += 1;
            return true;
        }
        if self.page.count < PAGE {
            self.page.items[self.page.count] = *info;
            self.page.count += 1;
            self.seen += 1;
            return true;
        }
        self.page.more = true;
        false
    }
}

impl<S: Source> Reader<S> {
    /// Open and validate a file. Reads and checks the header the same way the
    /// firmware does.
    pub fn open(mut src: S) -> Result<Reader<S>, OpenError> {
        let file_size = src.len();
        let mut hb = [0u8; HEADER_LEN];
        if file_size < BODY_AT || src.read(0, &mut hb) < HEADER_LEN {
            return Err(OpenError::Short);
        }
        let hdr = Header::parse(&hb)?;
        let body = file_size - BODY_AT;
        if hdr.records == 0
            || hdr.blocks == 0
            || hdr.countries >= 255
            || hdr.size > body
            || hdr.blocks > hdr.size / BLOCK
        {
            return Err(OpenError::Header);
        }
        for cls in &hdr.classes {
            for &c in cls {
                if c > 24 {
                    return Err(OpenError::Header);
                }
            }
        }
        Ok(Reader {
            src,
            hdr,
            file_size,
            cache: [0; 512],
            cache_sector: 0,
            cache_len: 0,
            cache_has: false,
        })
    }

    /// How many records the header claims.
    pub fn records(&self) -> u32 {
        self.hdr.records
    }

    /// How many ID blocks the header claims.
    pub fn blocks(&self) -> u32 {
        self.hdr.blocks
    }

    // ---- raw file access through the one-sector cache ----

    fn load_sector(&mut self, sector: u32) -> bool {
        if self.cache_has && self.cache_sector == sector {
            return self.cache_len > 0;
        }
        let off = match sector.checked_mul(512) {
            Some(o) => o,
            None => return false,
        };
        if off >= self.file_size {
            return false;
        }
        let n = self.src.read(off, &mut self.cache);
        self.cache_has = true;
        self.cache_sector = sector;
        self.cache_len = n.min(512) as u16;
        self.cache_len > 0
    }

    /// Read `out.len()` bytes of the file at `at`; `false` if they are not all
    /// present.
    fn file_read(&mut self, at: u32, out: &mut [u8]) -> bool {
        let end = at as u64 + out.len() as u64;
        if end > self.file_size as u64 {
            return false;
        }
        let mut done = 0usize;
        while done < out.len() {
            let abs = at + done as u32;
            let sector = abs / 512;
            if !self.load_sector(sector) {
                return false;
            }
            let o = (abs % 512) as usize;
            let avail = self.cache_len as usize;
            if o >= avail {
                return false;
            }
            let n = (out.len() - done).min(avail - o);
            out[done..done + n].copy_from_slice(&self.cache[o..o + n]);
            done += n;
        }
        true
    }

    /// Read `out.len()` bytes from the database body at `off` (an offset the
    /// header gives). A read that would run past the body is refused.
    fn db_read(&mut self, off: u32, out: &mut [u8]) -> bool {
        let len = out.len() as u32;
        if off >= self.hdr.size || len > self.hdr.size - off {
            return len == 0 && off <= self.hdr.size;
        }
        self.file_read(BODY_AT + off, out)
    }

    fn db_u32(&mut self, off: u32) -> u32 {
        let mut b = [0u8; 4];
        if self.db_read(off, &mut b) {
            u32::from_le_bytes(b)
        } else {
            0
        }
    }

    // ---- the bit reader (OpenDMR's packing) ----

    fn get_bits(&mut self, r: &mut Bits, width: i32) -> u32 {
        let mut width = width;
        let mut value = 0u32;
        while width > 0 {
            let byte = r.bit / 8;
            let used = (r.bit % 8) as i32;
            let take = (8 - used).min(width);
            if byte >= BLOCK - 4 {
                r.failed = true;
                return 0;
            }
            if !r.has || byte < r.buffer_at || byte >= r.buffer_at + r.buffer.len() as u32 {
                let left = BLOCK - 4 - byte;
                let n = left.min(r.buffer.len() as u32) as usize;
                r.buffer_at = byte;
                r.has = true;
                if !self.db_read(r.at.wrapping_add(byte), &mut r.buffer[..n]) {
                    r.failed = true;
                    return 0;
                }
            }
            let idx = (byte - r.buffer_at) as usize;
            if idx >= r.buffer.len() {
                r.failed = true;
                return 0;
            }
            let bits = (r.buffer[idx] >> (8 - used - take)) as u32 & ((1u32 << take) - 1);
            value = (value << take) | bits;
            r.bit += take as u32;
            width -= take;
        }
        value
    }

    /// A number: a 2-bit class, then that class's width of bits, added to the
    /// class's base.
    fn get_number(&mut self, r: &mut Bits, field: usize) -> u32 {
        let c = self.get_bits(r, 2) as usize;
        let mut base = 0u32;
        for i in 0..c {
            base = base.wrapping_add(1u32 << (self.hdr.classes[field][i] as u32));
        }
        base.wrapping_add(self.get_bits(r, self.hdr.classes[field][c] as i32))
    }

    /// An 8-bit length then that many raw bytes, stored into `out` (extra
    /// bytes are still read, to keep the bit stream aligned).
    fn get_text(&mut self, r: &mut Bits, out: &mut [u8]) -> usize {
        let length = self.get_bits(r, 8);
        let mut got = 0usize;
        for i in 0..length {
            let c = self.get_bits(r, 8) as u8;
            let i = i as usize;
            if i < out.len() {
                out[i] = c;
                got = i + 1;
            }
        }
        got
    }

    // ---- text lists (front-coded) ----

    /// Entry `n` of the front-coded list at `list`, into `out` (truncated to
    /// `out.len()`); `Some(len)` written, or `None` if there is no such entry.
    fn list_entry(&mut self, list: u32, n: u32, out: &mut [u8]) -> Option<usize> {
        if n >= self.db_u32(list) {
            return None;
        }
        let at = self.db_u32(list.wrapping_add(4).wrapping_add(4 * (n / CHUNK)));
        let mut at = at.wrapping_add(list);
        let mut text = [0u8; TEXT_MAX + 1];
        let mut length = 0u32;
        for _ in 0..=(n % CHUNK) {
            let mut head = [0u8; 2];
            if !self.db_read(at, &mut head) {
                return None;
            }
            let shared = head[0] as u32;
            let add = head[1] as u32;
            if shared > length || (shared + add) as usize > TEXT_MAX {
                return None;
            }
            if add > 0
                && !self.db_read(
                    at.wrapping_add(2),
                    &mut text[shared as usize..(shared + add) as usize],
                )
            {
                return None;
            }
            length = shared + add;
            at = at.wrapping_add(2 + add);
        }
        let n = (length as usize).min(out.len());
        out[..n].copy_from_slice(&text[..n]);
        Some(n)
    }

    fn list_into<const N: usize>(&mut self, list: u32, n: u32, out: &mut Text<N>) -> bool {
        let mut buf = [0u8; N];
        match self.list_entry(list, n, &mut buf) {
            Some(len) => {
                out.set(&buf[..len]);
                true
            }
            None => false,
        }
    }

    /// The country of an ID (its prefix-map byte), `0xFF` if none.
    fn country_of(&mut self, id: u32) -> u8 {
        if id >= MAX_IDS {
            return 0xFF;
        }
        let mut b = [0u8; 1];
        let country = if self.db_read(self.hdr.prefix.wrapping_add(id / 10000), &mut b) {
            b[0]
        } else {
            0xFF
        };
        if (country as u32) < self.hdr.countries {
            country
        } else {
            0xFF
        }
    }

    // ---- decoding one record ----

    /// Decode the record `n` of the block (0-based) at the current bit
    /// position, updating `cur`. `current` is the ID so far.
    fn decode_record(&mut self, r: &mut Bits, n: u32, current: &mut u32, cur: &mut Cur) {
        if n > 0 {
            *current = current.wrapping_add(self.get_number(r, FIELD_DELTA));
        }
        let sym = self.get_number(r, FIELD_CALL);
        if sym == 1 {
            let mut b = [0u8; 16];
            let l = self.get_text(r, &mut b);
            cur.call_prefix = 0;
            cur.call_text.set(&b[..l]);
        } else if sym >= 2 {
            let length = self.get_bits(r, 3);
            let width = if length < 5 {
                SUFFIX_BITS[length as usize]
            } else {
                0
            };
            let mut value = self.get_bits(r, width);
            cur.call_id = *current;
            cur.call_prefix = sym - 1;
            let mut letters = [0u8; 16];
            let mut len = 0usize;
            if length < 5 {
                len = length as usize;
                for i in (0..len).rev() {
                    letters[i] = b'A' + (value % 26) as u8;
                    value /= 26;
                }
            }
            cur.call_text.set(&letters[..len]);
        }
        // sym == 0: the callsign is carried from the previous record.
        let name_no = self.get_number(r, FIELD_NAME);
        cur.name_no = name_no;
        if name_no == 0 {
            let mut b = [0u8; 48];
            let l = self.get_text(r, &mut b);
            cur.name_inline.set(&b[..l]);
        }
        let psym = self.get_number(r, FIELD_PLACE);
        if psym == 1 {
            let other_idx = self.get_number(r, FIELD_OTHER);
            let other = self.db_u32(self.hdr.other.wrapping_add(4u32.wrapping_mul(other_idx)));
            cur.place_country = (other >> 24) as u8;
            cur.place_no = other & 0x00FF_FFFF;
        } else if psym >= 2 {
            cur.place_country = self.country_of(*current);
            cur.place_no = psym - 2;
        }
        // psym == 0: the place is carried from the previous record.
        cur.id = *current;
    }

    // ---- resolving a record's fields to text ----

    fn resolve_call(&mut self, cur: &Cur, out: &mut Text<16>) -> bool {
        if cur.call_prefix > 0 {
            let country = self.country_of(cur.call_id);
            if country == 0xFF {
                return false;
            }
            let list = self.db_u32(self.hdr.directory.wrapping_add(12 * country as u32));
            let mut pre = [0u8; 16];
            let len = match self.list_entry(list, cur.call_prefix - 1, &mut pre) {
                Some(l) => l,
                None => return false,
            };
            out.set(&pre[..len]);
            out.push(cur.call_text.as_bytes());
        } else {
            *out = cur.call_text;
        }
        true
    }

    fn resolve_name(&mut self, cur: &Cur, out: &mut Text<48>) -> bool {
        if cur.name_no > 0 {
            self.list_into(self.hdr.names, cur.name_no - 1, out)
        } else {
            *out = cur.name_inline;
            true
        }
    }

    fn resolve_place(&mut self, cur: &Cur, info: &mut Info) {
        let pc = cur.place_country as u32;
        if pc >= self.hdr.countries {
            return;
        }
        let lists = self.hdr.directory.wrapping_add(12 * pc);
        let places = self.db_u32(lists.wrapping_add(8));
        let mut buf = [0u8; TEXT_MAX + 1];
        if let Some(len) = self.list_entry(places, cur.place_no, &mut buf) {
            if len >= 2 {
                let state = ((buf[0] as u32) << 8) | buf[1] as u32;
                info.city.set(&buf[2..len]);
                if state != 0xFFFF {
                    let states = self.db_u32(lists.wrapping_add(4));
                    self.list_into(states, state, &mut info.state);
                }
            }
        }
        self.list_into(self.hdr.country_names, pc, &mut info.country);
    }

    /// Fill a full [`Info`] for a decoded record; `false` if the callsign or
    /// name cannot be resolved (the firmware treats such a record as absent).
    fn full_info(&mut self, cur: &Cur, info: &mut Info) -> bool {
        *info = Info {
            id: cur.id,
            ..Info::default()
        };
        if !self.resolve_call(cur, &mut info.callsign) {
            return false;
        }
        if !self.resolve_name(cur, &mut info.name) {
            return false;
        }
        self.resolve_place(cur, info);
        true
    }

    // ---- block scanning ----

    /// The block whose range contains `id` (the greatest block whose first ID
    /// is `<= id`), or 0 if `id` is below the first block.
    fn find_block(&mut self, id: u32) -> u32 {
        if self.hdr.blocks == 0 {
            return 0;
        }
        if id < self.db_u32(self.hdr.index) {
            return 0;
        }
        let (mut low, mut high) = (0u32, self.hdr.blocks - 1);
        while low < high {
            let mid = (low + high).div_ceil(2);
            if self.db_u32(self.hdr.index.wrapping_add(4 * mid)) <= id {
                low = mid;
            } else {
                high = mid - 1;
            }
        }
        low
    }

    /// Scan one block, offering matches in `[id_lo, id_hi)` that satisfy the
    /// query to the collector.
    fn scan_block(
        &mut self,
        block: u32,
        q: &Query,
        col: &mut Collector,
        id_lo: u32,
        id_hi: u32,
    ) -> Flow {
        let mut head = [0u8; 4];
        if !self.db_read(block.wrapping_mul(BLOCK), &mut head) || head[0] != BLOCK_MARK {
            return Flow::BlockDone;
        }
        let count = head[2] as u32 | (head[3] as u32) << 8;
        let mut r = Bits::new(block.wrapping_mul(BLOCK) + 4);
        let mut current = self.db_u32(self.hdr.index.wrapping_add(4 * block));
        let mut cur = Cur::fresh();
        for n in 0..count {
            self.decode_record(&mut r, n, &mut current, &mut cur);
            if r.failed {
                return Flow::BlockDone;
            }
            if current >= id_hi {
                return Flow::RangeDone;
            }
            if current < id_lo || current >= MAX_IDS {
                continue;
            }
            let mut info = Info::default();
            let matched = match q {
                Query::Id(_) => self.full_info(&cur, &mut info),
                Query::Call(s) => {
                    let mut call = Text::<16>::default();
                    self.resolve_call(&cur, &mut call)
                        && starts_with_ci(call.as_bytes(), s.as_bytes())
                        && self.build_from_call(&cur, call, &mut info)
                }
                Query::Name(s) => {
                    let mut name = Text::<48>::default();
                    self.resolve_name(&cur, &mut name)
                        && contains_ci(name.as_bytes(), s.as_bytes())
                        && self.build_from_name(&cur, name, &mut info)
                }
            };
            if matched && !col.offer(&info) {
                return Flow::Stop;
            }
        }
        Flow::BlockDone
    }

    /// Finish an [`Info`] for a call match whose callsign is already resolved.
    fn build_from_call(&mut self, cur: &Cur, call: Text<16>, info: &mut Info) -> bool {
        *info = Info {
            id: cur.id,
            callsign: call,
            ..Info::default()
        };
        if !self.resolve_name(cur, &mut info.name) {
            return false;
        }
        self.resolve_place(cur, info);
        true
    }

    /// Finish an [`Info`] for a name match whose name is already resolved.
    fn build_from_name(&mut self, cur: &Cur, name: Text<48>, info: &mut Info) -> bool {
        *info = Info {
            id: cur.id,
            name,
            ..Info::default()
        };
        if !self.resolve_call(cur, &mut info.callsign) {
            return false;
        }
        self.resolve_place(cur, info);
        true
    }

    /// Search the database and fill `page` with the `page_no`th page (0-based)
    /// of matches, sorted by ID ascending.
    pub fn search(&mut self, q: Query, page_no: u32, page: &mut Page) {
        *page = Page::default();
        let mut col = Collector {
            page,
            skip: page_no as u64 * PAGE as u64,
            seen: 0,
        };
        match q {
            Query::Id(s) => {
                let ranges = id_prefix_ranges(s);
                'ranges: for rng in ranges.iter().take(ranges_len(&ranges)) {
                    let (lo, hi) = *rng;
                    let mut b = self.find_block(lo);
                    loop {
                        match self.scan_block(b, &q, &mut col, lo, hi) {
                            Flow::Stop => break 'ranges,
                            Flow::RangeDone => break,
                            Flow::BlockDone => {
                                b += 1;
                                if b >= self.hdr.blocks {
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            Query::Call(s) | Query::Name(s) => {
                if s.is_empty() {
                    return;
                }
                let mut b = 0u32;
                while b < self.hdr.blocks {
                    match self.scan_block(b, &q, &mut col, 0, u32::MAX) {
                        Flow::Stop => break,
                        _ => b += 1,
                    }
                }
            }
        }
        let count = col.page.count as u64;
        col.page.skipped = (col.seen - count).min(u32::MAX as u64) as u32;
    }
}

// ---- ID-prefix ranges ----

/// The contiguous ID ranges a decimal prefix covers, in ascending order.
/// A fixed-size array (at most one range per decimal length, 1..=7) with an
/// end marker of `(0, 0)`.
type Ranges = [(u32, u32); 8];

fn ranges_len(r: &Ranges) -> usize {
    r.iter().take_while(|&&(lo, hi)| hi > lo).count()
}

fn id_prefix_ranges(s: &str) -> Ranges {
    let mut out: Ranges = [(0, 0); 8];
    let b = s.as_bytes();
    // Only decimal digits, and no ID has a leading zero.
    if b.is_empty() || b.len() > 7 || b[0] == b'0' || !b.iter().all(|c| c.is_ascii_digit()) {
        return out;
    }
    let mut p = 0u64;
    for &c in b {
        p = p * 10 + (c - b'0') as u64;
    }
    let base_len = b.len();
    let mut i = 0usize;
    for len in base_len..=7 {
        let scale = 10u64.pow((len - base_len) as u32);
        let lo = p * scale;
        let hi = (p + 1) * scale;
        let lo = lo.max(1);
        let hi = hi.min(MAX_IDS as u64);
        if lo < hi && i < out.len() {
            out[i] = (lo as u32, hi as u32);
            i += 1;
        }
    }
    out
}

// ---- case-insensitive ASCII matching ----

fn eq_ci(a: u8, b: u8) -> bool {
    a.eq_ignore_ascii_case(&b)
}

fn starts_with_ci(hay: &[u8], needle: &[u8]) -> bool {
    needle.len() <= hay.len() && hay.iter().zip(needle).all(|(&a, &b)| eq_ci(a, b))
}

fn contains_ci(hay: &[u8], needle: &[u8]) -> bool {
    if needle.is_empty() {
        return true;
    }
    if needle.len() > hay.len() {
        return false;
    }
    (0..=hay.len() - needle.len()).any(|i| starts_with_ci(&hay[i..], needle))
}

#[cfg(test)]
mod unit {
    use super::*;

    #[test]
    fn id_ranges_for_a_prefix() {
        let r = id_prefix_ranges("31");
        let got: &[(u32, u32)] = &r[..ranges_len(&r)];
        assert_eq!(
            got,
            &[
                (31, 32),
                (310, 320),
                (3100, 3200),
                (31000, 32000),
                (310000, 320000),
                (3100000, 3200000)
            ]
        );
    }

    #[test]
    fn id_ranges_reject_bad_input() {
        assert_eq!(ranges_len(&id_prefix_ranges("")), 0);
        assert_eq!(ranges_len(&id_prefix_ranges("0")), 0); // no ID has a leading zero
        assert_eq!(ranges_len(&id_prefix_ranges("07")), 0);
        assert_eq!(ranges_len(&id_prefix_ranges("12a")), 0);
        assert_eq!(ranges_len(&id_prefix_ranges("12345678")), 0); // too long
    }

    #[test]
    fn ranges_are_ascending_and_disjoint() {
        let r = id_prefix_ranges("5");
        let got = &r[..ranges_len(&r)];
        for w in got.windows(2) {
            assert!(w[0].1 <= w[1].0, "{:?} then {:?}", w[0], w[1]);
        }
    }

    #[test]
    fn ci_helpers() {
        assert!(starts_with_ci(b"W1ABC", b"w1"));
        assert!(!starts_with_ci(b"W1ABC", b"w2"));
        assert!(contains_ci(b"John Smith", b"smith"));
        assert!(!contains_ci(b"John Smith", b"jones"));
        assert!(contains_ci(b"anything", b""));
    }
}
