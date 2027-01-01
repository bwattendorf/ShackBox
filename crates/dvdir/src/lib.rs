//! A browsable directory of digital-voice networks for the ShackBox
//! hotspot ([MENU > DV > DV GW]) and D-STAR DR mode, so the operator picks a
//! network from a list instead of typing hosts.
//!
//! This crate does three things, all offline and with no allocation:
//!
//! - [`parse`]: read the published reflector and master host-file formats
//!   (DMR masters, XLX, YSF, FCS, M17, P25, NXDN, D-STAR DExtra/XRF,
//!   DPlus/REF, DCS) one line at a time, and a user CSV for D-STAR repeaters and
//!   talk-group names, into [`Entry`] records. A master's *password* is
//!   never kept: the DMR parser reads past it and drops it, so no password
//!   is ever written to the card file (the operator types it at link time).
//! - [`Builder`]: write the records to one compact card file,
//!   `\SHACKBOX\CONFIG\DVDIR.BIN`, with the build time (its age) and a
//!   CRC-32. [`Dir`] reads that file back, refusing a short, wrong-magic,
//!   wrong-version or corrupt file without ever panicking, and offers
//!   search by name, number and country, filtering by network kind, and
//!   [`Nearest`] (closest-first by GPS, for D-STAR repeaters).
//! - [`Favourites`]: a small set the operator stars, kept in its own tiny
//!   file.
//!
//! Nothing here opens a socket, reads the clock or keys the radio: the
//! firmware owns the HTTPS fetch, the SD card and the transmit path. The
//! D-STAR link that ShackBox actually builds is DExtra (XRF); DPlus (REF)
//! and DCS entries are kept in the directory but marked **not supported
//! yet** ([`Entry::supported`]) so the picker can grey them out.
//!
//! `no_std`, no allocation. The only floating point is the great-circle
//! distance for [`Nearest`] (as `crates/repeaters` does).
#![cfg_attr(not(test), no_std)]

pub mod parse;
pub mod refresh;

pub use parse::{LineError, Parser};
pub use refresh::{List, Planner};

/// Longest name kept (bytes): a reflector/master name or a repeater call.
pub const NAME_LEN: usize = 24;
/// Longest host name kept (bytes).
pub const HOST_LEN: usize = 64;
/// Longest location / country / description kept (bytes).
pub const LOC_LEN: usize = 24;

/// Card-file magic.
pub const MAGIC: [u8; 4] = *b"SBDV";
/// Card-file version this build writes and reads.
pub const VERSION: u8 = 1;
/// Fixed header length (magic, version, flags, reserved, built time, count).
pub const HEADER_LEN: usize = 16;
/// CRC-32 trailer length.
pub const TRAILER_LEN: usize = 4;
/// Fixed serialized length of one [`Entry`].
pub const REC_LEN: usize = 132;

/// `lat_e7`/`lon_e7` value that means "no position".
pub const POS_NONE: i32 = i32::MIN;

/// The kind of network (or record) an [`Entry`] is.
///
/// The numbers are the on-card codes: never renumber a released value.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Kind {
    /// A DMR master (BrandMeister, TGIF, FreeDMR and the like).
    DmrMaster = 0,
    /// An XLX multiprotocol reflector used for DMR.
    Xlx = 1,
    /// A YSF (System Fusion) reflector.
    YsfReflector = 2,
    /// An M17 reflector (name like `M17-XXX`).
    M17Reflector = 3,
    /// A P25 reflector.
    P25Reflector = 4,
    /// An NXDN reflector.
    NxdnReflector = 5,
    /// A D-STAR DExtra reflector (`XRF...`). The only D-STAR link built.
    DstarXrf = 6,
    /// A D-STAR DPlus reflector (`REF...`). Not supported yet.
    DstarRef = 7,
    /// A D-STAR DCS reflector (`DCS...`). Not supported yet.
    DstarDcs = 8,
    /// A D-STAR repeater (from a user CSV): `name` is the call, `host` the
    /// gateway, `number` the output frequency in kHz, `flags` low byte the
    /// module letter.
    DstarRepeater = 9,
    /// A talk-group name: `number` is the TG, `name` its name, `loc` the
    /// network it belongs to.
    TalkGroup = 10,
    /// An FCS (C4FM) reflector room. `name` is the `FCS…` designator (server
    /// and room, e.g. `FCS00199` = FCS001 room 99), `number` the digits after
    /// `FCS`, `loc` the room name/description. The host and port are **not**
    /// stored: they are derived from the room ID at link time (see
    /// docs/DVDIR_FORMAT.md). Carried but not linkable yet (ShackBox builds
    /// no FCS link), so [`Kind::supported`] is false.
    FcsReflector = 11,
}

