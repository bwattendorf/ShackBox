//! A minimal ODID (`IDS.BIN`) encoder, built only for these tests, so a file
//! can be round-tripped through the reader. It writes the same layout the
//! reader decodes (header, block index, bit-packed ID blocks, prefix map,
//! per-country directory, and front-coded text lists), so if the two agree
//! the reader reads the real on-card format.
//!
//! Made-up data only: invented IDs, callsigns (W1BAW is allowed), names and
//! places; no real personal data.

#![allow(dead_code)]

pub const BLOCK: usize = 4096;
const CHUNK: usize = 16;
// Class widths per field (DELTA, CALL, NAME, PLACE, OTHER). Generous so any
// value in these tests fits (deltas can span most of the 7-digit ID space);
// must stay <= 24.
pub const CLASSES: [[u8; 4]; 5] = [[8, 14, 20, 24]; 5];
const FIELD_DELTA: usize = 0;
const FIELD_CALL: usize = 1;
const FIELD_NAME: usize = 2;
const FIELD_PLACE: usize = 3;
const FIELD_OTHER: usize = 4;

const SUFFIX_BITS: [u32; 5] = [0, 5, 10, 15, 19];

/// What a contact should resolve to — the oracle the reader is checked
/// against.
#[derive(Clone, Debug, PartialEq, Eq, Default)]
pub struct Expect {
    pub id: u32,
    pub callsign: String,
    pub name: String,
    pub city: String,
    pub state: String,
    pub country: String,
}

/// How one record encodes its callsign.
#[derive(Clone)]
pub enum Call {
    /// A full callsign written inline.
    Inline(String),
    /// Country `country`'s prefix number `prefix_idx` plus a 0..=4 letter
    /// suffix.
    Prefix {
        country: u8,
        prefix_idx: u32,
        suffix: String,
    },
    /// Repeat the previous record's callsign (never valid as the first record
    /// of a block).
    Carry,
}

#[derive(Clone)]
pub enum Name {
    Inline(String),
    Listed(u32),
}

#[derive(Clone)]
pub enum Place {
    /// No place (and, after a place, carries the previous one).
    None,
    /// Place number `place_no` in the country of this record's ID.
    Country { place_no: u32 },
    /// Entry `idx` of the "other places" table.
    Other { idx: u32 },
}

#[derive(Clone)]
pub struct Rec {
    pub id: u32,
    pub call: Call,
    pub name: Name,
    pub place: Place,
}

#[derive(Clone, Default)]
pub struct Country {
    pub name: String,
    pub prefixes: Vec<String>,
    pub states: Vec<String>,
    /// (state index, city); state 0xFFFF means "no state".
    pub places: Vec<(u16, String)>,
}

#[derive(Default)]
pub struct Builder {
    pub records_per_block: usize,
    pub countries: Vec<Country>,
    pub names: Vec<String>,
    /// (country, place_no)
    pub other: Vec<(u8, u32)>,
    /// prefix map: one country byte per 10000 IDs (index = id / 10000).
    pub prefix_map: Vec<u8>,
}

// ---- bit writer (MSB first, matching the reader) ----

#[derive(Default)]
struct BitWriter {
    bytes: Vec<u8>,
    bit: usize,
}

impl BitWriter {
    fn put_bits(&mut self, value: u32, width: u32) {
        for i in (0..width).rev() {
            let b = (value >> i) & 1;
            let byte = self.bit / 8;
            if byte >= self.bytes.len() {
                self.bytes.push(0);
            }
            if b != 0 {
                let pos = 7 - (self.bit % 8);
                self.bytes[byte] |= 1 << pos;
            }
            self.bit += 1;
        }
    }

    fn put_number(&mut self, field: usize, value: u32) {
        let w = CLASSES[field];
        let mut base = 0u32;
        for c in 0..4u32 {
            let next = base + (1u32 << w[c as usize]);
            if value < next {
                self.put_bits(c, 2);
                self.put_bits(value - base, w[c as usize] as u32);
                return;
            }
            base = next;
        }
        panic!("value {value} too large for field {field} classes {w:?}");
    }

