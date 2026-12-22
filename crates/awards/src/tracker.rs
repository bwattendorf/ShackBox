//! Award progress from a log: DXCC, WAS, WAZ, VUCC, IOTA, POTA and SOTA.
//!
//! Contacts are added one at a time ([`Awards::add`]), so a log on the SD
//! card can be streamed through without holding it in RAM. Each award keeps
//! what was worked and what was confirmed, overall ("mixed"), by kind of
//! mode (CW, phone, data) and by band (the satellite slot for contacts
//! through a satellite).
//!
//! Rules applied (a programmer's reading of each award's public rules; see
//! `docs/LOGSYNC.md`; check them before an application):
//! - Contacts through a repeater, the internet, EchoLink or IRLP
//!   (`PROP_MODE` RPT, INTERNET, ECH, IRL) count for nothing.
//! - Confirmed means a QSL the award accepts: by default a paper card or
//!   LoTW (eQSL is not accepted by the ARRL awards); settable per award.
//! - DXCC: the `DXCC` field, else the prefix table. Entity 0 does not count.
//! - WAS: the `STATE` field, on contacts with the United States, Alaska or
//!   Hawaii (ADIF entities 291, 6, 110).
//! - WAZ: the `CQZ` field, else the prefix table.
//! - VUCC: 4-character grids on 6 m and up and via satellite, from
//!   `VUCC_GRIDS` when set (a station on a line or corner) else
//!   `GRIDSQUARE`.
//! - IOTA: the `IOTA` field, overall only.
//! - POTA hunter: each park of `POTA_REF` (the `@location` dropped).
//!   POTA activator: per park and UTC day, each (call, band, kind of mode)
//!   once; 10 make a valid activation.
//! - SOTA chaser: each summit of `SOTA_REF`. SOTA activator: per summit and
//!   UTC day, 4 different stations make a valid activation.
//!
//! An `Awards` of all-zero bytes is a valid empty tracker (so it can be
//! built in caller memory without a large value on the stack).

use crate::bits::Bits;
use crate::table::{LookupError, PrefixTable};
use crate::{
    band, call::Call, entities, mode_group, states, AwardQso, ModeGroup, QSL_CARD, QSL_LOTW,
};

/// The awards tracked.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
#[repr(u8)]
pub enum Award {
    Dxcc = 0,
    Was = 1,
    Waz = 2,
    Vucc = 3,
    Iota = 4,
    PotaHunter = 5,
    PotaActivator = 6,
    SotaChaser = 7,
    SotaActivator = 8,
}

pub const AWARDS: usize = 9;

impl Award {
    pub fn from_u32(n: u32) -> Option<Award> {
        Some(match n {
            0 => Award::Dxcc,
            1 => Award::Was,
            2 => Award::Waz,
            3 => Award::Vucc,
            4 => Award::Iota,
            5 => Award::PotaHunter,
            6 => Award::PotaActivator,
            7 => Award::SotaChaser,
            8 => Award::SotaActivator,
            _ => return None,
        })
    }

    /// The count for the basic award: DXCC 100 entities, WAS 50 states,
    /// WAZ 40 zones, IOTA 100 groups. 0 where it depends on the band
    /// ([`band::vucc_goal`]) or there is no single goal (POTA, SOTA).
    pub fn goal(self) -> u32 {
        match self {
            Award::Dxcc | Award::Iota => 100,
            Award::Was => 50,
            Award::Waz => 40,
            _ => 0,
        }
    }
}

/// Which part of an award: everything, one kind of mode, or one band slot.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Slot {
    Mixed,
    Mode(ModeGroup),
    Band(usize),
}

/// Number of slots: mixed, three kinds of mode, the bands.
pub const SLOTS: usize = 4 + band::COUNT;

impl Slot {
    pub fn index(self) -> Option<usize> {
        match self {
            Slot::Mixed => Some(0),
            Slot::Mode(ModeGroup::Cw) => Some(1),
            Slot::Mode(ModeGroup::Phone) => Some(2),
            Slot::Mode(ModeGroup::Data) => Some(3),
            Slot::Band(b) if b < band::COUNT => Some(4 + b),
            Slot::Band(_) => None,
        }
    }

