//! The streaming receiver: 12 kHz audio in, bursts, decoded frames and
//! learned seeds out. Receive only.
//!
//! 1. [`crate::dsp`] turns the audio into 750 Hz complex baseband, kept in
//!    a ring of about 8 s.
//! 2. A detector looks at every quarter of a level-1 symbol: is one tone
//!    clearly above the rest of the 500 Hz band, and above what is always in
//!    its bin (a steady carrier is not a hopping signal)? A run of such
//!    moments, the tone hopping over many bins, is a tone-shift burst. Each
//!    burst is reported ([`Event::Burst`]) whether or not anything can be
//!    decoded: this is the detect-only output.
//! 3. When a burst starts, the 7 s of audio from 1 s before it are copied
//!    into one of four slots (a frame lasts 3.9 to 5.3 s) once they have
//!    arrived, if enough of them held a hopping tone. Real signals fade and
//!    share the band, so the burst's edges are not trusted: every frame
//!    start inside the slot is searched, as vara-by-ear searches the whole
//!    recording.
//! 4. [`Receiver::work`] (call it from a low-priority task) either decodes
//!    queued slots, when the seeds are known, or advances the seed search on
//!    the slots kept for it ([`crate::seeds`]). When the seeds are found,
//!    the kept slots are decoded too.
//!
//! The seeds can be saved and given back ([`Receiver::seeds`],
//! [`Receiver::set_seeds`]) so that a restart does not search again.

use crate::dsp::FrontEnd;
use crate::format::{CALLSIGN_ROW, PILOTS, ROWS_500};
use crate::fsk::{
    geometry, median, tune_span, Candidate, Cplx, FrameBytes, Workspace, BB_RATE, MAX_FFT,
};
use crate::seeds::{offset_from_hist, Learner, Outcome, Phase, Slot, Use, SLOTS, SLOT_LEN};
use crate::tables::{generate, whitening, FskLevel, Seen, MAX_K};

/// Baseband samples kept (8.2 s).
pub const RING: usize = 6144;
/// Detector window: one level-1 symbol.
const DET_LEN: usize = 32;
const DET_FFT: usize = 128;
/// Detector step: a quarter symbol.
const DET_HOP: u64 = 8;
/// Detector band, quarter bins either side of 1500 Hz (+-299 Hz).
const DET_PASS: i32 = 51;
const DET_BINS: usize = (2 * DET_PASS + 1) as usize;
const DET_CENTRE: i32 = 256;
/// Weight of each new row in a detector bin's slow average (about 2.7 s).
const FLOOR_ALPHA: f32 = 1.0 / 256.0;
/// A row is clear when its strongest tone, less its bin's slow average,
/// is this many times the band's median.
const CLEAR_RATIO: f32 = 6.5;
/// Rows the detector learns the band's floor before judging (0.34 s).
const WARM_ROWS: u32 = 32;
/// The detector's sliding window is the last 16 rows (a u16 of flags); this
/// many must be clear to start a burst, and at most `DET_OFF` to end one.
const DET_ON: u32 = 10;
const DET_OFF: u32 = 4;
/// Audio kept before a burst's start (0.3 s) and after its end (0.9 s: a
/// frame's last symbols are often lost in the noise and end it early).
const LEAD: u64 = 225;
const TAIL: u64 = 675;
/// A burst that goes on longer than a slot (a busy band, or frames back to
/// back) is kept a slot at a time, the next slot this much later (2.5 s).
const LONG_STEP: u64 = 1875;
/// Shortest stretch worth keeping (the callsign frame, 3.9 s).
const SHORTEST: u64 = 2944;
/// Share of a slot's rows that must be clear (percent) for it to be kept.
const MIN_ACTIVE_PERCENT: u32 = 35;
/// Distinct tone bins a burst must use to count as tone shift.
pub const MIN_TONES: u8 = 6;
const EVENTS: usize = 16;
/// The levels this receiver decodes: rows 1, 2, 3 and 15 of the 500 Hz table.
pub const LEVELS: [u8; 4] = [1, 2, 3, CALLSIGN_ROW as u8];
/// An empty event slot (all zero bytes, as the rest of the receiver).
const NO_EVENT: Event = Event::Burst(Burst {
    at: 0,
    samples: 0,
    offset_dhz: 0,
    tones: 0,
    guess: Guess::Level1,
});
/// Frames remembered to drop the same frame found again in an overlapping slot.
const RECENT: usize = 8;

