//! Learning VARA's two seeds from received audio (vara-by-ear's method).
//!
//! **Table seed.** The generator can only be seeded into 65,536 states
//! (see [`crate::format::SEEDED_LOW_BYTE`]). For each one, the level's
//! tables are drawn and the pilots' tones are compared with the strongest
//! tone heard at each pilot's place, for every frame start the stored audio
//! allows; only the right state (and a few that draw the same hops and
//! pilots) makes them line up. Levels 1, 2 and 3 are tried in turn.
//!
//! **Whitening seed.** The frames found are turbo-decoded with each tied
//! table state, in both bit orders, and each of the 65,536 whitening states
//! is tried. The checksum is linear, so a frame's test reduces to comparing
//! a 16-bit signature of the decoded bits with one of the whitening
//! sequence: all candidates are tested in one pass. A whitening state that
//! passes the checksum of two or more frames and also leaves the frames'
//! padding empty is the answer.
//!
//! Everything is incremental: [`Learner::step`] does a bounded amount of
//! work, so the search can spread over many calls on the radio.

use crate::crc;
use crate::format::{coded_bits, info_bits, Kind, PILOTS, ROWS_500, SEEDED_LOW_BYTE};
use crate::frame::padding_tidy;
use crate::fsk::{at_q, geometry, median, Candidate, Cplx, Workspace, MAX_FFT, OVERSAMPLE, STEPS};
use crate::rng::{smallest_seeding_number, Rnd};
use crate::tables::{
    generate, permutation, pilot_positions, skip_row, whitening, FskLevel, Seen, MAX_K, MAX_SYM,
};

/// Baseband samples a stored stretch of audio spans (7.0 s: room for a
/// level-1 frame starting up to about 1.7 s from either end).
pub const SLOT_LEN: usize = 5250;
/// Stored stretches.
pub const SLOTS: usize = 4;
/// Frame starts kept for the table-seed search.
pub const MAX_POS: usize = 1024;
/// Rows between frame starts tried by the table-seed search.
const POS_STRIDE: usize = 2;
/// Tied table states taken on to decoding (vara-by-ear allows 400).
pub const MAX_TIED: usize = 64;
const MAX_SIGS: usize = MAX_TIED * 2 * SLOTS;
const MAX_CANDS: usize = 2 * MAX_TIED;
/// Pilots that must line up for the table seed to be believed (of 24).
const MIN_TABLE_PILOTS: u8 = 18;
/// Pilot places that must hold a clear tone for a start to count.
const MIN_PRESENT: u8 = 16;
/// Quarter bins a pilot's tone may be off and still count (vara-by-ear's).
const PILOT_TOLERANCE: u8 = 3;
const NO_TONE: u8 = 0xFF;

/// Who a slot is for.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Use {
    Free,
    /// Kept for learning the seeds.
    Held,
    /// Waiting to be decoded.
    Queued,
}

/// One stored stretch of baseband audio around a burst of activity.
pub struct Slot {
    pub audio: [Cplx; SLOT_LEN],
    pub len: usize,
    /// Baseband sample number of `audio[0]`.
    pub at: u64,
    pub usage: Use,
    /// Already part of a failed search.
    pub tried: bool,
    /// Arrival order.
    pub seq: u32,
}

impl Slot {
    pub const fn new() -> Self {
        Slot {
            audio: [[0; 2]; SLOT_LEN],
            len: 0,
            at: 0,
            usage: Use::Free,
            tried: false,
            seq: 0,
        }
    }

    pub fn samples(&self) -> &[Cplx] {
        &self.audio[..self.len.min(SLOT_LEN)]
    }
}

impl Default for Slot {
    fn default() -> Self {
        Self::new()
    }
}

/// Where the learner stands, for the screen.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Phase {
    Idle,
    /// Trying table states.
    Scan,
    /// Decoding the stored frames with each tied table state.
    Settle,
    /// Trying whitening states.
    White,
    /// Checking the candidates' padding.
    Resolve,
    Done,
}

/// What a step came to.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Outcome {
    /// Nothing to do.
    Idle,
    /// More to do.
    Working,
    /// The seeds: (table state, whitening state).
    Found(u32, u32),
    /// This set of stretches did not give the seeds.
    Failed,
}

#[derive(Clone, Copy, Default)]
struct Sig {
    sig: u16,
    tied: u8,
    order: u8,
}