impl Kind {
    /// The on-card code.
    pub const fn code(self) -> u8 {
        self as u8
    }

    /// The kind for a code, or `None`.
    pub fn from_code(c: u8) -> Option<Kind> {
        Some(match c {
            0 => Kind::DmrMaster,
            1 => Kind::Xlx,
            2 => Kind::YsfReflector,
            3 => Kind::M17Reflector,
            4 => Kind::P25Reflector,
            5 => Kind::NxdnReflector,
            6 => Kind::DstarXrf,
            7 => Kind::DstarRef,
            8 => Kind::DstarDcs,
            9 => Kind::DstarRepeater,
            10 => Kind::TalkGroup,
            11 => Kind::FcsReflector,
            _ => return None,
        })
    }

    /// The bit for this kind, for a kind mask in a filter.
    pub const fn bit(self) -> u32 {
        1 << (self as u32)
    }

    /// Whether ShackBox can actually link this kind today. DPlus (REF) and
    /// DCS are listed but their link handshakes are not built, so they are
    /// greyed out in the picker.
    pub const fn supported(self) -> bool {
        !matches!(self, Kind::DstarRef | Kind::DstarDcs | Kind::FcsReflector)
    }

    /// A short label for the picker.
    pub const fn label(self) -> &'static str {
        match self {
            Kind::DmrMaster => "DMR",
            Kind::Xlx => "XLX",
            Kind::YsfReflector => "YSF",
            Kind::M17Reflector => "M17",
            Kind::P25Reflector => "P25",
            Kind::NxdnReflector => "NXDN",
            Kind::DstarXrf => "XRF",
            Kind::DstarRef => "REF",
            Kind::DstarDcs => "DCS",
            Kind::DstarRepeater => "DSTAR RPT",
            Kind::TalkGroup => "TG",
            Kind::FcsReflector => "FCS",
        }
    }
}

/// One directory entry. Text fields are NUL-padded and hold printable
/// ASCII only.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Entry {
    pub kind: Kind,
    /// Whether ShackBox can link this entry (see [`Kind::supported`]).
    pub supported: bool,
    /// Reflector / master / TG number, or 0 if the kind has no number.
    pub number: u32,
    /// UDP port, or 0 to use the protocol's default port.
    pub port: u16,
    /// Kind-specific: the module letter for a D-STAR repeater, else 0.
    pub flags: u16,
    /// Latitude 1e-7 degrees, or [`POS_NONE`].
    pub lat_e7: i32,
    /// Longitude 1e-7 degrees, or [`POS_NONE`].
    pub lon_e7: i32,
    pub name: [u8; NAME_LEN],
    pub host: [u8; HOST_LEN],
    pub loc: [u8; LOC_LEN],
}

impl Entry {
    /// A blank entry of a kind, with its default `supported`.
    pub fn new(kind: Kind) -> Entry {
        Entry {
            kind,
            supported: kind.supported(),
            number: 0,
            port: 0,
            flags: 0,
            lat_e7: POS_NONE,
            lon_e7: POS_NONE,
            name: [0; NAME_LEN],
            host: [0; HOST_LEN],
            loc: [0; LOC_LEN],
        }
    }