    /// Slot from its index (see [`Slot::index`]).
    pub fn from_index(i: usize) -> Option<Slot> {
        Some(match i {
            0 => Slot::Mixed,
            1 => Slot::Mode(ModeGroup::Cw),
            2 => Slot::Mode(ModeGroup::Phone),
            3 => Slot::Mode(ModeGroup::Data),
            _ if i < SLOTS => Slot::Band(i - 4),
            _ => return None,
        })
    }
}

// What `add` and `new_one` report, one bit each.
pub const NEW_DXCC: u32 = 1;
pub const NEW_DXCC_BAND: u32 = 1 << 1;
pub const NEW_DXCC_MODE: u32 = 1 << 2;
pub const NEW_ZONE: u32 = 1 << 3;
pub const NEW_STATE: u32 = 1 << 4;
pub const NEW_GRID: u32 = 1 << 5;
pub const NEW_IOTA: u32 = 1 << 6;
pub const NEW_PARK: u32 = 1 << 7;
pub const NEW_SUMMIT: u32 = 1 << 8;
/// `add` only: this contact made an activation valid (POTA's 10th or
/// SOTA's 4th).
pub const NEW_ACTIVATION: u32 = 1 << 9;
/// `add` only: the contact counted for nothing (bad call, relayed).
pub const NOT_COUNTED: u32 = 1 << 31;

/// Worked and confirmed sets, per slot.
#[derive(Clone, Copy)]
struct Pair<const W: usize> {
    worked: [Bits<W>; SLOTS],
    confirmed: [Bits<W>; SLOTS],
}

impl<const W: usize> Pair<W> {
    const fn new() -> Self {
        Pair {
            worked: [Bits::new(); SLOTS],
            confirmed: [Bits::new(); SLOTS],
        }
    }

    /// Add `n` to the mixed, mode and band slots; true if new worked
    /// anywhere in `which` (bit 0 mixed, 1 mode, 2 band).
    fn add(&mut self, n: usize, mode: usize, band: Option<usize>, conf: bool) -> [bool; 3] {
        let mut out = [false; 3];
        let slots = [Some(0), Some(mode), band.map(|b| 4 + b)];
        for (o, s) in out.iter_mut().zip(slots) {
            let Some(s) = s else { continue };
            if let Some(w) = self.worked.get_mut(s) {
                *o = w.insert(n);
            }
            if conf {
                if let Some(c) = self.confirmed.get_mut(s) {
                    c.insert(n);
                }
            }
        }
        out
    }

    fn set(&self, slot: usize, confirmed: bool) -> Option<&Bits<W>> {
        if confirmed {
            self.confirmed.get(slot)
        } else {
            self.worked.get(slot)
        }
    }
}

/// A short reference (park or summit), upper case, `@location` dropped.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Ref {
    b: [u8; 16],
    len: u8,
}

impl Ref {
    pub fn new(s: &[u8]) -> Option<Ref> {
        let s = s.split(|&c| c == b'@').next().unwrap_or(&[]);
        let s = trim(s);
        if s.is_empty()
            || s.len() > 16
            || !s
                .iter()
                .all(|c| c.is_ascii_alphanumeric() || *c == b'-' || *c == b'/')
        {
            return None;
        }
        let mut r = Ref {
            b: [0; 16],
            len: s.len() as u8,
        };
        for (d, c) in r.b.iter_mut().zip(s) {
            *d = c.to_ascii_uppercase();
        }
        Some(r)
    }

    pub fn as_bytes(&self) -> &[u8] {
        self.b.get(..self.len as usize).unwrap_or(&[])
    }
}

fn trim(s: &[u8]) -> &[u8] {
    let a = s
        .iter()
        .position(|b| !b.is_ascii_whitespace())
        .unwrap_or(s.len());
    let e = s
        .iter()
        .rposition(|b| !b.is_ascii_whitespace())
        .map_or(a, |i| i + 1);
    s.get(a..e).unwrap_or(&[])
}

