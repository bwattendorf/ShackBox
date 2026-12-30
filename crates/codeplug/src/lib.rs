//! Digital-voice code plugs for ShackBox (docs/CODEPLUG.md).
//!
//! The user edits five spreadsheet files (`\SHACKBOX\CONFIG\CODEPLUG\`):
//!
//! - `CHANNELS.CSV`: one channel a row, with each mode's own settings
//!   (DMR colour code, slot, talk group or contact, RX group; D-STAR UR,
//!   RPT1, RPT2; YSF DG-ID; P25 NAC and talk group; NXDN RAN and group;
//!   M17 CAN and destination; analog tones; position);
//! - `DESTINATIONS.CSV`: where you talk, in every mode: DMR, P25 and NXDN
//!   talk groups and private IDs, D-STAR reflectors (REF/XRF/DCS/XLX and a
//!   module), YSF and FCS rooms, M17 reflectors and modules, with the
//!   network and the host a hotspot needs;
//! - `RXGROUPS.CSV`: receive group lists, one member a row;
//! - `ZONES.CSV`: zones, one channel a row;
//! - `PEOPLE.CSV`: one caller database across the modes, one station a
//!   callsign with every ID it has (DMR IDs, NXDN ID, P25 unit ID), name and
//!   place; up to 500,000 stations; rows of one callsign merge.
//!
//! [`load`] reads them into a [`Book`] whose storage is the caller's (a PC
//! or the browser), refusing every bad row with its file, line and reason
//! ([`Problem`]); the `write_*` functions write them back (a load and a
//! write give the file again). The importers (`anytone`, `gd77`, `icom`,
//! `chirpcsv`, `directory`) turn other programs' exports into the same rows
//! and the same checks.
//!
//! [`compile::compile`] turns a book into `CODEPLUG.BIN`, sorted fixed-size
//! records in 512-byte blocks with small static B-tree indexes, which the
//! radio reads a block at a time with [`reader::Reader`] (one block of RAM):
//! a channel by number, zone or site, a station by any of its IDs or by
//! callsign prefix, a destination's name, the nearest sites to a position.
//!
//! Transmit: nothing in a code plug allows transmit. A channel whose
//! transmit frequency (or receive frequency) is outside the radio's band
//! plan, whose TX is `OFF`, or whose mode cannot transmit is reported as
//! receive-only ([`rx_only`]); tx_guard decides again at every key-up.
//! Nothing here keys anything or changes a transmit setting.
//!
//! `no_std`, no allocation, never panics on any input.
#![no_std]

pub mod adms;
pub mod anytone;
pub mod chirpcsv;
pub mod compile;
pub mod csv;
pub mod directory;
pub mod dm32;
pub mod dvref;
pub mod export;
pub mod gd77;
pub mod icom;
pub mod icommem;
pub mod reader;

pub use chirp::bands;
use chirp::bands::Bands;
pub use chirp::{Mode, Sq};

use csv::{Record, Records};

/// Channel numbers 1..=MAX_CHANNELS.
pub const MAX_CHANNELS: usize = 10_000;
/// Destinations (DESTINATIONS.CSV).
pub const MAX_DESTS: usize = 20_000;
/// Stations in PEOPLE.CSV (after rows of one callsign merge; rows may be
/// more, up to MAX_PEOPLE too).
pub const MAX_PEOPLE: usize = 500_000;
/// DMR IDs one station may hold.
pub const PERSON_DMR_IDS: usize = 8;
/// RX group lists.
pub const MAX_RXGROUPS: usize = 250;
/// Destinations in one RX group list.
pub const GROUP_MEMBERS: usize = 32;
/// Zones.
pub const MAX_ZONES: usize = 250;
/// Channels in one zone.
pub const ZONE_CHANNELS: usize = 250;
/// Bytes of a name (channel, destination, group, zone).
pub const NAME_LEN: usize = 16;
/// Bytes of a channel comment.
pub const COMMENT_LEN: usize = 24;
/// Bytes of a D-STAR call field (UR, RPT1, RPT2).
pub const CALL_LEN: usize = 8;
/// Bytes of an M17 destination call.
pub const M17_LEN: usize = 9;
/// Bytes of a station or site callsign.
pub const SITE_LEN: usize = 10;
pub const PERSON_CALL: usize = 10;
pub const PERSON_NAME: usize = 24;
pub const PERSON_CITY: usize = 16;
pub const PERSON_STATE: usize = 12;
pub const PERSON_COUNTRY: usize = 16;
/// Bytes of a destination's network and host.
pub const NETWORK_LEN: usize = 8;
pub const HOST_LEN: usize = 30;
/// Bytes kept of one field of a row before it is checked.
pub const FIELD: usize = 40;
/// The largest DMR ID (24 bits; 16777215 is All Call).
pub const DMR_ID_MAX: u32 = 16_777_215;

// ------------------------------------------------------------------ text

/// A short ASCII text held in place.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Text<const N: usize> {
    b: [u8; N],
    n: u8,
}

impl<const N: usize> Default for Text<N> {
    fn default() -> Self {
        Self::EMPTY
    }
}

impl<const N: usize> Text<N> {
    pub const EMPTY: Self = Text { b: [0; N], n: 0 };

    pub fn as_bytes(&self) -> &[u8] {
        self.b.get(..self.n as usize).unwrap_or(&[])
    }

    pub fn is_empty(&self) -> bool {
        self.n == 0
    }

    /// Exactly `s`, if it fits.
    pub fn from(s: &[u8]) -> Option<Self> {
        let mut t = Self::EMPTY;
        t.b.get_mut(..s.len())?.copy_from_slice(s);
        t.n = s.len() as u8;
        Some(t)
    }

    /// `s` made to fit: printable ASCII only (others dropped), blanks at
    /// the ends trimmed, cut to N. (text, changed: something other than
    /// blanks at the ends was dropped)
    pub fn cut(s: &[u8]) -> (Self, bool) {
        let s = trim(s);
        let mut t = Self::EMPTY;
        let mut n = 0usize;
        let mut changed = false;
        for &c in s {
            if !(b' '..=b'~').contains(&c) {
                changed = true;
                continue;
            }
            match t.b.get_mut(n) {
                Some(slot) => {
                    *slot = c;
                    n += 1;
                }
                None => {
                    changed = true;
                    break;
                }
            }
        }
        while n > 0 && t.b.get(n - 1) == Some(&b' ') {
            n -= 1;
        }
        t.n = n as u8;
        (t, changed)
    }
}

/// Blanks and tabs at both ends removed.
pub fn trim(s: &[u8]) -> &[u8] {
    let a = s.iter().take_while(|&&c| c == b' ' || c == b'\t').count();
    let rest = s.get(a..).unwrap_or(&[]);
    let z = rest.len()
        - rest
            .iter()
            .rev()
            .take_while(|&&c| c == b' ' || c == b'\t')
            .count();
    rest.get(..z).unwrap_or(&[])
}

fn printable(s: &[u8]) -> bool {
    s.iter().all(|&c| (b' '..=b'~').contains(&c))
}

// ------------------------------------------------------------------ reasons

/// Which file a problem is in. For an import, the source program's file of
/// that kind (AnyTone's Channel.CSV is `Channels`).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum File {
    Channels = 0,
    Destinations = 1,
    RxGroups = 2,
    Zones = 3,
    People = 4,
}

impl File {
    pub fn text(self) -> &'static str {
        match self {
            File::Channels => "channels",
            File::Destinations => "destinations",
            File::RxGroups => "rxgroups",
            File::Zones => "zones",
            File::People => "people",
        }
    }
}

/// Why a row was refused (1..=39), what an import or merge changed in a row
/// it kept (40..=49), or why a kept channel is receive-only (50..). The
/// numbers are the C interface's SBX_CP_WHY_* and the page's.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Why {
    /// A required column is missing, or the file is not the kind expected.
    Header = 1,
    /// Not good CSV: an unclosed quote, too many fields, a record too long.
    Fields = 2,
    /// CH not a number 1..=10000.
    Ch = 3,
    /// A CH used before (the first row counts).
    ChRepeat = 4,
    /// A name too long (16) or not printable ASCII.
    Name = 5,
    /// A mode the radio cannot use.
    Mode = 6,
    /// RX missing or not a frequency.
    Rx = 7,
    /// A receive frequency the receiver does not cover.
    NotCovered = 8,
    /// TX not blank, OFF, an offset or a frequency.
    Tx = 9,
    /// CODE not right for the mode.
    Code = 10,
    /// DEST not right for the mode, or a destination not in
    /// DESTINATIONS.CSV or of another mode.
    Dest = 11,
    /// RXGROUP not in RXGROUPS.CSV, of another mode, or on a mode without.
    RxGroup = 12,
    /// RPT1 or RPT2 not a D-STAR call, on a mode other than DV, or RPT2
    /// without RPT1.
    Rpt = 13,
    /// TXTONE or RXTONE not a CTCSS tone or DCS code, or on a mode other
    /// than FM.
    Tone = 14,
    /// SKIP not Y or N.
    Skip = 15,
    /// LAT or LON bad, or only one of them.
    Position = 16,
    /// A comment too long (24) or not printable ASCII.
    Comment = 17,
    /// No room left (the limits, or the caller's storage).
    Full = 18,
    /// A destination name empty, too long or not printable.
    DestName = 19,
    /// A destination name used before (any case).
    DestRepeat = 20,
    /// A destination's MODE not one of DMR, P25, NXDN, DV, YSF, M17.
    DestMode = 21,
    /// A destination's ID out of range for its mode and type.
    DestId = 22,
    /// A destination's TYPE not right for its mode.
    DestType = 23,
    /// A group name empty, too long or not printable.
    GroupName = 24,
    /// A member that is not in DESTINATIONS.CSV.
    GroupMember = 25,
    /// A member of another mode than the group's first, or not a talk
    /// group or private ID.
    GroupMode = 26,
    /// More than 32 members.
    GroupFull = 27,
    /// A zone name empty, too long or not printable.
    ZoneName = 28,
    /// A zone channel that is not in CHANNELS.CSV.
    ZoneChannel = 29,
    /// More than 250 channels in a zone.
    ZoneFull = 30,
    /// A station's CALL empty or not a callsign.
    PersonCall = 31,
    /// A station's ID not a number in range, or more than 8 DMR IDs.
    PersonId = 32,
    /// A destination's NETWORK, MODULE, HOST or PORT not right for its
    /// mode.
    DestNetwork = 33,
    /// SITE not a callsign.
    Site = 34,
    /// TXRULE not ALWAYS, FREE or (DMR only) CCFREE.
    TxRule = 35,
    // ---- notes on rows kept
    /// A name or comment was cut or had characters dropped.
    NameCut = 40,
    /// A value the code plug has no place for was left out.
    Dropped = 41,
    /// A destination the import could not find or make; DEST left blank.
    DestDropped = 42,
    /// The same channel as one already in (mode, frequencies, code and
    /// destination): merged into it, not added again.
    Merged = 43,
    /// A station's row disagrees with an earlier row of the same callsign
    /// (another name, place or NXDN/P25 ID): the earlier value is kept.
    PersonConflict = 44,
    /// An ID already held by another callsign: both kept; the radio shows
    /// the first.
    IdShared = 45,
    // ---- receive-only channels (kept)
    /// TX is OFF.
    RxOnlyOff = 50,
    /// A mode that never transmits (WFM).
    RxOnlyMode = 51,
    /// The receive frequency is outside the band plan.
    RxOnlyRxBand = 52,
    /// The transmit frequency is outside the band plan.
    RxOnlyTxBand = 53,
}