    /// The position, if the entry has one.
    pub fn pos(&self) -> Option<(i32, i32)> {
        if self.lat_e7 == POS_NONE || self.lon_e7 == POS_NONE {
            None
        } else {
            Some((self.lat_e7, self.lon_e7))
        }
    }

    /// The name without its NUL padding.
    pub fn name_bytes(&self) -> &[u8] {
        trim_nul(&self.name)
    }

    /// The host without its NUL padding.
    pub fn host_bytes(&self) -> &[u8] {
        trim_nul(&self.host)
    }

    /// The location/country/description without its NUL padding.
    pub fn loc_bytes(&self) -> &[u8] {
        trim_nul(&self.loc)
    }

    /// Set the name (printable ASCII only, cut to [`NAME_LEN`]).
    pub fn set_name(&mut self, s: &[u8]) {
        copy_text(&mut self.name, s);
    }

    /// Set the host (printable ASCII only, cut to [`HOST_LEN`]).
    pub fn set_host(&mut self, s: &[u8]) {
        copy_text(&mut self.host, s);
    }

    /// Set the location/country/description (cut to [`LOC_LEN`]).
    pub fn set_loc(&mut self, s: &[u8]) {
        copy_text(&mut self.loc, s);
    }

    /// The module letter of a D-STAR repeater (`A`..`Z`), or `None`.
    pub fn module(&self) -> Option<u8> {
        let c = (self.flags & 0xFF) as u8;
        if c.is_ascii_uppercase() {
            Some(c)
        } else {
            None
        }
    }

    fn write(&self, out: &mut [u8]) -> Option<()> {
        let b = out.get_mut(..REC_LEN)?;
        for x in b.iter_mut() {
            *x = 0;
        }
        *b.get_mut(0)? = self.kind.code();
        *b.get_mut(1)? = u8::from(self.supported);
        put_u32(b.get_mut(4..8)?, self.number);
        put_u16(b.get_mut(8..10)?, self.port);
        put_u16(b.get_mut(10..12)?, self.flags);
        put_i32(b.get_mut(12..16)?, self.lat_e7);
        put_i32(b.get_mut(16..20)?, self.lon_e7);
        b.get_mut(20..20 + NAME_LEN)?.copy_from_slice(&self.name);
        b.get_mut(44..44 + HOST_LEN)?.copy_from_slice(&self.host);
        b.get_mut(108..108 + LOC_LEN)?.copy_from_slice(&self.loc);
        Some(())
    }

    fn read(b: &[u8]) -> Option<Entry> {
        let b = b.get(..REC_LEN)?;
        let kind = Kind::from_code(*b.first()?)?;
        let supported = *b.get(1)? != 0;
        let mut e = Entry::new(kind);
        e.supported = supported;
        e.number = get_u32(b.get(4..8)?);
        e.port = get_u16(b.get(8..10)?);
        e.flags = get_u16(b.get(10..12)?);
        e.lat_e7 = get_i32(b.get(12..16)?);
        e.lon_e7 = get_i32(b.get(16..20)?);
        e.name.copy_from_slice(b.get(20..20 + NAME_LEN)?);
        e.host.copy_from_slice(b.get(44..44 + HOST_LEN)?);
        e.loc.copy_from_slice(b.get(108..108 + LOC_LEN)?);
        Some(e)
    }
}

/// Copy printable ASCII (others become `?`), cut to fit `dst`, rest 0.
pub(crate) fn copy_text(dst: &mut [u8], s: &[u8]) {
    for d in dst.iter_mut() {
        *d = 0;
    }
    for (d, &c) in dst.iter_mut().zip(s.iter()) {
        *d = if (0x20..0x7F).contains(&c) { c } else { b'?' };
    }
}

fn trim_nul(b: &[u8]) -> &[u8] {
    let n = b.iter().position(|&c| c == 0).unwrap_or(b.len());
    b.get(..n).unwrap_or(&[])
}