#[derive(Clone, Copy, Default, PartialEq, Eq, PartialOrd, Ord)]
struct Answer {
    tidy: u8,
    top: u8,
    state: u32,
    white: u32,
}

#[derive(Clone, Copy, Default)]
struct Cand {
    tied: u8,
    order: u8,
    count: u8,
    white: u32,
}

/// The seed search (about 40 kB).
pub struct Learner {
    phase: Phase,
    level: u8,
    members: [usize; SLOTS],
    nmembers: usize,
    pilot_at: [u16; PILOTS],
    /// Quarter bin (from the band's low edge) of the clear tone at each
    /// pilot of each start, or [`NO_TONE`].
    observed: [[u8; MAX_POS]; PILOTS],
    npos: usize,
    base_q: i32,
    next: u32,
    best: u8,
    tied: [u32; MAX_TIED],
    ntied: usize,
    overflow: bool,
    frames: [(usize, Candidate); SLOTS],
    nframes: usize,
    lv: FskLevel,
    sigs: [Sig; MAX_SIGS],
    nsigs: usize,
    cands: [Cand; MAX_CANDS],
    ncands: usize,
    answers: [Answer; MAX_CANDS],
    nanswers: usize,
    hops: [u8; MAX_SYM],
    present: [u8; MAX_POS],
}

impl Learner {
    pub const fn new() -> Self {
        Learner {
            phase: Phase::Idle,
            level: 0,
            members: [0; SLOTS],
            nmembers: 0,
            pilot_at: [0; PILOTS],
            observed: [[0; MAX_POS]; PILOTS],
            npos: 0,
            base_q: 0,
            next: 0,
            best: 0,
            tied: [0; MAX_TIED],
            ntied: 0,
            overflow: false,
            frames: [(
                0,
                Candidate {
                    start: 0,
                    offset: 0,
                    hits: 0,
                    energy: 0.0,
                },
            ); SLOTS],
            nframes: 0,
            lv: FskLevel::new(),
            sigs: [Sig {
                sig: 0,
                tied: 0,
                order: 0,
            }; MAX_SIGS],
            nsigs: 0,
            cands: [Cand {
                tied: 0,
                order: 0,
                count: 0,
                white: 0,
            }; MAX_CANDS],
            ncands: 0,
            answers: [Answer {
                tidy: 0,
                top: 0,
                state: 0,
                white: 0,
            }; MAX_CANDS],
            nanswers: 0,
            hops: [0; MAX_SYM],
            present: [0; MAX_POS],
        }
    }

    pub fn phase(&self) -> Phase {
        self.phase
    }

    /// Level being searched (1 to 3; 0 before the first search).
    pub fn level(&self) -> u8 {
        self.level
    }

    /// Progress through the current phase, 0 to 1000.
    pub fn progress(&self) -> u16 {
        match self.phase {
            Phase::Scan | Phase::White => ((self.next as u64 * 1000) >> 16) as u16,
            Phase::Settle => (self.next as usize * 1000 / self.ntied.max(1)) as u16,
            Phase::Resolve => (self.next as usize * 1000 / self.ncands.max(1)) as u16,
            Phase::Done => 1000,
            Phase::Idle => 0,
        }
    }

    /// Best pilot agreement found so far by the table-seed scan (of 24).
    pub fn best_pilots(&self) -> u8 {
        self.best
    }

    /// Frame starts the table-seed scan is comparing against.
    pub fn positions(&self) -> usize {
        self.npos
    }

    /// Start a search on the held stretches not yet tried (at least two).
    pub fn start(&mut self, slots: &[Slot], ws: &mut Workspace) -> bool {
        self.nmembers = 0;
        for (i, s) in slots.iter().enumerate() {
            if s.usage == Use::Held && !s.tried && self.nmembers < SLOTS {
                self.members[self.nmembers] = i;
                self.nmembers += 1;
            }
        }
        if self.nmembers < 2 {
            self.phase = Phase::Idle;
            return false;
        }
        for level in 1..=3 {
            if self.begin_level(slots, level, ws) {
                return true;
            }
        }
        self.phase = Phase::Idle;
        false
    }

    /// The slots the current search uses.
    pub fn members(&self) -> &[usize] {
        &self.members[..self.nmembers]
    }

