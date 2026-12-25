//! The whole SAME receiver: audio in, decoded messages out.
//!
//! The header (or End Of Message) is transmitted three times (47 CFR
//! 11.31(a)(1)). This collects up to three bursts and votes byte by byte:
//! a byte is accepted when at least two of the received copies agree, as
//! the protocol intends (there is no checksum, so a single copy is never
//! trusted). The voted bytes are parsed as a `ZCZC` header or `NNNN`; if
//! two of three agree on a well-formed message it is emitted.

use crate::demod::{Bit, Demod, MAX_RUN};
use crate::frame::{Burst, Framer, MSG_MAX};
use crate::message::{parse, Header, Location, Msg};
use crate::tone::ToneDetect;

/// A decoded, voted message handed to the caller.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Event {
    /// A warning header. Every byte was agreed on by at least two of the
    /// three transmitted copies.
    Alert {
        header: Header,
        /// True if the alert covers one of the receiver's own counties, or
        /// no county filter is set.
        for_me: bool,
    },
    /// End Of Message.
    Eom,
}

/// Counts for a status display.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Counts {
    pub preambles: u32,
    pub alerts: u32,
    pub eoms: u32,
    /// Triples that never got two agreeing, well-formed copies.
    pub discarded: u32,
    /// Alerts filtered out because they covered none of the set counties.
    pub filtered: u32,
}

const MAX_COUNTIES: usize = 16;

pub struct Receiver {
    demod: Demod,
    framer: Framer,
    tone: ToneDetect,
    bursts: [Burst; 3],
    nbursts: usize,
    counties: [Location; MAX_COUNTIES],
    ncounties: usize,
    counts: Counts,
}

impl Receiver {
    /// `rate` must be 8000, 12000, 16000 or 24000 Hz.
    pub fn new(rate: u32) -> Option<Receiver> {
        Some(Receiver {
            demod: Demod::new(rate)?,
            framer: Framer::new(),
            tone: ToneDetect::new(rate),
            bursts: [Burst::default(), Burst::default(), Burst::default()],
            nbursts: 0,
            counties: [Location::default(); MAX_COUNTIES],
            ncounties: 0,
            counts: Counts::default(),
        })
    }

    pub fn counts(&self) -> Counts {
        Counts {
            preambles: self.framer.preambles(),
            ..self.counts
        }
    }

    /// Whether the 1050 Hz attention tone is present now.
    pub fn tone_on(&self) -> bool {
        self.tone.on()
    }

    pub fn level(&self) -> f32 {
        self.demod.level()
    }

    /// Set the receiver's own counties (`PSSCCC` or `0SSCCC`); an alert
    /// covering any of them has `for_me = true`. An empty list means no
    /// filter (every alert is `for_me`). At most [`MAX_COUNTIES`] are kept.
    pub fn set_counties(&mut self, codes: &[Location]) {
        self.ncounties = codes.len().min(MAX_COUNTIES);
        self.counties[..self.ncounties].copy_from_slice(&codes[..self.ncounties]);
    }

    fn user(&self) -> &[Location] {
        &self.counties[..self.ncounties]
    }

    /// Audio in; `out` is called for each decoded message with the raw
    /// voted header (or `NNNN`) bytes.
    pub fn push(&mut self, x: &[i16], out: &mut dyn FnMut(Event, &[u8])) {
        let mut bits = [Bit {
            mark: false,
            soft: 0.0,
            esum: 0.0,
        }; MAX_RUN];
        for &v in x {
            self.tone.sample(v);
            let k = self.demod.sample(v, &mut bits);
            for &bit in &bits[..k] {
                if let Some(b) = self.framer.bit(bit) {
                    self.on_burst(b, out);
                }
            }
        }
    }

    /// End a message in progress because the audio has stopped (the carrier
    /// or squelch dropped). This also marks the end of a transmission, so
    /// any leftover single copy is cleared and cannot be voted together
    /// with the next, unrelated transmission.
    pub fn flush(&mut self, out: &mut dyn FnMut(Event, &[u8])) {
        if let Some(b) = self.framer.flush() {
            self.on_burst(b, out);
        }
        self.nbursts = 0;
    }

    fn on_burst(&mut self, b: Burst, out: &mut dyn FnMut(Event, &[u8])) {
        if self.nbursts < 3 {
            self.bursts[self.nbursts] = b;
            self.nbursts += 1;
        } else {
            // Keep the three most recent.
            self.bursts.swap(0, 1);
            self.bursts.swap(1, 2);
            self.bursts[2] = b;
        }
        self.try_emit(out);
    }

    fn try_emit(&mut self, out: &mut dyn FnMut(Event, &[u8])) {
        if self.nbursts < 2 {
            return;
        }
        let mut voted = [0u8; MSG_MAX];
        let len = self.vote(&mut voted);
        // Every byte of `voted` is backed by at least two agreeing copies
        // (the prefix stops at the first byte that is not). Emit if it
        // parses as a header or EOM.
        if let Some(msg) = parse(&voted[..len]) {
            self.emit(msg, &voted[..len], out);
            self.nbursts = 0;
            return;
        }
        if self.nbursts >= 3 {
            // Three copies and still no agreement on a valid message.
            self.counts.discarded = self.counts.discarded.wrapping_add(1);
            self.nbursts = 0;
        }
    }

    /// The longest prefix every byte of which at least two of the collected
    /// bursts agree on (SAME has no checksum, so a single copy is never
    /// trusted). Stops at the first position with no two-copy agreement.
    fn vote(&self, voted: &mut [u8; MSG_MAX]) -> usize {
        let m = self.nbursts;
        let maxlen = self.bursts[..m].iter().map(|b| b.len).max().unwrap_or(0);
        for (i, slot) in voted.iter_mut().enumerate().take(maxlen.min(MSG_MAX)) {
            let mut best = 0u8;
            let mut best_n = 0u8;
            for b in &self.bursts[..m] {
                if i >= b.len {
                    continue;
                }
                let v = b.buf[i];
                let n = self.bursts[..m]
                    .iter()
                    .filter(|c| i < c.len && c.buf[i] == v)
                    .count() as u8;
                if n > best_n {
                    best_n = n;
                    best = v;
                }
            }
            if best_n >= 2 {
                *slot = best;
            } else {
                return i;
            }
        }
        maxlen.min(MSG_MAX)
    }

    fn emit(&mut self, msg: Msg, raw: &[u8], out: &mut dyn FnMut(Event, &[u8])) {
        match msg {
            Msg::Alert(header) => {
                let for_me = header.covers_any(self.user());
                if !for_me {
                    self.counts.filtered = self.counts.filtered.wrapping_add(1);
                }
                self.counts.alerts = self.counts.alerts.wrapping_add(1);
                out(Event::Alert { header, for_me }, raw);
            }
            Msg::Eom => {
                self.counts.eoms = self.counts.eoms.wrapping_add(1);
                out(Event::Eom, raw);
            }
        }
    }
}
