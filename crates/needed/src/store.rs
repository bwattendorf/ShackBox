//! A compact record of the units worked and confirmed per award slot, in
//! memory the caller lends, saved and loaded as bytes with a version, the
//! log id it is good through, and a CRC.
//!
//! The DXCC, WAS, WAC and WAZ families keep a `unit × slot` bit grid (slot
//! 0 = any, then the four mode classes, then the band slots) for worked and
//! for confirmed, so "new", "new on this band" and "new on this mode" are a
//! few bit reads. VUCC and FFMA grids, POTA and SOTA references, IOTA
//! groups and WPX prefixes are fixed-capacity lists. A list that fills sets
//! its own bit in [`Needed::full`]; a "needed?" question against that list
//! then never answers a wrong "new". The other lists go on answering.
//!
//! An all-zero area is an empty store (so caller-lent, zeroed memory needs
//! no init). Everything is fixed size: [`core::mem::size_of`] of [`Needed`]
//! is what the caller lends.

use awards::{band, entities};

use crate::classify::{classify, Contact, Credit};
use crate::mode::{self, CW, DATA, IMAGE, PHONE};
use crate::rule::{Award, Family, RULES};

/// slot 0: worked/confirmed on any band and mode.
pub const SLOT_ANY: usize = 0;
const SLOT_CW: usize = 1;
const SLOT_PHONE: usize = 2;
const SLOT_DATA: usize = 3;
const SLOT_IMAGE: usize = 4;
const SLOT_BAND0: usize = 5;
/// Number of slots: any, four mode classes, the band slots.
pub const SLOTS: usize = SLOT_BAND0 + band::COUNT;

// Units per bit-grid family.
const ENTITY_U: usize = entities::MAX_CODE as usize + 1; // 0..=522
const STATE_U: usize = 50;
const CONT_U: usize = 8;
const ZONE_U: usize = 40;

const ENTITY_BITS: usize = ENTITY_U * SLOTS;
const STATE_BITS: usize = STATE_U * SLOTS;
const CONT_BITS: usize = CONT_U * SLOTS;
const ZONE_BITS: usize = ZONE_U * SLOTS;
const TOTAL_BITS: usize = ENTITY_BITS + STATE_BITS + CONT_BITS + ZONE_BITS;
const WORDS: usize = TOTAL_BITS.div_ceil(32);

const ENTITY_OFF: usize = 0;
const STATE_OFF: usize = ENTITY_BITS;
const CONT_OFF: usize = STATE_OFF + STATE_BITS;
const ZONE_OFF: usize = CONT_OFF + CONT_BITS;

/// List capacities (the order's budget: 512 grids, 1024 references).
pub const VUCC_CAP: usize = 512;
pub const FFMA_CAP: usize = 512;
pub const REF_CAP: usize = 1024;
pub const IOTA_CAP: usize = 128;
/// Prefixes run out first: 128 of them is a few hundred contacts.
pub const PFX_CAP: usize = 1024;

/// The bits of [`Needed::full`], one a list.
pub const FULL_VUCC: u8 = 1;
pub const FULL_FFMA: u8 = 2;
pub const FULL_REFS: u8 = 4;
pub const FULL_IOTA: u8 = 8;
pub const FULL_PFX: u8 = 16;

/// Format magic and version, written into every saved store.
const MAGIC: u32 = 0x4e45_4431; // "NED1"
/// 2: 1024 prefixes, a full bit a list, the log's check value.
const VERSION: u16 = 2;

/// Reference kinds in the reference list.
const REF_POTA_THEIR: u8 = 1;
const REF_POTA_MINE: u8 = 2;
const REF_SOTA_THEIR: u8 = 3;
const REF_SOTA_MINE: u8 = 4;

const REF_LEN: usize = 16;
const PFX_LEN: usize = 8;

#[derive(Clone, Copy, PartialEq, Eq)]
struct GridE {
    grid: u16,
    band: u8,
    conf: u8,
}