const WHYS: [(Why, &str); 45] = [
    (Why::Header, "header"),
    (Why::Fields, "bad CSV"),
    (Why::Ch, "channel number"),
    (Why::ChRepeat, "channel again"),
    (Why::Name, "name"),
    (Why::Mode, "mode"),
    (Why::Rx, "RX frequency"),
    (Why::NotCovered, "not receivable"),
    (Why::Tx, "TX"),
    (Why::Code, "code"),
    (Why::Dest, "destination"),
    (Why::RxGroup, "RX group"),
    (Why::Rpt, "repeater call"),
    (Why::Tone, "tone"),
    (Why::Skip, "skip"),
    (Why::Position, "position"),
    (Why::Comment, "comment"),
    (Why::Full, "no room"),
    (Why::DestName, "destination name"),
    (Why::DestRepeat, "destination again"),
    (Why::DestMode, "destination mode"),
    (Why::DestId, "destination ID"),
    (Why::DestType, "destination type"),
    (Why::GroupName, "group name"),
    (Why::GroupMember, "unknown destination"),
    (Why::GroupMode, "group mode"),
    (Why::GroupFull, "group full"),
    (Why::ZoneName, "zone name"),
    (Why::ZoneChannel, "unknown channel"),
    (Why::ZoneFull, "zone full"),
    (Why::PersonCall, "callsign"),
    (Why::PersonId, "station ID"),
    (Why::DestNetwork, "network or host"),
    (Why::Site, "site"),
    (Why::TxRule, "transmit rule"),
    (Why::NameCut, "text cut"),
    (Why::Dropped, "value dropped"),
    (Why::DestDropped, "destination dropped"),
    (Why::Merged, "merged"),
    (Why::PersonConflict, "differs from earlier row"),
    (Why::IdShared, "ID on two callsigns"),
    (Why::RxOnlyOff, "RX only: TX off"),
    (Why::RxOnlyMode, "RX only: mode"),
    (Why::RxOnlyRxBand, "RX only: RX outside band plan"),
    (Why::RxOnlyTxBand, "RX only: TX outside band plan"),
];

impl Why {
    /// Short text for the screen, the page and the log.
    pub fn text(self) -> &'static str {
        WHYS.iter()
            .find(|(w, _)| *w == self)
            .map_or("?", |(_, t)| t)
    }

    pub fn from_code(c: u8) -> Option<Why> {
        WHYS.iter().find(|(w, _)| *w as u8 == c).map(|(w, _)| *w)
    }

    /// The row (or member) was refused.
    pub fn is_refusal(self) -> bool {
        (self as u8) < 40
    }

    /// The row was kept as a receive-only channel.
    pub fn is_rx_only(self) -> bool {
        (self as u8) >= 50
    }
}

/// One problem: the file, the line its row starts on (from 1) and why.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Problem {
    pub file: File,
    pub line: u32,
    pub why: Why,
    /// For [`Why::Merged`], the channel number (or destination index + 1)
    /// the row merged into; 0 otherwise.
    pub with: u32,
}

// ------------------------------------------------------------------ values

/// A destination's kind.
#[derive(Clone, Copy, Debug, PartialEq, Eq, PartialOrd, Ord)]
#[repr(u8)]
pub enum Kind {
    /// A talk group (DMR, P25, NXDN).
    Group = 1,
    /// One radio's ID.
    Private = 2,
    /// DMR All Call.
    All = 3,
    /// A network reflector or room (D-STAR, YSF/FCS, M17, P25, NXDN).
    Reflector = 4,
}

impl Kind {
    pub fn text(self) -> &'static str {
        match self {
            Kind::Group => "GROUP",
            Kind::Private => "PRIVATE",
            Kind::All => "ALL",
            Kind::Reflector => "REFLECTOR",
        }
    }
}

/// Where a channel talks: a talk group, a private ID, a reflector or a
/// room, in one mode.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Dest {
    pub name: Text<NAME_LEN>,
    /// Dmr, P25, Nxdn, Dv, Ysf or M17.
    pub mode: Mode,
    pub kind: Kind,
    /// Talk group or radio ID; reflector or room number (0 for M17).
    pub id: u32,
    /// The network ("BM", "TGIF", "REF", "XLX", "FCS", ...).
    pub network: Text<NETWORK_LEN>,
    /// A reflector module A..=Z, or 0.
    pub module: u8,
    /// The host a hotspot connects to, and its port (0 none).
    pub host: Text<HOST_LEN>,
    pub port: u16,
}

impl Dest {
    pub const EMPTY: Dest = Dest {
        name: Text::EMPTY,
        mode: Mode::Dmr,
        kind: Kind::Group,
        id: 0,
        network: Text::EMPTY,
        module: 0,
        host: Text::EMPTY,
        port: 0,
    };
}

/// One station in the caller database, by callsign.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Person {
    pub call: Text<PERSON_CALL>,
    pub dmr: [u32; PERSON_DMR_IDS],
    pub n_dmr: u8,
    /// NXDN ID (16 bits) or 0.
    pub nxdn: u32,
    /// P25 unit ID (24 bits) or 0.
    pub p25: u32,
    pub name: Text<PERSON_NAME>,
    pub city: Text<PERSON_CITY>,
    pub state: Text<PERSON_STATE>,
    pub country: Text<PERSON_COUNTRY>,
    /// The first line it came from.
    pub line: u32,
}

impl Person {
    pub const EMPTY: Person = Person {
        call: Text::EMPTY,
        dmr: [0; PERSON_DMR_IDS],
        n_dmr: 0,
        nxdn: 0,
        p25: 0,
        name: Text::EMPTY,
        city: Text::EMPTY,
        state: Text::EMPTY,
        country: Text::EMPTY,
        line: 0,
    };

    pub fn dmr_ids(&self) -> &[u32] {
        self.dmr.get(..self.n_dmr as usize).unwrap_or(&[])
    }
}

/// An RX group list: destinations of one mode.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Group {
    pub name: Text<NAME_LEN>,
    pub mode: Mode,
    /// Indexes into the destinations.
    pub members: [u16; GROUP_MEMBERS],
    pub n: u8,
}

impl Group {
    pub const EMPTY: Group = Group {
        name: Text::EMPTY,
        mode: Mode::Dmr,
        members: [0; GROUP_MEMBERS],
        n: 0,
    };

    pub fn members(&self) -> &[u16] {
        self.members.get(..self.n as usize).unwrap_or(&[])
    }
}

/// A zone: channel numbers, in the order given; any modes.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Zone {
    pub name: Text<NAME_LEN>,
    pub chans: [u16; ZONE_CHANNELS],
    pub n: u8,
}

impl Zone {
    pub const EMPTY: Zone = Zone {
        name: Text::EMPTY,
        chans: [0; ZONE_CHANNELS],
        n: 0,
    };

    pub fn chans(&self) -> &[u16] {
        self.chans.get(..self.n as usize).unwrap_or(&[])
    }
}

/// A channel's access code, by mode.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Code {
    None,
    /// Colour code 0..=15, time slot 1 or 2.
    Dmr {
        cc: u8,
        ts: u8,
    },
    /// DG-ID 0..=99 sent and listened for (0 listens for all).
    Ysf {
        tx: u8,
        rx: u8,
    },
    /// Network access code 0..=0xFFF.
    P25 {
        nac: u16,
    },
    /// RAN 0..=63.
    Nxdn {
        ran: u8,
    },
    /// Channel access number 0..=15.
    M17 {
        can: u8,
    },
}

/// Who a channel calls.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Target {
    None,
    /// A destination (index).
    Dest(u16),
    /// A talk group by number (DMR, P25, NXDN group call).
    Number(u32),
    /// A D-STAR UR call or an M17 destination call.
    Call(Text<M17_LEN>),
}

