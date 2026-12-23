//! The whole receiver: AM audio in (12 kHz), messages out.
//!
//! The pre-key is one steady tone and the bit sync `+` `*` is nearly one
//! steady tone too, so a clock loop has little to pull in on before the
//! block starts. Instead, while no block is being read, the sync is
//! looked for on all five sample phases of the bit (five [`Hunt`]s, one
//! decision each per bit); when one finds it, the next four samples are
//! waited for, the best phase (fewest bit errors, the middle one of a
//! tie) is taken, and the clock loop is set on it to follow the block.

use crate::block::{self, Framer, Hunt, Sync};
use crate::demod::{Demod, BAUD, RATE};
use crate::message::{self, Assembler, Message};

/// A multi-block message waiting this long for its next block is given
/// as incomplete (and resends are forgotten).
pub const QUIET_S: u32 = 30;

const PHASES: usize = (RATE / BAUD) as usize;

/// Counts for a quality display.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    pub framing: block::Stats,
    pub blocks: message::Stats,
}

pub struct Receiver {
    demod: Demod,
    hunts: [Hunt; PHASES],
    /// The sample phase (0..PHASES) of this sample.
    at: usize,
    /// Syncs found in the last few samples: (samples ago, the sync).
    found: [Option<Sync>; PHASES],
    /// Samples since the first of `found`.
    since: Option<usize>,
    framer: Framer,
    asm: Assembler,
    /// Samples since the last block.
    quiet: u32,
}

impl Default for Receiver {
    fn default() -> Self {
        Self::new()
    }
}

impl Receiver {
    pub fn new() -> Receiver {
        Receiver {
            demod: Demod::new(),
            hunts: [Hunt::new(); PHASES],
            at: 0,
            found: [None; PHASES],
            since: None,
            framer: Framer::new(),
            asm: Assembler::new(),
            quiet: 0,
        }
    }

    /// A receiver for `rate` Hz audio: only [`RATE`] (12000) is taken.
    pub fn with_rate(rate: u32) -> Option<Receiver> {
        (rate == RATE).then(Receiver::new)
    }

    /// Inside a block (sync seen, BCS not yet).
    pub fn in_block(&self) -> bool {
        self.framer.inside()
    }

    /// A multi-block message is waiting for its next block.
    pub fn building(&self) -> bool {
        self.asm.building()
    }

    pub fn stats(&self) -> Stats {
        Stats {
            framing: self.framer.stats(),
            blocks: self.asm.stats(),
        }
    }

    /// AM-detected audio in (12 kHz, signed 16-bit); each finished message
    /// to `out`.
    pub fn push(&mut self, x: &[i16], out: &mut dyn FnMut(&Message)) {
        for &s in x {
            self.sample(s, out);
        }
    }

    /// Give a multi-block message still being built (as incomplete).
    pub fn flush(&mut self, out: &mut dyn FnMut(&Message)) {
        self.asm.flush(out);
    }

    fn sample(&mut self, s: i16, out: &mut dyn FnMut(&Message)) {
        let d = self.demod.detect(s);
        let tone = self.demod.clock(d);
        let ph = self.at;
        self.at = (self.at + 1) % PHASES;
        self.quiet = self.quiet.saturating_add(1);
        if self.quiet == QUIET_S * RATE {
            self.asm.quiet(out);
        }
        if self.framer.inside() {
            if let Some(high) = tone {
                if let Some(b) = self.framer.push_tone(high) {
                    self.asm.block(b, out);
                    self.quiet = 0;
                }
            }
            return;
        }
        // Hunting on every phase.
        let hit = self.hunts.get_mut(ph).and_then(|h| h.push_tone(d > 0.0));
        let k = self.since.map_or(0, |n| n + 1);
        if let Some(slot) = self.found.get_mut(k) {
            *slot = hit;
        }
        if self.since.is_none() && hit.is_none() {
            return;
        }
        self.since = Some(k);
        if k + 1 < PHASES {
            return;
        }
        // The best of the last five samples: fewest errors, then the
        // middle of the run of equally good ones.
        let best = self
            .found
            .iter()
            .filter_map(|f| f.map(|s| s.errors))
            .min()
            .unwrap_or(0);
        let mut picks = [0usize; PHASES];
        let mut n = 0;
        for (i, f) in self.found.iter().enumerate() {
            if f.is_some_and(|s| s.errors == best) {
                if let Some(p) = picks.get_mut(n) {
                    *p = i;
                    n += 1;
                }
            }
        }
        let pick = picks.get(n.saturating_sub(1) / 2).copied().unwrap_or(0);
        let sync = self.found.get(pick).copied().flatten();
        self.found = [None; PHASES];
        self.since = None;
        for h in self.hunts.iter_mut() {
            h.reset();
        }
        if let Some(sync) = sync {
            // The picked phase found its sync `pick` samples after the
            // first; its next decision is a bit (PHASES samples) later,
            // `pick + 1` samples from now.
            self.demod.align((pick + 1) as u32);
            self.framer.start(sync);
        }
    }
}