#[derive(Clone, Copy)]
struct RefE {
    text: [u8; REF_LEN],
    len: u8,
    kind: u8,
    conf: u8,
}

#[derive(Clone, Copy)]
struct PfxE {
    text: [u8; PFX_LEN],
    len: u8,
    conf: u8,
}

#[derive(Clone, Copy)]
struct IotaE {
    id: u16,
    conf: u8,
}

/// The whole store (fixed size; all-zero is empty).
pub struct Needed {
    /// The log id this store is good through (the last contact folded in).
    pub log_id: u32,
    /// The caller's check value of the log this was built from (0 none).
    pub log_sum: u32,
    /// The lists that overflowed (`FULL_*`): no "new" from those.
    pub full: u8,
    worked: [u32; WORDS],
    conf: [u32; WORDS],
    vucc_n: u16,
    vucc: [GridE; VUCC_CAP],
    ffma_n: u16,
    ffma: [GridE; FFMA_CAP],
    refs_n: u16,
    refs: [RefE; REF_CAP],
    iota_n: u16,
    iota: [IotaE; IOTA_CAP],
    pfx_n: u16,
    pfx: [PfxE; PFX_CAP],
}

fn bit_get(words: &[u32], i: usize) -> bool {
    words
        .get(i / 32)
        .is_some_and(|w| w & (1u32 << (i % 32)) != 0)
}

/// Set bit `i`; returns true if it was newly set.
fn bit_set(words: &mut [u32], i: usize) -> bool {
    if let Some(w) = words.get_mut(i / 32) {
        let m = 1u32 << (i % 32);
        let newly = *w & m == 0;
        *w |= m;
        newly
    } else {
        false
    }
}

fn mode_slot(name: &[u8]) -> usize {
    match mode::class(name) {
        CW => SLOT_CW,
        PHONE => SLOT_PHONE,
        DATA => SLOT_DATA,
        IMAGE => SLOT_IMAGE,
        _ => SLOT_ANY,
    }
}

/// Base bit and unit count of a bit-grid family.
fn grid_base(family: Family) -> Option<(usize, usize)> {
    match family {
        Family::Dxcc => Some((ENTITY_OFF, ENTITY_U)),
        Family::Was => Some((STATE_OFF, STATE_U)),
        Family::Wac => Some((CONT_OFF, CONT_U)),
        Family::Waz => Some((ZONE_OFF, ZONE_U)),
        _ => None,
    }
}

/// The continent index 0..=6 of a two-letter code.
fn cont_index(c: &[u8]) -> Option<usize> {
    ["NA", "SA", "EU", "AF", "OC", "AS", "AN"]
        .iter()
        .position(|x| c.eq_ignore_ascii_case(x.as_bytes()))
}

/// The bit-grid unit index of a contact for a family.
fn unit_index(family: Family, q: &awards::AwardQso) -> Option<usize> {
    match family {
        Family::Dxcc => {
            let code = q.dxcc as usize;
            (code < ENTITY_U).then_some(code)
        }
        Family::Was => awards::states::index(crate::classify::state_code(q)),
        Family::Wac => cont_index(q.cont.as_bytes()),
        Family::Waz => (1..=40).contains(&q.cqz).then_some(q.cqz as usize - 1),
        _ => None,
    }
}

impl Default for Needed {
    fn default() -> Self {
        Self::new()
    }
}

impl Needed {
    /// An empty store.
    pub const fn new() -> Self {
        Needed {
            log_id: 0,
            log_sum: 0,
            full: 0,
            worked: [0; WORDS],
            conf: [0; WORDS],
            vucc_n: 0,
            vucc: [GridE {
                grid: 0,
                band: 0,
                conf: 0,
            }; VUCC_CAP],
            ffma_n: 0,
            ffma: [GridE {
                grid: 0,
                band: 0,
                conf: 0,
            }; FFMA_CAP],
            refs_n: 0,
            refs: [RefE {
                text: [0; REF_LEN],
                len: 0,
                kind: 0,
                conf: 0,
            }; REF_CAP],
            iota_n: 0,
            iota: [IotaE { id: 0, conf: 0 }; IOTA_CAP],
            pfx_n: 0,
            pfx: [PfxE {
                text: [0; PFX_LEN],
                len: 0,
                conf: 0,
            }; PFX_CAP],
        }
    }

