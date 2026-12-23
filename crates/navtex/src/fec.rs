//! Mode B (FEC) reception, M.476-5 Annex 1 § 3.2: bits to signals.
//!
//! The sender emits each character twice: first in the DX position, then,
//! after four other characters (280 ms later), again in the RX position
//! (§ 3.2.1.1). DX and RX positions alternate, so the RX copy of the
//! character sent in DX slot `2k` is in slot `2k + 5`, right after the DX
//! slot of character `k + 2`.
//!
//! Phasing (§ 3.2.1.2, § 3.2.5.2): the sender starts with phasing signal 2
//! (signal repetition) in every DX position and phasing signal 1 (alpha) in
//! every RX position. The receiver leaves stand-by on "phasing signal 1 -
//! phasing signal 2" or "2 - 1" followed by one more in the right place:
//! here, three 7-bit signals in a row reading alpha, rep, alpha or rep,
//! alpha, rep. That fixes the character boundaries and which slots are DX.
//!
//! Both copies are checked (§ 3.2.4.1): an unmutilated DX or RX copy is
//! taken (when both are good but differ, the one received more strongly),
//! and an error is given when both are mutilated.
//!
//! End: two alphas in a row in DX positions (the end of emission signal,
//! three alphas in DX, § 3.2.7.2 / 3.2.7.3) return to stand-by once the
//! RX copy still due after them (210 ms on) has been read, as does
//! a run of mutilated characters (§ 3.2.5.6: here 10 of the last 20).
//!
//! Also (not in the standard, which phases only on phasing signals): a
//! "late entry", for a receiver started or faded in during a message. In
//! stand-by, if at least ten of the last twelve 7-bit groups at some
//! alignment are good signals and at least three DX/RX pairs among them
//! agree (pairs of traffic signals), it falls in step there.
//!
//! Polarity: a signal received with B and Y swapped has three B in every
//! group, so it never passes the 4B/3Y check; both ways are tried in
//! stand-by, and the one that phases is kept.

use crate::ccir476::{invert, lookup, valid, Sym, ALPHA, BETA, REP};
use crate::demod::Bit;

/// What the decoder gives, one per DX/RX pair while in step.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Out {
    /// Phased (in step), from phasing signals (`late` false) or a late
    /// entry; `reversed` when the tones are the wrong way round.
    Synced { reversed: bool, late: bool },
    /// A character's code (traffic or service signal).
    Code(u8),
    /// Both copies mutilated.
    Error,
    /// A phasing pair (rep in DX, alpha in RX): nothing to print.
    Phasing,
    /// Back in stand-by: end of emission (`end` true) or too many errors.
    Lost { end: bool },
}

/// Counts for a quality display, and for the character error rate.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    /// Both copies good and the same.
    pub both: u32,
    /// One copy good (or both good and different): repaired by the other.
    pub one: u32,
    /// Neither good: an error printed.
    pub none: u32,
    pub syncs: u32,
}

const LOSS_WINDOW: u32 = 20;
const LOSS_LIMIT: u32 = 10;
const LATE_GROUPS: usize = 12;

#[derive(Clone, Copy, PartialEq, Eq)]
enum State {
    Standby,
    Phased,
}

pub struct Fec {
    state: State,
    /// The last 128 bits, newest in bit 0, B = 1.
    hist: u128,
    /// Their confidence, |soft| of each, newest first.
    soft: [f32; 7 * LATE_GROUPS],
    nbits: u32,
    invert: bool,
    /// Bits of the group in progress (0..7).
    k: u8,
    word: u8,
    conf: f32,
    /// The next group is a DX one.
    dx_next: bool,
    /// DX copies (code, confidence), by character number mod 4.
    dx: [(u8, f32); 4],
    dx_at: usize,
    alpha_run: u8,
    /// The end of emission seen: stand-by after the next RX group.
    ending: bool,
    /// Stand-by was entered with a character to give: `Lost` comes next.
    lost_next: bool,
    win: u32,
    win_bad: u32,
    stats: Stats,
}

impl Default for Fec {
    fn default() -> Self {
        Self::new()
    }
}

impl Fec {
    pub const fn new() -> Fec {
        Fec {
            state: State::Standby,
            hist: 0,
            soft: [0.0; 7 * LATE_GROUPS],
            nbits: 0,
            invert: false,
            k: 0,
            word: 0,
            conf: 0.0,
            dx_next: true,
            dx: [(REP, 0.0); 4],
            dx_at: 0,
            alpha_run: 0,
            ending: false,
            lost_next: false,
            win: 0,
            win_bad: 0,
            stats: Stats {
                both: 0,
                one: 0,
                none: 0,
                syncs: 0,
            },
        }
    }

    /// In step with a signal.
    pub fn phased(&self) -> bool {
        self.state == State::Phased
    }

    /// The tones are taken the wrong way round (B low).
    pub fn reversed(&self) -> bool {
        self.invert
    }

    pub fn stats(&self) -> Stats {
        self.stats
    }

    /// Back to stand-by (a retune).
    pub fn reset(&mut self) {
        let stats = self.stats;
        *self = Fec::new();
        self.stats = stats;
    }

    fn group(&self, i: usize, inv: bool) -> u8 {
        let w = ((self.hist >> (7 * i)) & 0x7F) as u8;
        if inv {
            invert(w)
        } else {
            w
        }
    }

    fn group_conf(&self, i: usize) -> f32 {
        self.soft[7 * i..7 * i + 7].iter().sum()
    }