/// What a burst's length suggests.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Guess {
    /// About 5.3 s: a level-1 frame.
    Level1,
    /// About 4.85 s: a level-2 or level-3 frame.
    Level2or3,
    /// About 3.9 s: the callsign frame after a CQ.
    Callsign,
    /// About 1.3 s: possibly a control frame (not decoded here).
    Control,
    Unknown,
}

impl Guess {
    fn from_ms(ms: u32) -> Self {
        match ms {
            5100..=5700 => Guess::Level1,
            4550..=5099 => Guess::Level2or3,
            3700..=4300 => Guess::Callsign,
            1100..=1600 => Guess::Control,
            _ => Guess::Unknown,
        }
    }
}

/// A tone-shift burst heard (detect only: nothing decoded yet).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Burst {
    /// Start, baseband samples (750 a second) since the receiver started.
    pub at: u64,
    /// Length, baseband samples.
    pub samples: u32,
    /// Tuning offset of the signal from 1500 Hz, tenths of a hertz.
    pub offset_dhz: i16,
    /// Distinct tone bins it used.
    pub tones: u8,
    pub guess: Guess,
}

/// A frame decoded.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Decoded {
    /// Start, baseband samples since the receiver started.
    pub at: u64,
    /// Row of the 500 Hz table (1, 2, 3, or 15 for a callsign frame).
    pub level: u8,
    pub offset_dhz: i16,
    /// Pilots that lined up (of 24).
    pub pilots: u8,
    /// The checksum passed. False only for a callsign frame that re-encodes
    /// to exactly what was received but fails the usual checksum rule.
    pub checksum_ok: bool,
    pub frame: FrameBytes,
}

/// What the receiver has to say.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u8)]
pub enum Event {
    Burst(Burst),
    Frame(Decoded),
    /// The seeds were learned: (table state, whitening state).
    Seeds(u32, u32),
    /// A seed search on the stored audio failed (more will be tried).
    SearchFailed,
}

/// Counters for the screen and for tests.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    pub bursts: u32,
    /// Stretches of audio kept for decoding or learning.
    pub kept: u32,
    pub frames: u32,
    /// Stretches that could not be kept (all slots busy) or were overwritten.
    pub dropped: u32,
    /// Kept stretches that decoded to nothing.
    pub undecoded: u32,
    /// Events lost because nobody read them.
    pub events_lost: u32,
}

/// What the detector saw since a burst's slot began.
#[derive(Clone, Copy, Debug, Default)]
struct Window {
    /// First baseband sample the next slot of this burst would keep.
    from: u64,
    rows: u32,
    clear: u32,
    /// Tone bins (one bit each) held for two rows.
    tones: u32,
}

/// The receiver (about 245 kB: put it in static memory).
///
/// All zero bytes are a valid receiver, the same as [`Self::new`] (its
/// enums are `repr(u8)` with a zero first variant, and it holds no
/// references or `Option`s), so it can be made in place in zeroed memory.
/// It readies itself on first use.
pub struct Receiver {
    ready: bool,
    front: FrontEnd,
    ring: [Cplx; RING],
    written: u64,
    // Detector
    window: [Cplx; DET_LEN],
    row: [f32; MAX_FFT],
    vals: [f32; MAX_FFT],
    floor: [f32; DET_BINS],
    det_rows: u32,
    /// Tone bin of the last clear row, plus one (0: the row was not clear).
    last_bin: u8,
    clear_bits: u16,
    active: bool,
    start: u64,
    last_clear: u64,
    hist: [u16; DET_BINS],
    win: Window,
    /// End of the last stretch kept (so a burst's end is not kept twice).
    kept_to: u64,
    /// A burst ended: keep the stretch up to here once it has arrived
    /// (0: none).
    due: u64,
    // Frames
    slots: [Slot; SLOTS],
    seq: u32,
    ws: Workspace,
    seen: Seen,
    learner: Learner,
    has_seeds: bool,
    table_seed: u32,
    white_seed: u32,
    levels: [FskLevel; 4],
    white: [u8; MAX_K],
    /// Recent frames: (start + 1, level); 0 is empty.
    recent: [(u64, u8); RECENT],
    recent_at: usize,
    events: [Event; EVENTS],
    ev_head: usize,
    ev_len: usize,
    stats: Stats,
}