/// A set of references (parks or summits), up to `N`.
#[derive(Clone, Copy)]
struct Refs<const N: usize> {
    items: [Ref; N],
    len: usize,
    /// References that did not fit.
    dropped: u32,
}

impl<const N: usize> Refs<N> {
    const fn new() -> Self {
        Refs {
            items: [Ref { b: [0; 16], len: 0 }; N],
            len: 0,
            dropped: 0,
        }
    }

    fn contains(&self, r: &Ref) -> bool {
        self.items.get(..self.len).is_some_and(|s| s.contains(r))
    }

    fn insert(&mut self, r: Ref) -> bool {
        if self.contains(&r) {
            return false;
        }
        match self.items.get_mut(self.len) {
            Some(slot) => {
                *slot = r;
                self.len += 1;
                true
            }
            None => {
                self.dropped = self.dropped.saturating_add(1);
                false
            }
        }
    }
}

/// One activation (a reference on one UTC day) and the contacts it has.
#[derive(Clone, Copy)]
struct Act<const NEED: usize> {
    r: Ref,
    date: u32,
    n: u8,
    seen: [u32; NEED],
}

/// Activations, up to `M`, each valid at `NEED` different contacts.
#[derive(Clone, Copy)]
struct Acts<const M: usize, const NEED: usize> {
    items: [Act<NEED>; M],
    len: usize,
    dropped: u32,
}

impl<const M: usize, const NEED: usize> Acts<M, NEED> {
    const fn new() -> Self {
        Acts {
            items: [Act {
                r: Ref { b: [0; 16], len: 0 },
                date: 0,
                n: 0,
                seen: [0; NEED],
            }; M],
            len: 0,
            dropped: 0,
        }
    }

    /// Count contact `key` for `r` on `date`; true if this made it valid.
    fn add(&mut self, r: Ref, date: u32, key: u32) -> bool {
        let found = self
            .items
            .get(..self.len)
            .and_then(|s| s.iter().position(|a| a.r == r && a.date == date));
        let i = match found {
            Some(i) => i,
            None => {
                let Some(slot) = self.items.get_mut(self.len) else {
                    self.dropped = self.dropped.saturating_add(1);
                    return false;
                };
                *slot = Act {
                    r,
                    date,
                    n: 0,
                    seen: [0; NEED],
                };
                self.len += 1;
                self.len - 1
            }
        };
        let Some(a) = self.items.get_mut(i) else {
            return false;
        };
        let n = a.n as usize;
        if n >= NEED || a.seen.get(..n).is_some_and(|s| s.contains(&key)) {
            return false;
        }
        if let Some(s) = a.seen.get_mut(n) {
            *s = key;
        }
        a.n += 1;
        a.n as usize == NEED
    }

    fn valid(&self) -> impl Iterator<Item = &Act<NEED>> {
        self.items
            .get(..self.len)
            .unwrap_or(&[])
            .iter()
            .filter(|a| a.n as usize >= NEED)
    }

    /// Valid activations, and different references among them.
    fn counts(&self) -> (u32, u32) {
        let mut n = 0;
        let mut refs = 0;
        let all = self.items.get(..self.len).unwrap_or(&[]);
        for (i, a) in all.iter().enumerate() {
            if (a.n as usize) < NEED {
                continue;
            }
            n += 1;
            let earlier = all.get(..i).unwrap_or(&[]);
            if !earlier.iter().any(|b| b.r == a.r && b.n as usize >= NEED) {
                refs += 1;
            }
        }
        (n, refs)
    }
}

/// FNV-1a over some byte strings, for remembering contacts compactly.
fn fnv(parts: &[&[u8]]) -> u32 {
    let mut h: u32 = 0x811c_9dc5;
    for p in parts {
        for &b in *p {
            h ^= b.to_ascii_uppercase() as u32;
            h = h.wrapping_mul(0x0100_0193);
        }
        h ^= 0xff;
        h = h.wrapping_mul(0x0100_0193);
    }
    h
}

