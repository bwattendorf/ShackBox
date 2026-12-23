//! The messages between nodes, and what a node does with them.
//!
//! Every message: "FD", version 1, type, sender node; the body; CRC-16
//! (X.25, low byte first) of everything before it. Little-endian numbers.
//!
//! | type | body |
//! |---|---|
//! | 1 STATUS | count, then count x (node, entries held u32) |
//! | 2 REQUEST | to node, of node, from entry u32, how many (1..32) |
//! | 3 ENTRY | node, entry u32, kind: 0 contact (time u32, kHz u32, mode, call, class, section: each text a length byte and its bytes), 1 void (node, entry u32) |

use crate::{Contact, Entry, Log, Mode, Text, What, MAX_NODES};

/// Longest message.
pub const MSG_MAX: usize = 7 + 1 + 5 * MAX_NODES;
/// Entries sent for one REQUEST at most.
pub const REQ_MAX: u8 = 32;

const STATUS: u8 = 1;
const REQUEST: u8 = 2;
const ENTRY: u8 = 3;

fn crc16(data: &[u8]) -> u16 {
    let mut crc: u16 = 0xFFFF;
    for &b in data {
        crc ^= b as u16;
        for _ in 0..8 {
            crc = if crc & 1 != 0 {
                (crc >> 1) ^ 0x8408
            } else {
                crc >> 1
            };
        }
    }
    !crc
}

struct W<'a> {
    b: &'a mut [u8],
    n: usize,
}

impl W<'_> {
    fn u8(&mut self, v: u8) -> Option<()> {
        *self.b.get_mut(self.n)? = v;
        self.n += 1;
        Some(())
    }
    fn u32(&mut self, v: u32) -> Option<()> {
        for x in v.to_le_bytes() {
            self.u8(x)?;
        }
        Some(())
    }
    fn text(&mut self, t: &[u8]) -> Option<()> {
        self.u8(t.len() as u8)?;
        for &c in t {
            self.u8(c)?;
        }
        Some(())
    }
    fn head(&mut self, kind: u8, sender: u8) -> Option<()> {
        self.u8(b'F')?;
        self.u8(b'D')?;
        self.u8(1)?;
        self.u8(kind)?;
        self.u8(sender)
    }
    fn finish(mut self) -> Option<usize> {
        let c = crc16(self.b.get(..self.n)?);
        self.u8(c as u8)?;
        self.u8((c >> 8) as u8)?;
        Some(self.n)
    }
}

struct R<'a> {
    b: &'a [u8],
    n: usize,
}

impl R<'_> {
    fn u8(&mut self) -> Option<u8> {
        let v = *self.b.get(self.n)?;
        self.n += 1;
        Some(v)
    }
    fn u32(&mut self) -> Option<u32> {
        let mut v = [0u8; 4];
        for x in v.iter_mut() {
            *x = self.u8()?;
        }
        Some(u32::from_le_bytes(v))
    }
    fn text<const N: usize>(&mut self) -> Option<Text<N>> {
        let len = self.u8()? as usize;
        let s = self.b.get(self.n..self.n + len)?;
        self.n += len;
        Text::new(s)
    }
}

/// A STATUS message for this node's log.
pub fn status<const N: usize>(log: &Log<N>, out: &mut [u8]) -> Option<usize> {
    let mut w = W { b: out, n: 0 };
    w.head(STATUS, log.me())?;
    let nodes = log.nodes();
    w.u8(nodes.len() as u8)?;
    for &(node, have) in nodes {
        w.u8(node)?;
        w.u32(have)?;
    }
    w.finish()
}

/// An ENTRY message.
pub fn entry(sender: u8, e: &Entry, out: &mut [u8]) -> Option<usize> {
    let mut w = W { b: out, n: 0 };
    w.head(ENTRY, sender)?;
    w.u8(e.node)?;
    w.u32(e.seq)?;
    match e.what {
        What::Contact(c) => {
            w.u8(0)?;
            w.u32(c.time)?;
            w.u32(c.khz)?;
            w.u8(c.mode.code())?;
            w.text(c.call.as_bytes())?;
            w.text(c.class.as_bytes())?;
            w.text(c.section.as_bytes())?;
        }
        What::Void { node, seq } => {
            w.u8(1)?;
            w.u8(node)?;
            w.u32(seq)?;
        }
    }
    w.finish()
}

/// A REQUEST message.
pub fn request(sender: u8, to: u8, of: u8, from: u32, count: u8, out: &mut [u8]) -> Option<usize> {
    let mut w = W { b: out, n: 0 };
    w.head(REQUEST, sender)?;
    w.u8(to)?;
    w.u8(of)?;
    w.u32(from)?;
    w.u8(count)?;
    w.finish()
}