impl Receiver {
    /// All zeros, for static placement; [`Self::reset`] before use.
    pub const fn new() -> Self {
        Receiver {
            ready: false,
            front: FrontEnd::zeroed(),
            ring: [[0; 2]; RING],
            written: 0,
            window: [[0; 2]; DET_LEN],
            row: [0.0; MAX_FFT],
            vals: [0.0; MAX_FFT],
            floor: [0.0; DET_BINS],
            det_rows: 0,
            last_bin: 0,
            clear_bits: 0,
            active: false,
            start: 0,
            last_clear: 0,
            hist: [0; DET_BINS],
            win: Window {
                from: 0,
                rows: 0,
                clear: 0,
                tones: 0,
            },
            kept_to: 0,
            due: 0,
            slots: [Slot::new(), Slot::new(), Slot::new(), Slot::new()],
            seq: 0,
            ws: Workspace::zeroed(),
            seen: Seen::new(),
            learner: Learner::new(),
            has_seeds: false,
            table_seed: 0,
            white_seed: 0,
            levels: [
                FskLevel::new(),
                FskLevel::new(),
                FskLevel::new(),
                FskLevel::new(),
            ],
            white: [0; MAX_K],
            recent: [(0, 0); RECENT],
            recent_at: 0,
            events: [NO_EVENT; EVENTS],
            ev_head: 0,
            ev_len: 0,
            stats: Stats {
                bursts: 0,
                kept: 0,
                frames: 0,
                dropped: 0,
                undecoded: 0,
                events_lost: 0,
            },
        }
    }

    /// Start afresh: forget the audio, the bursts and the events, keep the
    /// seeds if known.
    pub fn reset(&mut self) {
        if !self.ready {
            self.front.init();
            self.ws.init();
            self.ready = true;
        }
        self.front.reset();
        self.written = 0;
        self.clear_bits = 0;
        self.active = false;
        self.hist.fill(0);
        self.floor.fill(0.0);
        self.det_rows = 0;
        self.win = Window::default();
        self.kept_to = 0;
        self.due = 0;
        for s in self.slots.iter_mut() {
            s.usage = Use::Free;
            s.tried = false;
        }
        self.learner = Learner::new();
        self.recent = [(0, 0); RECENT];
        self.events = [NO_EVENT; EVENTS];
        self.ev_head = 0;
        self.ev_len = 0;
        self.stats = Stats::default();
    }

    /// The learned or given seeds: (table state, whitening state).
    pub fn seeds(&self) -> Option<(u32, u32)> {
        self.has_seeds.then_some((self.table_seed, self.white_seed))
    }

    /// Use these seeds (from an earlier run). False, and nothing changed, if
    /// they cannot be seeded states.
    pub fn set_seeds(&mut self, table: u32, white: u32) -> bool {
        let low = crate::format::SEEDED_LOW_BYTE;
        if table & !0xFF_FFFF != 0
            || white & !0xFF_FFFF != 0
            || table & 0xFF != low
            || white & 0xFF != low
        {
            return false;
        }
        for (i, &n) in LEVELS.iter().enumerate() {
            if !generate(
                &ROWS_500,
                n as usize,
                table,
                &mut self.seen,
                &mut self.levels[i],
            ) {
                return false;
            }
        }
        whitening(white, &mut self.white);
        (self.has_seeds, self.table_seed, self.white_seed) = (true, table, white);
        self.learner = Learner::new();
        for s in self.slots.iter_mut() {
            if s.usage == Use::Held {
                s.usage = Use::Queued;
            }
        }
        true
    }

    /// Forget the seeds (to learn them again, say after a VARA update).
    pub fn forget_seeds(&mut self) {
        self.has_seeds = false;
        self.learner = Learner::new();
    }

    pub fn stats(&self) -> Stats {
        self.stats
    }

    /// The seed search's phase, level, progress (0 to 1000) and best pilot
    /// agreement so far (of 24).
    pub fn search_state(&self) -> (Phase, u8, u16, u8) {
        (
            self.learner.phase(),
            self.learner.level(),
            self.learner.progress(),
            self.learner.best_pilots(),
        )
    }

