//! Blocks to messages: multi-block reassembly, repeats, and what the text
//! says (flight, message number, position).
//!
//! A block ending in ETB is followed by more of the same message. A
//! following block is joined on when it comes from the same address and
//! mode and its block id is the next one (`0`..`9` then `0` again for
//! downlinks, `A`..`Z` then `a`..`z` then `A` again for uplinks: **our
//! assumption**, the public descriptions give the id ranges but not the
//! order). The same block id again replaces the last block (a resend).
//! Anything else ends the message being built, which is then given as
//! incomplete, and each block is given on its own. Blocks that fail the
//! BCS are always given on their own, marked failed, and never joined.

use crate::block::{Block, TEXT_MAX};

/// Text kept for one reassembled message: four full blocks. A longer one
/// is given in parts, each marked incomplete.
pub const MSG_TEXT_MAX: usize = 4 * TEXT_MAX;

/// A message (one block, or several joined).
#[derive(Clone, Copy, Debug)]
pub struct Message<'a> {
    /// Mode character (`2`: category A).
    pub mode: u8,
    /// The address field as sent: the aircraft registration, padded to 7
    /// (see [`Message::registration`]).
    pub address: [u8; 7],
    /// Technical acknowledgement (NAK is 0x15).
    pub ack: u8,
    pub label: [u8; 2],
    /// The (first) block's id.
    pub block_id: u8,
    /// 7-bit text, all blocks joined.
    pub text: &'a [u8],
    /// Blocks joined.
    pub blocks: u8,
    /// Characters with wrong parity, all blocks.
    pub parity_errors: u16,
    /// Every block passed the BCS check. A failed message is shown as
    /// failed, never as good.
    pub bcs_ok: bool,
    /// The last block ended in ETX (nothing missing at the end).
    pub complete: bool,
}

/// A position from the text (see [`Message::position`]).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Position {
    /// Latitude, thousandths of a degree, north positive (unconfirmed
    /// scaling: see [`Message::position`]).
    pub lat_mdeg: i32,
    /// Longitude, thousandths of a degree, east positive.
    pub lon_mdeg: i32,
    /// Where the position (its N/S letter) starts in the text: the raw
    /// characters are `text[at..at + 13]`.
    pub at: usize,
}

/// A downlink (aircraft to ground): the block id is a digit.
pub fn is_downlink(block_id: u8) -> bool {
    block_id.is_ascii_digit()
}

impl Message<'_> {
    /// The registration: the address without its leading padding (`.` or
    /// space; padding with dots is how it is commonly shown, assumed here).
    pub fn registration(&self) -> &[u8] {
        let n = self
            .address
            .iter()
            .take_while(|&&c| c == b'.' || c == b' ')
            .count();
        let mut a: &[u8] = &self.address[n..];
        while let [rest @ .., b' '] = a {
            a = rest;
        }
        a
    }

    pub fn downlink(&self) -> bool {
        is_downlink(self.block_id)
    }

    /// A downlink's text starts with a 4-character message number and a
    /// 6-character flight id (Wavecom's page; the Commons sample reads
    /// `L05A` `CI5118`).
    pub fn msg_no(&self) -> Option<&[u8]> {
        (self.downlink() && self.text.len() >= 10).then(|| &self.text[..4])
    }

    /// See [`Message::msg_no`].
    pub fn flight(&self) -> Option<&[u8]> {
        (self.downlink() && self.text.len() >= 10).then(|| &self.text[4..10])
    }

    /// A position in labels `H1` and `20`: `POS` then N or S and five
    /// digits, E or W and six digits (`POSN43312W123174`), as airframes.io's
    /// notes describe it. **Unconfirmed units**: read here as thousandths
    /// of a degree (43.312, -123.174) as those notes do; it could as well
    /// be degrees and tenths of minutes (43 deg 31.2 min). Keep the raw
    /// text next to it (see [`Position::at`]). `None` for other labels,
    /// no such text, or values out of range.
    pub fn position(&self) -> Option<Position> {
        if self.label != *b"H1" && self.label != *b"20" {
            return None;
        }
        let t = self.text;
        (0..t.len().saturating_sub(2))
            .filter(|&i| &t[i..i + 3] == b"POS")
            .find_map(|i| parse_pos(t, i + 3))
    }
}

fn digits(t: &[u8]) -> Option<i32> {
    t.iter().try_fold(0i32, |a, &c| {
        c.is_ascii_digit().then(|| a * 10 + (c - b'0') as i32)
    })
}

/// `[NS]ddddd[EW]dddddd` at `at`.
fn parse_pos(t: &[u8], at: usize) -> Option<Position> {
    let p = t.get(at..at + 13)?;
    let ns = match p[0] {
        b'N' => 1,
        b'S' => -1,
        _ => return None,
    };
    let ew = match p[6] {
        b'E' => 1,
        b'W' => -1,
        _ => return None,
    };
    let lat = digits(&p[1..6])?;
    let lon = digits(&p[7..13])?;
    if lat > 90_000 || lon > 180_000 {
        return None;
    }
    Some(Position {
        lat_mdeg: ns * lat,
        lon_mdeg: ew * lon,
        at,
    })
}

