//! Bits to bursts: find the preamble, byte-align, and collect one
//! transmission's bytes (47 CFR 11.31(a)).
//!
//! Each header and each End Of Message is preceded by a preamble of sixteen
//! `0xAB` bytes (`10101011`), used here to find the byte boundary. Bits are
//! sent least-significant first within each byte. Once a run of preamble
//! bytes has been seen, the bytes that follow (the message) are collected
//! until the signal fades, the next preamble begins, or the buffer is full;
//! each completed burst is handed to the caller for voting.

use crate::demod::Bit;

/// The preamble byte, `10101011` (11.31(a)(2)).
pub const PREAMBLE: u8 = 0xAB;
/// Consecutive preamble bytes needed to trust a byte boundary. Noise does
/// not hold this specific pattern, and a false single match is discarded
/// when the first data byte is read.
pub const MIN_PREAMBLE: u32 = 4;
/// The longest message kept: `ZCZC` + `-ORG-EEE` + 31 `-PSSCCC` + `+TTTT`
/// + `-JJJHHMM` + `-LLLLLLLL-`, with a little room.
pub const MSG_MAX: usize = 288;
/// Consecutive weak bits (about three bytes) that end a burst as the
/// carrier gone.
const LOST_BITS: u32 = 24;
/// A bit is weak when its level is below this fraction of the burst's.
const WEAK_FRAC: f32 = 0.25;

/// A collected transmission (the bytes after one preamble).
#[derive(Clone)]
pub struct Burst {
    pub buf: [u8; MSG_MAX],
    pub len: usize,
}

impl Default for Burst {
    fn default() -> Self {
        Burst {
            buf: [0; MSG_MAX],
            len: 0,
        }
    }
}

enum Mode {
    /// Not yet byte-aligned: watching for the preamble.
    Hunt,
    /// Byte-aligned, still in the preamble (counting `0xAB` bytes).
    Preamble,
    /// Collecting the message bytes.
    Message,
}

pub struct Framer {
    mode: Mode,
    shift: u8,
    pre_run: u32,
    cur: u8,
    nbit: u8,
    buf: [u8; MSG_MAX],
    len: usize,
    ab_run: u32,
    weak_run: u32,
    lvl: f32,
    preambles: u32,
}

impl Default for Framer {
    fn default() -> Self {
        Framer::new()
    }
}

impl Framer {
    pub const fn new() -> Framer {
        Framer {
            mode: Mode::Hunt,
            shift: 0,
            pre_run: 0,
            cur: 0,
            nbit: 0,
            buf: [0; MSG_MAX],
            len: 0,
            ab_run: 0,
            weak_run: 0,
            lvl: 0.0,
            preambles: 0,
        }
    }

    pub fn reset(&mut self) {
        *self = Framer::new();
    }

    /// How many preambles have been locked onto since the last reset.
    pub fn preambles(&self) -> u32 {
        self.preambles
    }

    /// Feed one demodulated bit. Returns a finished burst when one ends.
    pub fn bit(&mut self, b: Bit) -> Option<Burst> {
        // Carrier-loss watch, independent of byte boundaries. Only while a
        // message is being collected.
        if matches!(self.mode, Mode::Message) {
            if b.esum < self.lvl * WEAK_FRAC {
                self.weak_run += 1;
                if self.weak_run >= LOST_BITS {
                    return Some(self.finish());
                }
            } else {
                self.weak_run = 0;
                self.lvl += 0.1 * (b.esum - self.lvl);
            }
        }

        // Shift the bit in, least-significant first.
        self.shift = (self.shift >> 1) | ((b.mark as u8) << 7);

        match self.mode {
            Mode::Hunt => {
                if self.shift == PREAMBLE {
                    // A byte boundary: the next bit begins a fresh byte.
                    self.mode = Mode::Preamble;
                    self.pre_run = 1;
                    self.cur = 0;
                    self.nbit = 0;
                }
                None
            }
            Mode::Preamble => self.byte_in(b, true),
            Mode::Message => self.byte_in(b, false),
        }
    }

    /// Assemble a byte (least-significant bit first) and act on it.
    fn byte_in(&mut self, b: Bit, preamble: bool) -> Option<Burst> {
        self.cur |= (b.mark as u8) << self.nbit;
        self.nbit += 1;
        if self.nbit < 8 {
            return None;
        }
        let byte = self.cur;
        self.cur = 0;
        self.nbit = 0;

        if preamble {
            if byte == PREAMBLE {
                self.pre_run += 1;
                return None;
            }
            // First non-preamble byte.
            if self.pre_run < MIN_PREAMBLE {
                // Too short to trust: a false lock. Hunt again.
                self.mode = Mode::Hunt;
                return None;
            }
            self.preambles = self.preambles.wrapping_add(1);
            self.mode = Mode::Message;
            self.buf[0] = byte;
            self.len = 1;
            self.ab_run = 0;
            self.weak_run = 0;
            self.lvl = b.esum.max(1.0);
            return None;
        }

        // In the message.
        if self.len < MSG_MAX {
            self.buf[self.len] = byte;
            self.len += 1;
        } else {
            return Some(self.finish());
        }
        if byte == PREAMBLE {
            self.ab_run += 1;
            if self.ab_run >= MIN_PREAMBLE {
                // The next transmission's preamble: drop it from this burst
                // and emit, then carry straight on in the new preamble.
                self.len -= self.ab_run as usize;
                let out = self.make_burst();
                self.mode = Mode::Preamble;
                self.pre_run = self.ab_run;
                self.ab_run = 0;
                self.len = 0;
                return Some(out);
            }
        } else {
            self.ab_run = 0;
        }
        None
    }

    fn make_burst(&self) -> Burst {
        let len = self.len.min(MSG_MAX);
        let mut buf = [0u8; MSG_MAX];
        buf[..len].copy_from_slice(&self.buf[..len]);
        Burst { buf, len }
    }

    /// End the current burst and hunt for the next preamble.
    fn finish(&mut self) -> Burst {
        let out = self.make_burst();
        self.mode = Mode::Hunt;
        self.shift = 0;
        self.pre_run = 0;
        self.ab_run = 0;
        self.weak_run = 0;
        self.len = 0;
        self.cur = 0;
        self.nbit = 0;
        out
    }

    /// Force the current message (if any) to end, e.g. when the audio stops.
    pub fn flush(&mut self) -> Option<Burst> {
        if matches!(self.mode, Mode::Message) && self.len > 0 {
            Some(self.finish())
        } else {
            None
        }
    }
}
