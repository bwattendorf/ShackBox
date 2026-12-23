//! CI-V frames: `FE FE <to> <from> <cmd> [sub] [data] FD`.
//!
//! `FB` as the command byte is OK, `FA` is NG. `FC` on the bus is the
//! jammer code a station sends when it detects a collision: a frame that
//! contains it is thrown away.

/// Preamble byte (sent twice).
pub const PREAMBLE: u8 = 0xFE;
/// End of message.
pub const EOM: u8 = 0xFD;
/// OK reply code.
pub const OK: u8 = 0xFB;
/// NG reply code.
pub const NG: u8 = 0xFA;
/// Collision (jammer) code.
pub const JAM: u8 = 0xFC;
/// Broadcast / transceive address.
pub const BROADCAST: u8 = 0x00;

/// Longest payload (sub command + data) kept. `1A 00` memory contents
/// are 1 + 68 bytes; anything longer is junk.
pub const MAX_PAYLOAD: usize = 80;
/// Longest encoded frame.
pub const MAX_FRAME: usize = MAX_PAYLOAD + 6;

/// One frame. `payload` is everything after the command byte (sub
/// command and data together, since sub commands are 0, 1 or more bytes).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Frame {
    pub to: u8,
    pub from: u8,
    pub cmd: u8,
    len: u8,
    buf: [u8; MAX_PAYLOAD],
}

impl Frame {
    /// A frame with this payload; `None` if the payload is too long or
    /// contains a byte reserved for framing (FC, FD, FE).
    pub fn new(to: u8, from: u8, cmd: u8, payload: &[u8]) -> Option<Self> {
        if payload.len() > MAX_PAYLOAD || payload.iter().any(|&b| b >= JAM && b != 0xFF) {
            return None;
        }
        if [to, from, cmd].iter().any(|&b| b >= JAM && b != 0xFF) {
            return None;
        }
        let mut buf = [0u8; MAX_PAYLOAD];
        buf.get_mut(..payload.len())?.copy_from_slice(payload);
        Some(Frame {
            to,
            from,
            cmd,
            len: payload.len() as u8,
            buf,
        })
    }

    /// Sub command and data.
    pub fn payload(&self) -> &[u8] {
        self.buf.get(..usize::from(self.len)).unwrap_or(&[])
    }

    /// Encode into `out`; returns the length, or `None` if `out` is short.
    pub fn encode(&self, out: &mut [u8]) -> Option<usize> {
        let p = self.payload();
        let n = p.len() + 6;
        let o = out.get_mut(..n)?;
        let (head, rest) = o.split_at_mut(5);
        head.copy_from_slice(&[PREAMBLE, PREAMBLE, self.to, self.from, self.cmd]);
        let (body, end) = rest.split_at_mut(p.len());
        body.copy_from_slice(p);
        end.copy_from_slice(&[EOM]);
        Some(n)
    }

    /// OK reply to `req`, from `me`.
    pub fn ok(me: u8, to: u8) -> Self {
        Frame {
            to,
            from: me,
            cmd: OK,
            len: 0,
            buf: [0; MAX_PAYLOAD],
        }
    }

    /// NG reply.
    pub fn ng(me: u8, to: u8) -> Self {
        Frame {
            to,
            from: me,
            cmd: NG,
            len: 0,
            buf: [0; MAX_PAYLOAD],
        }
    }
}

/// What the parser saw.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Event {
    /// A whole frame.
    Frame(Frame),
    /// A jammer code: the frame in progress was dropped.
    Collision,
    /// A frame that was too short or too long was dropped.
    Junk,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum St {
    Idle,
    Pre1,
    Body,
}

/// Byte-at-a-time frame parser.
#[derive(Clone, Debug)]
pub struct Parser {
    st: St,
    n: usize,
    buf: [u8; MAX_PAYLOAD + 3],
    overflow: bool,
}