    /// One bit in; at most one result out.
    pub fn bit(&mut self, bit: Bit) -> Option<Out> {
        self.hist = (self.hist << 1) | bit.b as u128;
        self.soft.copy_within(0..7 * LATE_GROUPS - 1, 1);
        self.soft[0] = libm::fabsf(bit.soft);
        self.nbits = self.nbits.saturating_add(1);
        if self.lost_next {
            self.lost_next = false;
            return Some(Out::Lost { end: true });
        }
        match self.state {
            State::Standby => self.hunt(),
            State::Phased => self.in_step(bit),
        }
    }

    fn hunt(&mut self) -> Option<Out> {
        if self.nbits < 21 {
            return None;
        }
        for inv in [false, true] {
            let (a, b, c) = (self.group(0, inv), self.group(1, inv), self.group(2, inv));
            if (a, b, c) == (ALPHA, REP, ALPHA) || (a, b, c) == (REP, ALPHA, REP) {
                // a is the group just ended: alpha means it was an RX slot.
                self.start(inv, a == ALPHA);
                self.dx = [(REP, 0.0); 4];
                return Some(Out::Synced {
                    reversed: inv,
                    late: false,
                });
            }
        }
        if self.nbits as usize >= 7 * LATE_GROUPS {
            for inv in [false, true] {
                if let Some(rx_now) = self.late_entry(inv) {
                    self.start(inv, rx_now);
                    // The DX copies still to be paired, from the history:
                    // DX(k), DX(k-1), DX(k-2) at the ring's newest places.
                    let first = if rx_now { 1 } else { 0 };
                    for j in 0..3 {
                        let g = first + 2 * j;
                        let at = (self.dx_at + 4 - j) % 4;
                        self.dx[at] = (self.group(g, inv), self.group_conf(g));
                    }
                    return Some(Out::Synced {
                        reversed: inv,
                        late: true,
                    });
                }
            }
        }
        None
    }

    /// Late entry at this alignment: `Some(true)` if the group just ended
    /// was an RX one, `Some(false)` DX.
    fn late_entry(&self, inv: bool) -> Option<bool> {
        let g: [u8; LATE_GROUPS] = core::array::from_fn(|i| self.group(i, inv));
        if g.iter().filter(|&&w| valid(w)).count() < LATE_GROUPS - 2 {
            return None;
        }
        // Group 0 RX: pairs (0,5),(2,7),(4,9),(6,11); group 0 DX: (1,6),(3,8),(5,10).
        let agree = |start: usize| {
            (start..LATE_GROUPS - 5)
                .step_by(2)
                .filter(|&i| g[i] == g[i + 5] && valid(g[i]) && !matches!(g[i], ALPHA | REP | BETA))
                .count()
        };
        let (rx, dx) = (agree(0), agree(1));
        if rx >= 3 && rx > dx {
            Some(true)
        } else if dx >= 3 && dx > rx {
            Some(false)
        } else {
            None
        }
    }

    fn start(&mut self, inv: bool, rx_now: bool) {
        self.state = State::Phased;
        self.invert = inv;
        self.k = 0;
        self.word = 0;
        self.conf = 0.0;
        self.dx_next = rx_now;
        self.dx_at = 0;
        self.alpha_run = 0;
        self.ending = false;
        self.win = 0;
        self.win_bad = 0;
        self.stats.syncs += 1;
    }

    fn in_step(&mut self, bit: Bit) -> Option<Out> {
        self.word = (self.word << 1) | bit.b as u8;
        self.conf += libm::fabsf(bit.soft);
        self.k += 1;
        if self.k < 7 {
            return None;
        }
        let w = if self.invert {
            invert(self.word)
        } else {
            self.word
        };
        let conf = self.conf;
        self.k = 0;
        self.word = 0;
        self.conf = 0.0;
        let dx = self.dx_next;
        self.dx_next = !dx;
        if dx {
            self.dx_at = (self.dx_at + 1) % 4;
            self.dx[self.dx_at] = (w, conf);
            if w == ALPHA {
                self.alpha_run += 1;
                self.ending |= self.alpha_run >= 2;
            } else {
                self.alpha_run = 0;
            }
            return None;
        }
        // An RX group: the copy of the character sent two DX slots ago.
        let (d, dc) = self.dx[(self.dx_at + 2) % 4];
        let out = self.combine(d, dc, w, conf);
        if self.ending {
            self.state = State::Standby;
            self.nbits = 0;
            self.lost_next = true;
            return Some(out);
        }
        self.win += 1;
        self.win_bad += (out == Out::Error) as u32;
        if self.win >= LOSS_WINDOW {
            let lost = self.win_bad >= LOSS_LIMIT;
            self.win = 0;
            self.win_bad = 0;
            if lost {
                self.state = State::Standby;
                self.nbits = 0;
                return Some(Out::Lost { end: false });
            }
        }
        Some(out)
    }

    fn combine(&mut self, d: u8, dc: f32, r: u8, rc: f32) -> Out {
        if d == REP && r == ALPHA {
            return Out::Phasing;
        }
        let (dv, rv) = (lookup(d).is_some(), lookup(r).is_some());
        match (dv, rv) {
            (true, true) if d == r => {
                self.stats.both += 1;
                Out::Code(d)
            }
            (true, true) => {
                self.stats.one += 1;
                Out::Code(if rc > dc { r } else { d })
            }
            (true, false) => {
                self.stats.one += 1;
                Out::Code(d)
            }
            (false, true) => {
                self.stats.one += 1;
                Out::Code(r)
            }
            (false, false) => {
                self.stats.none += 1;
                Out::Error
            }
        }
    }
}

/// Is this code a traffic signal (not alpha, beta or rep)?
pub fn is_traffic(c: u8) -> bool {
    matches!(lookup(c), Some(Sym::Traffic(_)))
}