/// A 4-character Maidenhead grid as a number below 32400.
pub fn grid_index(g: &[u8]) -> Option<u16> {
    let g = g.get(..4)?;
    let f1 = g[0]
        .to_ascii_uppercase()
        .checked_sub(b'A')
        .filter(|v| *v < 18)?;
    let f2 = g[1]
        .to_ascii_uppercase()
        .checked_sub(b'A')
        .filter(|v| *v < 18)?;
    let d1 = g[2].checked_sub(b'0').filter(|v| *v < 10)?;
    let d2 = g[3].checked_sub(b'0').filter(|v| *v < 10)?;
    Some(((f1 as u16 * 18 + f2 as u16) * 10 + d1 as u16) * 10 + d2 as u16)
}

/// The text of a grid number.
pub fn grid_text(i: u16) -> [u8; 4] {
    let d2 = (i % 10) as u8;
    let d1 = (i / 10 % 10) as u8;
    let f2 = (i / 100 % 18) as u8;
    let f1 = (i / 1800 % 18) as u8;
    [b'A' + f1, b'A' + f2, b'0' + d1, b'0' + d2]
}

/// IOTA group "EU-005" as a number (continent index * 1000 + group).
pub fn iota_index(s: &[u8]) -> Option<usize> {
    if s.len() != 6 || s.get(2) != Some(&b'-') {
        return None;
    }
    let c = [s[0].to_ascii_uppercase(), s[1].to_ascii_uppercase()];
    let ci = [b"NA", b"SA", b"EU", b"AF", b"OC", b"AS", b"AN"]
        .iter()
        .position(|x| **x == c)?;
    let d = s.get(3..6)?;
    if !d.iter().all(u8::is_ascii_digit) {
        return None;
    }
    let n = d.iter().fold(0usize, |n, b| n * 10 + (b - b'0') as usize);
    (1..=999).contains(&n).then_some(ci * 1000 + n)
}

/// Everything tracked. `VUCC`: grid and band entries; `PARKS`: parks
/// hunted; `SUMMITS`: summits chased; `ACTS`: activations of each kind.
pub struct Awards<const VUCC: usize, const PARKS: usize, const SUMMITS: usize, const ACTS: usize> {
    dxcc: Pair<32>,
    was: Pair<2>,
    waz: Pair<2>,
    iota_worked: Bits<219>,
    iota_confirmed: Bits<219>,
    /// grid | slot << 15 | confirmed << 20
    vucc: [u32; VUCC],
    vucc_len: usize,
    vucc_dropped: u32,
    parks: Refs<PARKS>,
    summits: Refs<SUMMITS>,
    pota_acts: Acts<ACTS, 10>,
    sota_acts: Acts<ACTS, 4>,
    /// Per award: 0 = the default (card or LoTW), else 0x80 | mask.
    accept: [u8; AWARDS],
    added: u32,
    skipped: u32,
}

/// The sizes used on the radio: about 34 kB on the ARM.
pub type RadioAwards = Awards<1024, 512, 256, 64>;

/// A contact or decode to check with [`Awards::new_one`]. Empty fields
/// are not checked.
#[derive(Clone, Copy, Default)]
pub struct Candidate<'a> {
    pub call: &'a [u8],
    /// ADIF DXCC code when the caller already knows it (a spot or the
    /// decoder's own lookup); it wins over the table's answer for `call`.
    /// 0 = look `call` up.
    pub dxcc: u16,
    /// Band slot ([`band::index`]); `None` skips the band checks.
    pub band: Option<usize>,
    pub mode: Option<ModeGroup>,
    pub grid: &'a [u8],
    pub park: &'a [u8],
    pub summit: &'a [u8],
    pub state: &'a [u8],
    pub iota: &'a [u8],
}

fn mode_slot(m: ModeGroup) -> usize {
    match m {
        ModeGroup::Cw => 1,
        ModeGroup::Phone => 2,
        ModeGroup::Data => 3,
    }
}