impl Default for Parser {
    fn default() -> Self {
        Self::new()
    }
}

impl Parser {
    pub const fn new() -> Self {
        Parser {
            st: St::Idle,
            n: 0,
            buf: [0; MAX_PAYLOAD + 3],
            overflow: false,
        }
    }

    /// Forget any partial frame.
    pub fn reset(&mut self) {
        self.st = St::Idle;
        self.n = 0;
        self.overflow = false;
    }

    /// Feed one byte.
    pub fn push(&mut self, b: u8) -> Option<Event> {
        if b == JAM {
            let was = self.st != St::Idle;
            self.reset();
            return was.then_some(Event::Collision);
        }
        match self.st {
            St::Idle => {
                if b == PREAMBLE {
                    self.st = St::Pre1;
                }
                None
            }
            St::Pre1 => {
                if b == PREAMBLE {
                    self.st = St::Body;
                    self.n = 0;
                    self.overflow = false;
                } else {
                    self.st = St::Idle;
                }
                None
            }
            St::Body => {
                if b == PREAMBLE {
                    // Extra preamble bytes before the address are allowed;
                    // one in the middle of a frame starts a new frame.
                    let junk = self.n > 0;
                    self.n = 0;
                    self.overflow = false;
                    return junk.then_some(Event::Junk);
                }
                if b == EOM {
                    let ev = self.finish();
                    self.reset();
                    return Some(ev);
                }
                match self.buf.get_mut(self.n) {
                    Some(slot) => {
                        *slot = b;
                        self.n += 1;
                    }
                    None => self.overflow = true,
                }
                None
            }
        }
    }

    fn finish(&self) -> Event {
        if self.overflow {
            return Event::Junk;
        }
        match self.buf.get(..self.n) {
            Some([to, from, cmd, rest @ ..]) => match Frame::new(*to, *from, *cmd, rest) {
                Some(f) => Event::Frame(f),
                None => Event::Junk,
            },
            _ => Event::Junk,
        }
    }
}

/// Result of comparing the bus against what we just sent.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum EchoResult {
    /// More bytes to come.
    Pending,
    /// Our whole frame came back unchanged.
    Echoed,
    /// A byte differed (or a jammer was seen): send [`JAM`] three times,
    /// wait, and send again.
    Collision,
}

/// On the one-wire CI-V bus every byte a station sends comes back to it.
/// Load the frame just sent and feed every received byte while it lasts.
#[derive(Clone, Debug)]
pub struct EchoCheck {
    sent: [u8; MAX_FRAME],
    len: usize,
    pos: usize,
    active: bool,
}

impl Default for EchoCheck {
    fn default() -> Self {
        Self::new()
    }
}

impl EchoCheck {
    pub const fn new() -> Self {
        EchoCheck {
            sent: [0; MAX_FRAME],
            len: 0,
            pos: 0,
            active: false,
        }
    }

    /// Start checking `bytes` (the encoded frame just sent). Returns false
    /// (and checks nothing) if it is longer than a frame.
    pub fn start(&mut self, bytes: &[u8]) -> bool {
        let Some(dst) = self.sent.get_mut(..bytes.len()) else {
            self.active = false;
            return false;
        };
        dst.copy_from_slice(bytes);
        self.len = bytes.len();
        self.pos = 0;
        self.active = !bytes.is_empty();
        true
    }

    /// True while bytes are still expected.
    pub fn active(&self) -> bool {
        self.active
    }

    /// Feed one received byte.
    pub fn push(&mut self, b: u8) -> EchoResult {
        if !self.active {
            return EchoResult::Pending;
        }
        let want = self.sent.get(self.pos).copied();
        if b == JAM || want != Some(b) {
            self.active = false;
            return EchoResult::Collision;
        }
        self.pos += 1;
        if self.pos >= self.len {
            self.active = false;
            EchoResult::Echoed
        } else {
            EchoResult::Pending
        }
    }
}