    /// Next event, oldest first.
    pub fn next_event(&mut self) -> Option<Event> {
        if self.ev_len == 0 {
            return None;
        }
        let e = self.events[self.ev_head];
        self.ev_head = (self.ev_head + 1) % EVENTS;
        self.ev_len -= 1;
        Some(e)
    }

    fn emit(&mut self, e: Event) {
        if self.ev_len == EVENTS {
            // Drop the oldest.
            self.ev_head = (self.ev_head + 1) % EVENTS;
            self.ev_len -= 1;
            self.stats.events_lost += 1;
        }
        let at = (self.ev_head + self.ev_len) % EVENTS;
        self.events[at] = e;
        self.ev_len += 1;
    }

    /// Baseband samples taken since [`Self::reset`].
    pub fn baseband_samples(&self) -> u64 {
        self.written
    }

    /// 12 kHz signed 16-bit audio in (any chunk size). Cheap: detection and
    /// copying only; decoding and the seed search are in [`Self::work`].
    pub fn push(&mut self, audio: &[i16]) {
        if !self.ready {
            self.reset();
        }
        for &x in audio {
            if let Some(c) = self.front.push(x) {
                self.ring[(self.written % RING as u64) as usize] = c;
                self.written += 1;
                if self.written.is_multiple_of(DET_HOP) && self.written >= DET_LEN as u64 {
                    self.detect();
                }
                if self.due != 0 && self.written >= self.due {
                    self.keep_due();
                }
            }
        }
    }

    fn detect(&mut self) {
        for (i, w) in self.window.iter_mut().enumerate() {
            let n = self.written - DET_LEN as u64 + i as u64;
            *w = self.ring[(n % RING as u64) as usize];
        }
        if !self
            .ws
            .fft()
            .power(&self.window, 0, DET_LEN, DET_FFT, &mut self.row)
        {
            return;
        }
        let (mut arg, mut top) = (0i32, -1.0f32);
        let mut count = 0;
        for q in -DET_PASS..=DET_PASS {
            let e = self.row[(DET_CENTRE + q).rem_euclid(DET_FFT as i32) as usize];
            self.vals[count] = e;
            // A running mean at first, then a slow average.
            let alpha = FLOOR_ALPHA.max(1.0 / (self.det_rows + 1) as f32);
            let f = &mut self.floor[count];
            let above = e - *f;
            *f += alpha * (e - *f);
            count += 1;
            if above > top {
                top = above;
                arg = q;
            }
        }
        self.det_rows = self.det_rows.saturating_add(1);
        let warm = self.det_rows > WARM_ROWS;
        let clear = warm && top > CLEAR_RATIO * median(&mut self.vals[..count]) && top > 0.0;
        let bin = ((arg + DET_CENTRE + 2) / 4) as u32 % 32;
        // A tone counts when it holds for two rows (half a level-1 symbol):
        // noise is clear now and then, but not twice in one bin.
        let held = clear && self.last_bin == bin as u8 + 1;
        self.last_bin = if clear { bin as u8 + 1 } else { 0 };
        self.clear_bits = (self.clear_bits << 1) | clear as u16;
        let n = self.clear_bits.count_ones();
        if !self.active {
            if n < DET_ON {
                return;
            }
            self.active = true;
            let oldest = 15 - self.clear_bits.leading_zeros() as u64;
            self.start = self
                .written
                .saturating_sub(oldest * DET_HOP + DET_LEN as u64);
            self.hist.fill(0);
            // The last burst's tail is cut short by this one.
            self.keep_due();
            let oldest_kept = self.written.saturating_sub(RING as u64 - 1);
            self.win = Window {
                from: self.start.saturating_sub(LEAD).max(oldest_kept),
                ..Window::default()
            };
        }
        self.win.rows += 1;
        self.win.clear += clear as u32;
        if held {
            self.win.tones |= 1 << bin;
        }
        if clear {
            self.last_clear = self.written;
            if let Some(h) = self.hist.get_mut((arg + DET_PASS) as usize) {
                *h = h.saturating_add(1);
            }
        }
        if n <= DET_OFF {
            self.active = false;
            self.clear_bits = 0;
            self.close_burst();
        } else if self.written >= self.win.from + SLOT_LEN as u64 {
            // Still going after a slot's worth: keep that much, go on.
            let to = self.written;
            self.keep_window(to.saturating_sub(SLOT_LEN as u64), to);
            self.win = Window {
                from: self.win.from + LONG_STEP,
                ..Window::default()
            };
        }
    }