    /// Collect, for every start in the stored stretches, the clear tone at
    /// each pilot's place (vara-by-ear's `strongest_tone`). Starts with too
    /// few clear pilots are dropped; if there are too many, those with the
    /// most clear pilots are kept.
    fn begin_level(&mut self, slots: &[Slot], level: u8, ws: &mut Workspace) -> bool {
        self.level = level;
        self.next = 0;
        self.best = 0;
        self.ntied = 0;
        self.overflow = false;
        self.npos = 0;
        let Some(row) = ROWS_500.get(level as usize - 1) else {
            return false;
        };
        let Kind::Fsk {
            sps, first, last, ..
        } = row.kind
        else {
            return false;
        };
        self.pilot_at = pilot_positions(row.symbols);
        let probe = FskLevel {
            symbols: row.symbols,
            sps,
            ..FskLevel::new()
        };
        let (len, n, hop) = geometry(sps);
        let (lo, hi, pass) = band(first, last, sps);
        self.base_q = lo;
        let mut power = [0.0f32; MAX_FFT];
        // Two passes: count how many starts have each number of clear
        // pilots, then keep the best up to MAX_POS.
        let mut by_present = [0usize; PILOTS + 1];
        for pass_no in 0..2 {
            let mut threshold = MIN_PRESENT as usize;
            let mut room_at_threshold = MAX_POS;
            if pass_no == 1 {
                let mut total = 0;
                for p in (MIN_PRESENT as usize..=PILOTS).rev() {
                    if total + by_present[p] >= MAX_POS {
                        threshold = p;
                        room_at_threshold = MAX_POS - total;
                        break;
                    }
                    total += by_present[p];
                }
            }
            for m in 0..self.nmembers {
                let Some(slot) = slots.get(self.members[m]) else {
                    continue;
                };
                let seg = slot.samples();
                let starts = Workspace::starts(seg.len(), &probe);
                for start in (0..starts).step_by(POS_STRIDE) {
                    if pass_no == 1 && self.npos == MAX_POS {
                        break;
                    }
                    let mut present = 0u8;
                    let mut obs = [NO_TONE; PILOTS];
                    for (p, o) in obs.iter_mut().enumerate() {
                        let at = (start + STEPS * self.pilot_at[p] as usize) * hop;
                        if ws.fft().power(seg, at, len, n, &mut power) {
                            if let Some(q) = clear_tone(&power, n, lo, hi, pass, sps) {
                                *o = (q - lo).clamp(0, NO_TONE as i32 - 1) as u8;
                                present += 1;
                            }
                        }
                    }
                    if pass_no == 0 {
                        by_present[present as usize] += 1;
                        continue;
                    }
                    let keep = present as usize > threshold
                        || (present as usize == threshold && room_at_threshold > 0);
                    if present < MIN_PRESENT || !keep {
                        continue;
                    }
                    if present as usize == threshold {
                        room_at_threshold -= 1;
                    }
                    for (p, &o) in obs.iter().enumerate() {
                        self.observed[p][self.npos] = o;
                    }
                    self.present[self.npos] = present;
                    self.npos += 1;
                }
            }
        }
        self.phase = if self.npos > 0 {
            Phase::Scan
        } else {
            Phase::Idle
        };
        self.npos > 0
    }

    /// Do up to `budget` units of work (a unit is one table state, 256
    /// whitening states, or decoding the stored frames once).
    pub fn step(
        &mut self,
        slots: &[Slot],
        ws: &mut Workspace,
        seen: &mut Seen,
        budget: u32,
    ) -> Outcome {
        let mut left = budget.max(1);
        while left > 0 {
            match self.phase {
                Phase::Idle | Phase::Done => return Outcome::Idle,
                Phase::Scan => {
                    let take = left.min(65_536 - self.next);
                    for _ in 0..take {
                        let state = SEEDED_LOW_BYTE | (self.next << 8);
                        let s = self.score(state, seen);
                        if s > self.best {
                            self.best = s;
                            self.ntied = 0;
                            self.overflow = false;
                        }
                        if s == self.best {
                            if self.ntied < MAX_TIED {
                                self.tied[self.ntied] = state;
                                self.ntied += 1;
                            } else {
                                self.overflow = true;
                            }
                        }
                        self.next += 1;
                    }
                    left -= take;
                    if self.next == 65_536 {
                        let placed = self.best >= MIN_TABLE_PILOTS
                            && !self.overflow
                            && self.place_frames(slots, ws, seen);
                        if !placed {
                            if let Some(o) = self.next_level(slots, ws) {
                                return o;
                            }
                            continue;
                        }
                        self.next = 0;
                        self.nsigs = 0;
                        self.phase = Phase::Settle;
                    }
                }
                Phase::Settle => {
                    let t = self.next as usize;
                    left -= 1;
                    if t < self.ntied {
                        self.signatures(slots, ws, seen, t);
                        self.next += 1;
                        continue;
                    }
                    self.sigs[..self.nsigs].sort_unstable_by_key(|s| s.sig);
                    self.next = 0;
                    self.ncands = 0;
                    self.phase = Phase::White;
                }
                Phase::White => {
                    let take = left.min((65_536 - self.next).div_ceil(256));
                    for _ in 0..take {
                        let end = (self.next + 256).min(65_536);
                        while self.next < end {
                            self.try_white(SEEDED_LOW_BYTE | (self.next << 8));
                            self.next += 1;
                        }
                    }
                    left -= take;
                    if self.next == 65_536 {
                        self.keep_top_candidates();
                        self.next = 0;
                        self.nanswers = 0;
                        self.phase = Phase::Resolve;
                    }
                }
                Phase::Resolve => {
                    left -= 1;
                    let c = self.next as usize;
                    if c < self.ncands {
                        self.check_candidate(slots, ws, seen, c);
                        self.next += 1;
                        continue;
                    }
                    match self.decide() {
                        Some((t, w)) => {
                            self.phase = Phase::Done;
                            return Outcome::Found(t, w);
                        }
                        None => {
                            if let Some(o) = self.next_level(slots, ws) {
                                return o;
                            }
                        }
                    }
                }
            }
        }
        Outcome::Working
    }

