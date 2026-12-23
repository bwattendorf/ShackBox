//! The whole receiver: audio in, text and messages out.

use crate::ccir476::{lookup, Sym, BELL, BLANK, FIGS, LTRS, TABLE, UNASSIGNED, WRU};
use crate::demod::Demod;
use crate::fec::{Fec, Out, Stats};
use crate::message::{Event, Header, Parser, Seen, ERROR_CHAR};

/// Text kept for one message (a long weather forecast fits).
pub const TEXT_MAX: usize = 4096;
/// Messages remembered for telling repeats.
pub const SEEN_MAX: usize = 64;
/// A message open this long with no signal is ended, cut short.
pub const GONE_S: u32 = 30;

/// A message just ended.
#[derive(Clone, Copy, Debug)]
pub struct Message<'a> {
    pub header: Header,
    pub text: &'a [u8],
    /// Characters both copies lost (`*` in the text).
    pub errors: usize,
    /// Ended with NNNN (not cut short).
    pub complete: bool,
    /// More text came than [`TEXT_MAX`].
    pub truncated: bool,
    /// The same B1-B4 was received well before (serial 00 never is).
    pub repeat: bool,
}

/// Something for the caller.
pub enum Rx<'a> {
    /// A decoded character for a live text window: ASCII, LF for a new
    /// line (CR dropped), `*` for a lost character.
    Char(u8),
    /// A message has begun.
    Begin(Header),
    Message(Message<'a>),
}

pub struct Receiver {
    rate: u32,
    demod: Demod,
    fec: Fec,
    figures: bool,
    parser: Parser<TEXT_MAX>,
    seen: Seen<SEEN_MAX>,
    /// Samples since the decoder was last in step.
    quiet: u32,
    bad_headers: u32,
}

impl Receiver {
    /// See [`Demod::new`] for the rates and centres taken.
    pub fn new(rate: u32, center_hz: u32) -> Option<Receiver> {
        Some(Receiver {
            rate,
            demod: Demod::new(rate, center_hz)?,
            fec: Fec::new(),
            figures: false,
            parser: Parser::new(),
            seen: Seen::new(),
            quiet: 0,
            bad_headers: 0,
        })
    }

    /// Move to another centre frequency, keeping the messages heard and
    /// the repeat list; a message being read is ended. `false` (and nothing
    /// changed) for a centre [`Demod::new`] refuses.
    pub fn retune(&mut self, center_hz: u32, out: &mut dyn FnMut(Rx)) -> bool {
        let Some(d) = Demod::new(self.rate, center_hz) else {
            return false;
        };
        self.demod = d;
        self.fec.reset();
        self.end_cut(out);
        true
    }

    pub fn phased(&self) -> bool {
        self.fec.phased()
    }

    pub fn reversed(&self) -> bool {
        self.fec.reversed()
    }

    pub fn in_message(&self) -> bool {
        self.parser.in_message()
    }

    pub fn stats(&self) -> Stats {
        self.fec.stats()
    }

    pub fn bad_headers(&self) -> u32 {
        self.bad_headers
    }

    /// AFC correction, Hz.
    pub fn afc_hz(&self) -> f32 {
        self.demod.afc_hz()
    }

    pub fn demod_level(&self) -> f32 {
        self.demod.level()
    }

    /// Audio in.
    pub fn push(&mut self, x: &[i16], out: &mut dyn FnMut(Rx)) {
        for &v in x {
            if self.fec.phased() {
                self.quiet = 0;
            } else if self.parser.in_message() {
                self.quiet += 1;
                if self.quiet >= GONE_S * self.rate {
                    self.quiet = 0;
                    self.end_cut(out);
                }
            }
            let Some(bit) = self.demod.sample(v) else {
                continue;
            };
            let Some(o) = self.fec.bit(bit) else { continue };
            match o {
                Out::Synced { .. } => {
                    self.demod.set_locked(true);
                    self.figures = false;
                }
                Out::Lost { .. } => {
                    self.demod.set_locked(false);
                    self.figures = false;
                    self.character(b'\n', out);
                }
                Out::Phasing => {}
                Out::Error => self.character(ERROR_CHAR, out),
                Out::Code(c) => {
                    if let Some(ch) = self.letter(c) {
                        self.character(ch, out);
                    }
                }
            }
        }
    }

    /// The case shifts applied: the character to print, if any.
    fn letter(&mut self, c: u8) -> Option<u8> {
        let Some(Sym::Traffic(i)) = lookup(c) else {
            return None;
        };
        let t = TABLE[i as usize];
        let ch = if self.figures { t.figure } else { t.letter };
        match ch {
            LTRS => {
                self.figures = false;
                None
            }
            FIGS => {
                self.figures = true;
                None
            }
            BLANK | WRU | UNASSIGNED | BELL | b'\r' => None,
            _ => Some(ch),
        }
    }

    fn character(&mut self, ch: u8, out: &mut dyn FnMut(Rx)) {
        out(Rx::Char(ch));
        match self.parser.push(ch) {
            Some(Event::Begin(h)) => out(Rx::Begin(h)),
            Some(Event::End { complete }) => self.ended(complete, out),
            Some(Event::BadHeader) => self.bad_headers += 1,
            None => {}
        }
    }

    fn end_cut(&mut self, out: &mut dyn FnMut(Rx)) {
        if let Some(Event::End { complete }) = self.parser.cut() {
            self.ended(complete, out);
        }
    }

    fn ended(&mut self, complete: bool, out: &mut dyn FnMut(Rx)) {
        let Some(header) = self.parser.header() else {
            return;
        };
        let text = self.parser.text();
        let errors = self.parser.errors();
        let repeat = self.seen.note(&header, errors, text.len());
        out(Rx::Message(Message {
            header,
            text,
            errors,
            complete,
            truncated: self.parser.truncated(),
            repeat,
        }));
        // A message cut by the next ZCZC: that one's header is read next.
    }
}