    /// Forget everything. In place: a new store by value is 40 kB of the
    /// caller's stack, and the radio's task has 8.
    pub fn clear(&mut self) {
        self.log_id = 0;
        self.log_sum = 0;
        self.full = 0;
        self.worked.fill(0);
        self.conf.fill(0);
        self.vucc_n = 0;
        self.ffma_n = 0;
        self.refs_n = 0;
        self.iota_n = 0;
        self.pfx_n = 0;
    }

    // --- bit-grid queries (worked status of a unit on a slot) ---

    fn gw(&self, base: usize, unit: usize, slot: usize) -> bool {
        bit_get(&self.worked, base + unit * SLOTS + slot)
    }
    fn gc(&self, base: usize, unit: usize, slot: usize) -> bool {
        bit_get(&self.conf, base + unit * SLOTS + slot)
    }

    /// Fold a counted contact into a bit-grid family.
    fn grid_record(&mut self, family: Family, q: &awards::AwardQso, confirmed: bool) {
        let Some((base, count)) = grid_base(family) else {
            return;
        };
        let Some(unit) = unit_index(family, q) else {
            return;
        };
        if unit >= count {
            return;
        }
        let ms = mode_slot(q.base.mode.as_bytes());
        let bs = band::of(q).map(|b| SLOT_BAND0 + b);
        let i = base + unit * SLOTS;
        bit_set(&mut self.worked, i + SLOT_ANY);
        bit_set(&mut self.worked, i + ms);
        if let Some(bs) = bs {
            bit_set(&mut self.worked, i + bs);
        }
        if confirmed {
            bit_set(&mut self.conf, i + SLOT_ANY);
            bit_set(&mut self.conf, i + ms);
            if let Some(bs) = bs {
                bit_set(&mut self.conf, i + bs);
            }
        }
    }

    // --- list helpers ---

    fn grid_find(list: &[GridE], n: usize, grid: u16, band: Option<u8>) -> Option<usize> {
        list[..n]
            .iter()
            .position(|e| e.grid == grid && band.is_none_or(|b| e.band == b))
    }

    fn grid_record_list(
        list: &mut [GridE],
        n: &mut u16,
        full: &mut u8,
        full_bit: u8,
        grid: u16,
        band: u8,
        confirmed: bool,
    ) {
        if let Some(i) = Self::grid_find(list, *n as usize, grid, Some(band)) {
            if confirmed {
                list[i].conf = 1;
            }
            return;
        }
        let cap = list.len();
        if (*n as usize) < cap {
            list[*n as usize] = GridE {
                grid,
                band,
                conf: confirmed as u8,
            };
            *n += 1;
        } else {
            *full |= full_bit;
        }
    }

    fn ref_find(&self, text: &[u8], kind: u8) -> Option<usize> {
        self.refs[..self.refs_n as usize]
            .iter()
            .position(|e| e.kind == kind && &e.text[..e.len as usize] == text)
    }

    fn ref_record(&mut self, text: &[u8], kind: u8, confirmed: bool) {
        let t = &text[..text.len().min(REF_LEN)];
        if let Some(i) = self.ref_find(t, kind) {
            if confirmed {
                self.refs[i].conf = 1;
            }
            return;
        }
        if (self.refs_n as usize) < REF_CAP {
            let mut e = RefE {
                text: [0; REF_LEN],
                len: t.len() as u8,
                kind,
                conf: confirmed as u8,
            };
            e.text[..t.len()].copy_from_slice(t);
            self.refs[self.refs_n as usize] = e;
            self.refs_n += 1;
        } else {
            self.full |= FULL_REFS;
        }
    }