    /// Keep `from..to` if the detector found it busy with a hopping tone.
    fn keep_window(&mut self, from: u64, to: u64) {
        let w = self.win;
        let busy = w.rows > 0 && w.clear * 100 >= w.rows * MIN_ACTIVE_PERCENT;
        let fresh = to >= self.kept_to + LEAD;
        if busy && fresh && w.tones.count_ones() >= MIN_TONES as u32 && to >= from + SHORTEST {
            self.keep(from, to);
            self.kept_to = to;
        }
    }

    /// End a burst still under way now (say when the audio stops) and
    /// keep it; [`Self::work`] then decodes it.
    pub fn flush(&mut self) {
        if self.active {
            self.active = false;
            self.clear_bits = 0;
            self.close_burst();
        }
        self.keep_due();
    }

    fn close_burst(&mut self) {
        let (start, end) = (self.start, self.last_clear.max(self.start));
        let samples = (end - start) as u32;
        let ms = (samples as u64 * 1000 / BB_RATE as u64) as u32;
        let mut bins = [false; 32];
        for (i, &c) in self.hist.iter().enumerate() {
            if c > 0 {
                let b = ((i as i32 - DET_PASS + DET_CENTRE + 2) / 4) as usize % bins.len();
                bins[b] = true;
            }
        }
        let tones = bins.iter().filter(|&&b| b).count() as u8;
        let offset_q = offset_from_hist(&self.hist, DET_CENTRE - DET_PASS, 54, 74, tune_span(128));
        let offset_dhz = (offset_q * 7500 / 128) as i16;
        self.stats.bursts += 1;
        self.emit(Event::Burst(Burst {
            at: start,
            samples,
            offset_dhz,
            tones,
            guess: Guess::from_ms(ms),
        }));
        self.due = end + TAIL;
    }

    /// Keep the last slot's worth of a burst that has ended, up to its tail
    /// or now if sooner: a data frame that follows a control frame in one
    /// burst is at the end.
    fn keep_due(&mut self) {
        if self.due == 0 {
            return;
        }
        let to = core::mem::take(&mut self.due).min(self.written);
        let oldest_kept = self.written.saturating_sub(RING as u64 - 1);
        let from = to.saturating_sub(SLOT_LEN as u64).max(oldest_kept);
        self.keep_window(from, to);
    }

    /// Copy a stretch of the ring into a slot.
    fn keep(&mut self, from: u64, to: u64) {
        let Some(i) = self.free_slot() else {
            self.stats.dropped += 1;
            return;
        };
        let oldest = self.written.saturating_sub(RING as u64 - 1);
        let from = from.max(oldest);
        let len = (to.min(self.written).saturating_sub(from) as usize).min(SLOT_LEN);
        let seq = self.seq;
        self.seq = self.seq.wrapping_add(1);
        let learning = !self.has_seeds;
        let s = &mut self.slots[i];
        for (k, a) in s.audio[..len].iter_mut().enumerate() {
            *a = self.ring[((from + k as u64) % RING as u64) as usize];
        }
        s.len = len;
        s.at = from;
        s.usage = if learning { Use::Held } else { Use::Queued };
        s.tried = false;
        s.seq = seq;
        self.stats.kept += 1;
        if learning {
            // New audio: a search that failed may now succeed with all of it.
            for o in self.slots.iter_mut() {
                o.tried = false;
            }
        }
    }

    /// A free slot, else the oldest one the seed search is not using.
    fn free_slot(&mut self) -> Option<usize> {
        if let Some(i) = self.slots.iter().position(|s| s.usage == Use::Free) {
            return Some(i);
        }
        let busy =
            |i: usize| self.learner.phase() != Phase::Idle && self.learner.members().contains(&i);
        let victim = (0..SLOTS)
            .filter(|&i| !busy(i))
            .max_by_key(|&i| self.seq.wrapping_sub(self.slots[i].seq));
        if victim.is_some() {
            self.stats.dropped += 1;
        }
        victim
    }

