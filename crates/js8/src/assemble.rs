//! Joining a message's frames. A message is a run of frames on one audio
//! frequency, the first marked [`FIRST`](crate::code::FIRST) and the last
//! [`LAST`](crate::code::LAST), one frame a slot. Frames are matched to an
//! open message by frequency (within `TOLERANCE_HZ`) and given to it in
//! order; a message no frame has joined for `timeout_s` is dropped (or
//! handed out as it is, if asked). ShackBox's own; JS8Core leaves this to
//! its host application.

use crate::code::{FIRST, LAST};
use crate::text::Text;

/// Longest joined message kept.
pub const MESSAGE_MAX: usize = 512;
/// How far apart in frequency two frames of a message may be, Hz.
pub const TOLERANCE_HZ: f32 = 10.0;

/// A frame's piece, as the message layer read it.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Piece {
    /// A command, call or heartbeat ([`crate::message::render`]'s text).
    Header,
    /// Text.
    Text,
}

#[derive(Clone, Copy)]
struct Open {
    used: bool,
    freq_hz: f32,
    last_s: u32,
    last_piece: Piece,
    text: Text<MESSAGE_MAX>,
}

const EMPTY: Open = Open {
    used: false,
    freq_hz: 0.0,
    last_s: 0,
    last_piece: Piece::Text,
    text: Text::new(),
};

/// What a frame did.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Event {
    /// It completed a message (now in [`Assembler::done`]).
    Complete,
    /// It joined or began a message still open.
    Open,
    /// A later frame with no open message at its frequency (its start was
    /// not heard): kept as the start of one.
    Orphan,
}

/// Up to `S` messages being joined at once.
pub struct Assembler<const S: usize> {
    open: [Open; S],
    done: Text<MESSAGE_MAX>,
    timeout_s: u32,
}

impl<const S: usize> Assembler<S> {
    /// Messages are dropped after `timeout_s` seconds with no frame.
    pub const fn new(timeout_s: u32) -> Self {
        Assembler {
            open: [EMPTY; S],
            done: Text::new(),
            timeout_s,
        }
    }

    /// The message the last [`Event::Complete`] finished.
    pub fn done(&self) -> &Text<MESSAGE_MAX> {
        &self.done
    }

    /// Drop messages older than the timeout at `now_s`.
    pub fn expire(&mut self, now_s: u32) {
        for o in self.open.iter_mut() {
            if o.used && now_s.saturating_sub(o.last_s) > self.timeout_s {
                o.used = false;
            }
        }
    }

    /// Open messages (for a display of what is arriving): frequency, text.
    pub fn pending(&self) -> impl Iterator<Item = (f32, &[u8])> {
        self.open
            .iter()
            .filter(|o| o.used)
            .map(|o| (o.freq_hz, o.text.as_bytes()))
    }

    /// Take a frame heard at `now_s` on `freq_hz` with frame type `kind`
    /// and its rendered `text`.
    pub fn push(&mut self, now_s: u32, freq_hz: f32, kind: u8, piece: Piece, text: &[u8]) -> Event {
        self.expire(now_s);
        let near = self
            .open
            .iter()
            .position(|o| o.used && libm::fabsf(o.freq_hz - freq_hz) <= TOLERANCE_HZ);
        let first = kind & FIRST != 0;
        let last = kind & LAST != 0;
        if first && last {
            if let Some(k) = near {
                self.open[k].used = false;
            }
            self.done.clear();
            self.done.push_bytes(text);
            return Event::Complete;
        }
        let (k, event) = match (first, near) {
            (false, Some(k)) => (k, Event::Open),
            (true, Some(k)) => {
                // A new message where an unfinished one was: start again.
                self.open[k].text.clear();
                (k, Event::Open)
            }
            (_, None) => {
                // A free entry, or the oldest one.
                let k = self.open.iter().position(|o| !o.used).unwrap_or_else(|| {
                    let mut k = 0;
                    for (i, o) in self.open.iter().enumerate() {
                        if o.last_s < self.open[k].last_s {
                            k = i;
                        }
                    }
                    k
                });
                self.open[k] = EMPTY;
                self.open[k].used = true;
                (k, if first { Event::Open } else { Event::Orphan })
            }
        };
        let o = &mut self.open[k];
        if !o.text.is_empty() && o.last_piece == Piece::Header {
            o.text.push(b' ');
        }
        o.text.push_bytes(text);
        o.freq_hz = freq_hz;
        o.last_s = now_s;
        o.last_piece = piece;
        if last {
            self.done = o.text;
            o.used = false;
            return Event::Complete;
        }
        event
    }
}