    fn iota_record(&mut self, id: u16, confirmed: bool) {
        if let Some(e) = self.iota[..self.iota_n as usize]
            .iter_mut()
            .find(|e| e.id == id)
        {
            if confirmed {
                e.conf = 1;
            }
            return;
        }
        if (self.iota_n as usize) < IOTA_CAP {
            self.iota[self.iota_n as usize] = IotaE {
                id,
                conf: confirmed as u8,
            };
            self.iota_n += 1;
        } else {
            self.full |= FULL_IOTA;
        }
    }

    fn pfx_record(&mut self, text: &[u8], confirmed: bool) {
        let t = &text[..text.len().min(PFX_LEN)];
        if let Some(e) = self.pfx[..self.pfx_n as usize]
            .iter_mut()
            .find(|e| &e.text[..e.len as usize] == t)
        {
            if confirmed {
                e.conf = 1;
            }
            return;
        }
        if (self.pfx_n as usize) < PFX_CAP {
            let mut e = PfxE {
                text: [0; PFX_LEN],
                len: t.len() as u8,
                conf: confirmed as u8,
            };
            e.text[..t.len()].copy_from_slice(t);
            self.pfx[self.pfx_n as usize] = e;
            self.pfx_n += 1;
        } else {
            self.full |= FULL_PFX;
        }
    }

    fn grid16(q: &awards::AwardQso) -> Option<u16> {
        for src in [q.base.grid.as_bytes(), q.vucc.as_bytes()] {
            if let Some(g) = src.get(..4) {
                if let Some(i) = awards::tracker::grid_index(g) {
                    return Some(i);
                }
            }
        }
        None
    }

    /// Fold a contact into the store: every award variant that counts marks
    /// its unit as worked (and confirmed if the award accepts the QSL).
    /// Idempotent. Call once per contact, in log order.
    pub fn add(&mut self, c: &Contact<'_>) {
        let q = c.q;
        for rule in RULES.iter() {
            if !classify(c, rule, Credit::Worked).counts() {
                continue;
            }
            let conf = classify(c, rule, Credit::Confirmed).counts();
            match rule.family {
                Family::Dxcc | Family::Was | Family::Wac | Family::Waz => {
                    self.grid_record(rule.family, q, conf);
                }
                Family::Vucc => {
                    if let (Some(g), Some(b)) = (Self::grid16(q), band::of(q)) {
                        let mut full = self.full;
                        Self::grid_record_list(
                            &mut self.vucc,
                            &mut self.vucc_n,
                            &mut full,
                            FULL_VUCC,
                            g,
                            b as u8,
                            conf,
                        );
                        self.full = full;
                    }
                }
                Family::Ffma => {
                    if let Some(g) = Self::grid16(q) {
                        let mut full = self.full;
                        Self::grid_record_list(
                            &mut self.ffma,
                            &mut self.ffma_n,
                            &mut full,
                            FULL_FFMA,
                            g,
                            SLOT_BAND0 as u8,
                            conf,
                        );
                        self.full = full;
                    }
                }
                Family::Pota => {
                    let (text, kind) = if rule.award == Award::PotaHunter {
                        (q.pota.as_bytes(), REF_POTA_THEIR)
                    } else {
                        (q.my_pota.as_bytes(), REF_POTA_MINE)
                    };
                    if !text.is_empty() {
                        self.ref_record(text, kind, conf);
                    }
                }
                Family::Sota => {
                    let (text, kind) = if rule.award == Award::SotaChaser {
                        (q.sota.as_bytes(), REF_SOTA_THEIR)
                    } else {
                        (q.my_sota.as_bytes(), REF_SOTA_MINE)
                    };
                    if !text.is_empty() {
                        self.ref_record(text, kind, conf);
                    }
                }
                Family::Iota => {
                    if let Some(id) = awards::tracker::iota_index(q.iota.as_bytes()) {
                        self.iota_record(id as u16, conf);
                    }
                }
                Family::Wpx => {
                    let pfx = awards::call::prefix_of(q.base.call.as_bytes());
                    if !pfx.is_empty() {
                        self.pfx_record(pfx, conf);
                    }
                }
                Family::UsaCa | Family::Wwff => {}
            }
        }
    }

