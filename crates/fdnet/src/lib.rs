//! Field Day networked logging for ShackBox: every station in the tent
//! keeps the same log, the same dupe list and the same running score.
//!
//! Each station (a "node", numbered 1..255 by the operators) appends its
//! own contacts to its own numbered list; a contact can be struck out
//! later by a "void" entry, which is itself an entry. The shared log is
//! the union of all the nodes' lists. Nodes swap short messages over
//! Wi-Fi (UDP broadcast, or anything that carries datagrams and may lose,
//! repeat or reorder them):
//!
//! - ENTRY: one entry (sent when it is logged, and on request);
//! - STATUS: for each node known, how many of its entries this node holds
//!   (sent every few seconds);
//! - REQUEST: "send me node X's entries from number N", addressed to the
//!   node whose STATUS showed it had them.
//!
//! An entry is kept only in order (number N after N - 1), so a lost or
//! reordered message just leaves a gap that the next STATUS exposes and a
//! REQUEST fills. Every node ends up with the same entries, and since the
//! dupe decision depends only on the entries (the earliest of equal
//! contacts, by time, then node, then number, counts; the others are
//! dupes), every node shows the same dupes and the same score.
//!
//! The rules are ARRL Field Day's: a station once per band per mode
//! (phone, CW, digital); phone 1 point, CW and digital 2 (the power
//! multiplier and bonuses: `contest::fieldday`). Messages carry a CRC;
//! anything malformed is ignored. No sockets here: the firmware sends and
//! receives the bytes. `no_std`, no allocation.
#![cfg_attr(not(test), no_std)]

pub mod wire;

use logbook::band;

/// Nodes in one network at most.
pub const MAX_NODES: usize = 16;

/// Mode group for the dupe rule and points.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Mode {
    Cw,
    Phone,
    Digital,
}

impl Mode {
    pub fn code(self) -> u8 {
        match self {
            Mode::Cw => 0,
            Mode::Phone => 1,
            Mode::Digital => 2,
        }
    }
    pub fn from_code(c: u8) -> Option<Mode> {
        Some(match c {
            0 => Mode::Cw,
            1 => Mode::Phone,
            2 => Mode::Digital,
            _ => return None,
        })
    }
    /// Field Day points.
    pub fn points(self) -> u32 {
        match self {
            Mode::Phone => 1,
            Mode::Cw | Mode::Digital => 2,
        }
    }
}

/// Short upper-case text (letters, digits, '/').
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Text<const N: usize> {
    len: u8,
    b: [u8; N],
}

impl<const N: usize> Text<N> {
    pub const fn empty() -> Self {
        Text { len: 0, b: [0; N] }
    }

    /// Upper-cased; `None` if too long, empty, or not letters, digits and '/'.
    pub fn new(s: &[u8]) -> Option<Self> {
        if s.is_empty() || s.len() > N {
            return None;
        }
        let mut t = Text { len: s.len() as u8, b: [0; N] };
        for (d, &c) in t.b.iter_mut().zip(s) {
            let c = c.to_ascii_uppercase();
            if !(c.is_ascii_uppercase() || c.is_ascii_digit() || c == b'/') {
                return None;
            }
            *d = c;
        }
        Some(t)
    }

    pub fn as_bytes(&self) -> &[u8] {
        self.b.get(..self.len as usize).unwrap_or(&[])
    }
}

/// One contact.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Contact {
    /// UTC, seconds since 1970.
    pub time: u32,
    /// Frequency, kHz.
    pub khz: u32,
    pub mode: Mode,
    pub call: Text<12>,
    /// Their class, e.g. "3A".
    pub class: Text<4>,
    /// Their ARRL/RAC section, or "DX".
    pub section: Text<4>,
}

impl Contact {
    /// The band's name ("20m"), empty off the amateur bands.
    pub fn band(&self) -> &'static str {
        band::name(self.khz.saturating_mul(1000))
    }

    fn same_slot(&self, o: &Contact) -> bool {
        self.call == o.call && self.mode == o.mode && self.band() == o.band()
    }
}

/// What an entry says.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum What {
    Contact(Contact),
    /// Strike out entry `seq` of node `node`.
    Void { node: u8, seq: u32 },
}

/// An entry: entry number `seq` (1, 2, ...) of node `node`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Entry {
    pub node: u8,
    pub seq: u32,
    pub what: What,
}

/// Why something was not done.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// The log is full.
    Full,
    /// More nodes than `MAX_NODES`.
    TooManyNodes,
    /// A contact off the amateur bands, or a node number of 0.
    Invalid,
}

/// The shared log as seen by one node, holding up to `N` entries.
pub struct Log<const N: usize> {
    me: u8,
    entries: [Option<Entry>; N],
    /// Struck out by a void entry (kept beside each entry).
    dead: [bool; N],
    n: usize,
    /// Nodes known and how many of each one's entries are held.
    nodes: [(u8, u32); MAX_NODES],
    n_nodes: usize,
    /// Entries that could not be kept because the log was full.
    pub refused: u32,
}

/// The running score.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Tally {
    /// Contacts that count.
    pub contacts: u32,
    pub dupes: u32,
    pub voided: u32,
    /// Contact points (before the power multiplier and bonuses).
    pub points: u32,
    /// Counting contacts by mode: CW, phone, digital.
    pub by_mode: [u32; 3],
}

impl<const N: usize> Log<N> {
    /// The log of node `me` (1..255).
    pub const fn new(me: u8) -> Self {
        Log { me, entries: [None; N], dead: [false; N], n: 0, nodes: [(0, 0); MAX_NODES], n_nodes: 0, refused: 0 }
    }