/// One channel: a site's mode (or a plain frequency) and where it talks.
/// When a channel may be keyed, as DMR radios have it ("TX permit"). It is
/// asked once, at the key-up, and only ever refuses one.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
#[repr(u8)]
pub enum TxRule {
    /// Nothing asked (a blank TXRULE).
    #[default]
    Always = 0,
    /// Not while there is a signal on the channel.
    Free = 1,
    /// DMR: not while the channel's color code is heard.
    CcFree = 2,
}

impl TxRule {
    /// As CHANNELS.CSV writes it.
    pub fn text(self) -> &'static str {
        match self {
            TxRule::Always => "",
            TxRule::Free => "FREE",
            TxRule::CcFree => "CCFREE",
        }
    }

    fn parse(s: &[u8]) -> Option<TxRule> {
        if s.is_empty() || s.eq_ignore_ascii_case(b"ALWAYS") {
            Some(TxRule::Always)
        } else if s.eq_ignore_ascii_case(b"FREE") {
            Some(TxRule::Free)
        } else if s.eq_ignore_ascii_case(b"CCFREE") {
            Some(TxRule::CcFree)
        } else {
            None
        }
    }

    /// One rule for two files' same channel: none is lost, and two
    /// different ones give the one asked in every mode.
    fn with(self, o: TxRule) -> TxRule {
        match (self, o) {
            (a, b) if a == b => a,
            (TxRule::Always, r) | (r, TxRule::Always) => r,
            _ => TxRule::Free,
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Channel {
    /// 1..=MAX_CHANNELS.
    pub ch: u16,
    pub name: Text<NAME_LEN>,
    /// The repeater site's callsign ("" for a plain frequency).
    pub site: Text<SITE_LEN>,
    pub mode: Mode,
    /// Narrow FM.
    pub narrow: bool,
    pub rx_hz: u32,
    /// The transmit frequency; 0 for TX OFF.
    pub tx_hz: u32,
    pub code: Code,
    pub dest: Target,
    /// Index into the groups, or NO_GROUP.
    pub rxgroup: u8,
    /// D-STAR access repeater ("" simplex).
    pub rpt1: Text<CALL_LEN>,
    /// D-STAR gateway ("" none).
    pub rpt2: Text<CALL_LEN>,
    pub tx_sq: Sq,
    pub rx_sq: Sq,
    pub skip: bool,
    /// Latitude and longitude, millionths of a degree.
    pub pos: Option<(i32, i32)>,
    pub comment: Text<COMMENT_LEN>,
    pub tx_rule: TxRule,
}

/// [`Channel::rxgroup`] when there is none.
pub const NO_GROUP: u8 = 0xFF;

impl Channel {
    pub const EMPTY: Channel = Channel {
        ch: 0,
        name: Text::EMPTY,
        site: Text::EMPTY,
        mode: Mode::Fm,
        narrow: false,
        rx_hz: 0,
        tx_hz: 0,
        code: Code::None,
        dest: Target::None,
        rxgroup: NO_GROUP,
        rpt1: Text::EMPTY,
        rpt2: Text::EMPTY,
        tx_sq: Sq::None,
        rx_sq: Sq::None,
        skip: false,
        pos: None,
        comment: Text::EMPTY,
        tx_rule: TxRule::Always,
    };

    /// The same radio channel as `o`: mode, frequencies, code, destination,
    /// D-STAR routing and tones, at the same site (or one of them has none).
    pub fn same_as(&self, o: &Channel) -> bool {
        self.mode == o.mode
            && self.narrow == o.narrow
            && self.rx_hz == o.rx_hz
            && self.tx_hz == o.tx_hz
            && self.code == o.code
            && self.dest == o.dest
            && self.rpt1 == o.rpt1
            && self.rpt2 == o.rpt2
            && self.tx_sq == o.tx_sq
            && self.rx_sq == o.rx_sq
            && (self.site.is_empty() || o.site.is_empty() || self.site == o.site)
    }
}

/// Is a channel with these values receive-only under `bands`? (`None`: it
/// may be marked transmit-capable; tx_guard still decides at key-up.)
pub fn rx_only_of(mode: Mode, rx_hz: u32, tx_hz: u32, bands: &Bands) -> Option<Why> {
    if tx_hz == 0 {
        Some(Why::RxOnlyOff)
    } else if !mode.can_transmit() {
        Some(Why::RxOnlyMode)
    } else if !bands.allows(rx_hz) {
        Some(Why::RxOnlyRxBand)
    } else if !bands.allows(tx_hz) {
        Some(Why::RxOnlyTxBand)
    } else {
        None
    }
}

/// [`rx_only_of`] for a channel.
pub fn rx_only(c: &Channel, bands: &Bands) -> Option<Why> {
    rx_only_of(c.mode, c.rx_hz, c.tx_hz, bands)
}

/// The destination mode a channel mode talks to (NXDN-N is NXDN).
pub fn family(m: Mode) -> Option<Mode> {
    match m {
        Mode::Dmr | Mode::P25 | Mode::Dv | Mode::Ysf | Mode::M17 => Some(m),
        Mode::Nxdn | Mode::NxdnN => Some(Mode::Nxdn),
        _ => None,
    }
}

// ------------------------------------------------------------------ the book

/// What a load uses besides the files.
#[derive(Clone, Copy)]
pub struct Options {
    /// The transmit band check for the receive-only notes.
    pub bands: Bands,
    /// What the receiver tunes ([`bands::stock_coverage`] if unsure).
    pub cover: fn(u32) -> bool,
}

impl Options {
    pub fn new(bands: Bands) -> Self {
        Options {
            bands,
            cover: chirp::bands::stock_coverage,
        }
    }
}

/// The caller's storage for a book. The slices' lengths are the limits (at
/// most the MAX_* constants are used).
pub struct Store<'a> {
    pub channels: &'a mut [Channel],
    pub dests: &'a mut [Dest],
    pub groups: &'a mut [Group],
    pub zones: &'a mut [Zone],
    pub people: &'a mut [Person],
}

/// A code plug in the caller's storage.
pub struct Book<'a> {
    chans: &'a mut [Channel],
    n_ch: usize,
    used: [u8; MAX_CHANNELS / 8 + 1],
    sorted: bool,
    dests: &'a mut [Dest],
    n_ds: usize,
    groups: &'a mut [Group],
    n_gr: usize,
    zones: &'a mut [Zone],
    n_zn: usize,
    people: &'a mut [Person],
    n_pp: usize,
}

const DSTAR_NETS: [&[u8]; 4] = [b"REF", b"XRF", b"DCS", b"XLX"];

impl<'a> Book<'a> {
    pub fn new(s: Store<'a>) -> Self {
        Book {
            chans: s.channels,
            n_ch: 0,
            used: [0; MAX_CHANNELS / 8 + 1],
            sorted: true,
            dests: s.dests,
            n_ds: 0,
            groups: s.groups,
            n_gr: 0,
            zones: s.zones,
            n_zn: 0,
            people: s.people,
            n_pp: 0,
        }
    }

    pub fn clear(&mut self) {
        self.n_ch = 0;
        self.used = [0; MAX_CHANNELS / 8 + 1];
        self.sorted = true;
        self.n_ds = 0;
        self.n_gr = 0;
        self.n_zn = 0;
        self.n_pp = 0;
    }

    /// The channels (by channel number once [`Book::finish`] has run).
    pub fn channels(&self) -> &[Channel] {
        self.chans.get(..self.n_ch).unwrap_or(&[])
    }

    pub fn dests(&self) -> &[Dest] {
        self.dests.get(..self.n_ds).unwrap_or(&[])
    }

    pub fn groups(&self) -> &[Group] {
        self.groups.get(..self.n_gr).unwrap_or(&[])
    }

    pub fn zones(&self) -> &[Zone] {
        self.zones.get(..self.n_zn).unwrap_or(&[])
    }

    /// The caller database (by callsign once [`Book::finish`] has run).
    pub fn people(&self) -> &[Person] {
        self.people.get(..self.n_pp).unwrap_or(&[])
    }

    fn ch_used(&self, ch: u16) -> bool {
        self.used
            .get(ch as usize / 8)
            .is_some_and(|b| b & (1 << (ch % 8)) != 0)
    }

    /// The lowest channel number not in use, from `from`.
    pub fn free_ch(&self, from: u16) -> Option<u16> {
        (from.max(1)..=MAX_CHANNELS as u16).find(|&c| !self.ch_used(c))
    }

    /// Sort the channels by number (done by `finish`, and before zones).
    pub fn sort_channels(&mut self) {
        if !self.sorted {
            if let Some(c) = self.chans.get_mut(..self.n_ch) {
                c.sort_unstable_by_key(|c| c.ch);
            }
            self.sorted = true;
        }
    }

    /// The channel numbered `ch`.
    pub fn channel(&self, ch: u16) -> Option<&Channel> {
        if !self.ch_used(ch) {
            return None;
        }
        if self.sorted {
            let cs = self.channels();
            cs.binary_search_by_key(&ch, |c| c.ch)
                .ok()
                .and_then(|i| cs.get(i))
        } else {
            self.channels().iter().find(|c| c.ch == ch)
        }
    }

    /// The lowest-numbered channel named `name` (any case), and with
    /// `rx_hz` if that is not 0.
    pub fn channel_named(&self, name: &[u8], rx_hz: u32) -> Option<&Channel> {
        self.channels()
            .iter()
            .filter(|c| {
                c.name.as_bytes().eq_ignore_ascii_case(name) && (rx_hz == 0 || c.rx_hz == rx_hz)
            })
            .min_by_key(|c| c.ch)
    }