fn put_u16(b: &mut [u8], v: u16) {
    if let Some(d) = b.get_mut(..2) {
        d.copy_from_slice(&v.to_le_bytes());
    }
}
fn put_u32(b: &mut [u8], v: u32) {
    if let Some(d) = b.get_mut(..4) {
        d.copy_from_slice(&v.to_le_bytes());
    }
}
fn put_i32(b: &mut [u8], v: i32) {
    put_u32(b, v as u32);
}
fn get_u16(b: &[u8]) -> u16 {
    b.get(..2)
        .and_then(|s| s.try_into().ok())
        .map(u16::from_le_bytes)
        .unwrap_or(0)
}
fn get_u32(b: &[u8]) -> u32 {
    b.get(..4)
        .and_then(|s| s.try_into().ok())
        .map(u32::from_le_bytes)
        .unwrap_or(0)
}
fn get_i32(b: &[u8]) -> i32 {
    get_u32(b) as i32
}

// --- CRC-32 (the zip/PNG one) -------------------------------------------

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

/// CRC-32 over `data`, continuing from `crc` (start at 0).
pub fn crc32(crc: u32, data: &[u8]) -> u32 {
    let mut c = !crc;
    for &b in data {
        c = CRC_TABLE[((c ^ u32::from(b)) & 0xFF) as usize] ^ (c >> 8);
    }
    !c
}

// --- Writing the card file ----------------------------------------------

/// Writes a `DVDIR.BIN` into a caller-provided buffer (the firmware lends
/// one from the heap; the PC tool uses its own copy of the format). Push
/// entries, then [`Builder::finish`].
pub struct Builder<'a> {
    buf: &'a mut [u8],
    len: usize,
    count: u32,
    built_unix: u32,
    full: bool,
}

impl<'a> Builder<'a> {
    /// Start a builder. `built_unix` is the build time (seconds since the
    /// Unix epoch), stored as the file's age; 0 if unknown. Returns `None`
    /// if the buffer cannot even hold the header and trailer.
    pub fn new(buf: &'a mut [u8], built_unix: u32) -> Option<Builder<'a>> {
        if buf.len() < HEADER_LEN + TRAILER_LEN {
            return None;
        }
        Some(Builder {
            buf,
            len: HEADER_LEN,
            count: 0,
            built_unix,
            full: false,
        })
    }

    /// Add one entry. Returns `false` (and keeps the file consistent) if
    /// there is no room; once full, every later push also returns `false`.
    pub fn push(&mut self, e: &Entry) -> bool {
        if self.full {
            return false;
        }
        let end = self.len + REC_LEN;
        // Keep room for the CRC trailer.
        if end + TRAILER_LEN > self.buf.len() {
            self.full = true;
            return false;
        }
        let Some(slot) = self.buf.get_mut(self.len..end) else {
            self.full = true;
            return false;
        };
        if e.write(slot).is_none() {
            self.full = true;
            return false;
        }
        self.len = end;
        self.count = self.count.wrapping_add(1);
        true
    }

    /// How many entries have been pushed.
    pub fn count(&self) -> u32 {
        self.count
    }

    /// Whether a push has been refused for lack of room.
    pub fn is_full(&self) -> bool {
        self.full
    }

    /// Finish the header and append the CRC, returning the file bytes.
    pub fn finish(self) -> Option<&'a [u8]> {
        let total = self.len + TRAILER_LEN;
        let head = self.buf.get_mut(..HEADER_LEN)?;
        head.get_mut(0..4)?.copy_from_slice(&MAGIC);
        *head.get_mut(4)? = VERSION;
        *head.get_mut(5)? = 0; // flags
        put_u16(head.get_mut(6..8)?, 0); // reserved
        put_u32(head.get_mut(8..12)?, self.built_unix);
        put_u32(head.get_mut(12..16)?, self.count);
        let crc = crc32(0, self.buf.get(..self.len)?);
        put_u32(self.buf.get_mut(self.len..total)?, crc);
        self.buf.get(..total)
    }
}

// --- Reading the card file ----------------------------------------------