    /// After a level fails: the next level, else give up.
    fn next_level(&mut self, slots: &[Slot], ws: &mut Workspace) -> Option<Outcome> {
        let mut level = self.level + 1;
        while level <= 3 {
            if self.begin_level(slots, level, ws) {
                return None;
            }
            level += 1;
        }
        self.phase = Phase::Idle;
        Some(Outcome::Failed)
    }

    /// Pilot agreement of one table state, at the best stored start.
    fn score(&mut self, state: u32, seen: &mut Seen) -> u8 {
        let level = self.level as usize;
        let mut rnd = Rnd::at(state);
        for row in &ROWS_500[..level - 1] {
            skip_row(&mut rnd, row, seen);
        }
        let row = &ROWS_500[level - 1];
        let Kind::Fsk {
            first, last, step, ..
        } = row.kind
        else {
            return 0;
        };
        permutation(&mut rnd, coded_bits(row) as usize, seen, None);
        permutation(&mut rnd, info_bits(row) as usize, seen, None);
        let bins = (last - first) as u32 + 1;
        let choices = if step > 1 {
            bins / step as u32 + 1
        } else {
            bins
        };
        let used = (row.symbols as usize - 1).min(MAX_SYM);
        for (i, h) in self.hops[..used].iter_mut().enumerate() {
            let odd = (step > 1 && i % 2 == 0) as u32;
            *h = (first as u32 + odd + step as u32 * rnd.draw(choices)) as u8;
        }
        let unit = (1u32 << row.bps) / 8;
        let mut want = [0u8; PILOTS];
        for (p, w) in want.iter_mut().enumerate() {
            let v = unit * rnd.draw(8);
            let h = (self.hops[self.pilot_at[p] as usize] as u32).saturating_sub(first as u32);
            let q = OVERSAMPLE as u32 * (first as u32 + (h + step as u32 * v) % bins);
            *w = (q as i32 - self.base_q).clamp(0, 254) as u8;
        }
        let mut best = 0u8;
        let npos = self.npos;
        for j in 0..npos {
            if self.present[j] <= best {
                continue;
            }
            let mut hits = 0u8;
            for (obs, &w) in self.observed.iter().zip(&want) {
                let o = obs[j];
                hits += (o != NO_TONE && o.abs_diff(w) <= PILOT_TOLERANCE) as u8;
            }
            best = best.max(hits);
        }
        best
    }

    /// Find frames in the stored stretches with the first tied state's
    /// tables (tied states share hops and pilots). False if fewer than two.
    fn place_frames(&mut self, slots: &[Slot], ws: &mut Workspace, seen: &mut Seen) -> bool {
        self.nframes = 0;
        if self.ntied == 0
            || !generate(
                &ROWS_500,
                self.level as usize,
                self.tied[0],
                seen,
                &mut self.lv,
            )
        {
            return false;
        }
        for m in 0..self.nmembers {
            let i = self.members[m];
            let Some(slot) = slots.get(i) else { continue };
            let mut out = [Candidate::default(); 1];
            let starts = Workspace::starts(slot.len, &self.lv);
            if ws.search(slot.samples(), &self.lv, 0, starts, &mut out) > 0 {
                self.frames[self.nframes] = (i, out[0]);
                self.nframes += 1;
            }
        }
        self.nframes >= 2
    }