/// A message, read and checked.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Msg {
    Status {
        sender: u8,
        n: usize,
        nodes: [(u8, u32); MAX_NODES],
    },
    Request {
        sender: u8,
        to: u8,
        of: u8,
        from: u32,
        count: u8,
    },
    Entry {
        sender: u8,
        entry: Entry,
    },
}

impl Msg {
    /// The node that sent it.
    pub fn sender(&self) -> u8 {
        match *self {
            Msg::Status { sender, .. }
            | Msg::Request { sender, .. }
            | Msg::Entry { sender, .. } => sender,
        }
    }
}

/// The sender of a good message (for "last heard" times), `None` if it is
/// not one.
pub fn sender(b: &[u8]) -> Option<u8> {
    parse(b).map(|m| m.sender())
}

/// Read a message; `None` if it is not one (bad CRC, version, layout).
pub fn parse(b: &[u8]) -> Option<Msg> {
    if b.len() < 7 || b.len() > 255 {
        return None;
    }
    let (body, c) = b.split_at(b.len() - 2);
    if crc16(body) != u16::from_le_bytes([*c.first()?, *c.get(1)?]) {
        return None;
    }
    let mut r = R { b: body, n: 0 };
    if r.u8()? != b'F' || r.u8()? != b'D' || r.u8()? != 1 {
        return None;
    }
    let kind = r.u8()?;
    let sender = r.u8()?;
    if sender == 0 {
        return None;
    }
    let m = match kind {
        STATUS => {
            let n = r.u8()? as usize;
            if n > MAX_NODES {
                return None;
            }
            let mut nodes = [(0u8, 0u32); MAX_NODES];
            for s in nodes.iter_mut().take(n) {
                *s = (r.u8()?, r.u32()?);
            }
            Msg::Status { sender, n, nodes }
        }
        REQUEST => Msg::Request {
            sender,
            to: r.u8()?,
            of: r.u8()?,
            from: r.u32()?,
            count: r.u8()?.min(REQ_MAX),
        },
        ENTRY => {
            let node = r.u8()?;
            let seq = r.u32()?;
            let what = match r.u8()? {
                0 => What::Contact(Contact {
                    time: r.u32()?,
                    khz: r.u32()?,
                    mode: Mode::from_code(r.u8()?)?,
                    call: r.text()?,
                    class: r.text()?,
                    section: r.text()?,
                }),
                1 => What::Void {
                    node: r.u8()?,
                    seq: r.u32()?,
                },
                _ => return None,
            };
            Msg::Entry {
                sender,
                entry: Entry { node, seq, what },
            }
        }
        _ => return None,
    };
    if r.n != body.len() {
        return None;
    }
    Some(m)
}

/// Take a received message into the log; `send` is called with each
/// message to broadcast in answer (REQUESTs for what this node lacks,
/// ENTRYs for a REQUEST addressed to it). Malformed messages and this
/// node's own echoes are ignored.
pub fn handle<const N: usize>(log: &mut Log<N>, b: &[u8], send: &mut dyn FnMut(&[u8])) {
    let Some(m) = parse(b) else { return };
    let me = log.me();
    let mut out = [0u8; MSG_MAX];
    match m {
        Msg::Entry { sender, entry: e } => {
            if sender != me {
                // Errors (full log, too many nodes, invalid) leave the gap,
                // which STATUS will show again.
                let _ = log.take(e);
            }
        }
        Msg::Status { sender, n, nodes } => {
            if sender == me {
                return;
            }
            for &(node, theirs) in nodes.iter().take(n) {
                if node == me {
                    // This node's own entries the others hold (after a
                    // restart): number new ones above them.
                    log.heard_own(theirs);
                }
                let ours = log.have(node);
                if theirs > ours && node != 0 {
                    let count = (theirs - ours).min(REQ_MAX as u32) as u8;
                    if let Some(len) = request(me, sender, node, ours + 1, count, &mut out) {
                        if let Some(msg) = out.get(..len) {
                            send(msg);
                        }
                    }
                }
            }
        }
        Msg::Request {
            to,
            of,
            from,
            count,
            ..
        } => {
            if to != me {
                return;
            }
            for k in 0..count as u32 {
                let Some(e) = log.get(of, from.saturating_add(k)).copied() else {
                    break;
                };
                if let Some(len) = entry(me, &e, &mut out) {
                    if let Some(msg) = out.get(..len) {
                        send(msg);
                    }
                }
            }
        }
    }
}