/// Why a card file could not be read.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// Shorter than the header, or than its stated entries plus trailer.
    Short,
    /// Not a `DVDIR.BIN`.
    Magic,
    /// A version this build does not know.
    Version,
    /// A header field (count) that makes the file too long for its bytes.
    Header,
    /// The CRC does not match.
    Crc,
    /// A record with a kind code this build does not know.
    Record,
}

/// A read-only view of a `DVDIR.BIN`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Dir<'a> {
    data: &'a [u8],
    count: u32,
    built_unix: u32,
}

impl<'a> Dir<'a> {
    /// Open and fully validate a card file.
    pub fn open(bytes: &'a [u8]) -> Result<Dir<'a>, Error> {
        let head = bytes.get(..HEADER_LEN).ok_or(Error::Short)?;
        if head.get(0..4) != Some(&MAGIC) {
            return Err(Error::Magic);
        }
        if *head.get(4).ok_or(Error::Short)? != VERSION {
            return Err(Error::Version);
        }
        let count = get_u32(head.get(12..16).ok_or(Error::Short)?);
        let built_unix = get_u32(head.get(8..12).ok_or(Error::Short)?);
        let body = (count as usize).checked_mul(REC_LEN).ok_or(Error::Header)?;
        let total = HEADER_LEN
            .checked_add(body)
            .and_then(|v| v.checked_add(TRAILER_LEN))
            .ok_or(Error::Header)?;
        if bytes.len() < total {
            return Err(Error::Short);
        }
        let want = get_u32(bytes.get(HEADER_LEN + body..total).ok_or(Error::Short)?);
        if crc32(0, bytes.get(..HEADER_LEN + body).ok_or(Error::Short)?) != want {
            return Err(Error::Crc);
        }
        // Every record's kind must be known (so `get` never returns `None`
        // for an in-range index).
        for i in 0..count as usize {
            let at = HEADER_LEN + i * REC_LEN;
            let code = *bytes.get(at).ok_or(Error::Short)?;
            if Kind::from_code(code).is_none() {
                return Err(Error::Record);
            }
        }
        Ok(Dir {
            data: bytes,
            count,
            built_unix,
        })
    }

    /// Reopen a buffer that [`Dir::open`] has already accepted, without
    /// re-checking the CRC. Only for a caller that has validated the exact
    /// same bytes with `open` and is holding on to them (the FFI does this
    /// so a picker's many `get`s are not each O(n)); returns `None` if the
    /// header no longer looks like a directory.
    pub fn trusting(bytes: &'a [u8]) -> Option<Dir<'a>> {
        let head = bytes.get(..HEADER_LEN)?;
        if head.get(0..4) != Some(&MAGIC) || *head.get(4)? != VERSION {
            return None;
        }
        let count = get_u32(head.get(12..16)?);
        let built_unix = get_u32(head.get(8..12)?);
        let body = (count as usize).checked_mul(REC_LEN)?;
        if bytes.len() < HEADER_LEN + body + TRAILER_LEN {
            return None;
        }
        Some(Dir {
            data: bytes,
            count,
            built_unix,
        })
    }

    /// Number of entries.
    pub fn len(&self) -> usize {
        self.count as usize
    }

    /// Whether the directory is empty.
    pub fn is_empty(&self) -> bool {
        self.count == 0
    }

    /// The build time (seconds since the Unix epoch), 0 if unknown.
    pub fn built_unix(&self) -> u32 {
        self.built_unix
    }

    /// The `i`-th entry (0-based).
    pub fn get(&self, i: usize) -> Option<Entry> {
        if i >= self.len() {
            return None;
        }
        let at = HEADER_LEN + i * REC_LEN;
        Entry::read(self.data.get(at..at + REC_LEN)?)
    }

    /// Every entry in order.
    pub fn iter(&self) -> impl Iterator<Item = Entry> + '_ {
        (0..self.len()).filter_map(move |i| self.get(i))
    }

    /// Entries of one kind.
    pub fn of_kind(&self, kind: Kind) -> impl Iterator<Item = Entry> + '_ {
        self.iter().filter(move |e| e.kind == kind)
    }