    /// The destination named `name` (any case).
    pub fn dest_index(&self, name: &[u8]) -> Option<usize> {
        self.dests()
            .iter()
            .position(|c| c.name.as_bytes().eq_ignore_ascii_case(name))
    }

    pub fn group_index(&self, name: &[u8]) -> Option<usize> {
        self.groups()
            .iter()
            .position(|g| g.name.as_bytes().eq_ignore_ascii_case(name))
    }

    pub fn zone_index(&self, name: &[u8]) -> Option<usize> {
        self.zones()
            .iter()
            .position(|z| z.name.as_bytes().eq_ignore_ascii_case(name))
    }

    // ---------------------------------------------------- adding rows

    /// A DESTINATIONS.CSV row (see docs/CODEPLUG.md for each mode's rules).
    pub fn add_dest(&mut self, row: &DestRow) -> Result<usize, Why> {
        use DestCol as D;
        let name = row.get(D::Name).ok_or(Why::DestName)?;
        if name.is_empty() || name.len() > NAME_LEN || !printable(name) {
            return Err(Why::DestName);
        }
        if self.dest_index(name).is_some() {
            return Err(Why::DestRepeat);
        }
        let mode = row
            .get(D::Mode)
            .and_then(Mode::parse_memory)
            .filter(|m| {
                matches!(
                    m,
                    Mode::Dmr | Mode::P25 | Mode::Nxdn | Mode::Dv | Mode::Ysf | Mode::M17
                )
            })
            .ok_or(Why::DestMode)?;
        let id_t = row.get(D::Id).ok_or(Why::DestId)?;
        let id = if id_t.is_empty() {
            0
        } else {
            parse_u32(id_t).ok_or(Why::DestId)?
        };
        let reflector_mode = matches!(mode, Mode::Dv | Mode::Ysf | Mode::M17);
        let kind = match row.get(D::Type).ok_or(Why::DestType)? {
            b"" if reflector_mode => Kind::Reflector,
            b"" => Kind::Group,
            t if t.eq_ignore_ascii_case(b"GROUP") && !reflector_mode => Kind::Group,
            t if t.eq_ignore_ascii_case(b"PRIVATE") && !reflector_mode => Kind::Private,
            t if t.eq_ignore_ascii_case(b"ALL") && mode == Mode::Dmr => Kind::All,
            t if t.eq_ignore_ascii_case(b"REFLECTOR") && mode != Mode::Dmr => Kind::Reflector,
            _ => return Err(Why::DestType),
        };
        let (lo, hi) = match (mode, kind) {
            (Mode::Dmr, _) => (1, DMR_ID_MAX),
            (Mode::P25, Kind::Private) => (1, DMR_ID_MAX),
            (Mode::P25 | Mode::Nxdn, _) => (1, 65_535),
            (Mode::Dv, _) => (1, 999),
            (Mode::Ysf, _) => (0, 99_999),
            _ => (0, 0), // M17: by name and module
        };
        if id < lo || id > hi || (mode == Mode::Ysf && id_t.is_empty()) {
            return Err(Why::DestId);
        }
        let network = row.get(D::Network).ok_or(Why::DestNetwork)?;
        let mut net = Text::<NETWORK_LEN>::from(network).ok_or(Why::DestNetwork)?;
        for c in net.b.iter_mut().take(network.len()) {
            c.make_ascii_uppercase();
            if !(c.is_ascii_alphanumeric() || *c == b'-') {
                return Err(Why::DestNetwork);
            }
        }
        let module = match row.get(D::Module).ok_or(Why::DestNetwork)? {
            [] => 0,
            [m] if m.is_ascii_alphabetic() => m.to_ascii_uppercase(),
            _ => return Err(Why::DestNetwork),
        };
        let host_t = row.get(D::Host).ok_or(Why::DestNetwork)?;
        if host_t.len() > HOST_LEN || !host_t.iter().all(|&c| c.is_ascii_graphic()) {
            return Err(Why::DestNetwork);
        }
        let port = match row.get(D::Port).ok_or(Why::DestNetwork)? {
            [] => 0,
            p => parse_u32(p)
                .filter(|&v| v <= 65_535)
                .ok_or(Why::DestNetwork)? as u16,
        };
        let ok = match mode {
            Mode::Dv => DSTAR_NETS.iter().any(|n| net.as_bytes() == *n) && module != 0,
            Mode::Ysf => net.is_empty() || net.as_bytes() == b"YSF" || net.as_bytes() == b"FCS",
            Mode::M17 => module != 0,
            _ => true,
        };
        if !ok {
            return Err(Why::DestNetwork);
        }
        let i = self.n_ds;
        if i >= MAX_DESTS {
            return Err(Why::Full);
        }
        let slot = self.dests.get_mut(i).ok_or(Why::Full)?;
        *slot = Dest {
            name: Text::from(name).ok_or(Why::DestName)?,
            mode,
            kind,
            id,
            network: net,
            module,
            host: Text::from(host_t).ok_or(Why::DestNetwork)?,
            port,
        };
        self.n_ds += 1;
        Ok(i)
    }

    /// A PEOPLE.CSV row (CALL, DMR_ID, NXDN_ID, P25_ID, NAME, CITY, STATE,
    /// COUNTRY). DMR_ID may hold several IDs split by blanks, `|` or `;`.
    /// Name and place are cut to their sizes without a note. Rows of one
    /// callsign are merged by `finish`.
    pub fn add_person(&mut self, f: &[&[u8]; 8], line: u32) -> Result<usize, Why> {
        let call = parse_person_call(trim(f[0])).ok_or(Why::PersonCall)?;
        let mut p = Person {
            call,
            line,
            ..Person::EMPTY
        };
        for id in f[1]
            .split(|&c| c == b' ' || c == b'|' || c == b';')
            .filter(|s| !s.is_empty())
        {
            let v = parse_u32(id)
                .filter(|&v| v != 0 && v <= DMR_ID_MAX)
                .ok_or(Why::PersonId)?;
            if !p.dmr_ids().contains(&v) {
                let slot = p.dmr.get_mut(p.n_dmr as usize).ok_or(Why::PersonId)?;
                *slot = v;
                p.n_dmr += 1;
            }
        }
        let opt_id = |s: &[u8], max: u32| -> Result<u32, Why> {
            match trim(s) {
                b"" => Ok(0),
                s => parse_u32(s)
                    .filter(|&v| v != 0 && v <= max)
                    .ok_or(Why::PersonId),
            }
        };
        p.nxdn = opt_id(f[2], 65_535)?;
        p.p25 = opt_id(f[3], DMR_ID_MAX)?;
        p.name = Text::cut(f[4]).0;
        p.city = Text::cut(f[5]).0;
        p.state = Text::cut(f[6]).0;
        p.country = Text::cut(f[7]).0;
        let i = self.n_pp;
        if i >= MAX_PEOPLE {
            return Err(Why::Full);
        }
        let slot = self.people.get_mut(i).ok_or(Why::Full)?;
        *slot = p;
        self.n_pp += 1;
        Ok(i)
    }

    /// An RXGROUPS.CSV row (a member of a group; the group is made by its
    /// first member). Members are talk groups or private IDs of one mode.
    pub fn add_group_member(&mut self, group: &[u8], member: &[u8]) -> Result<usize, Why> {
        if group.is_empty() || group.len() > NAME_LEN || !printable(group) {
            return Err(Why::GroupName);
        }
        let ci = self.dest_index(member).ok_or(Why::GroupMember)?;
        let (cmode, ckind) = self
            .dests()
            .get(ci)
            .map_or((Mode::Dmr, Kind::Group), |c| (c.mode, c.kind));
        if !matches!(cmode, Mode::Dmr | Mode::P25 | Mode::Nxdn) || ckind == Kind::Reflector {
            return Err(Why::GroupMode);
        }
        let gi = match self.group_index(group) {
            Some(g) => g,
            None => {
                let g = self.n_gr;
                if g >= MAX_RXGROUPS {
                    return Err(Why::Full);
                }
                let slot = self.groups.get_mut(g).ok_or(Why::Full)?;
                *slot = Group {
                    name: Text::from(group).ok_or(Why::GroupName)?,
                    mode: cmode,
                    ..Group::EMPTY
                };
                self.n_gr += 1;
                g
            }
        };
        let g = self.groups.get_mut(gi).ok_or(Why::Full)?;
        if g.mode != cmode {
            return Err(Why::GroupMode);
        }
        if g.members().contains(&(ci as u16)) {
            return Ok(gi);
        }
        let slot = g.members.get_mut(g.n as usize).ok_or(Why::GroupFull)?;
        *slot = ci as u16;
        g.n += 1;
        Ok(gi)
    }

    /// A ZONES.CSV row (a channel of a zone; the zone is made by its first
    /// channel). Channels must be in already.
    pub fn add_zone_member(&mut self, zone: &[u8], ch: &[u8]) -> Result<usize, Why> {
        if zone.is_empty() || zone.len() > NAME_LEN || !printable(zone) {
            return Err(Why::ZoneName);
        }
        self.sort_channels();
        let ch = parse_u32(ch)
            .filter(|&c| c <= u32::from(u16::MAX))
            .map(|c| c as u16)
            .filter(|&c| self.channel(c).is_some())
            .ok_or(Why::ZoneChannel)?;
        let zi = match self.zone_index(zone) {
            Some(z) => z,
            None => {
                let z = self.n_zn;
                if z >= MAX_ZONES {
                    return Err(Why::Full);
                }
                let slot = self.zones.get_mut(z).ok_or(Why::Full)?;
                *slot = Zone {
                    name: Text::from(zone).ok_or(Why::ZoneName)?,
                    ..Zone::EMPTY
                };
                self.n_zn += 1;
                z
            }
        };
        let z = self.zones.get_mut(zi).ok_or(Why::Full)?;
        if z.chans().contains(&ch) {
            return Ok(zi);
        }
        let slot = z.chans.get_mut(z.n as usize).ok_or(Why::ZoneFull)?;
        *slot = ch;
        z.n += 1;
        Ok(zi)
    }

