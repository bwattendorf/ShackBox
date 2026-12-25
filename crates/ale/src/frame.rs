//! ALE word stream to call addresses, soundings and a heard-stations list.
//!
//! A call cycle is built of words whose 3-bit preamble gives the role of the
//! three characters they carry (MIL-STD-188-141 Appendix A): a TO word names
//! the station being called, THIS-IS (TIS) and THIS-WAS (TWAS) the calling
//! station, FROM the originator. An address longer than three characters
//! continues in following DATA or REPEAT words. '@' is the address fill
//! character and is trimmed.
//!
//! A sounding is a station identifying itself (TWAS, or TIS) without calling
//! anyone (no TO): here a TWAS/TIS section with no TO seen since the last
//! TWAS is flagged as a sounding.
//!
//! Receive only, no allocation, no floating point.

use crate::word::{printable, Word, WordType};

/// Longest address kept (characters).
pub const CALL_MAX: usize = 15;
/// Stations remembered.
pub const HEARD_MAX: usize = 16;

/// One remembered station.
#[derive(Clone, Copy)]
pub struct Heard {
    call: [u8; CALL_MAX],
    len: u8,
    pub kind: WordType,
    pub count: u16,
    pub last_seconds: u32,
    pub sounding: bool,
    /// 0..=31, higher is better (tone confidence less Golay corrections).
    pub quality: u8,
}

impl Heard {
    pub fn call(&self) -> &[u8] {
        &self.call[..self.len as usize]
    }
}

/// A section being assembled: a role and its characters.
struct Section {
    kind: WordType,
    buf: [u8; CALL_MAX],
    len: usize,
    q_sum: u32,
    q_n: u32,
    active: bool,
}

pub struct Assembler {
    sec: Section,
    cycle_had_to: bool,
    heard: [Heard; HEARD_MAX],
    n_heard: usize,
    /// Total address sections committed (for a counter display).
    pub sections: u32,
    pub soundings: u32,
}

impl Default for Assembler {
    fn default() -> Self {
        Self::new()
    }
}

impl Assembler {
    pub fn new() -> Assembler {
        Assembler {
            sec: Section {
                kind: WordType::Data,
                buf: [0; CALL_MAX],
                len: 0,
                q_sum: 0,
                q_n: 0,
                active: false,
            },
            cycle_had_to: false,
            heard: [Heard {
                call: [0; CALL_MAX],
                len: 0,
                kind: WordType::Data,
                count: 0,
                last_seconds: 0,
                sounding: false,
                quality: 0,
            }; HEARD_MAX],
            n_heard: 0,
            sections: 0,
            soundings: 0,
        }
    }

    pub fn heard(&self) -> &[Heard] {
        &self.heard[..self.n_heard]
    }

    pub fn reset(&mut self) {
        *self = Assembler::new();
    }

    /// Finish any open section (call at the end of a transmission, when the
    /// signal goes idle). Safe to call when nothing is open.
    pub fn flush(&mut self, seconds: u32) {
        self.finish(seconds);
    }

    /// One decoded word with its quality (0..=31) and the receive time.
    pub fn push(&mut self, w: &Word, quality: u8, seconds: u32) {
        if w.kind.is_leading() {
            self.finish(seconds);
            if w.kind == WordType::To {
                self.cycle_had_to = true;
            }
            self.sec.kind = w.kind;
            self.sec.len = 0;
            self.sec.q_sum = 0;
            self.sec.q_n = 0;
            self.sec.active = true;
        }
        // Append this word's characters to the open section.
        if self.sec.active {
            for &c in &w.chars {
                if self.sec.len < CALL_MAX {
                    self.sec.buf[self.sec.len] = printable(c);
                    self.sec.len += 1;
                }
            }
            self.sec.q_sum += quality as u32;
            self.sec.q_n += 1;
        }
    }