    fn put_text(&mut self, s: &[u8]) {
        assert!(s.len() <= 255);
        self.put_bits(s.len() as u32, 8);
        for &b in s {
            self.put_bits(b as u32, 8);
        }
    }
}

// ---- front-coded list ----

fn common_prefix(a: &[u8], b: &[u8]) -> usize {
    a.iter().zip(b).take_while(|(x, y)| x == y).count()
}

/// Encode a front-coded list of byte strings (offsets relative to the list
/// start, an offset per 16th entry).
fn encode_list(entries: &[Vec<u8>]) -> Vec<u8> {
    let count = entries.len();
    let num_chunks = count.div_ceil(CHUNK);
    let entries_off = 4 + 4 * num_chunks;
    let mut body: Vec<u8> = Vec::new();
    let mut chunk_offsets: Vec<u32> = Vec::with_capacity(num_chunks);
    let mut prev: &[u8] = &[];
    for (i, e) in entries.iter().enumerate() {
        assert!(e.len() <= 80, "list entry too long: {} bytes", e.len());
        if i % CHUNK == 0 {
            chunk_offsets.push((entries_off + body.len()) as u32);
            prev = &[];
        }
        let shared = common_prefix(prev, e).min(prev.len()).min(255);
        let suffix = &e[shared..];
        assert!(suffix.len() <= 255);
        body.push(shared as u8);
        body.push(suffix.len() as u8);
        body.extend_from_slice(suffix);
        prev = e;
    }
    let mut out = Vec::new();
    out.extend_from_slice(&(count as u32).to_le_bytes());
    for o in &chunk_offsets {
        out.extend_from_slice(&o.to_le_bytes());
    }
    out.extend_from_slice(&body);
    out
}

fn u32le(v: u32) -> [u8; 4] {
    v.to_le_bytes()
}

impl Builder {
    pub fn country_of(&self, id: u32) -> u8 {
        let bucket = (id / 10000) as usize;
        let c = self.prefix_map.get(bucket).copied().unwrap_or(0xFF);
        if (c as usize) < self.countries.len() {
            c
        } else {
            0xFF
        }
    }

    /// Resolve what the reader should return for a record, given the carried
    /// call/place state (which resets at each block start).
    fn resolve(
        &self,
        rec: &Rec,
        carry_call: &mut Option<(u8, u32, String)>, // (prefix_idx(0=inline), call_id, text)
        carry_place: &mut Option<(u8, u32)>,        // (country, place_no)
    ) -> Expect {
        // callsign
        match &rec.call {
            Call::Inline(s) => *carry_call = Some((0, rec.id, s.clone())),
            Call::Prefix {
                prefix_idx, suffix, ..
            } => *carry_call = Some((*prefix_idx as u8 + 1, rec.id, suffix.clone())),
            Call::Carry => {}
        }
        let callsign = match carry_call {
            Some((0, _, text)) => truncate(text, 16),
            Some((p, call_id, suffix)) => {
                let country = self.country_of(*call_id);
                let mut s = self.countries[country as usize].prefixes[(*p - 1) as usize].clone();
                s.push_str(suffix);
                truncate(&s, 16)
            }
            None => String::new(),
        };
        // name
        let name = match &rec.name {
            Name::Inline(s) => truncate(s, 48),
            Name::Listed(i) => truncate(&self.names[*i as usize], 48),
        };
        // place
        match &rec.place {
            Place::None => {}
            Place::Country { place_no } => {
                *carry_place = Some((self.country_of(rec.id), *place_no))
            }
            Place::Other { idx } => {
                let (c, pn) = self.other[*idx as usize];
                *carry_place = Some((c, pn));
            }
        }
        let (mut city, mut state, mut country_name) = (String::new(), String::new(), String::new());
        if let Some((pc, pn)) = *carry_place {
            if (pc as usize) < self.countries.len() {
                let c = &self.countries[pc as usize];
                if let Some((st, ci)) = c.places.get(pn as usize) {
                    city = truncate(ci, 40);
                    if *st != 0xFFFF {
                        if let Some(sname) = c.states.get(*st as usize) {
                            state = truncate(sname, 32);
                        }
                    }
                }
                country_name = truncate(&c.name, 32);
            }
        }
        Expect {
            id: rec.id,
            callsign,
            name,
            city,
            state,
            country: country_name,
        }
    }