    /// A CHANNELS.CSV row, checked and added.
    pub fn add_channel(&mut self, row: &ChanRow, opts: &Options) -> Result<&Channel, Why> {
        let c = self.check_channel(row, opts)?;
        let i = self.push_channel(c)?;
        self.chans.get(i).ok_or(Why::Full)
    }

    /// Add a checked channel; its index.
    pub fn push_channel(&mut self, c: Channel) -> Result<usize, Why> {
        if self.ch_used(c.ch) {
            return Err(Why::ChRepeat);
        }
        let n = self.n_ch;
        if n >= MAX_CHANNELS {
            return Err(Why::Full);
        }
        let slot = self.chans.get_mut(n).ok_or(Why::Full)?;
        *slot = c;
        if let Some(b) = self.used.get_mut(c.ch as usize / 8) {
            *b |= 1 << (c.ch % 8);
        }
        if n > 0 && self.chans.get(n - 1).is_some_and(|p| p.ch > c.ch) {
            self.sorted = false;
        }
        self.n_ch += 1;
        Ok(n)
    }

    /// A channel already in that is the same radio channel as `c`
    /// ([`Channel::same_as`]); its index.
    pub fn find_same(&self, c: &Channel) -> Option<usize> {
        self.channels().iter().position(|o| o.same_as(c))
    }

    /// Merge `c` into channel `i`: a site, a position or a transmit rule it
    /// lacked is taken.
    pub fn merge_into(&mut self, i: usize, c: &Channel) {
        if let Some(o) = self.chans.get_mut(i) {
            if o.site.is_empty() {
                o.site = c.site;
            }
            if o.pos.is_none() {
                o.pos = c.pos;
            }
            o.tx_rule = o.tx_rule.with(c.tx_rule);
        }
    }

    /// Check a CHANNELS.CSV row without adding it.
    pub fn check_channel(&self, row: &ChanRow, opts: &Options) -> Result<Channel, Why> {
        use ChanCol as C;
        let ch = row
            .get(C::Ch)
            .and_then(parse_u32)
            .filter(|&c| (1..=MAX_CHANNELS as u32).contains(&c))
            .ok_or(Why::Ch)? as u16;
        if self.ch_used(ch) {
            return Err(Why::ChRepeat);
        }
        let name = row.get(C::Name).ok_or(Why::Name)?;
        if name.len() > NAME_LEN || !printable(name) {
            return Err(Why::Name);
        }
        let site = match row.get(C::Site).ok_or(Why::Site)? {
            b"" => Text::EMPTY,
            s => parse_person_call(s).ok_or(Why::Site)?,
        };
        let (mode, narrow) = row.get(C::Mode).and_then(parse_mode).ok_or(Why::Mode)?;
        let rx_hz = row
            .get(C::Rx)
            .and_then(chirp::parse_mhz)
            .filter(|&hz| hz != 0)
            .ok_or(Why::Rx)?;
        if !(opts.cover)(rx_hz) {
            return Err(Why::NotCovered);
        }
        let tx_hz = parse_tx(row.get(C::Tx).ok_or(Why::Tx)?, rx_hz).ok_or(Why::Tx)?;
        let code = parse_code(mode, row.get(C::Code).ok_or(Why::Code)?).ok_or(Why::Code)?;
        let dest = self.parse_target(mode, row.get(C::Dest).ok_or(Why::Dest)?)?;
        let rxgroup = match row.get(C::RxGroup).ok_or(Why::RxGroup)? {
            b"" => NO_GROUP,
            g => {
                let fam = family(mode).ok_or(Why::RxGroup)?;
                let gi = self.group_index(g).ok_or(Why::RxGroup)?;
                if self.groups().get(gi).map(|g| g.mode) != Some(fam) {
                    return Err(Why::RxGroup);
                }
                gi as u8
            }
        };
        let rpt1 = parse_call::<CALL_LEN>(row.get(C::Rpt1).ok_or(Why::Rpt)?).ok_or(Why::Rpt)?;
        let rpt2 = parse_call::<CALL_LEN>(row.get(C::Rpt2).ok_or(Why::Rpt)?).ok_or(Why::Rpt)?;
        if (!rpt1.is_empty() || !rpt2.is_empty()) && mode != Mode::Dv
            || rpt1.is_empty() && !rpt2.is_empty()
        {
            return Err(Why::Rpt);
        }
        let tx_sq = parse_sq(row.get(C::TxTone).ok_or(Why::Tone)?).ok_or(Why::Tone)?;
        let rx_sq = parse_sq(row.get(C::RxTone).ok_or(Why::Tone)?).ok_or(Why::Tone)?;
        if (tx_sq != Sq::None || rx_sq != Sq::None) && mode != Mode::Fm {
            return Err(Why::Tone);
        }
        let skip = parse_yes(row.get(C::Skip).ok_or(Why::Skip)?).ok_or(Why::Skip)?;
        let lat = row.get(C::Lat).ok_or(Why::Position)?;
        let lon = row.get(C::Lon).ok_or(Why::Position)?;
        let pos = match (lat.is_empty(), lon.is_empty()) {
            (true, true) => None,
            (false, false) => {
                let la = parse_deg(lat)
                    .filter(|v| v.abs() <= 90_000_000)
                    .ok_or(Why::Position)?;
                let lo = parse_deg(lon)
                    .filter(|v| v.abs() <= 180_000_000)
                    .ok_or(Why::Position)?;
                Some((la, lo))
            }
            _ => return Err(Why::Position),
        };
        let comment = row.get(C::Comment).ok_or(Why::Comment)?;
        if comment.len() > COMMENT_LEN || !printable(comment) {
            return Err(Why::Comment);
        }
        let tx_rule = row
            .get(C::TxRule)
            .and_then(TxRule::parse)
            .filter(|&r| r != TxRule::CcFree || mode == Mode::Dmr)
            .ok_or(Why::TxRule)?;
        Ok(Channel {
            ch,
            name: Text::from(name).ok_or(Why::Name)?,
            site,
            mode,
            narrow,
            rx_hz,
            tx_hz,
            code,
            dest,
            rxgroup,
            rpt1,
            rpt2,
            tx_sq,
            rx_sq,
            skip,
            pos,
            comment: Text::from(comment).ok_or(Why::Comment)?,
            tx_rule,
        })
    }

    /// DEST for a channel mode: a destination of that mode by name; for
    /// DMR, P25 and NXDN a talk group number; for DV a UR call; for M17 a
    /// destination call.
    fn parse_target(&self, mode: Mode, s: &[u8]) -> Result<Target, Why> {
        if s.is_empty() {
            return Ok(Target::None);
        }
        let fam = family(mode).ok_or(Why::Dest)?;
        if let Some(i) = self.dest_index(s) {
            return match self.dests().get(i) {
                Some(c) if c.mode == fam => Ok(Target::Dest(i as u16)),
                _ => Err(Why::Dest),
            };
        }
        match fam {
            Mode::Dv => parse_call::<CALL_LEN>(s)
                .and_then(|t| Text::from(t.as_bytes()))
                .map(Target::Call)
                .ok_or(Why::Dest),
            Mode::M17 => parse_m17(s).map(Target::Call).ok_or(Why::Dest),
            Mode::Ysf => Err(Why::Dest),
            _ => {
                let max = if fam == Mode::Dmr { DMR_ID_MAX } else { 65_535 };
                parse_u32(s)
                    .filter(|&v| v != 0 && v <= max)
                    .map(Target::Number)
                    .ok_or(Why::Dest)
            }
        }
    }

    /// After the rows are in: channels sorted by number; the caller
    /// database sorted by callsign with each callsign's rows merged (DMR
    /// IDs joined; the first non-blank name, place, NXDN and P25 ID kept,
    /// a different later one reported as [`Why::PersonConflict`]).
    pub fn finish(&mut self, sink: &mut Sink) {
        self.sort_channels();
        let n = self.n_pp;
        let Some(ps) = self.people.get_mut(..n) else {
            return;
        };
        ps.sort_unstable_by(|a, b| {
            a.call
                .as_bytes()
                .cmp(b.call.as_bytes())
                .then(a.line.cmp(&b.line))
        });
        let mut w = 0usize;
        let mut r = 0usize;
        while r < n {
            let Some(mut p) = ps.get(r).copied() else {
                break;
            };
            let mut k = r + 1;
            while let Some(q) = ps.get(k).copied() {
                if q.call != p.call {
                    break;
                }
                let mut conflict = false;
                let mut too_many = false;
                for &id in q.dmr_ids() {
                    if !p.dmr_ids().contains(&id) {
                        match p.dmr.get_mut(p.n_dmr as usize) {
                            Some(slot) => {
                                *slot = id;
                                p.n_dmr += 1;
                            }
                            None => too_many = true,
                        }
                    }
                }
                for (a, b) in [(&mut p.nxdn, q.nxdn), (&mut p.p25, q.p25)] {
                    if *a == 0 {
                        *a = b;
                    } else if b != 0 && b != *a {
                        conflict = true;
                    }
                }
                conflict |= merge_text(&mut p.name, &q.name);
                conflict |= merge_text(&mut p.city, &q.city);
                conflict |= merge_text(&mut p.state, &q.state);
                conflict |= merge_text(&mut p.country, &q.country);
                if too_many {
                    sink.put(File::People, q.line, Why::PersonId);
                } else if conflict {
                    sink.put(File::People, q.line, Why::PersonConflict);
                }
                k += 1;
            }
            if let Some(slot) = ps.get_mut(w) {
                *slot = p;
            }
            w += 1;
            r = k;
        }
        self.n_pp = w;
        sink.sum.people = w as u32;
    }
}

