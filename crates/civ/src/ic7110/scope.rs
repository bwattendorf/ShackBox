//! The scope's line over USB (`27 00`): eleven frames, the first with where
//! it is, the other ten with 475 points of 0..=160 between them.
//!
//! A line with a piece missing is thrown away whole: a shifted line shows
//! signals where there are none. Over Wi-Fi the line comes in one long
//! frame; that is not read here.

use super::{Band, ADDR};
use crate::bcd;
use crate::frame::{Frame, BROADCAST};
use crate::CONTROLLER_ADDR;

pub const POINTS: usize = 475;
/// The highest value a point has.
pub const TOP: u8 = 160;
const PIECES: u8 = 11;

/// What part of the spectrum the line shows, in Hz.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum View {
    /// Centre mode: the centre, and the number of the radio's SPAN setting.
    Center { hz: i64, span: i64 },
    /// Fixed and scroll modes: the two edges. The lower one can be below 0.
    Edges { lo: i64, hi: i64 },
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Line {
    /// A whole line is ready in [`Scope::points`].
    Ready { band: Band, view: View },
    /// The radio says the scope is off the frequency: there is no line.
    OutOfRange { band: Band, view: View },
    /// Something was missing or wrong; waiting for the next first piece.
    Lost,
}

#[derive(Clone, Copy, Debug)]
struct Head {
    band: Band,
    view: View,
    next: u8,
}

#[derive(Clone, Debug)]
pub struct Scope {
    head: Option<Head>,
    n: usize,
    buf: [u8; POINTS],
}

impl Default for Scope {
    fn default() -> Self {
        Self::new()
    }
}

/// A scope frequency: like the radio's other ones, but "F" as the 1 GHz
/// digit means below zero.
fn signed_hz(b: &[u8]) -> Option<i64> {
    let [a, c, d, e, top] = b else {
        return None;
    };
    let neg = top >> 4 == 0xF;
    let top = if neg { top & 0x0F } else { *top };
    let v = i64::try_from(bcd::bcd_to_freq(&[*a, *c, *d, *e, top])?).ok()?;
    Some(if neg { -v } else { v })
}

fn view(mode: u8, info: &[u8]) -> Option<View> {
    let (a, b) = (signed_hz(info.get(..5)?)?, signed_hz(info.get(5..)?)?);
    match mode {
        0 if a >= 0 && b > 0 => Some(View::Center { hz: a, span: b }),
        1..=3 if a < b => Some(View::Edges { lo: a, hi: b }),
        _ => None,
    }
}

impl Scope {
    pub const fn new() -> Self {
        Scope {
            head: None,
            n: 0,
            buf: [0; POINTS],
        }
    }

    /// The points of the last whole line, while [`Line::Ready`] was the last
    /// thing said; empty otherwise.
    pub fn points(&self) -> &[u8] {
        if self.head.is_none() && self.n == POINTS {
            &self.buf
        } else {
            &[]
        }
    }

    fn drop_line(&mut self) {
        self.head = None;
        self.n = 0;
    }

    fn lost(&mut self) -> Option<Line> {
        let had = self.head.is_some();
        self.drop_line();
        had.then_some(Line::Lost)
    }

    /// Give it every frame; the ones that are not scope lines are left alone.
    pub fn push(&mut self, f: &Frame) -> Option<Line> {
        if f.from != ADDR || !(f.to == CONTROLLER_ADDR || f.to == BROADCAST) || f.cmd != 0x27 {
            return None;
        }
        let [0x00, band, order, max, rest @ ..] = f.payload() else {
            return None;
        };
        let (Some(band), Some(order), Some(PIECES)) =
            (Band::from_byte(*band), bcd::bcd1(*order), bcd::bcd1(*max))
        else {
            return self.lost();
        };
        if order == 1 {
            return self.first(band, rest);
        }
        let mut h = self.head?;
        let end = self.n.saturating_add(rest.len());
        let room = self.buf.get_mut(self.n..end);
        let (Some(room), true) = (
            room,
            h.band == band && h.next == order && !rest.is_empty() && rest.iter().all(|&p| p <= TOP),
        ) else {
            return self.lost();
        };
        room.copy_from_slice(rest);
        self.n = end;
        if order < PIECES {
            h.next = order + 1;
            self.head = Some(h);
            return None;
        }
        if self.n != POINTS {
            return self.lost();
        }
        self.head = None;
        Some(Line::Ready { band, view: h.view })
    }

    fn first(&mut self, band: Band, rest: &[u8]) -> Option<Line> {
        // a line that was still open is lost, but this one can be good
        let had = self.head.is_some();
        self.drop_line();
        let parsed = match rest {
            [mode, info @ .., out] if info.len() == 10 => view(*mode, info).map(|v| (v, *out)),
            _ => None,
        };
        match parsed {
            Some((view, 0)) => {
                self.head = Some(Head {
                    band,
                    view,
                    next: 2,
                });
                had.then_some(Line::Lost)
            }
            Some((view, 1)) => Some(Line::OutOfRange { band, view }),
            _ => Some(Line::Lost),
        }
    }
}