    /// Decode every placed frame with tied state `t` (both bit orders) and
    /// keep each result's checksum signature.
    fn signatures(&mut self, slots: &[Slot], ws: &mut Workspace, seen: &mut Seen, t: usize) {
        if !generate(
            &ROWS_500,
            self.level as usize,
            self.tied[t],
            seen,
            &mut self.lv,
        ) {
            return;
        }
        let bytes = self.lv.frame_bytes();
        for f in 0..self.nframes {
            let (i, c) = self.frames[f];
            let Some(slot) = slots.get(i) else { continue };
            if !ws.read_tones(slot.samples(), &self.lv, c.start, c.offset) {
                continue;
            }
            for order in 0..2u8 {
                if !ws.decode_bits(&self.lv, order == 0) || self.nsigs == MAX_SIGS {
                    continue;
                }
                let mut b = [0u8; MAX_K / 8];
                pack(&ws.bits, &mut b[..bytes]);
                self.sigs[self.nsigs] = Sig {
                    sig: signature(&b[..bytes]),
                    tied: t as u8,
                    order,
                };
                self.nsigs += 1;
            }
        }
    }

    fn try_white(&mut self, w: u32) {
        let bytes = self.lv.frame_bytes();
        if bytes < 3 {
            return;
        }
        let mut wb = [0u8; MAX_K];
        whitening(w, &mut wb[..bytes * 8]);
        let mut b = [0u8; MAX_K / 8];
        pack(&wb, &mut b[..bytes]);
        let sw = signature(&b[..bytes]) ^ crc::crc16(&[0u8; MAX_K / 8][..bytes - 2]);
        let sigs = &self.sigs[..self.nsigs];
        let first = sigs.partition_point(|s| s.sig < sw);
        let mut i = first;
        while i < sigs.len() && sigs[i].sig == sw {
            let (t, o) = (sigs[i].tied, sigs[i].order);
            let count = sigs[first..]
                .iter()
                .take_while(|s| s.sig == sw)
                .filter(|s| s.tied == t && s.order == o)
                .count();
            let dup = sigs[first..i].iter().any(|s| s.tied == t && s.order == o);
            if count >= 2 && !dup && self.ncands < MAX_CANDS {
                self.cands[self.ncands] = Cand {
                    tied: t,
                    order: o,
                    count: count as u8,
                    white: w,
                };
                self.ncands += 1;
            }
            i += 1;
        }
    }

    /// For each (table state, bit order) keep only the whitening states that
    /// pass the most frames.
    fn keep_top_candidates(&mut self) {
        let mut kept = 0;
        for c in 0..self.ncands {
            let me = self.cands[c];
            let top = self.cands[..self.ncands]
                .iter()
                .filter(|x| x.tied == me.tied && x.order == me.order)
                .map(|x| x.count)
                .max()
                .unwrap_or(0);
            if me.count == top {
                self.cands[kept] = me;
                kept += 1;
            }
        }
        self.ncands = kept;
    }

    fn check_candidate(&mut self, slots: &[Slot], ws: &mut Workspace, seen: &mut Seen, c: usize) {
        let cand = self.cands[c];
        let state = self.tied[cand.tied as usize];
        if !generate(&ROWS_500, self.level as usize, state, seen, &mut self.lv) {
            return;
        }
        let mut white = [0u8; MAX_K];
        whitening(cand.white, &mut white[..self.lv.k as usize]);
        let mut tidy = 0u8;
        for f in 0..self.nframes {
            let (i, pos) = self.frames[f];
            let Some(slot) = slots.get(i) else { continue };
            if !ws.read_tones(slot.samples(), &self.lv, pos.start, pos.offset)
                || !ws.decode_bits(&self.lv, cand.order == 0)
            {
                continue;
            }
            if let Some(fr) = ws.frame(&self.lv, &white) {
                if crc::frame_ok(fr.as_slice()) && padding_tidy(fr.as_slice()) {
                    tidy += 1;
                }
            }
        }
        if self.nanswers < MAX_CANDS {
            self.answers[self.nanswers] = Answer {
                tidy,
                top: cand.count,
                state,
                white: cand.white,
            };
            self.nanswers += 1;
        }
    }

