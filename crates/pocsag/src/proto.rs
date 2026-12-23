//! POCSAG bits to messages.

use crate::bch;

/// The synchronisation codeword.
pub const SYNC: u32 = 0x7CD2_15D8;
/// The idle codeword.
pub const IDLE: u32 = 0x7A89_C197;
/// Message codewords kept for one message at most.
pub const MAX_CW: usize = 84;
/// Longest text.
pub const MAX_TEXT: usize = 240;
/// Messages that can wait to be read.
pub const QUEUE: usize = 4;

/// How the message text is read.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    /// An address with no text (a tone or "beep" page).
    Tone,
    /// 4-bit characters: digits, space, '-', 'U', '(', ')', '*'.
    Numeric,
    /// 7-bit ASCII.
    Alpha,
}

/// A received page.
#[derive(Clone, Copy, Debug)]
pub struct Message {
    /// The pager's address (RIC), 21 bits.
    pub ric: u32,
    /// Function bits (0..3); by custom 0 is numeric and the others
    /// alphanumeric, which is how the text is read here.
    pub function: u8,
    pub kind: Kind,
    pub len: usize,
    pub text: [u8; MAX_TEXT],
    /// Codewords with more errors than could be put right (their bits are
    /// used as received).
    pub bad_codewords: u16,
    /// Bits put right.
    pub fixed_bits: u16,
}

impl Message {
    pub fn text(&self) -> &[u8] {
        self.text.get(..self.len).unwrap_or(&[])
    }
}

/// Counts for a status display.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Counts {
    pub batches: u32,
    pub codewords: u32,
    pub bad_codewords: u32,
    pub messages: u32,
    pub dropped: u32,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum State {
    Hunt,
    /// In a batch: codeword `n` (0..16) of it; 16 = expecting sync.
    Batch(u8),
}

/// The decoder.
pub struct Decoder {
    state: State,
    shreg: u32,
    nbits: u8,
    invert: bool,
    // The message being collected.
    open: bool,
    ric: u32,
    function: u8,
    data: [u32; MAX_CW],
    n_data: usize,
    bad: u16,
    fixed: u16,
    q: [Option<Message>; QUEUE],
    q_head: usize,
    q_n: usize,
    counts: Counts,
}

impl Default for Decoder {
    fn default() -> Self {
        Self::new()
    }
}

fn near(a: u32, b: u32) -> bool {
    (a ^ b).count_ones() <= 2
}

const NUMERIC: &[u8; 16] = b"0123456789*U -)(";

impl Decoder {
    pub const fn new() -> Self {
        Decoder {
            state: State::Hunt,
            shreg: 0,
            nbits: 0,
            invert: false,
            open: false,
            ric: 0,
            function: 0,
            data: [0; MAX_CW],
            n_data: 0,
            bad: 0,
            fixed: 0,
            q: [None; QUEUE],
            q_head: 0,
            q_n: 0,
            counts: Counts {
                batches: 0,
                codewords: 0,
                bad_codewords: 0,
                messages: 0,
                dropped: 0,
            },
        }
    }

    pub fn counts(&self) -> Counts {
        self.counts
    }

    /// True while in step with a transmission.
    pub fn in_sync(&self) -> bool {
        self.state != State::Hunt
    }

    /// Messages waiting.
    pub fn waiting(&self) -> usize {
        self.q_n
    }

    /// The oldest waiting message, taken off the queue.
    pub fn read(&mut self) -> Option<Message> {
        if self.q_n == 0 {
            return None;
        }
        let m = self.q.get_mut(self.q_head)?.take();
        self.q_head = (self.q_head + 1) % QUEUE;
        self.q_n -= 1;
        m
    }

    /// The transmission ended: finish a message in progress and hunt.
    pub fn flush(&mut self) {
        self.finish();
        self.state = State::Hunt;
    }

