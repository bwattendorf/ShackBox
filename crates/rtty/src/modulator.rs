//! Text to the frequency samples Open705's transmitter takes.
//!
//! Open705's SHARC FM-modulates a frequency given at 24 kHz as Q15 of
//! 4000 Hz. A bit at 45.45 baud is exactly 528 samples at 24 kHz (50 baud
//! 480, 75 baud 320, 100 baud 240), and the 1.5-bit stop is a whole number
//! of samples too. The tones are mark at `mark_hz` and space `shift_hz`
//! away (above, or below when reversed), as offsets from the carrier.
//! Between characters the line idles on mark.

use crate::baudot::{self, Shift, FIGS, LTRS};
use crate::Baud;

/// Sample rate the samples are for.
pub const RATE: u32 = 24_000;
const QUEUE: usize = 256;
/// Frame length in half bits: start, five data, 1.5 stop.
const HALF_BITS: u32 = 15;

/// What the receiver is known to be set to.
#[derive(Clone, Copy, PartialEq, Eq)]
enum Known {
    Unknown,
    Is(Shift),
}

pub struct Modulator {
    q: [u8; QUEUE],
    head: usize,
    len: usize,
    last: u8,
    baud: Baud,
    mark_q15: i32,
    space_q15: i32,
    known: Known,
    /// Codes to send before the next queue byte (a shift, then the code).
    pend: [u8; 2],
    pend_n: usize,
    /// The frame going out: bits 0..=5 are start and data, then the stop.
    code: u8,
    in_frame: bool,
    pos: u32,
    active: bool,
    stopping: bool,
}

fn hz_q15(hz: i32) -> i32 {
    hz * 8192 / 1000
}

impl Modulator {
    pub const fn new() -> Self {
        Modulator {
            q: [0; QUEUE],
            head: 0,
            len: 0,
            last: 0,
            baud: Baud::B45_45,
            mark_q15: 2125 * 8192 / 1000,
            space_q15: 2295 * 8192 / 1000,
            known: Known::Unknown,
            pend: [0; 2],
            pend_n: 0,
            code: 0,
            in_frame: false,
            pos: 0,
            active: false,
            stopping: false,
        }
    }

    /// Rate and tones: `mark_hz` above the carrier, space `shift_hz` higher
    /// (lower if `reverse`). Takes effect at the next bit.
    pub fn configure(&mut self, baud: Baud, mark_hz: i32, shift_hz: i32, reverse: bool) {
        self.baud = baud;
        let mark = mark_hz.clamp(0, 3500);
        let shift = shift_hz.clamp(10, 1000);
        let space = if reverse { mark - shift } else { mark + shift };
        self.mark_q15 = hz_q15(mark);
        self.space_q15 = hz_q15(space.clamp(0, 3900));
    }

    /// Queue text. Characters Baudot cannot send are dropped. Returns the
    /// bytes taken from `text`; fewer than its length when the queue is full.
    pub fn send(&mut self, text: &[u8]) -> usize {
        let mut taken = 0;
        for &c in text {
            // A line feed goes out as CR LF, so it needs two places.
            let need = if c == b'\n' && self.last != b'\r' {
                2
            } else {
                1
            };
            if self.len + need > QUEUE {
                break;
            }
            // "\r\n" is one line end, not two carriage returns.
            if c == b'\n' && self.last != b'\r' {
                self.push(b'\r');
            }
            self.push(c);
            taken += 1;
        }
        taken
    }

    fn push(&mut self, c: u8) {
        self.q[(self.head + self.len) % QUEUE] = c;
        self.len += 1;
        self.last = c;
    }

    /// Bytes waiting.
    pub fn queued(&self) -> usize {
        self.len
    }

    /// Begin: the line goes to mark and sends what is queued.
    pub fn start(&mut self) {
        self.active = true;
        self.stopping = false;
        self.in_frame = false;
        self.pend_n = 0;
        self.known = Known::Unknown; // the receiver may have missed our first shift
    }

    /// Finish what is queued and then end.
    pub fn stop(&mut self) {
        self.stopping = true;
    }

    /// End now.
    pub fn abort(&mut self) {
        self.active = false;
        self.len = 0;
        self.pend_n = 0;
        self.in_frame = false;
    }

    pub fn busy(&self) -> bool {
        self.active
    }

    /// The next code to send, with any shift it needs placed first.
    fn next_code(&mut self) -> Option<u8> {
        loop {
            if self.pend_n > 0 {
                let c = self.pend[0];
                self.pend[0] = self.pend[1];
                self.pend_n -= 1;
                return Some(c);
            }
            if self.len == 0 {
                return None;
            }
            let c = self.q[self.head];
            self.head = (self.head + 1) % QUEUE;
            self.len -= 1;
            let Some((code, need)) = baudot::encode(c) else {
                continue; // not in Baudot
            };
            match need {
                None => {
                    // Space, CR, LF: same in both. After a space a receiver
                    // that unshifts on space is in letters, one that does
                    // not is where it was: only letters is certain.
                    if c == b' ' && self.known != Known::Is(Shift::Letters) {
                        self.known = Known::Unknown;
                    }
                    return Some(code);
                }
                Some(shift) => {
                    if self.known == Known::Is(shift) {
                        return Some(code);
                    }
                    self.known = Known::Is(shift);
                    self.pend[0] = code;
                    self.pend_n = 1;
                    return Some(if shift == Shift::Letters { LTRS } else { FIGS });
                }
            }
        }
    }

    /// The next frequency sample, or `None` when the transmission is over.
    pub fn next_sample(&mut self) -> Option<i16> {
        if !self.active {
            return None;
        }
        let bit = (RATE as f32 / self.baud.rate() + 0.5) as u32;
        if !self.in_frame {
            match self.next_code() {
                Some(c) => {
                    self.code = c;
                    self.in_frame = true;
                    self.pos = 0;
                }
                None if self.stopping => {
                    self.active = false;
                    return None;
                }
                None => return Some(self.mark_q15 as i16), // idle on mark
            }
        }
        let half = bit / 2;
        let idx = self.pos / half; // half-bit index 0..15
        let level_mark = match idx {
            0 | 1 => false,                                    // start: space
            2..=11 => (self.code >> ((idx - 2) / 2)) & 1 == 1, // data, LSB first
            _ => true,                                         // stop: mark
        };
        self.pos += 1;
        if self.pos >= half * HALF_BITS {
            self.in_frame = false;
        }
        Some(if level_mark {
            self.mark_q15
        } else {
            self.space_q15
        } as i16)
    }
}

impl Default for Modulator {
    fn default() -> Self {
        Self::new()
    }
}