    /// vara-by-ear's rule: one answer leaves the most frames' padding empty
    /// (at least two); or several table states decode identically with one
    /// whitening state, and the one with the smallest seeding number is
    /// taken (they differ only in lower levels' tables).
    fn decide(&mut self) -> Option<(u32, u32)> {
        let a = &mut self.answers[..self.nanswers];
        a.sort_unstable_by(|x, y| y.cmp(x));
        let first = *a.first()?;
        if first.tidy < 2 {
            return None;
        }
        if a.len() == 1 || first.tidy > a[1].tidy {
            return Some((first.state, first.white));
        }
        let same = a
            .iter()
            .filter(|x| (x.tidy, x.top) == (first.tidy, first.top));
        if same.clone().any(|x| x.white != first.white) {
            return None;
        }
        let chosen = same.min_by_key(|x| smallest_seeding_number(x.state).unwrap_or(u32::MAX))?;
        Some((chosen.state, chosen.white))
    }
}

impl Default for Learner {
    fn default() -> Self {
        Self::new()
    }
}

/// Pack bits (one per byte, most significant first) into `out`.
pub fn pack(bits: &[u8], out: &mut [u8]) {
    for (i, o) in out.iter_mut().enumerate() {
        *o = 0;
        for b in 0..8 {
            *o = (*o << 1) | (bits.get(i * 8 + b).copied().unwrap_or(0) & 1);
        }
    }
}

/// CRC of all but the last two bytes, XOR the last two: equal for the
/// decoded bits and the whitening exactly when their XOR passes the
/// checksum (with the CRC of zeros folded into the whitening's side).
fn signature(b: &[u8]) -> u16 {
    let n = b.len().saturating_sub(2);
    crc::crc16(&b[..n])
        ^ u16::from_be_bytes([
            b.get(n).copied().unwrap_or(0),
            b.get(n + 1).copied().unwrap_or(0),
        ])
}

/// Quarter-bin range searched for a level's tones (vara-by-ear's: four bins
/// below, five above), and the half-width of the front end's passband in
/// quarter bins.
fn band(first: u8, last: u8, sps: u16) -> (i32, i32, i32) {
    let lo = OVERSAMPLE * (first as i32 - 4);
    let hi = OVERSAMPLE * (last as i32 + 5);
    (lo, hi, (sps as i32 * 2) / 5)
}

/// The quarter bin of a clear tone (eight times the band's median) in a
/// row, if there is one.
fn clear_tone(
    power: &[f32; MAX_FFT],
    n: usize,
    lo: i32,
    hi: i32,
    pass: i32,
    sps: u16,
) -> Option<i32> {
    let centre = 2 * sps as i32;
    let (lo, hi) = (lo.max(centre - pass), hi.min(centre + pass + 1));
    let mut vals = [0.0f32; MAX_FFT];
    let mut count = 0;
    let (mut arg, mut top) = (lo, -1.0f32);
    for q in lo..hi {
        let e = at_q(power, n, q);
        if count < MAX_FFT {
            vals[count] = e;
            count += 1;
        }
        if e > top {
            top = e;
            arg = q;
        }
    }
    let m = median(&mut vals[..count]);
    (count > 0 && top > 8.0 * m).then_some(arg)
}

/// The tuning offset (quarter bins, within +-`span`) that best explains a
/// histogram of heard tones (`hist[i]` counts quarter bin `base + i`): most
/// of them on the grid of bins `first..=last`, few outside the band.
pub fn offset_from_hist(hist: &[u16], base: i32, first: u8, last: u8, span: i32) -> i32 {
    let (q_first, q_last) = (OVERSAMPLE * first as i32, OVERSAMPLE * last as i32);
    let mut best: (i32, i32) = (i32::MIN, 0);
    for o in -span..=span {
        let mut score = 0i32;
        for (i, &c) in hist.iter().enumerate() {
            if c == 0 {
                continue;
            }
            let q = base + i as i32 - o;
            let on_grid = (q - q_first).rem_euclid(OVERSAMPLE);
            let in_band = q >= q_first - 1 && q <= q_last + 1;
            if in_band && (on_grid <= 1 || on_grid == OVERSAMPLE - 1) {
                score += c as i32;
            } else if !in_band {
                score -= 2 * c as i32;
            }
        }
        if score > best.0 || (score == best.0 && o.abs() < best.1.abs()) {
            best = (score, o);
        }
    }
    best.1
}