    /// Build the file bytes and the expected resolution of every record (in
    /// the record order given, which must be ascending unique IDs).
    pub fn build(&self, records: &[Rec]) -> (Vec<u8>, Vec<Expect>) {
        let per = self.records_per_block.max(1);
        let num_blocks = records.len().div_ceil(per).max(1);

        // ---- blocks + block index + oracle ----
        let mut blocks_region = vec![0u8; num_blocks * BLOCK];
        let mut index: Vec<u32> = Vec::with_capacity(num_blocks);
        let mut expects: Vec<Expect> = Vec::with_capacity(records.len());

        for b in 0..num_blocks {
            let start = b * per;
            let end = ((b + 1) * per).min(records.len());
            let chunk = &records[start..end];
            index.push(chunk.first().map(|r| r.id).unwrap_or(0));
            let mut w = BitWriter::default();
            let mut carry_call: Option<(u8, u32, String)> = None;
            let mut carry_place: Option<(u8, u32)> = None;
            let mut prev_id = 0u32;
            for (n, rec) in chunk.iter().enumerate() {
                if n > 0 {
                    w.put_number(FIELD_DELTA, rec.id - prev_id);
                }
                match &rec.call {
                    Call::Inline(s) => {
                        w.put_number(FIELD_CALL, 1);
                        w.put_text(s.as_bytes());
                    }
                    Call::Prefix {
                        prefix_idx, suffix, ..
                    } => {
                        w.put_number(FIELD_CALL, prefix_idx + 2);
                        let len = suffix.len() as u32;
                        assert!(len <= 4);
                        w.put_bits(len, 3);
                        let mut value = 0u32;
                        for &c in suffix.as_bytes() {
                            value = value * 26 + (c - b'A') as u32;
                        }
                        w.put_bits(value, SUFFIX_BITS[len as usize]);
                    }
                    Call::Carry => {
                        assert!(n > 0, "carry call cannot be first in a block");
                        w.put_number(FIELD_CALL, 0);
                    }
                }
                match &rec.name {
                    Name::Inline(s) => {
                        w.put_number(FIELD_NAME, 0);
                        w.put_text(s.as_bytes());
                    }
                    Name::Listed(i) => w.put_number(FIELD_NAME, i + 1),
                }
                match &rec.place {
                    Place::None => w.put_number(FIELD_PLACE, 0),
                    Place::Country { place_no } => w.put_number(FIELD_PLACE, place_no + 2),
                    Place::Other { idx } => {
                        w.put_number(FIELD_PLACE, 1);
                        w.put_number(FIELD_OTHER, *idx);
                    }
                }
                expects.push(self.resolve(rec, &mut carry_call, &mut carry_place));
                prev_id = rec.id;
            }
            assert!(
                w.bytes.len() <= BLOCK - 4,
                "block {b} overflowed: {} bytes",
                w.bytes.len()
            );
            let base = b * BLOCK;
            blocks_region[base] = 0xD1;
            blocks_region[base + 1] = 0;
            blocks_region[base + 2] = (chunk.len() & 0xFF) as u8;
            blocks_region[base + 3] = ((chunk.len() >> 8) & 0xFF) as u8;
            blocks_region[base + 4..base + 4 + w.bytes.len()].copy_from_slice(&w.bytes);
        }

        // ---- metadata (appended after the blocks region) ----
        let meta_base = blocks_region.len() as u32; // body-relative offset of metadata
        let mut meta: Vec<u8> = Vec::new();
        let off = |meta: &Vec<u8>| meta_base + meta.len() as u32;

        // index table
        let index_off = off(&meta);
        for id in &index {
            meta.extend_from_slice(&u32le(*id));
        }
        // prefix map
        let prefix_off = off(&meta);
        meta.extend_from_slice(&self.prefix_map);
        // country names list
        let country_names_off = off(&meta);
        let cn: Vec<Vec<u8>> = self
            .countries
            .iter()
            .map(|c| c.name.as_bytes().to_vec())
            .collect();
        meta.extend_from_slice(&encode_list(&cn));
        // names list
        let names_off = off(&meta);
        let nm: Vec<Vec<u8>> = self.names.iter().map(|s| s.as_bytes().to_vec()).collect();
        meta.extend_from_slice(&encode_list(&nm));
        // other table
        let other_off = off(&meta);
        for (c, pn) in &self.other {
            let v = ((*c as u32) << 24) | (*pn & 0x00FF_FFFF);
            meta.extend_from_slice(&u32le(v));
        }
        // per-country lists (prefixes, states, places); then the directory
        let mut dir_entries: Vec<(u32, u32, u32)> = Vec::new();
        for c in &self.countries {
            let p_off = off(&meta);
            let p: Vec<Vec<u8>> = c.prefixes.iter().map(|s| s.as_bytes().to_vec()).collect();
            meta.extend_from_slice(&encode_list(&p));
            let s_off = off(&meta);
            let s: Vec<Vec<u8>> = c.states.iter().map(|s| s.as_bytes().to_vec()).collect();
            meta.extend_from_slice(&encode_list(&s));
            let pl_off = off(&meta);
            let pl: Vec<Vec<u8>> = c
                .places
                .iter()
                .map(|(st, city)| {
                    let mut e = vec![(st >> 8) as u8, (st & 0xFF) as u8];
                    e.extend_from_slice(city.as_bytes());
                    e
                })
                .collect();
            meta.extend_from_slice(&encode_list(&pl));
            dir_entries.push((p_off, s_off, pl_off));
        }
        // directory
        let directory_off = off(&meta);
        for (p, s, pl) in &dir_entries {
            meta.extend_from_slice(&u32le(*p));
            meta.extend_from_slice(&u32le(*s));
            meta.extend_from_slice(&u32le(*pl));
        }

        let mut body = blocks_region;
        body.extend_from_slice(&meta);
        let size = body.len() as u32;

        // ---- header ----
        let mut hdr = vec![0u8; 4096];
        hdr[0..4].copy_from_slice(b"ODID");
        hdr[4] = 1; // version
        hdr[8..12].copy_from_slice(&u32le(records.len() as u32)); // records
        hdr[12..16].copy_from_slice(&u32le(num_blocks as u32)); // blocks
        hdr[16..20].copy_from_slice(&u32le(self.countries.len() as u32)); // countries
        hdr[20..24].copy_from_slice(&u32le(4096)); // base
        hdr[24..28].copy_from_slice(&u32le(size)); // size
                                                   // 28..32 reserved
        hdr[32..36].copy_from_slice(&u32le(index_off));
        hdr[36..40].copy_from_slice(&u32le(prefix_off));
        hdr[40..44].copy_from_slice(&u32le(country_names_off));
        hdr[44..48].copy_from_slice(&u32le(directory_off));
        hdr[48..52].copy_from_slice(&u32le(names_off));
        hdr[52..56].copy_from_slice(&u32le(other_off));
        for (f, cls) in CLASSES.iter().enumerate() {
            for (k, c) in cls.iter().enumerate() {
                hdr[56 + f * 4 + k] = *c;
            }
        }
        // 76..80 crc (left 0; the reader does not verify it)

        let mut file = hdr;
        file.extend_from_slice(&body);
        (file, expects)
    }
}

fn truncate(s: &str, n: usize) -> String {
    // Truncate to at most n bytes, matching the reader's fixed buffers (test
    // strings are ASCII, so no char-boundary worries).
    if s.len() <= n {
        s.to_string()
    } else {
        s[..n].to_string()
    }
}
