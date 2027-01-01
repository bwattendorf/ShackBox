//! The whole 2G ALE receive chain: audio in, heard stations out.
//!
//! [`crate::demod`] turns audio into tribit tone values; a sliding 49-symbol
//! window is word-synchronised by the triple-redundancy vote (at the right
//! word phase the three copies agree, so the split count is near zero), then
//! Golay-decoded ([`crate::code`]) and parsed ([`crate::frame`]). Receive
//! only; nothing here transmits.

use crate::code::{self, TONES};
use crate::demod::{Demod, Sym};
use crate::frame::{Assembler, Heard};
use crate::golay::Decoder;
use crate::word::Word;

/// Most vote splits allowed before a window is even Golay-decoded. A clean
/// signal at the right phase has 0; a wrong phase has about 37; noise alone
/// sits high, so Golay runs only near a real word boundary.
const SPLIT_GATE: u8 = 10;

/// Symbols that must pass between two accepted words (a word is 49 symbols;
/// this stops a single reception being counted twice).
const MIN_GAP: u64 = 44;

/// After the best-aligned window of a word has been seen, wait this many
/// symbols with nothing better before committing it. A word's gate passes
/// for several symbols either side of the true boundary; the true boundary
/// has the fewest vote splits, so the receiver keeps the lowest-split
/// candidate and commits once it has settled.
const SETTLE: u64 = 12;

/// A candidate word alignment the receiver is still improving on.
#[derive(Clone, Copy)]
struct Pend {
    sym_n: u64,
    splits: u8,
    gerr: u8,
    word24: u32,
    quality: u8,
}

struct Core {
    dec: Decoder,
    ring: [u8; TONES],
    conf: [u16; TONES],
    filled: usize,
    widx: usize,
    l: u64,
    rate: u32,
    samples: u64,
    sym_n: u64,
    asm: Assembler,
    words_ok: u32,
    windows_gated: u32,
    last_word: Option<Word>,
    idle: u64,
    pend: Option<Pend>,
    last_commit: Option<u64>,
}

/// Symbols of no accepted word after which an open address section is
/// flushed (the transmission has ended); longer than one word (49).
const FLUSH_IDLE: u64 = 60;

impl Core {
    fn on_symbol(&mut self, s: Sym) {
        self.samples += self.l;
        self.sym_n += 1;
        self.ring[self.widx] = s.tone;
        self.conf[self.widx] = s.conf as u16;
        self.widx = if self.widx + 1 == TONES {
            0
        } else {
            self.widx + 1
        };
        if self.filled < TONES {
            self.filled += 1;
            return;
        }
        self.idle += 1;
        if self.idle == FLUSH_IDLE {
            self.asm.flush((self.samples / self.rate as u64) as u32);
        }
        // A settled pending word (nothing better arrived in SETTLE symbols)
        // is committed.
        if let Some(p) = self.pend {
            if self.sym_n.wrapping_sub(p.sym_n) > SETTLE {
                self.commit(p);
                self.pend = None;
            }
        }
        // Oldest-first window matching the transmit order.
        let mut win = [0u8; TONES];
        let mut cavg: u32 = 0;
        for (i, w) in win.iter_mut().enumerate() {
            let p = (self.widx + i) % TONES;
            *w = self.ring[p];
            cavg += self.conf[p] as u32;
        }
        let (word49, splits) = code::vote(&win);
        if splits > SPLIT_GATE {
            return;
        }
        self.windows_gated += 1;
        let Some((word24, gerr)) = code::decode_voted(&word49, &self.dec) else {
            return;
        };
        if !Word::from_bits(word24).plausible() {
            return;
        }
        // Keep the lowest-split (then lowest-error) alignment as the word's
        // true boundary; a worse neighbour is ignored.
        let base = (cavg / TONES as u32 / 8) as u8; // 0..=31
        let penalty = (gerr as u32) * 2 + (splits as u32);
        let quality = base.saturating_sub(penalty.min(255) as u8).max(1);
        let cand = Pend {
            sym_n: self.sym_n,
            splits,
            gerr,
            word24,
            quality,
        };
        match self.pend {
            None => self.pend = Some(cand),
            Some(p) => {
                if (cand.splits, cand.gerr) < (p.splits, p.gerr) {
                    self.pend = Some(cand);
                }
            }
        }
    }

    /// Commit a chosen word to the frame assembler, respecting the minimum
    /// spacing between words (a reception is not counted twice).
    fn commit(&mut self, p: Pend) {
        if let Some(prev) = self.last_commit {
            if p.sym_n.wrapping_sub(prev) < MIN_GAP {
                return;
            }
        }
        self.last_commit = Some(p.sym_n);
        self.idle = 0;
        self.words_ok = self.words_ok.saturating_add(1);
        let w = Word::from_bits(p.word24);
        self.last_word = Some(w);
        let seconds = (self.samples / self.rate as u64) as u32;
        self.asm.push(&w, p.quality, seconds);
    }
}

pub struct Receiver {
    demod: Demod,
    core: Core,
}

impl Receiver {
    /// A receiver for `rate` Hz (a multiple of 125, 24..=192 samples a
    /// symbol: 8000, 12000, 16000 or 24000 all work). `None` otherwise.
    pub fn new(rate: u32) -> Option<Receiver> {
        let demod = Demod::new(rate)?;
        let l = (rate / 125) as u64;
        Some(Receiver {
            demod,
            core: Core {
                dec: Decoder::new(),
                ring: [0; TONES],
                conf: [0; TONES],
                filled: 0,
                widx: 0,
                l,
                rate,
                samples: 0,
                sym_n: 0,
                pend: None,
                last_commit: None,
                asm: Assembler::new(),
                words_ok: 0,
                windows_gated: 0,
                last_word: None,
                idle: 0,
            },
        })
    }

    /// Start over: the demodulator, the sync and the heard list are cleared.
    pub fn reset(&mut self) {
        self.demod.reset();
        let rate = self.core.rate;
        self.core.ring = [0; TONES];
        self.core.conf = [0; TONES];
        self.core.filled = 0;
        self.core.widx = 0;
        self.core.samples = 0;
        self.core.sym_n = 0;
        self.core.pend = None;
        self.core.last_commit = None;
        self.core.asm.reset();
        self.core.words_ok = 0;
        self.core.windows_gated = 0;
        self.core.last_word = None;
        self.core.idle = 0;
        self.core.rate = rate;
    }

    /// Flush any open address section (end of a transmission). Done
    /// automatically after the signal goes idle; call it to force the last
    /// section out now.
    pub fn flush(&mut self) {
        self.core
            .asm
            .flush((self.core.samples / self.core.rate as u64) as u32);
    }

    /// Push audio samples (signed 16-bit mono at the receiver's rate).
    pub fn push(&mut self, x: &[i16]) {
        let Receiver { demod, core } = self;
        demod.push(x, &mut |s| core.on_symbol(s));
    }

    /// The heard-stations list.
    pub fn heard(&self) -> &[Heard] {
        self.core.asm.heard()
    }

    /// Words decoded (Golay-valid) since the last reset.
    pub fn words(&self) -> u32 {
        self.core.words_ok
    }

    /// Soundings seen.
    pub fn soundings(&self) -> u32 {
        self.core.asm.soundings
    }

    /// Address sections committed.
    pub fn sections(&self) -> u32 {
        self.core.asm.sections
    }

    /// The most recently decoded word, if any.
    pub fn last_word(&self) -> Option<Word> {
        self.core.last_word
    }

    /// Seconds of audio processed.
    pub fn seconds(&self) -> u32 {
        (self.core.samples / self.core.rate as u64) as u32
    }
}