/// Take `b` if `a` is blank; true if both are set and differ (any case).
fn merge_text<const N: usize>(a: &mut Text<N>, b: &Text<N>) -> bool {
    if a.is_empty() {
        *a = *b;
        false
    } else {
        !b.is_empty() && !a.as_bytes().eq_ignore_ascii_case(b.as_bytes())
    }
}

// ------------------------------------------------------------------ rows

/// CHANNELS.CSV's columns, in the order written.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum ChanCol {
    Ch,
    Name,
    Site,
    Mode,
    Rx,
    Tx,
    Code,
    Dest,
    RxGroup,
    Rpt1,
    Rpt2,
    TxTone,
    RxTone,
    Skip,
    Lat,
    Lon,
    Comment,
    TxRule,
}

pub const CHAN_COLS: usize = 18;

/// The header names, in order.
pub const CHAN_HEADS: [&str; CHAN_COLS] = [
    "CH", "NAME", "SITE", "MODE", "RX", "TX", "CODE", "DEST", "RXGROUP", "RPT1", "RPT2", "TXTONE",
    "RXTONE", "SKIP", "LAT", "LON", "COMMENT", "TXRULE",
];

/// DESTINATIONS.CSV's columns.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum DestCol {
    Name,
    Mode,
    Id,
    Type,
    Network,
    Module,
    Host,
    Port,
}

pub const DEST_COLS: usize = 8;
pub const DEST_HEADS: [&str; DEST_COLS] = [
    "NAME", "MODE", "ID", "TYPE", "NETWORK", "MODULE", "HOST", "PORT",
];
pub const RXGROUP_HEADS: [&str; 2] = ["GROUP", "DEST"];
pub const ZONE_HEADS: [&str; 2] = ["ZONE", "CH"];
pub const PEOPLE_HEADS: [&str; 8] = [
    "CALL", "DMR_ID", "NXDN_ID", "P25_ID", "NAME", "CITY", "STATE", "COUNTRY",
];

/// A row of N text fields as a file or an import gave them. A field longer
/// than FIELD is marked and refused when checked.
#[derive(Clone, Copy, Debug)]
pub struct Row<const N: usize> {
    v: [Text<FIELD>; N],
    long: [bool; N],
}

impl<const N: usize> Default for Row<N> {
    fn default() -> Self {
        Row {
            v: [Text::EMPTY; N],
            long: [false; N],
        }
    }
}

impl<const N: usize> Row<N> {
    /// Field `i` (blank if never set); `None` if it was too long.
    pub fn at(&self, i: usize) -> Option<&[u8]> {
        if self.long.get(i).copied().unwrap_or(false) {
            None
        } else {
            Some(self.v.get(i).map_or(&[][..], |t| t.as_bytes()))
        }
    }

    pub fn set_at(&mut self, i: usize, s: &[u8]) {
        let t = Text::from(s);
        if let Some(l) = self.long.get_mut(i) {
            *l = t.is_none();
        }
        if let Some(slot) = self.v.get_mut(i) {
            *slot = t.unwrap_or(Text::EMPTY);
        }
    }
}

/// A CHANNELS.CSV row.
pub type ChanRow = Row<CHAN_COLS>;
/// A DESTINATIONS.CSV row.
pub type DestRow = Row<DEST_COLS>;

impl Row<CHAN_COLS> {
    pub fn get(&self, c: ChanCol) -> Option<&[u8]> {
        self.at(c as usize)
    }
    pub fn set(&mut self, c: ChanCol, s: &[u8]) {
        self.set_at(c as usize, s)
    }
    /// Set a text column cut to `max` (for an importer): true if it was cut
    /// or changed.
    pub fn set_cut(&mut self, c: ChanCol, s: &[u8], max: usize) -> bool {
        let (t, changed) = Text::<FIELD>::cut(s);
        let b = t.as_bytes();
        let mut n = b.len().min(max);
        while n > 0 && b.get(n - 1) == Some(&b' ') {
            n -= 1;
        }
        self.set(c, b.get(..n).unwrap_or(&[]));
        changed || b.len() > max
    }
}

impl Row<DEST_COLS> {
    pub fn get(&self, c: DestCol) -> Option<&[u8]> {
        self.at(c as usize)
    }
    pub fn set(&mut self, c: DestCol, s: &[u8]) {
        self.set_at(c as usize, s)
    }
}

// ------------------------------------------------------------------ values

/// A decimal number of 1..=9 digits.
pub fn parse_u32(s: &[u8]) -> Option<u32> {
    if s.is_empty() || s.len() > 9 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    s.iter().try_fold(0u32, |v, &c| {
        v.checked_mul(10)?.checked_add(u32::from(c - b'0'))
    })
}

/// Y / YES / 1 / S (true), N / NO / 0 / blank (false), any case.
pub fn parse_yes(s: &[u8]) -> Option<bool> {
    let any = |l: &[&[u8]]| l.iter().any(|y| s.eq_ignore_ascii_case(y));
    if s.is_empty() || any(&[b"N", b"NO", b"0"]) {
        Some(false)
    } else if any(&[b"Y", b"YES", b"1", b"S"]) {
        Some(true)
    } else {
        None
    }
}

/// MODE: the radio's names (MEMORY.CSV's), and NFM for narrow FM.
pub fn parse_mode(s: &[u8]) -> Option<(Mode, bool)> {
    if s.eq_ignore_ascii_case(b"NFM") {
        return Some((Mode::Fm, true));
    }
    match Mode::parse_memory(s) {
        Some(Mode::CwR) | None => None,
        Some(m) => Some((m, false)),
    }
}

/// TX: blank (the RX frequency), OFF, +offset / -offset (MHz), or a
/// frequency (MHz). 0 for OFF.
pub fn parse_tx(s: &[u8], rx: u32) -> Option<u32> {
    match s.split_first() {
        None => Some(rx),
        Some((b'+', rest)) => rx.checked_add(chirp::parse_mhz(rest)?),
        Some((b'-', rest)) => rx.checked_sub(chirp::parse_mhz(rest)?).filter(|&t| t != 0),
        _ if s.eq_ignore_ascii_case(b"OFF") => Some(0),
        _ => chirp::parse_mhz(s).filter(|&t| t != 0),
    }
}

fn small(s: &[u8], max: u32) -> Option<u8> {
    parse_u32(s).filter(|&v| v <= max).map(|v| v as u8)
}

fn split_slash(s: &[u8]) -> (&[u8], Option<&[u8]>) {
    match s.iter().position(|&c| c == b'/') {
        Some(i) => (s.get(..i).unwrap_or(&[]), s.get(i + 1..)),
        None => (s, None),
    }
}

/// CODE for a mode; blank gives the mode's default (DMR 1/1, YSF 0, P25
/// 293, NXDN 0, M17 0).
pub fn parse_code(mode: Mode, s: &[u8]) -> Option<Code> {
    let (a, b) = split_slash(s);
    Some(match mode {
        Mode::Dmr => {
            if s.is_empty() {
                Code::Dmr { cc: 1, ts: 1 }
            } else {
                let cc = small(a, 15)?;
                let ts = match b {
                    None => 1,
                    Some(t) => small(t, 2).filter(|&t| t >= 1)?,
                };
                Code::Dmr { cc, ts }
            }
        }
        Mode::Ysf => {
            if s.is_empty() {
                Code::Ysf { tx: 0, rx: 0 }
            } else {
                let tx = small(a, 99)?;
                let rx = match b {
                    None => tx,
                    Some(r) => small(r, 99)?,
                };
                Code::Ysf { tx, rx }
            }
        }
        Mode::P25 => {
            if s.is_empty() {
                Code::P25 { nac: 0x293 }
            } else {
                if s.len() > 3 {
                    return None;
                }
                let mut v: u16 = 0;
                for &c in s {
                    v = v * 16 + (c as char).to_digit(16)? as u16;
                }
                Code::P25 { nac: v }
            }
        }
        Mode::Nxdn | Mode::NxdnN => {
            if b.is_some() {
                return None;
            }
            Code::Nxdn {
                ran: if s.is_empty() { 0 } else { small(s, 63)? },
            }
        }
        Mode::M17 => {
            if b.is_some() {
                return None;
            }
            Code::M17 {
                can: if s.is_empty() { 0 } else { small(s, 15)? },
            }
        }
        _ => {
            if !s.is_empty() {
                return None;
            }
            Code::None
        }
    })
}

/// A D-STAR call field: up to N of A-Z, 0-9, '/' and blank (lower case
/// raised).
fn parse_call<const N: usize>(s: &[u8]) -> Option<Text<N>> {
    let mut t = Text::<N>::from(s)?;
    for c in t.b.iter_mut().take(s.len()) {
        c.make_ascii_uppercase();
        if !(c.is_ascii_uppercase() || c.is_ascii_digit() || *c == b'/' || *c == b' ') {
            return None;
        }
    }
    Some(t)
}

/// An M17 destination: up to 9 of A-Z, 0-9, '-', '/', '.', or '@' first
/// ("@ALL").
fn parse_m17(s: &[u8]) -> Option<Text<M17_LEN>> {
    let mut t = Text::<M17_LEN>::from(s)?;
    for (i, c) in t.b.iter_mut().take(s.len()).enumerate() {
        c.make_ascii_uppercase();
        let ok = c.is_ascii_uppercase()
            || c.is_ascii_digit()
            || matches!(*c, b'-' | b'/' | b'.')
            || (*c == b'@' && i == 0);
        if !ok {
            return None;
        }
    }
    Some(t)
}