    /// One bit in.
    pub fn push(&mut self, bit: u8) {
        self.shreg = (self.shreg << 1) | (bit & 1) as u32;
        match self.state {
            State::Hunt => {
                // At most one wrong bit while hunting: noise alone would
                // match two errors far too often.
                if (self.shreg ^ SYNC).count_ones() <= 1 {
                    self.invert = false;
                    self.start_batch();
                } else if (!self.shreg ^ SYNC).count_ones() <= 1 {
                    self.invert = true;
                    self.start_batch();
                }
            }
            State::Batch(n) => {
                self.nbits += 1;
                if self.nbits < 32 {
                    return;
                }
                self.nbits = 0;
                let cw = if self.invert { !self.shreg } else { self.shreg };
                if n >= 16 {
                    if near(cw, SYNC) {
                        self.start_batch();
                    } else {
                        // No sync where one was due: the transmission ended.
                        self.flush();
                    }
                } else {
                    self.codeword(cw, n / 2);
                    self.state = State::Batch(n + 1);
                }
            }
        }
    }

    fn start_batch(&mut self) {
        self.state = State::Batch(0);
        self.nbits = 0;
        self.counts.batches = self.counts.batches.wrapping_add(1);
    }

    fn codeword(&mut self, raw: u32, frame: u8) {
        self.counts.codewords = self.counts.codewords.wrapping_add(1);
        let (cw, fixed, bad) = match bch::correct(raw) {
            Some((c, f)) => (c, f, false),
            None => (raw, 0, true),
        };
        if bad {
            self.counts.bad_codewords = self.counts.bad_codewords.wrapping_add(1);
        }
        if !bad && cw == IDLE {
            self.finish();
            return;
        }
        if cw & 0x8000_0000 == 0 {
            if bad {
                // An address we cannot trust: end the message before it.
                self.finish();
                return;
            }
            self.finish();
            self.open = true;
            self.ric = (((cw >> 13) & 0x3_FFFF) << 3) | frame as u32;
            self.function = ((cw >> 11) & 3) as u8;
            self.n_data = 0;
            self.bad = 0;
            self.fixed = fixed as u16;
        } else if self.open {
            if let Some(d) = self.data.get_mut(self.n_data) {
                *d = (cw >> 11) & 0xF_FFFF;
                self.n_data += 1;
            }
            self.bad = self.bad.saturating_add(bad as u16);
            self.fixed = self.fixed.saturating_add(fixed as u16);
        }
    }

    fn finish(&mut self) {
        if !self.open {
            return;
        }
        self.open = false;
        let mut m = Message {
            ric: self.ric,
            function: self.function,
            kind: Kind::Tone,
            len: 0,
            text: [0; MAX_TEXT],
            bad_codewords: self.bad,
            fixed_bits: self.fixed,
        };
        let data = self.data.get(..self.n_data).unwrap_or(&[]);
        if !data.is_empty() {
            if self.function == 0 {
                m.kind = Kind::Numeric;
                for &d in data {
                    for k in 0..5 {
                        let nib = ((d >> (16 - 4 * k)) & 0xF) as u8;
                        // Each digit is sent least significant bit first.
                        let v = nib.reverse_bits() >> 4;
                        if let (Some(t), Some(&c)) =
                            (m.text.get_mut(m.len), NUMERIC.get(v as usize))
                        {
                            *t = c;
                            m.len += 1;
                        }
                    }
                }
                while m.len > 0 && m.text.get(m.len - 1) == Some(&b' ') {
                    m.len -= 1;
                }
            } else {
                m.kind = Kind::Alpha;
                let mut acc: u8 = 0;
                let mut nb = 0;
                'all: for &d in data {
                    for k in (0..20).rev() {
                        // Characters are 7 bits, least significant first.
                        acc |= (((d >> k) & 1) as u8) << nb;
                        nb += 1;
                        if nb == 7 {
                            let out = match acc {
                                0x00 | 0x03 | 0x04 | 0x17 => break 'all,
                                0x0D => None,
                                0x0A => Some(0x0A),
                                c if (0x20..0x7F).contains(&c) => Some(c),
                                _ => Some(b'.'),
                            };
                            if let (Some(c), Some(t)) = (out, m.text.get_mut(m.len)) {
                                *t = c;
                                m.len += 1;
                            }
                            acc = 0;
                            nb = 0;
                        }
                    }
                }
            }
        }
        self.counts.messages = self.counts.messages.wrapping_add(1);
        if self.q_n >= QUEUE {
            self.counts.dropped = self.counts.dropped.wrapping_add(1);
            return;
        }
        let at = (self.q_head + self.q_n) % QUEUE;
        if let Some(s) = self.q.get_mut(at) {
            *s = Some(m);
            self.q_n += 1;
        }
    }
}