impl<const VUCC: usize, const PARKS: usize, const SUMMITS: usize, const ACTS: usize>
    Awards<VUCC, PARKS, SUMMITS, ACTS>
{
    pub const fn new() -> Self {
        Awards {
            dxcc: Pair::new(),
            was: Pair::new(),
            waz: Pair::new(),
            iota_worked: Bits::new(),
            iota_confirmed: Bits::new(),
            vucc: [0; VUCC],
            vucc_len: 0,
            vucc_dropped: 0,
            parks: Refs::new(),
            summits: Refs::new(),
            pota_acts: Acts::new(),
            sota_acts: Acts::new(),
            accept: [0; AWARDS],
            added: 0,
            skipped: 0,
        }
    }

    /// Forget every contact (the accept settings stay).
    pub fn clear(&mut self) {
        let accept = self.accept;
        *self = Self::new();
        self.accept = accept;
    }

    /// Which confirmations an award accepts ([`crate::QSL_CARD`] and so
    /// on). Affects contacts added afterwards: clear and add the log again.
    pub fn set_accept(&mut self, a: Award, mask: u8) {
        if let Some(s) = self.accept.get_mut(a as usize) {
            *s = 0x80 | (mask & 0x7f);
        }
    }

    pub fn accept(&self, a: Award) -> u8 {
        match self.accept.get(a as usize) {
            Some(&v) if v & 0x80 != 0 => v & 0x7f,
            _ => QSL_CARD | QSL_LOTW,
        }
    }

    /// Contacts counted, and contacts that counted for nothing.
    pub fn totals(&self) -> (u32, u32) {
        (self.added, self.skipped)
    }

    /// Items that did not fit (VUCC grids, parks, summits, activations):
    /// counts are then too low; a bigger tracker is needed.
    pub fn overflow(&self) -> u32 {
        self.vucc_dropped
            .saturating_add(self.parks.dropped)
            .saturating_add(self.summits.dropped)
            .saturating_add(self.pota_acts.dropped)
            .saturating_add(self.sota_acts.dropped)
    }

    fn conf(&self, q: &AwardQso, a: Award) -> bool {
        q.qsl & self.accept(a) != 0
    }

    /// Count one contact. Returns the `NEW_*` bits for what it newly
    /// worked, or [`NOT_COUNTED`].
    pub fn add(&mut self, q: &AwardQso, table: Option<&PrefixTable<'_>>) -> u32 {
        let call = q.base.call.as_bytes();
        let parsed = Call::parse(call);
        if parsed.is_err() || q.relayed() {
            self.skipped = self.skipped.saturating_add(1);
            return NOT_COUNTED;
        }
        self.added = self.added.saturating_add(1);
        let mut out = 0;
        let group = mode_group(q.base.mode.as_bytes());
        let ms = mode_slot(group);
        let bs = band::of(q);
        let looked = table.map(|t| t.lookup(call));
        let (mut dxcc, mut cq) = (q.dxcc, q.cqz);
        if let Some(Ok(r)) = looked {
            if dxcc == 0 {
                dxcc = r.dxcc;
            }
            if cq == 0 {
                cq = r.cq;
            }
        }
        if matches!(looked, Some(Err(LookupError::Maritime))) && q.dxcc == 0 {
            dxcc = 0;
        }

        if dxcc != 0 {
            let c = self.conf(q, Award::Dxcc);
            let n = self.dxcc.add(dxcc as usize, ms, bs, c);
            out |= bit(n[0], NEW_DXCC) | bit(n[1], NEW_DXCC_MODE) | bit(n[2], NEW_DXCC_BAND);
        }
        if states::US_ENTITIES.contains(&dxcc) {
            if let Some(s) = states::index(q.state.as_bytes()) {
                let c = self.conf(q, Award::Was);
                out |= bit(self.was.add(s, ms, bs, c)[0], NEW_STATE);
            }
        }
        if (1..=40).contains(&cq) {
            let c = self.conf(q, Award::Waz);
            out |= bit(self.waz.add(cq as usize, ms, bs, c)[0], NEW_ZONE);
        }
        if let Some(i) = iota_index(q.iota.as_bytes()) {
            out |= bit(self.iota_worked.insert(i), NEW_IOTA);
            if self.conf(q, Award::Iota) {
                self.iota_confirmed.insert(i);
            }
        }
        if let Some(b) = bs.filter(|b| band::vucc(*b)) {
            let c = self.conf(q, Award::Vucc);
            let list = if q.vucc.is_empty() {
                q.base.grid.as_bytes()
            } else {
                q.vucc.as_bytes()
            };
            for g in list.split(|&x| x == b',') {
                if let Some(gi) = grid_index(trim(g)) {
                    out |= bit(self.vucc_add(gi, b, c), NEW_GRID);
                }
            }
        }
        for p in q.pota.as_bytes().split(|&x| x == b',') {
            if let Some(r) = Ref::new(p) {
                out |= bit(self.parks.insert(r), NEW_PARK);
            }
        }
        if let Some(r) = Ref::new(q.sota.as_bytes()) {
            out |= bit(self.summits.insert(r), NEW_SUMMIT);
        }
        let band_name = q.base.band.as_bytes();
        let g = [mode_slot(group) as u8];
        for p in q.my_pota.as_bytes().split(|&x| x == b',') {
            if let Some(r) = Ref::new(p) {
                let key = fnv(&[call, band_name, &g]);
                out |= bit(self.pota_acts.add(r, q.base.date, key), NEW_ACTIVATION);
            }
        }
        if let Some(r) = Ref::new(q.my_sota.as_bytes()) {
            let base = parsed.map(|c| fnv(&[c.base()])).unwrap_or(0);
            out |= bit(self.sota_acts.add(r, q.base.date, base), NEW_ACTIVATION);
        }
        out
    }

    fn vucc_add(&mut self, grid: u16, slot: usize, conf: bool) -> bool {
        let key = grid as u32 | (slot as u32) << 15;
        let list = self.vucc.get_mut(..self.vucc_len).unwrap_or(&mut []);
        if let Some(e) = list.iter_mut().find(|e| **e & 0xF_FFFF == key) {
            if conf {
                *e |= 1 << 20;
            }
            return false;
        }
        match self.vucc.get_mut(self.vucc_len) {
            Some(e) => {
                *e = key | (conf as u32) << 20;
                self.vucc_len += 1;
                true
            }
            None => {
                self.vucc_dropped = self.vucc_dropped.saturating_add(1);
                false
            }
        }
    }

    fn vucc_entries(&self) -> &[u32] {
        self.vucc.get(..self.vucc_len).unwrap_or(&[])
    }

    /// Worked (or confirmed) count of an award in a slot. VUCC counts only
    /// band slots; IOTA, POTA and SOTA only [`Slot::Mixed`] (for POTA and
    /// SOTA activators: valid activations; `confirmed` asks instead for the
    /// number of different parks or summits activated).
    pub fn count(&self, a: Award, slot: Slot, confirmed: bool) -> u32 {
        let Some(si) = slot.index() else { return 0 };
        match a {
            Award::Dxcc => self.dxcc.set(si, confirmed).map_or(0, Bits::count),
            Award::Was => self.was.set(si, confirmed).map_or(0, Bits::count),
            Award::Waz => self.waz.set(si, confirmed).map_or(0, Bits::count),
            Award::Vucc => match slot {
                Slot::Band(b) => self
                    .vucc_entries()
                    .iter()
                    .filter(|e| {
                        (**e >> 15) & 0x1f == b as u32 && (!confirmed || **e & 1 << 20 != 0)
                    })
                    .count() as u32,
                _ => 0,
            },
            Award::Iota if si == 0 => {
                if confirmed {
                    self.iota_confirmed.count()
                } else {
                    self.iota_worked.count()
                }
            }
            Award::PotaHunter if si == 0 => self.parks.len as u32,
            Award::SotaChaser if si == 0 => self.summits.len as u32,
            Award::PotaActivator if si == 0 => {
                let (n, refs) = self.pota_acts.counts();
                if confirmed {
                    refs
                } else {
                    n
                }
            }
            Award::SotaActivator if si == 0 => {
                let (n, refs) = self.sota_acts.counts();
                if confirmed {
                    refs
                } else {
                    n
                }
            }
            _ => 0,
        }
    }

    /// Contacts so far toward an activation of `reference` on `date`
    /// (POTA needs 10, SOTA 4).
    pub fn activation_progress(&self, sota: bool, reference: &[u8], date: u32) -> u32 {
        let Some(r) = Ref::new(reference) else {
            return 0;
        };
        let n = if sota {
            self.sota_acts
                .items
                .get(..self.sota_acts.len)
                .and_then(|s| s.iter().find(|a| a.r == r && a.date == date))
                .map(|a| a.n)
        } else {
            self.pota_acts
                .items
                .get(..self.pota_acts.len)
                .and_then(|s| s.iter().find(|a| a.r == r && a.date == date))
                .map(|a| a.n)
        };
        n.unwrap_or(0) as u32
    }

    /// Valid activations in order: reference and date.
    pub fn activations(&self, sota: bool) -> impl Iterator<Item = (&[u8], u32)> {
        let (p, s) = if sota {
            (
                None,
                Some(self.sota_acts.valid().map(|a| (a.r.as_bytes(), a.date))),
            )
        } else {
            (
                Some(self.pota_acts.valid().map(|a| (a.r.as_bytes(), a.date))),
                None,
            )
        };
        p.into_iter().flatten().chain(s.into_iter().flatten())
    }

    /// The `n`th entity of the table still needed for DXCC in `slot`
    /// (not worked, or not confirmed): its index in the table. Each DXCC
    /// code is listed once (its first entity).
    pub fn dxcc_needed(
        &self,
        table: &PrefixTable<'_>,
        slot: Slot,
        confirmed: bool,
        n: usize,
    ) -> Option<usize> {
        let set = self.dxcc.set(slot.index()?, confirmed)?;
        (0..table.entities())
            .filter(|&i| {
                table.entity(i).is_some_and(|e| {
                    e.dxcc != 0
                        && !set.contains(e.dxcc as usize)
                        && table.by_dxcc(e.dxcc) == Some(i)
                })
            })
            .nth(n)
    }

    /// DXCC entities in `slot` counted the way the DXCC award does: only
    /// current entities of the ADIF enumeration ([`crate::entities`]).
    /// A code not in the enumeration (a user table's own) is in neither
    /// this nor [`Awards::dxcc_deleted`], only in [`Awards::count`].
    pub fn dxcc_current(&self, slot: Slot, confirmed: bool) -> u32 {
        self.dxcc_where(slot, confirmed, false)
    }

    /// Deleted DXCC entities in `slot` (the ARRL lists these apart from
    /// the current total).
    pub fn dxcc_deleted(&self, slot: Slot, confirmed: bool) -> u32 {
        self.dxcc_where(slot, confirmed, true)
    }

    fn dxcc_where(&self, slot: Slot, confirmed: bool, deleted: bool) -> u32 {
        let Some(set) = slot.index().and_then(|s| self.dxcc.set(s, confirmed)) else {
            return 0;
        };
        entities::ENTITIES
            .iter()
            .filter(|e| e.deleted == deleted && set.contains(e.code as usize))
            .count() as u32
    }

    /// Current DXCC entities still needed in `slot` (not worked, or not
    /// confirmed), in code order, from the shipped enumeration: needs no
    /// prefix table.
    pub fn dxcc_needed_current(
        &self,
        slot: Slot,
        confirmed: bool,
    ) -> impl Iterator<Item = &'static entities::DxccEntity> + '_ {
        let set = slot.index().and_then(|s| self.dxcc.set(s, confirmed));
        entities::current().filter(move |e| set.is_some_and(|s| !s.contains(e.code as usize)))
    }

    /// Has entity `code` been worked (or confirmed) in `slot`?
    pub fn dxcc_has(&self, code: u16, slot: Slot, confirmed: bool) -> bool {
        code != 0
            && slot
                .index()
                .and_then(|s| self.dxcc.set(s, confirmed))
                .is_some_and(|s| s.contains(code as usize))
    }

    /// States still needed for WAS in `slot`.
    pub fn was_needed(
        &self,
        slot: Slot,
        confirmed: bool,
    ) -> impl Iterator<Item = &'static str> + '_ {
        let set = slot.index().and_then(|s| self.was.set(s, confirmed));
        states::CODES
            .iter()
            .enumerate()
            .filter(move |(i, _)| set.is_some_and(|s| !s.contains(*i)))
            .map(|(_, c)| *c)
    }

    /// CQ zones still needed for WAZ in `slot`.
    pub fn waz_needed(&self, slot: Slot, confirmed: bool) -> impl Iterator<Item = u8> + '_ {
        let set = slot.index().and_then(|s| self.waz.set(s, confirmed));
        (1u8..=40).filter(move |z| set.is_some_and(|s| !s.contains(*z as usize)))
    }

    /// VUCC grids on a band slot, worked or confirmed.
    pub fn vucc_grids(
        &self,
        band_slot: usize,
        confirmed: bool,
    ) -> impl Iterator<Item = [u8; 4]> + '_ {
        self.vucc_entries()
            .iter()
            .filter(move |e| {
                (**e >> 15) & 0x1f == band_slot as u32 && (!confirmed || **e & 1 << 20 != 0)
            })
            .map(|e| grid_text((*e & 0x7fff) as u16))
    }

    /// What a decoded call, a spot or a heard station would add, without
    /// counting it: the `NEW_*` bits (never worked before).
    pub fn new_one(&self, c: &Candidate<'_>, table: Option<&PrefixTable<'_>>) -> u32 {
        let mut out = 0;
        let bs = c.band;
        let looked = if c.call.is_empty() {
            None
        } else {
            table.and_then(|t| t.lookup(c.call).ok())
        };
        let dxcc = if c.dxcc != 0 {
            c.dxcc
        } else {
            looked.map_or(0, |r| r.dxcc)
        };
        if dxcc != 0 {
            let d = dxcc as usize;
            out |= bit(!self.dxcc.worked[0].contains(d), NEW_DXCC);
            if let Some(b) = bs.filter(|b| *b < band::COUNT) {
                out |= bit(
                    !self.dxcc.worked.get(4 + b).is_some_and(|s| s.contains(d)),
                    NEW_DXCC_BAND,
                );
            }
            if let Some(m) = c.mode {
                out |= bit(
                    !self
                        .dxcc
                        .worked
                        .get(mode_slot(m))
                        .is_some_and(|s| s.contains(d)),
                    NEW_DXCC_MODE,
                );
            }
        }
        if let Some(r) = looked {
            if (1..=40).contains(&r.cq) {
                out |= bit(!self.waz.worked[0].contains(r.cq as usize), NEW_ZONE);
            }
        }
        if let Some(s) = states::index(c.state) {
            out |= bit(!self.was.worked[0].contains(s), NEW_STATE);
        }
        if let (Some(b), Some(g)) = (bs.filter(|b| band::vucc(*b)), grid_index(c.grid)) {
            let key = g as u32 | (b as u32) << 15;
            out |= bit(
                !self.vucc_entries().iter().any(|e| *e & 0xF_FFFF == key),
                NEW_GRID,
            );
        }
        if let Some(i) = iota_index(c.iota) {
            out |= bit(!self.iota_worked.contains(i), NEW_IOTA);
        }
        for p in c.park.split(|&x| x == b',') {
            if let Some(r) = Ref::new(p) {
                out |= bit(!self.parks.contains(&r), NEW_PARK);
            }
        }
        if let Some(r) = Ref::new(c.summit) {
            out |= bit(!self.summits.contains(&r), NEW_SUMMIT);
        }
        out
    }
}

impl<const VUCC: usize, const PARKS: usize, const SUMMITS: usize, const ACTS: usize> Default
    for Awards<VUCC, PARKS, SUMMITS, ACTS>
{
    fn default() -> Self {
        Self::new()
    }
}

fn bit(b: bool, f: u32) -> u32 {
    if b {
        f
    } else {
        0
    }
}