    /// Entries whose name contains `sub` (ASCII case-insensitive). An empty
    /// `sub` matches everything.
    pub fn search_name<'s>(&'s self, sub: &'s [u8]) -> impl Iterator<Item = Entry> + 's {
        self.iter()
            .filter(move |e| contains_ci(e.name_bytes(), sub))
    }

    /// Entries whose location/country/description contains `sub`.
    pub fn search_country<'s>(&'s self, sub: &'s [u8]) -> impl Iterator<Item = Entry> + 's {
        self.iter().filter(move |e| contains_ci(e.loc_bytes(), sub))
    }

    /// Entries with this number (reflector/master/TG number), optionally of
    /// one kind.
    pub fn by_number(&self, number: u32, kind: Option<Kind>) -> impl Iterator<Item = Entry> + '_ {
        self.iter()
            .filter(move |e| e.number == number && kind.is_none_or(|k| e.kind == k))
    }

    /// Entries matching a [`Query`].
    pub fn find<'q>(&'q self, q: &'q Query<'q>) -> impl Iterator<Item = Entry> + 'q {
        self.iter().filter(move |e| q.matches(e))
    }
}

/// What a picker is filtering by. All set filters must match; an unset one
/// (0 mask, empty text) matches everything.
#[derive(Clone, Copy, Debug, Default)]
pub struct Query<'a> {
    /// Bits of [`Kind::bit`]; 0 = any kind.
    pub kinds: u32,
    /// Substring of the name (ASCII case-insensitive); empty = any.
    pub name: &'a [u8],
    /// Substring of the location/country; empty = any.
    pub country: &'a [u8],
    /// Only entries ShackBox can link today.
    pub supported_only: bool,
}

impl<'a> Query<'a> {
    pub fn matches(&self, e: &Entry) -> bool {
        if self.kinds != 0 && self.kinds & e.kind.bit() == 0 {
            return false;
        }
        if self.supported_only && !e.supported {
            return false;
        }
        if !self.name.is_empty() && !contains_ci(e.name_bytes(), self.name) {
            return false;
        }
        if !self.country.is_empty() && !contains_ci(e.loc_bytes(), self.country) {
            return false;
        }
        true
    }
}

/// ASCII case-insensitive substring test. An empty needle matches.
pub fn contains_ci(hay: &[u8], needle: &[u8]) -> bool {
    if needle.is_empty() {
        return true;
    }
    if needle.len() > hay.len() {
        return false;
    }
    let last = hay.len() - needle.len();
    (0..=last).any(|i| {
        hay.get(i..i + needle.len())
            .is_some_and(|w| w.eq_ignore_ascii_case(needle))
    })
}

// --- Nearest D-STAR repeaters -------------------------------------------

/// A repeater entry with its distance and bearing from the radio.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Found {
    pub entry: Entry,
    pub dist_m: u32,
    /// Degrees true, 0..359.
    pub bearing: u16,
}

/// Keeps the `N` nearest D-STAR repeaters to a position, closest first.
#[derive(Clone, Copy, Debug)]
pub struct Nearest<const N: usize> {
    lat_e7: i32,
    lon_e7: i32,
    best: [Option<Found>; N],
    pub matched: u32,
}

impl<const N: usize> Nearest<N> {
    pub const fn new(lat_e7: i32, lon_e7: i32) -> Self {
        Nearest {
            lat_e7,
            lon_e7,
            best: [None; N],
            matched: 0,
        }
    }