    // --- queries used by evaluate ---

    /// Worked status of a unit on a bit-grid family.
    pub(crate) fn grid_status(
        &self,
        family: Family,
        q: &awards::AwardQso,
    ) -> Option<(bool, bool, bool, bool)> {
        // (worked_any, worked_band, worked_mode, confirmed_any)
        let (base, _) = grid_base(family)?;
        let unit = unit_index(family, q)?;
        let ms = mode_slot(q.base.mode.as_bytes());
        let bs = band::of(q).map(|b| SLOT_BAND0 + b);
        Some((
            self.gw(base, unit, SLOT_ANY),
            bs.is_some_and(|s| self.gw(base, unit, s)),
            self.gw(base, unit, ms),
            self.gc(base, unit, SLOT_ANY),
        ))
    }

    /// Is a state (by its code) worked at all?
    pub(crate) fn state_worked(&self, code: &[u8]) -> Option<bool> {
        let unit = awards::states::index(code)?;
        Some(self.gw(STATE_OFF, unit, SLOT_ANY))
    }

    /// (present, confirmed) of a VUCC grid on a band, or FFMA grid.
    pub(crate) fn grid_list_status(
        &self,
        q: &awards::AwardQso,
        ffma: bool,
    ) -> Option<(bool, bool)> {
        let g = Self::grid16(q)?;
        if ffma {
            Self::grid_find(&self.ffma, self.ffma_n as usize, g, None)
                .map(|i| (true, self.ffma[i].conf != 0))
                .or(Some((false, false)))
        } else {
            let b = band::of(q)? as u8;
            Self::grid_find(&self.vucc, self.vucc_n as usize, g, Some(b))
                .map(|i| (true, self.vucc[i].conf != 0))
                .or(Some((false, false)))
        }
    }

    pub(crate) fn ref_status(&self, text: &[u8], kind: u8) -> (bool, bool) {
        let t = &text[..text.len().min(REF_LEN)];
        match self.ref_find(t, kind) {
            Some(i) => (true, self.refs[i].conf != 0),
            None => (false, false),
        }
    }

    pub(crate) fn iota_status(&self, id: u16) -> (bool, bool) {
        self.iota[..self.iota_n as usize]
            .iter()
            .find(|e| e.id == id)
            .map(|e| (true, e.conf != 0))
            .unwrap_or((false, false))
    }

    pub(crate) fn pfx_status(&self, text: &[u8]) -> (bool, bool) {
        let t = &text[..text.len().min(PFX_LEN)];
        self.pfx[..self.pfx_n as usize]
            .iter()
            .find(|e| &e.text[..e.len as usize] == t)
            .map(|e| (true, e.conf != 0))
            .unwrap_or((false, false))
    }

    /// The POTA/SOTA reference kinds, for evaluate.
    pub(crate) const REF_POTA_THEIR: u8 = REF_POTA_THEIR;
    pub(crate) const REF_POTA_MINE: u8 = REF_POTA_MINE;
    pub(crate) const REF_SOTA_THEIR: u8 = REF_SOTA_THEIR;
    pub(crate) const REF_SOTA_MINE: u8 = REF_SOTA_MINE;

    // --- save / load ---

    /// The most bytes [`Needed::save`] can write.
    pub const fn max_bytes() -> usize {
        // header (16) + two bit arrays + every list at capacity + crc (4)
        16 + WORDS * 4 * 2
            + 2
            + VUCC_CAP * 4
            + 2
            + FFMA_CAP * 4
            + 2
            + REF_CAP * (REF_LEN + 3)
            + 2
            + IOTA_CAP * 3
            + 2
            + PFX_CAP * (PFX_LEN + 2)
            + 4
    }