/// A station or site callsign: 1..=10 of A-Z, 0-9, '/', '-' (lower case raised).
pub fn parse_person_call(s: &[u8]) -> Option<Text<PERSON_CALL>> {
    if s.is_empty() {
        return None;
    }
    let mut t = Text::<PERSON_CALL>::from(s)?;
    for c in t.b.iter_mut().take(s.len()) {
        c.make_ascii_uppercase();
        if !(c.is_ascii_uppercase() || c.is_ascii_digit() || *c == b'/' || *c == b'-') {
            return None;
        }
    }
    Some(t)
}

/// TXTONE / RXTONE: blank, a CTCSS tone ("88.5"), or a DCS code ("D023N",
/// "D023I"; "D023" is N).
pub fn parse_sq(s: &[u8]) -> Option<Sq> {
    match s.split_first() {
        None => Some(Sq::None),
        Some((b'D' | b'd', rest)) => {
            let (code, inv) = match rest.split_last() {
                Some((b'N' | b'n', c)) => (c, false),
                Some((b'I' | b'i' | b'R' | b'r', c)) => (c, true),
                _ => (rest, false),
            };
            chirp::parse_dcs(code).map(|code| Sq::Dcs {
                code,
                inverted: inv,
            })
        }
        _ => chirp::parse_tone(s).map(Sq::Tone),
    }
}

/// Decimal degrees ("42.123456", "-71.5") as millionths; more than 6
/// decimals are cut.
pub fn parse_deg(s: &[u8]) -> Option<i32> {
    let (neg, s) = match s.split_first() {
        Some((b'-', r)) => (true, r),
        Some((b'+', r)) => (false, r),
        _ => (false, s),
    };
    let (w, f) = match s.iter().position(|&c| c == b'.') {
        Some(i) => (s.get(..i)?, s.get(i + 1..)?),
        None => (s, &b""[..]),
    };
    if w.is_empty() || w.len() > 3 || !w.iter().all(u8::is_ascii_digit) {
        return None;
    }
    if !f.iter().all(u8::is_ascii_digit) {
        return None;
    }
    let mut v: i32 = 0;
    for &c in w {
        v = v * 10 + i32::from(c - b'0');
    }
    let mut frac: i32 = 0;
    for i in 0..6 {
        frac = frac * 10 + f.get(i).map_or(0, |&c| i32::from(c - b'0'));
    }
    let v = v * 1_000_000 + frac;
    Some(if neg { -v } else { v })
}

// ------------------------------------------------------------------ loading

/// The five files' text (any may be empty).
#[derive(Clone, Copy, Default)]
pub struct Files<'f> {
    pub channels: &'f [u8],
    pub dests: &'f [u8],
    pub rxgroups: &'f [u8],
    pub zones: &'f [u8],
    pub people: &'f [u8],
}

/// What a load or import did.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Summary {
    pub channels: u32,
    pub dests: u32,
    pub group_members: u32,
    pub zone_members: u32,
    /// Stations after merging.
    pub people: u32,
    pub refused: u32,
    pub notes: u32,
    pub rx_only: u32,
    pub merged: u32,
}

/// Where problems go, with the counts kept.
pub struct Sink<'s> {
    f: &'s mut dyn FnMut(Problem),
    pub sum: Summary,
}

impl<'s> Sink<'s> {
    pub fn new(f: &'s mut dyn FnMut(Problem)) -> Self {
        Sink {
            f,
            sum: Summary::default(),
        }
    }

    pub fn put(&mut self, file: File, line: u32, why: Why) {
        self.put_with(file, line, why, 0)
    }

    /// [`Sink::put`] with what the row merged into.
    pub fn put_with(&mut self, file: File, line: u32, why: Why, with: u32) {
        if why.is_refusal() {
            self.sum.refused += 1;
        } else if why.is_rx_only() {
            self.sum.rx_only += 1;
        } else if why == Why::Merged {
            self.sum.merged += 1;
        } else {
            self.sum.notes += 1;
        }
        (self.f)(Problem {
            file,
            line,
            why,
            with,
        });
    }
}

/// Run `each` for every data row of one of our files, after its header
/// (which must have the `need` columns): the row's line and the fields in
/// `heads`' order (empty when the file lacks the column).
fn rows_of<const N: usize>(
    text: &[u8],
    file: File,
    heads: &[&str; N],
    need: &[usize],
    rec: &mut Record,
    sink: &mut Sink,
    mut each: impl FnMut(u32, &[&[u8]; N], &mut Sink),
) {
    let mut rs = Records::new(text, b',', true);
    let mut map: Option<[Option<usize>; N]> = None;
    while let Some(r) = rs.next_into(rec) {
        let line = match r {
            Ok(l) => l,
            Err((l, why)) => {
                sink.put(file, l, why);
                if map.is_none() {
                    return;
                }
                continue;
            }
        };
        match &map {
            None => {
                let mut m = [None; N];
                for (slot, h) in m.iter_mut().zip(heads.iter()) {
                    *slot = csv::find_col(rec, &[h], false);
                }
                if need.iter().any(|&i| m.get(i).copied().flatten().is_none()) {
                    sink.put(file, line, Why::Header);
                    return;
                }
                map = Some(m);
            }
            Some(m) => {
                let mut f: [&[u8]; N] = [&[]; N];
                for (slot, col) in f.iter_mut().zip(m.iter()) {
                    if let Some(c) = col {
                        *slot = rec.get(*c);
                    }
                }
                each(line, &f, sink);
            }
        }
    }
}

fn row_from<const N: usize>(f: &[&[u8]; N]) -> Row<N> {
    let mut row = Row::<N>::default();
    for (i, v) in f.iter().enumerate() {
        row.set_at(i, v);
    }
    row
}

/// Read the files into `book` (cleared first): destinations, RX groups,
/// channels, zones, people, in that order, since each refers to the ones
/// before; then [`Book::finish`]. Every refused row, every note and every
/// receive-only channel goes to `report`.
pub fn load(
    files: &Files,
    book: &mut Book,
    opts: &Options,
    rec: &mut Record,
    report: &mut dyn FnMut(Problem),
) -> Summary {
    book.clear();
    let mut sink = Sink::new(report);
    rows_of(
        files.dests,
        File::Destinations,
        &DEST_HEADS,
        &[0, 1],
        rec,
        &mut sink,
        |line, f, s| match book.add_dest(&row_from(f)) {
            Ok(_) => s.sum.dests += 1,
            Err(w) => s.put(File::Destinations, line, w),
        },
    );
    rows_of(
        files.rxgroups,
        File::RxGroups,
        &RXGROUP_HEADS,
        &[0, 1],
        rec,
        &mut sink,
        |line, f, s| match book.add_group_member(f[0], f[1]) {
            Ok(_) => s.sum.group_members += 1,
            Err(w) => s.put(File::RxGroups, line, w),
        },
    );
    rows_of(
        files.channels,
        File::Channels,
        &CHAN_HEADS,
        &[0, 3, 4],
        rec,
        &mut sink,
        |line, f, s| {
            add_channel_reporting(book, &row_from(f), opts, File::Channels, line, s);
        },
    );
    rows_of(
        files.zones,
        File::Zones,
        &ZONE_HEADS,
        &[0, 1],
        rec,
        &mut sink,
        |line, f, s| match book.add_zone_member(f[0], f[1]) {
            Ok(_) => s.sum.zone_members += 1,
            Err(w) => s.put(File::Zones, line, w),
        },
    );
    rows_of(
        files.people,
        File::People,
        &PEOPLE_HEADS,
        &[0],
        rec,
        &mut sink,
        |line, f, s| {
            if let Err(w) = book.add_person(f, line) {
                s.put(File::People, line, w);
            }
        },
    );
    book.finish(&mut sink);
    sink.sum
}

/// Add a channel row; report a refusal, or the receive-only note.
pub fn add_channel_reporting(
    book: &mut Book,
    row: &ChanRow,
    opts: &Options,
    file: File,
    line: u32,
    s: &mut Sink,
) -> bool {
    match book.add_channel(row, opts) {
        Ok(c) => {
            let ro = rx_only(c, &opts.bands);
            s.sum.channels += 1;
            if let Some(w) = ro {
                s.put(file, line, w);
            }
            true
        }
        Err(w) => {
            s.put(file, line, w);
            false
        }
    }
}

// ------------------------------------------------------------------ writing

/// Text written into a caller's buffer; `None` from `done` once it did not
/// fit.
pub struct Out<'a> {
    buf: &'a mut [u8],
    n: usize,
    ok: bool,
}

impl<'a> Out<'a> {
    pub fn new(buf: &'a mut [u8]) -> Self {
        Out {
            buf,
            n: 0,
            ok: true,
        }
    }

    pub fn put(&mut self, s: &[u8]) {
        for &c in s {
            match self.buf.get_mut(self.n) {
                Some(slot) => {
                    *slot = c;
                    self.n += 1;
                }
                None => self.ok = false,
            }
        }
    }

    pub fn num(&mut self, v: u32) {
        let mut d = [0u8; 10];
        let mut i = d.len();
        let mut v = v;
        loop {
            i -= 1;
            if let Some(slot) = d.get_mut(i) {
                *slot = b'0' + (v % 10) as u8;
            }
            v /= 10;
            if v == 0 || i == 0 {
                break;
            }
        }
        self.put(d.get(i..).unwrap_or(&[]));
    }