    /// Finish the open section, committing an address if it is one.
    fn finish(&mut self, seconds: u32) {
        if !self.sec.active {
            return;
        }
        self.sec.active = false;
        // Trim trailing '@' fill (and spaces).
        let mut len = self.sec.len;
        while len > 0 && (self.sec.buf[len - 1] == b'@' || self.sec.buf[len - 1] == b' ') {
            len -= 1;
        }
        if len == 0 {
            return;
        }
        let is_address = matches!(
            self.sec.kind,
            WordType::To | WordType::Tis | WordType::Twas | WordType::From
        );
        if !is_address {
            return;
        }
        let quality = self.sec.q_sum.checked_div(self.sec.q_n).unwrap_or(0) as u8;
        let sounding =
            matches!(self.sec.kind, WordType::Twas | WordType::Tis) && !self.cycle_had_to;
        self.sections += 1;
        if sounding {
            self.soundings += 1;
        }
        self.commit(len, self.sec.kind, quality, sounding, seconds);
        // THIS-WAS ends a transmission: a new cycle starts afterwards.
        if self.sec.kind == WordType::Twas {
            self.cycle_had_to = false;
        }
    }

    fn commit(&mut self, len: usize, kind: WordType, quality: u8, sounding: bool, seconds: u32) {
        let call = &self.sec.buf[..len];
        // Update an existing entry with the same call.
        for h in self.heard[..self.n_heard].iter_mut() {
            if h.call() == call {
                h.count = h.count.saturating_add(1);
                h.kind = kind;
                h.last_seconds = seconds;
                h.sounding = sounding;
                h.quality = quality;
                return;
            }
        }
        // New station: use a free slot, or replace the oldest.
        let slot = if self.n_heard < HEARD_MAX {
            let s = self.n_heard;
            self.n_heard += 1;
            s
        } else {
            let mut oldest = 0;
            for i in 1..HEARD_MAX {
                if self.heard[i].last_seconds < self.heard[oldest].last_seconds {
                    oldest = i;
                }
            }
            oldest
        };
        let mut h = Heard {
            call: [0; CALL_MAX],
            len: len as u8,
            kind,
            count: 1,
            last_seconds: seconds,
            sounding,
            quality,
        };
        h.call[..len].copy_from_slice(call);
        self.heard[slot] = h;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn word(kind: WordType, s: &[u8; 3]) -> Word {
        Word { kind, chars: *s }
    }

    #[test]
    fn a_simple_call_lists_both_stations() {
        let mut a = Assembler::new();
        a.push(&word(WordType::To, b"W1A"), 30, 10);
        a.push(&word(WordType::Tis, b"K0B"), 30, 10);
        a.flush(10);
        let h = a.heard();
        assert_eq!(h.len(), 2);
        let calls: Vec<&[u8]> = h.iter().map(|x| x.call()).collect();
        assert!(calls.contains(&&b"W1A"[..]));
        assert!(calls.contains(&&b"K0B"[..]));
        // The called station is TO; neither is a sounding (a TO was seen).
        for x in h {
            assert!(!x.sounding);
        }
    }

    #[test]
    fn an_extended_address_spans_data_words() {
        let mut a = Assembler::new();
        a.push(&word(WordType::To, b"ABC"), 31, 5);
        a.push(&word(WordType::Data, b"DEF"), 31, 5);
        a.push(&word(WordType::Twas, b"K0B"), 31, 5);
        a.flush(5);
        let h = a.heard();
        let called = h.iter().find(|x| x.kind == WordType::To).unwrap();
        assert_eq!(called.call(), b"ABCDEF");
    }

    #[test]
    fn a_bare_this_was_is_a_sounding() {
        let mut a = Assembler::new();
        a.push(&word(WordType::Twas, b"N0C"), 20, 7);
        a.flush(7);
        let h = a.heard();
        assert_eq!(h.len(), 1);
        assert!(h[0].sounding);
        assert_eq!(a.soundings, 1);
        assert_eq!(h[0].call(), b"N0C");
    }

    #[test]
    fn fill_at_is_trimmed() {
        let mut a = Assembler::new();
        a.push(&word(WordType::Tis, b"AB@"), 25, 1);
        a.flush(1);
        assert_eq!(a.heard()[0].call(), b"AB");
    }

    #[test]
    fn repeat_count_and_time_update() {
        let mut a = Assembler::new();
        a.push(&word(WordType::Twas, b"N0C"), 20, 7);
        a.push(&word(WordType::Twas, b"N0C"), 20, 42);
        a.flush(42);
        let h = a.heard();
        assert_eq!(h.len(), 1);
        assert_eq!(h[0].count, 2);
        assert_eq!(h[0].last_seconds, 42);
    }
}