    /// Write the store to `out`; returns the length, or `None` if `out` is
    /// too small.
    pub fn save(&self, out: &mut [u8]) -> Option<usize> {
        let mut w = Writer::new(out);
        w.u32(MAGIC)?;
        w.u16(VERSION)?;
        w.u16(self.full as u16)?;
        w.u32(self.log_id)?;
        w.u32(self.log_sum)?;
        for &x in &self.worked {
            w.u32(x)?;
        }
        for &x in &self.conf {
            w.u32(x)?;
        }
        w.grid_list(&self.vucc, self.vucc_n)?;
        w.grid_list(&self.ffma, self.ffma_n)?;
        w.u16(self.refs_n)?;
        for e in &self.refs[..self.refs_n as usize] {
            w.bytes(&e.text)?;
            w.u8(e.len)?;
            w.u8(e.kind)?;
            w.u8(e.conf)?;
        }
        w.u16(self.iota_n)?;
        for e in &self.iota[..self.iota_n as usize] {
            w.u16(e.id)?;
            w.u8(e.conf)?;
        }
        w.u16(self.pfx_n)?;
        for e in &self.pfx[..self.pfx_n as usize] {
            w.bytes(&e.text)?;
            w.u8(e.len)?;
            w.u8(e.conf)?;
        }
        let crc = crc32(w.done());
        w.u32(crc)?;
        Some(w.pos)
    }

    /// Replace the store from `bytes`. On any problem (bad magic, version,
    /// length, CRC, or a count past capacity) the store is left unchanged
    /// and `false` is returned. The bytes are checked first and then read
    /// into the store itself, never into a second one on the stack.
    pub fn load(&mut self, bytes: &[u8]) -> bool {
        let Some(body) = Self::check(bytes) else {
            return false;
        };
        self.clear();
        if self.fill(body).is_none() {
            self.clear(); // not reached: `check` walked the same bytes
            return false;
        }
        true
    }

    /// The bytes without their CRC, if they are a whole store of ours.
    fn check(bytes: &[u8]) -> Option<&[u8]> {
        if bytes.len() < 20 {
            return None;
        }
        let (body, crc) = bytes.split_at(bytes.len() - 4);
        if crc32(body) != u32::from_le_bytes(crc.try_into().ok()?) {
            return None;
        }
        let mut r = Reader::new(body);
        if r.u32()? != MAGIC || r.u16()? != VERSION {
            return None;
        }
        r.skip(2 + 4 + 4 + WORDS * 4 * 2)?;
        for (cap, each) in [
            (VUCC_CAP, 4),
            (FFMA_CAP, 4),
            (REF_CAP, REF_LEN + 3),
            (IOTA_CAP, 3),
            (PFX_CAP, PFX_LEN + 2),
        ] {
            let n = r.u16()? as usize;
            if n > cap {
                return None;
            }
            r.skip(n * each)?;
        }
        r.at_end().then_some(body)
    }

    /// Read checked bytes into this empty store.
    fn fill(&mut self, body: &[u8]) -> Option<()> {
        let mut r = Reader::new(body);
        r.skip(4 + 2)?; // magic, version
        self.full = r.u16()? as u8;
        self.log_id = r.u32()?;
        self.log_sum = r.u32()?;
        for x in self.worked.iter_mut().chain(self.conf.iter_mut()) {
            *x = r.u32()?;
        }
        self.vucc_n = r.grid_list(&mut self.vucc)?;
        self.ffma_n = r.grid_list(&mut self.ffma)?;
        let n = r.u16()?;
        for e in self.refs.get_mut(..n as usize)? {
            r.bytes(&mut e.text)?;
            e.len = r.u8()?.min(REF_LEN as u8);
            e.kind = r.u8()?;
            e.conf = r.u8()?;
        }
        self.refs_n = n;
        let n = r.u16()?;
        for e in self.iota.get_mut(..n as usize)? {
            e.id = r.u16()?;
            e.conf = r.u8()?;
        }
        self.iota_n = n;
        let n = r.u16()?;
        for e in self.pfx.get_mut(..n as usize)? {
            r.bytes(&mut e.text)?;
            e.len = r.u8()?.min(PFX_LEN as u8);
            e.conf = r.u8()?;
        }
        self.pfx_n = n;
        Some(())
    }
}