/// The block id that follows `id` (our assumption, see the module docs).
pub fn next_block_id(id: u8) -> Option<u8> {
    match id {
        b'0'..=b'8' | b'A'..=b'Y' | b'a'..=b'y' => Some(id + 1),
        b'9' => Some(b'0'),
        b'Z' => Some(b'a'),
        b'z' => Some(b'A'),
        _ => None,
    }
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Stats {
    /// Blocks that passed the BCS check.
    pub good: u32,
    /// Blocks that failed it.
    pub failed: u32,
    /// Good blocks heard again (resends): not given twice.
    pub repeats: u32,
}

/// The message being built from ETB blocks.
struct Partial {
    mode: u8,
    address: [u8; 7],
    ack: u8,
    label: [u8; 2],
    first_id: u8,
    last_id: u8,
    text: [u8; MSG_TEXT_MAX],
    len: usize,
    /// Where the last block's text starts (to replace it on a resend).
    last_at: usize,
    blocks: u8,
    parity_errors: u16,
}

pub struct Assembler {
    part: Partial,
    building: bool,
    /// A single block's text, stripped of parity.
    one: [u8; TEXT_MAX],
    /// The last good block: address, block id, BCS (to drop resends).
    last_good: Option<([u8; 7], u8, u16)>,
    stats: Stats,
}

impl Default for Assembler {
    fn default() -> Self {
        Self::new()
    }
}

impl Assembler {
    pub const fn new() -> Assembler {
        Assembler {
            part: Partial {
                mode: 0,
                address: [0; 7],
                ack: 0,
                label: [0; 2],
                first_id: 0,
                last_id: 0,
                text: [0; MSG_TEXT_MAX],
                len: 0,
                last_at: 0,
                blocks: 0,
                parity_errors: 0,
            },
            building: false,
            one: [0; TEXT_MAX],
            last_good: None,
            stats: Stats {
                good: 0,
                failed: 0,
                repeats: 0,
            },
        }
    }

    pub fn stats(&self) -> Stats {
        self.stats
    }

    /// A multi-block message is waiting for its next block.
    pub fn building(&self) -> bool {
        self.building
    }

    /// A finished block in; messages out.
    pub fn block(&mut self, b: &Block, out: &mut dyn FnMut(&Message)) {
        if !b.bcs_ok {
            self.stats.failed = self.stats.failed.wrapping_add(1);
            self.single(b, out);
            return;
        }
        self.stats.good = self.stats.good.wrapping_add(1);
        let key = (b.address(), b.block_id(), b.bcs);
        if self.last_good == Some(key) {
            self.stats.repeats = self.stats.repeats.wrapping_add(1);
            return;
        }
        self.last_good = Some(key);
        if self.building {
            let p = &self.part;
            let same = p.address == b.address() && p.mode == b.mode();
            if same && b.block_id() == p.last_id {
                // A resend of the last block (a changed one: an exact
                // repeat was dropped above).
                self.part.len = self.part.last_at;
                self.part.blocks = self.part.blocks.saturating_sub(1);
                if self.append(b) {
                    self.finish_if_last(b, out);
                    return;
                }
            } else if same && next_block_id(p.last_id) == Some(b.block_id()) && self.append(b) {
                self.finish_if_last(b, out);
                return;
            }
            // Not a continuation, or no room: give what was built.
            self.flush(out);
        }
        if b.last() {
            self.single(b, out);
        } else {
            let p = &mut self.part;
            p.mode = b.mode();
            p.address = b.address();
            p.ack = b.ack();
            p.label = b.label();
            p.first_id = b.block_id();
            p.len = 0;
            p.blocks = 0;
            p.parity_errors = 0;
            self.building = self.append(b);
        }
    }

    /// After a long quiet spell: give the message being built (as
    /// incomplete) and forget the last block, so the same block heard
    /// much later is given again.
    pub fn quiet(&mut self, out: &mut dyn FnMut(&Message)) {
        self.flush(out);
        self.last_good = None;
    }

    /// Give the message being built (incomplete) now: no more blocks are
    /// expected (a timeout, or the receiver stopping).
    pub fn flush(&mut self, out: &mut dyn FnMut(&Message)) {
        if !self.building {
            return;
        }
        self.building = false;
        let p = &self.part;
        out(&Message {
            mode: p.mode,
            address: p.address,
            ack: p.ack,
            label: p.label,
            block_id: p.first_id,
            text: &p.text[..p.len],
            blocks: p.blocks,
            parity_errors: p.parity_errors,
            bcs_ok: true,
            complete: false,
        });
    }

    /// Add a good block's text; `false` (nothing added) when it does not
    /// fit.
    fn append(&mut self, b: &Block) -> bool {
        let p = &mut self.part;
        let n = b.text_len();
        let Some(dst) = p.text.get_mut(p.len..p.len + n) else {
            return false;
        };
        for (d, c) in dst.iter_mut().zip(b.text()) {
            *d = c;
        }
        p.last_at = p.len;
        p.len += n;
        p.last_id = b.block_id();
        p.blocks = p.blocks.saturating_add(1);
        p.parity_errors = p.parity_errors.saturating_add(b.parity_errors);
        true
    }

    fn finish_if_last(&mut self, b: &Block, out: &mut dyn FnMut(&Message)) {
        if !b.last() {
            return;
        }
        self.building = false;
        let p = &self.part;
        out(&Message {
            mode: p.mode,
            address: p.address,
            ack: p.ack,
            label: p.label,
            block_id: p.first_id,
            text: &p.text[..p.len],
            blocks: p.blocks,
            parity_errors: p.parity_errors,
            bcs_ok: true,
            complete: true,
        });
    }

    fn single(&mut self, b: &Block, out: &mut dyn FnMut(&Message)) {
        let n = b.text_len().min(TEXT_MAX);
        for (d, c) in self.one.iter_mut().zip(b.text()) {
            *d = c;
        }
        out(&Message {
            mode: b.mode(),
            address: b.address(),
            ack: b.ack(),
            label: b.label(),
            block_id: b.block_id(),
            text: &self.one[..n],
            blocks: 1,
            parity_errors: b.parity_errors,
            bcs_ok: b.bcs_ok,
            complete: b.last(),
        });
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn msg<'a>(label: &[u8; 2], text: &'a [u8], id: u8) -> Message<'a> {
        Message {
            mode: b'2',
            address: *b".N123AB",
            ack: 0x15,
            label: *label,
            block_id: id,
            text,
            blocks: 1,
            parity_errors: 0,
            bcs_ok: true,
            complete: true,
        }
    }

    #[test]
    fn registration_flight_and_number() {
        let m = msg(b"B9", b"L05ACI5118/KLAX", b'2');
        assert_eq!(m.registration(), b"N123AB");
        assert_eq!(m.msg_no(), Some(&b"L05A"[..]));
        assert_eq!(m.flight(), Some(&b"CI5118"[..]));
        let up = msg(b"B9", b"L05ACI5118/KLAX", b'A');
        assert_eq!((up.msg_no(), up.flight()), (None, None));
        assert_eq!(msg(b"B9", b"SHORT", b'2').flight(), None);
        let mut m = msg(b"B9", b"", b'2');
        m.address = *b"B-18722";
        assert_eq!(m.registration(), b"B-18722");
    }

    #[test]
    fn positions_in_h1_and_20() {
        let m = msg(b"H1", b"M01AXX0001POSN43312W123174,ABC", b'1');
        let p = m.position().unwrap();
        assert_eq!((p.lat_mdeg, p.lon_mdeg), (43_312, -123_174));
        assert_eq!(&m.text[p.at..p.at + 13], b"N43312W123174");
        let m = msg(b"20", b"POSS38160E077075", b'1');
        assert_eq!(
            m.position().map(|p| (p.lat_mdeg, p.lon_mdeg)),
            Some((-38_160, 77_075))
        );
        // The first POS that parses wins.
        let m = msg(b"20", b"POSITION POSN01000E002000", b'1');
        assert_eq!(
            m.position().map(|p| (p.lat_mdeg, p.lon_mdeg)),
            Some((1000, 2000))
        );
    }

    #[test]
    fn no_position_where_there_is_none() {
        assert_eq!(
            msg(b"B9", b"POSN43312W123174", b'1').position(),
            None,
            "other label"
        );
        assert_eq!(
            msg(b"H1", b"POSN4331W123174", b'1').position(),
            None,
            "short"
        );
        assert_eq!(msg(b"H1", b"POSN43312X123174", b'1').position(), None);
        assert_eq!(
            msg(b"H1", b"POSN93312W123174", b'1').position(),
            None,
            "range"
        );
        assert_eq!(msg(b"H1", b"POSN43312W1231", b'1').position(), None, "cut");
        assert_eq!(msg(b"H1", b"PO", b'1').position(), None);
        assert_eq!(msg(b"H1", b"", b'1').position(), None);
    }

    #[test]
    fn block_id_order() {
        assert_eq!(next_block_id(b'0'), Some(b'1'));
        assert_eq!(next_block_id(b'9'), Some(b'0'));
        assert_eq!(next_block_id(b'Z'), Some(b'a'));
        assert_eq!(next_block_id(b'z'), Some(b'A'));
        assert_eq!(next_block_id(0x15), None);
    }
}