    /// Six fraction digits, trailing zeros dropped but `min` kept.
    fn frac(&mut self, f: u32, min: usize) {
        let mut d = [0u8; 6];
        let mut f = f;
        for i in (0..6).rev() {
            if let Some(slot) = d.get_mut(i) {
                *slot = b'0' + (f % 10) as u8;
            }
            f /= 10;
        }
        let mut n = 6;
        while n > min && d.get(n - 1) == Some(&b'0') {
            n -= 1;
        }
        self.put(d.get(..n).unwrap_or(&[]));
    }

    /// MHz with 3 to 6 decimals ("146.520", "446.00625").
    pub fn mhz(&mut self, hz: u32) {
        self.num(hz / 1_000_000);
        self.put(b".");
        self.frac(hz % 1_000_000, 3);
    }

    /// Degrees with 1 to 6 decimals.
    pub fn deg(&mut self, v: i32) {
        if v < 0 {
            self.put(b"-");
        }
        let a = v.unsigned_abs();
        self.num(a / 1_000_000);
        self.put(b".");
        self.frac(a % 1_000_000, 1);
    }

    /// A CSV field: quoted when it holds a comma, a quote, or blanks at an
    /// end.
    pub fn field(&mut self, s: &[u8]) {
        let q = s.iter().any(|&c| c == b',' || c == b'"')
            || s.first() == Some(&b' ')
            || s.last() == Some(&b' ');
        if !q {
            self.put(s);
            return;
        }
        self.put(b"\"");
        for &c in s {
            if c == b'"' {
                self.put(b"\"\"");
            } else {
                self.put(&[c]);
            }
        }
        self.put(b"\"");
    }

    pub fn sq(&mut self, s: Sq) {
        match s {
            Sq::None => {}
            Sq::Tone(t) => {
                self.num(u32::from(t / 10));
                self.put(b".");
                self.num(u32::from(t % 10));
            }
            Sq::Dcs { code, inverted } => {
                self.put(b"D");
                self.put(&[
                    b'0' + ((code >> 6) & 7) as u8,
                    b'0' + ((code >> 3) & 7) as u8,
                    b'0' + (code & 7) as u8,
                ]);
                self.put(if inverted { b"I" } else { b"N" });
            }
        }
    }

    pub fn len(&self) -> usize {
        self.n
    }

    pub fn is_empty(&self) -> bool {
        self.n == 0
    }

    pub fn done(self) -> Option<usize> {
        self.ok.then_some(self.n)
    }
}

/// A value written into a small buffer (for the importers).
pub(crate) fn text_of<const N: usize>(buf: &mut [u8; N], f: impl FnOnce(&mut Out)) -> &[u8] {
    let mut o = Out::new(&mut buf[..]);
    f(&mut o);
    let n = o.done().unwrap_or(0);
    buf.get(..n).unwrap_or(&[])
}

pub const CHANNELS_TITLE: &str = "# ShackBox code plug: channels (docs/CODEPLUG.md)";
pub const DESTS_TITLE: &str = "# ShackBox code plug: destinations (talk groups, reflectors, rooms)";
pub const RXGROUPS_TITLE: &str = "# ShackBox code plug: RX group lists, one member a line";
pub const ZONES_TITLE: &str = "# ShackBox code plug: zones, one channel a line";
pub const PEOPLE_TITLE: &str = "# ShackBox code plug: caller database, one station a line";

fn header(o: &mut Out, title: &str, heads: &[&str]) {
    o.put(title.as_bytes());
    o.put(b"\r\n");
    for (i, h) in heads.iter().enumerate() {
        if i > 0 {
            o.put(b",");
        }
        o.put(h.as_bytes());
    }
    o.put(b"\r\n");
}

/// MODE as written ("NFM" for narrow FM).
pub fn mode_text(mode: Mode, narrow: bool) -> &'static str {
    if mode == Mode::Fm && narrow {
        "NFM"
    } else {
        mode.name()
    }
}

/// CODE as written.
pub fn write_code(o: &mut Out, code: Code) {
    match code {
        Code::None => {}
        Code::Dmr { cc, ts } => {
            o.num(cc.into());
            o.put(b"/");
            o.num(ts.into());
        }
        Code::Ysf { tx, rx } => {
            o.num(tx.into());
            if rx != tx {
                o.put(b"/");
                o.num(rx.into());
            }
        }
        Code::P25 { nac } => {
            const HEX: &[u8; 16] = b"0123456789ABCDEF";
            for sh in [8u16, 4, 0] {
                let d = HEX
                    .get(((nac >> sh) & 15) as usize)
                    .copied()
                    .unwrap_or(b'0');
                o.put(&[d]);
            }
        }
        Code::Nxdn { ran } => o.num(ran.into()),
        Code::M17 { can } => o.num(can.into()),
    }
}

/// One channel's line as CHANNELS.CSV writes it.
pub fn write_channel_line(book: &Book, c: &Channel, o: &mut Out) {
    o.num(u32::from(c.ch));
    o.put(b",");
    o.field(c.name.as_bytes());
    o.put(b",");
    o.field(c.site.as_bytes());
    o.put(b",");
    o.put(mode_text(c.mode, c.narrow).as_bytes());
    o.put(b",");
    o.mhz(c.rx_hz);
    o.put(b",");
    if c.tx_hz == 0 {
        o.put(b"OFF");
    } else if c.tx_hz != c.rx_hz {
        o.mhz(c.tx_hz);
    }
    o.put(b",");
    write_code(o, c.code);
    o.put(b",");
    match c.dest {
        Target::None => {}
        Target::Dest(i) => {
            let n = book
                .dests()
                .get(i as usize)
                .map_or(&[][..], |k| k.name.as_bytes());
            o.field(n);
        }
        Target::Number(v) => o.num(v),
        Target::Call(t) => o.field(t.as_bytes()),
    }
    o.put(b",");
    if let Some(g) = book.groups().get(c.rxgroup as usize) {
        o.field(g.name.as_bytes());
    }
    o.put(b",");
    o.field(c.rpt1.as_bytes());
    o.put(b",");
    o.field(c.rpt2.as_bytes());
    o.put(b",");
    o.sq(c.tx_sq);
    o.put(b",");
    o.sq(c.rx_sq);
    o.put(b",");
    if c.skip {
        o.put(b"Y");
    }
    o.put(b",");
    if let Some((la, lo)) = c.pos {
        o.deg(la);
        o.put(b",");
        o.deg(lo);
    } else {
        o.put(b",");
    }
    o.put(b",");
    o.field(c.comment.as_bytes());
    o.put(b",");
    o.put(c.tx_rule.text().as_bytes());
    o.put(b"\r\n");
}

/// CHANNELS.CSV. Bytes written, or `None` if `out` is too small.
pub fn write_channels(book: &Book, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    header(&mut o, CHANNELS_TITLE, &CHAN_HEADS);
    for c in book.channels() {
        write_channel_line(book, c, &mut o);
    }
    o.done()
}

/// DESTINATIONS.CSV.
pub fn write_dests(book: &Book, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    header(&mut o, DESTS_TITLE, &DEST_HEADS);
    for c in book.dests() {
        o.field(c.name.as_bytes());
        o.put(b",");
        o.put(c.mode.name().as_bytes());
        o.put(b",");
        if c.id != 0 || c.mode == Mode::Ysf {
            o.num(c.id);
        }
        o.put(b",");
        o.put(c.kind.text().as_bytes());
        o.put(b",");
        o.put(c.network.as_bytes());
        o.put(b",");
        if c.module != 0 {
            o.put(&[c.module]);
        }
        o.put(b",");
        o.field(c.host.as_bytes());
        o.put(b",");
        if c.port != 0 {
            o.num(c.port.into());
        }
        o.put(b"\r\n");
    }
    o.done()
}

/// RXGROUPS.CSV.
pub fn write_rxgroups(book: &Book, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    header(&mut o, RXGROUPS_TITLE, &RXGROUP_HEADS);
    for g in book.groups() {
        for &m in g.members() {
            o.field(g.name.as_bytes());
            o.put(b",");
            let n = book
                .dests()
                .get(m as usize)
                .map_or(&[][..], |k| k.name.as_bytes());
            o.field(n);
            o.put(b"\r\n");
        }
    }
    o.done()
}

/// ZONES.CSV.
pub fn write_zones(book: &Book, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    header(&mut o, ZONES_TITLE, &ZONE_HEADS);
    for z in book.zones() {
        for &ch in z.chans() {
            o.field(z.name.as_bytes());
            o.put(b",");
            o.num(ch.into());
            o.put(b"\r\n");
        }
    }
    o.done()
}

/// PEOPLE.CSV (one line a station, DMR IDs split by blanks).
pub fn write_people(book: &Book, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    header(&mut o, PEOPLE_TITLE, &PEOPLE_HEADS);
    for p in book.people() {
        o.field(p.call.as_bytes());
        o.put(b",");
        for (i, &id) in p.dmr_ids().iter().enumerate() {
            if i > 0 {
                o.put(b" ");
            }
            o.num(id);
        }
        o.put(b",");
        if p.nxdn != 0 {
            o.num(p.nxdn);
        }
        o.put(b",");
        if p.p25 != 0 {
            o.num(p.p25);
        }
        o.put(b",");
        o.field(p.name.as_bytes());
        o.put(b",");
        o.field(p.city.as_bytes());
        o.put(b",");
        o.field(p.state.as_bytes());
        o.put(b",");
        o.field(p.country.as_bytes());
        o.put(b"\r\n");
    }
    o.done()
}

/// The longest line each writer makes (CRLF included), for sizing buffers.
pub const CHANNELS_LINE_MAX: usize = 260;
pub const DESTS_LINE_MAX: usize = 120;
pub const RXGROUPS_LINE_MAX: usize = 72;
pub const ZONES_LINE_MAX: usize = 48;
pub const PEOPLE_LINE_MAX: usize = 240;