    pub fn me(&self) -> u8 {
        self.me
    }

    /// Entries held.
    pub fn len(&self) -> usize {
        self.n
    }

    pub fn is_empty(&self) -> bool {
        self.n == 0
    }

    /// Entries held, in arrival order.
    pub fn entries(&self) -> impl Iterator<Item = &Entry> {
        self.entries.iter().take(self.n).flatten()
    }

    /// The nodes known and how many entries of each are held.
    pub fn nodes(&self) -> &[(u8, u32)] {
        self.nodes.get(..self.n_nodes).unwrap_or(&[])
    }

    /// How many of `node`'s entries are held.
    pub fn have(&self, node: u8) -> u32 {
        self.nodes().iter().find(|n| n.0 == node).map_or(0, |n| n.1)
    }

    fn slot(&mut self, node: u8) -> Result<usize, Error> {
        if node == 0 {
            return Err(Error::Invalid);
        }
        if let Some(i) = self.nodes().iter().position(|n| n.0 == node) {
            return Ok(i);
        }
        let i = self.n_nodes;
        let s = self.nodes.get_mut(i).ok_or(Error::TooManyNodes)?;
        *s = (node, 0);
        self.n_nodes += 1;
        Ok(i)
    }

    /// Take an entry if it is the next one of its node. True if it was new
    /// and kept.
    pub fn take(&mut self, e: Entry) -> Result<bool, Error> {
        if e.node == 0 || e.seq == 0 {
            return Err(Error::Invalid);
        }
        if let What::Contact(c) = e.what {
            if c.band().is_empty() {
                return Err(Error::Invalid);
            }
        }
        let i = self.slot(e.node)?;
        let have = self.nodes.get(i).map_or(0, |n| n.1);
        if e.seq != have + 1 {
            return Ok(false);
        }
        let Some(dst) = self.entries.get_mut(self.n) else {
            self.refused = self.refused.saturating_add(1);
            return Err(Error::Full);
        };
        *dst = Some(e);
        // Mark what this void strikes out, or whether this entry was
        // already struck out by a void that came first.
        let dead_now = match e.what {
            What::Void { node, seq } => {
                if let Some(t) = self.index_of(node, seq) {
                    if let Some(d) = self.dead.get_mut(t) {
                        *d = true;
                    }
                }
                false
            }
            What::Contact(_) => self.entries().any(|o| o.what == What::Void { node: e.node, seq: e.seq }),
        };
        if let Some(d) = self.dead.get_mut(self.n) {
            *d = dead_now;
        }
        self.n += 1;
        if let Some(s) = self.nodes.get_mut(i) {
            s.1 = e.seq;
        }
        Ok(true)
    }

    fn add_own(&mut self, what: What) -> Result<Entry, Error> {
        let e = Entry { node: self.me, seq: self.have(self.me) + 1, what };
        self.take(e)?;
        Ok(e)
    }

    /// Log a contact made at this node; returns the entry to send.
    pub fn log(&mut self, c: Contact) -> Result<Entry, Error> {
        self.add_own(What::Contact(c))
    }

    /// Strike out an entry (any node's); returns the entry to send.
    pub fn void(&mut self, node: u8, seq: u32) -> Result<Entry, Error> {
        self.add_own(What::Void { node, seq })
    }

    /// Entry `seq` of `node`, if held.
    pub fn get(&self, node: u8, seq: u32) -> Option<&Entry> {
        self.entries().find(|e| e.node == node && e.seq == seq)
    }

    fn index_of(&self, node: u8, seq: u32) -> Option<usize> {
        self.entries().position(|e| e.node == node && e.seq == seq)
    }

    /// Live contacts (not struck out) with their entries.
    fn live(&self) -> impl Iterator<Item = (&Entry, &Contact)> {
        self.entries.iter().zip(self.dead.iter()).take(self.n).filter_map(|(e, &d)| match e {
            Some(e @ Entry { what: What::Contact(c), .. }) if !d => Some((e, c)),
            _ => None,
        })
    }

    /// Whether a contact entry counts (`Some(true)`), is a dupe
    /// (`Some(false)`), or is struck out or not a contact (`None`).
    pub fn counts(&self, e: &Entry) -> Option<bool> {
        let What::Contact(c) = e.what else { return None };
        let i = self.index_of(e.node, e.seq)?;
        if self.dead.get(i).copied().unwrap_or(true) {
            return None;
        }
        Some(!self.earlier_same(e, &c))
    }

    fn earlier_same(&self, e: &Entry, c: &Contact) -> bool {
        let key = (c.time, e.node, e.seq);
        self.live().any(|(o, oc)| (oc.time, o.node, o.seq) < key && oc.same_slot(c))
    }

    /// Would this contact be a dupe now?
    pub fn is_dupe(&self, c: &Contact) -> bool {
        self.live().any(|(_, oc)| oc.same_slot(c))
    }

    /// The running score over the whole shared log (about n^2 / 2 checks
    /// for n entries).
    pub fn tally(&self) -> Tally {
        let mut t = Tally::default();
        for (e, &dead) in self.entries.iter().zip(self.dead.iter()).take(self.n) {
            let Some(e) = e else { continue };
            let What::Contact(c) = e.what else { continue };
            let state = if dead { None } else { Some(!self.earlier_same(e, &c)) };
            match state {
                Some(true) => {
                    t.contacts += 1;
                    t.points += c.mode.points();
                    if let Some(m) = t.by_mode.get_mut(c.mode.code() as usize) {
                        *m += 1;
                    }
                }
                Some(false) => t.dupes += 1,
                None => t.voided += 1,
            }
        }
        t
    }
}