    /// Consider one entry (only D-STAR repeaters with a position count).
    pub fn offer(&mut self, e: &Entry) {
        if e.kind != Kind::DstarRepeater {
            return;
        }
        let Some((lat, lon)) = e.pos() else { return };
        let (d_km, b) = aprs::stations::distance_bearing(
            f64::from(self.lat_e7) / 1e7,
            f64::from(self.lon_e7) / 1e7,
            f64::from(lat) / 1e7,
            f64::from(lon) / 1e7,
        );
        if !d_km.is_finite() || !b.is_finite() {
            return;
        }
        self.matched = self.matched.wrapping_add(1);
        let item = Found {
            entry: *e,
            dist_m: libm::round(d_km * 1000.0).max(0.0).min(f64::from(u32::MAX)) as u32,
            bearing: (libm::round(b) as i64).rem_euclid(360) as u16,
        };
        let pos = self
            .best
            .iter()
            .position(|s| s.is_none_or(|x| item.dist_m < x.dist_m));
        let Some(pos) = pos else { return };
        let mut carry = Some(item);
        for slot in self.best.iter_mut().skip(pos) {
            carry = core::mem::replace(slot, carry);
            if carry.is_none() {
                break;
            }
        }
    }

    /// Feed a whole directory.
    pub fn scan(&mut self, dir: &Dir) {
        for e in dir.of_kind(Kind::DstarRepeater) {
            self.offer(&e);
        }
    }

    /// The nearest kept, closest first.
    pub fn found(&self) -> impl Iterator<Item = &Found> {
        self.best.iter().map_while(|s| s.as_ref())
    }

    pub fn count(&self) -> usize {
        self.found().count()
    }

    pub fn get(&self, i: usize) -> Option<&Found> {
        self.best.get(i).and_then(|s| s.as_ref())
    }
}

// --- Favourites ----------------------------------------------------------

/// Favourites card-file magic.
pub const FAV_MAGIC: [u8; 4] = *b"SBFV";
/// Favourites file header length.
pub const FAV_HEADER_LEN: usize = 8;
/// Serialized length of one favourite key.
pub const FAV_KEY_LEN: usize = 12;

/// A key that identifies a favourite across directory rebuilds: the kind
/// plus the number, or (when the kind has no number) a hash of the name.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct FavKey {
    pub kind: Kind,
    pub number: u32,
    pub name_hash: u32,
}

impl FavKey {
    /// The key for an entry: its number when it has one, else a name hash.
    pub fn of(e: &Entry) -> FavKey {
        if e.number != 0 {
            FavKey {
                kind: e.kind,
                number: e.number,
                name_hash: 0,
            }
        } else {
            FavKey {
                kind: e.kind,
                number: 0,
                name_hash: fnv1a(e.name_bytes()),
            }
        }
    }
}

/// FNV-1a over bytes, lower-cased (so a name's case does not change a key).
fn fnv1a(b: &[u8]) -> u32 {
    let mut h: u32 = 0x811c_9dc5;
    for &c in b {
        h ^= u32::from(c.to_ascii_lowercase());
        h = h.wrapping_mul(0x0100_0193);
    }
    h
}

/// The operator's starred entries, kept in `\SHACKBOX\CONFIG\DVFAV.BIN`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Favourites<const N: usize> {
    keys: [Option<FavKey>; N],
}

impl<const N: usize> Default for Favourites<N> {
    fn default() -> Self {
        Favourites { keys: [None; N] }
    }
}

impl<const N: usize> Favourites<N> {
    pub const fn new() -> Self {
        Favourites { keys: [None; N] }
    }