// --- little-endian cursor over caller bytes ---

struct Writer<'a> {
    buf: &'a mut [u8],
    pos: usize,
}
impl<'a> Writer<'a> {
    fn new(buf: &'a mut [u8]) -> Self {
        Writer { buf, pos: 0 }
    }
    fn u8(&mut self, v: u8) -> Option<()> {
        *self.buf.get_mut(self.pos)? = v;
        self.pos += 1;
        Some(())
    }
    fn u16(&mut self, v: u16) -> Option<()> {
        self.bytes(&v.to_le_bytes())
    }
    fn u32(&mut self, v: u32) -> Option<()> {
        self.bytes(&v.to_le_bytes())
    }
    fn bytes(&mut self, b: &[u8]) -> Option<()> {
        let end = self.pos.checked_add(b.len())?;
        self.buf.get_mut(self.pos..end)?.copy_from_slice(b);
        self.pos = end;
        Some(())
    }
    fn grid_list(&mut self, list: &[GridE], n: u16) -> Option<()> {
        self.u16(n)?;
        for e in &list[..n as usize] {
            self.u16(e.grid)?;
            self.u8(e.band)?;
            self.u8(e.conf)?;
        }
        Some(())
    }
    fn done(&self) -> &[u8] {
        &self.buf[..self.pos]
    }
}

struct Reader<'a> {
    buf: &'a [u8],
    pos: usize,
}
impl<'a> Reader<'a> {
    fn new(buf: &'a [u8]) -> Self {
        Reader { buf, pos: 0 }
    }
    fn u8(&mut self) -> Option<u8> {
        let v = *self.buf.get(self.pos)?;
        self.pos += 1;
        Some(v)
    }
    fn u16(&mut self) -> Option<u16> {
        let mut b = [0; 2];
        self.bytes(&mut b)?;
        Some(u16::from_le_bytes(b))
    }
    fn u32(&mut self) -> Option<u32> {
        let mut b = [0; 4];
        self.bytes(&mut b)?;
        Some(u32::from_le_bytes(b))
    }
    fn bytes(&mut self, out: &mut [u8]) -> Option<()> {
        let end = self.pos.checked_add(out.len())?;
        out.copy_from_slice(self.buf.get(self.pos..end)?);
        self.pos = end;
        Some(())
    }
    fn skip(&mut self, n: usize) -> Option<()> {
        let end = self.pos.checked_add(n)?;
        self.buf.get(self.pos..end)?;
        self.pos = end;
        Some(())
    }
    fn grid_list(&mut self, list: &mut [GridE]) -> Option<u16> {
        let n = self.u16()?;
        if n as usize > list.len() {
            return None;
        }
        for e in list.iter_mut().take(n as usize) {
            e.grid = self.u16()?;
            e.band = self.u8()?;
            e.conf = self.u8()?;
        }
        Some(n)
    }
    fn at_end(&self) -> bool {
        self.pos == self.buf.len()
    }
}

/// CRC-32 (IEEE 802.3), bitwise.
pub fn crc32(data: &[u8]) -> u32 {
    let mut crc = 0xFFFF_FFFFu32;
    for &b in data {
        crc ^= b as u32;
        for _ in 0..8 {
            let m = (crc & 1).wrapping_neg();
            crc = (crc >> 1) ^ (0xEDB8_8320 & m);
        }
    }
    !crc
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn under_forty_kb() {
        assert!(
            core::mem::size_of::<Needed>() < 40 * 1024,
            "size = {}",
            core::mem::size_of::<Needed>()
        );
    }

    #[test]
    fn empty_is_all_zero() {
        let n = Needed::new();
        assert_eq!(n.full, 0);
        assert_eq!(n.vucc_n, 0);
        assert_eq!(n.refs_n, 0);
    }
}