    /// Do up to `budget` units of decoding or seed search. Returns true if
    /// there is more to do.
    pub fn work(&mut self, budget: u32) -> bool {
        if !self.ready {
            self.reset();
        }
        if self.has_seeds {
            let next = (0..SLOTS)
                .filter(|&i| self.slots[i].usage == Use::Queued)
                .max_by_key(|&i| self.seq.wrapping_sub(self.slots[i].seq));
            if let Some(i) = next {
                self.decode_slot(i);
                self.slots[i].usage = Use::Free;
            }
            return self.slots.iter().any(|s| s.usage == Use::Queued);
        }
        if self.learner.phase() == Phase::Idle && !self.learner.start(&self.slots, &mut self.ws) {
            return false;
        }
        match self
            .learner
            .step(&self.slots, &mut self.ws, &mut self.seen, budget)
        {
            Outcome::Found(t, w) => {
                self.emit(Event::Seeds(t, w));
                self.set_seeds(t, w);
                true
            }
            Outcome::Failed => {
                for &i in self.learner.members() {
                    if let Some(s) = self.slots.get_mut(i) {
                        s.tried = true;
                    }
                }
                // Audio kept while the search ran: try again with all of it.
                let members = self.learner.members();
                if self
                    .slots
                    .iter()
                    .enumerate()
                    .any(|(i, s)| s.usage == Use::Held && !members.contains(&i))
                {
                    for s in self.slots.iter_mut() {
                        s.tried = false;
                    }
                }
                self.emit(Event::SearchFailed);
                true
            }
            Outcome::Working => true,
            Outcome::Idle => false,
        }
    }

    /// Decode every frame of every level in a slot.
    fn decode_slot(&mut self, i: usize) {
        let mut found = 0;
        // Spans (baseband samples) already decoded in this slot.
        let mut taken = [(0u64, 0u64); 6];
        let mut ntaken = 0;
        for li in 0..LEVELS.len() {
            let mut cands = [Candidate::default(); 6];
            let n = {
                let slot = &self.slots[i];
                let lv = &self.levels[li];
                let starts = Workspace::starts(slot.len, lv);
                self.ws.search(slot.samples(), lv, 0, starts, &mut cands)
            };
            for c in &cands[..n] {
                let Some(d) = self.try_candidate(i, li, c) else {
                    continue;
                };
                let (_, _, hop) = geometry(self.levels[li].sps);
                let span = (self.levels[li].used_symbols() * hop * 8) as u64;
                let (a, b) = (d.at, d.at + span);
                if taken[..ntaken].iter().any(|&(x, y)| a < y && x < b) {
                    continue;
                }
                if ntaken < taken.len() {
                    taken[ntaken] = (a, b);
                    ntaken += 1;
                }
                found += 1;
                if self.is_new(d.at, d.level) {
                    self.stats.frames += 1;
                    self.emit(Event::Frame(d));
                }
            }
        }
        if found == 0 {
            self.stats.undecoded += 1;
        }
    }

    /// Not the same frame as one already reported (overlapping slots).
    fn is_new(&mut self, at: u64, level: u8) -> bool {
        if self
            .recent
            .iter()
            .any(|&(t, l)| l == level && t != 0 && t.abs_diff(at + 1) < 32)
        {
            return false;
        }
        self.recent[self.recent_at] = (at + 1, level);
        self.recent_at = (self.recent_at + 1) % RECENT;
        true
    }

    fn try_candidate(&mut self, i: usize, li: usize, c: &Candidate) -> Option<Decoded> {
        let slot = &self.slots[i];
        let lv = &self.levels[li];
        let exact = lv.number as usize == CALLSIGN_ROW;
        let (frame, ok) = self
            .ws
            .decode_at(slot.samples(), lv, c, &self.white, exact)?;
        let (_, _, hop) = geometry(lv.sps);
        Some(Decoded {
            at: slot.at + (c.start * hop) as u64,
            level: lv.number,
            offset_dhz: (c.offset * 7500 / lv.sps as i32) as i16,
            pilots: c.hits.min(PILOTS as u8),
            checksum_ok: ok,
            frame,
        })
    }
}

impl Default for Receiver {
    fn default() -> Self {
        Self::new()
    }
}