    pub fn len(&self) -> usize {
        self.keys.iter().filter(|k| k.is_some()).count()
    }

    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }

    pub fn is_full(&self) -> bool {
        self.keys.iter().all(|k| k.is_some())
    }

    pub fn contains(&self, e: &Entry) -> bool {
        let k = FavKey::of(e);
        self.keys.contains(&Some(k))
    }

    /// Star an entry (if room and not already starred). Returns whether it
    /// is starred afterwards.
    pub fn add(&mut self, e: &Entry) -> bool {
        if self.contains(e) {
            return true;
        }
        let k = FavKey::of(e);
        if let Some(slot) = self.keys.iter_mut().find(|s| s.is_none()) {
            *slot = Some(k);
            true
        } else {
            false
        }
    }

    /// Unstar an entry.
    pub fn remove(&mut self, e: &Entry) {
        let k = FavKey::of(e);
        for slot in self.keys.iter_mut() {
            if *slot == Some(k) {
                *slot = None;
            }
        }
    }

    /// Star if not starred, unstar if starred. Returns whether it is
    /// starred afterwards.
    pub fn toggle(&mut self, e: &Entry) -> bool {
        if self.contains(e) {
            self.remove(e);
            false
        } else {
            self.add(e)
        }
    }

    /// The starred entries of a directory, in directory order.
    pub fn entries<'d>(&'d self, dir: &'d Dir) -> impl Iterator<Item = Entry> + 'd {
        dir.iter().filter(move |e| self.contains(e))
    }

    /// Write the favourites file into `buf`, returning its bytes.
    pub fn write<'b>(&self, buf: &'b mut [u8]) -> Option<&'b [u8]> {
        let n = self.len();
        let body = n * FAV_KEY_LEN;
        let total = FAV_HEADER_LEN + body + TRAILER_LEN;
        let out = buf.get_mut(..total)?;
        out.get_mut(0..4)?.copy_from_slice(&FAV_MAGIC);
        *out.get_mut(4)? = VERSION;
        *out.get_mut(5)? = 0;
        put_u16(out.get_mut(6..8)?, n as u16);
        let mut at = FAV_HEADER_LEN;
        for k in self.keys.iter().flatten() {
            let slot = out.get_mut(at..at + FAV_KEY_LEN)?;
            *slot.get_mut(0)? = k.kind.code();
            slot.get_mut(1..4)?.copy_from_slice(&[0, 0, 0]);
            put_u32(slot.get_mut(4..8)?, k.number);
            put_u32(slot.get_mut(8..12)?, k.name_hash);
            at += FAV_KEY_LEN;
        }
        let crc = crc32(0, out.get(..FAV_HEADER_LEN + body)?);
        put_u32(out.get_mut(FAV_HEADER_LEN + body..total)?, crc);
        out.get(..total)
    }

    /// Read a favourites file. A short, wrong-magic or corrupt file gives
    /// [`Error`]; unknown kinds are skipped.
    pub fn load(bytes: &[u8]) -> Result<Favourites<N>, Error> {
        let head = bytes.get(..FAV_HEADER_LEN).ok_or(Error::Short)?;
        if head.get(0..4) != Some(&FAV_MAGIC) {
            return Err(Error::Magic);
        }
        if *head.get(4).ok_or(Error::Short)? != VERSION {
            return Err(Error::Version);
        }
        let n = get_u16(head.get(6..8).ok_or(Error::Short)?) as usize;
        let body = n.checked_mul(FAV_KEY_LEN).ok_or(Error::Header)?;
        let total = FAV_HEADER_LEN + body + TRAILER_LEN;
        if bytes.len() < total {
            return Err(Error::Short);
        }
        let want = get_u32(
            bytes
                .get(FAV_HEADER_LEN + body..total)
                .ok_or(Error::Short)?,
        );
        if crc32(0, bytes.get(..FAV_HEADER_LEN + body).ok_or(Error::Short)?) != want {
            return Err(Error::Crc);
        }
        let mut f = Favourites::new();
        for i in 0..n {
            let at = FAV_HEADER_LEN + i * FAV_KEY_LEN;
            let slot = bytes.get(at..at + FAV_KEY_LEN).ok_or(Error::Short)?;
            let Some(kind) = Kind::from_code(*slot.first().ok_or(Error::Short)?) else {
                continue;
            };
            let key = FavKey {
                kind,
                number: get_u32(slot.get(4..8).ok_or(Error::Short)?),
                name_hash: get_u32(slot.get(8..12).ok_or(Error::Short)?),
            };
            if let Some(dst) = f.keys.iter_mut().find(|s| s.is_none()) {
                *dst = Some(key);
            }
        }
        Ok(f)
    }
}
