//! A MarsChat frame: WSPR's 50 message bits read another way.
//!
//! The bits are numbered in the order they are sent, b0 first. As a `u64`
//! here, b0 is bit 49 ([`wspr::Packed::bits`]). Fields, in order:
//!
//! | bits      | field                                              |
//! |-----------|----------------------------------------------------|
//! | b0        | marker, 1 for MarsChat                             |
//! | b1-b2     | frame type ([`Kind`])                              |
//! | b3-b5     | sequence number, counting 0 to 7 and round again   |
//! | b6-b8     | sequence number last received from the other side  |
//! | b9        | encrypted (not allowed on amateur bands)           |
//! | b10       | more fragments follow                              |
//! | b11       | show the text in Cyrillic                          |
//! | b12-b41   | payload: five 6-bit codes, the first in b12-b17    |
//! | b42-b49   | CRC-8 of b0-b41                                    |
//!
//! The CRC is CRC-8/AUTOSAR (polynomial 0x2F, start 0xFF, result inverted,
//! no reflection) over b0..b41 written as six bytes, most significant bit
//! first, the six bits after b41 zero.

/// What a frame is for.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    /// Text to anyone listening; no acknowledgements.
    Beacon,
    /// Text in a two-way chat, acknowledged and repeated until it is.
    Data,
    /// Nothing to say: keeps a chat going and reports how the other side
    /// is heard ([`Report`]).
    Ack,
    /// Protocol signalling ([`Control`]).
    Ctrl,
}

impl Kind {
    pub const fn from_bits(v: u8) -> Kind {
        match v & 3 {
            0 => Kind::Beacon,
            1 => Kind::Data,
            2 => Kind::Ack,
            _ => Kind::Ctrl,
        }
    }

    pub const fn bits(self) -> u8 {
        match self {
            Kind::Beacon => 0,
            Kind::Data => 1,
            Kind::Ack => 2,
            Kind::Ctrl => 3,
        }
    }

    /// Carries text.
    pub const fn is_text(self) -> bool {
        matches!(self, Kind::Beacon | Kind::Data)
    }
}

/// Flag bits as kept in [`Frame::flags`].
pub const FLAG_ENCRYPTED: u8 = 1;
pub const FLAG_MORE: u8 = 2;
pub const FLAG_CYRILLIC: u8 = 4;

/// One frame's fields.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Frame {
    pub kind: Kind,
    /// 0..=7.
    pub seq: u8,
    /// 0..=7.
    pub ack: u8,
    /// [`FLAG_ENCRYPTED`], [`FLAG_MORE`], [`FLAG_CYRILLIC`].
    pub flags: u8,
    /// 30 bits.
    pub payload: u32,
}

impl Frame {
    /// The five 6-bit codes of the payload, in the order sent.
    pub fn codes(&self) -> [u8; 5] {
        let mut c = [0u8; 5];
        for (i, o) in c.iter_mut().enumerate() {
            *o = ((self.payload >> (24 - 6 * i)) & 0x3F) as u8;
        }
        c
    }

    pub const fn encrypted(&self) -> bool {
        self.flags & FLAG_ENCRYPTED != 0
    }

    pub const fn more(&self) -> bool {
        self.flags & FLAG_MORE != 0
    }

    pub const fn cyrillic(&self) -> bool {
        self.flags & FLAG_CYRILLIC != 0
    }

    /// A signal report (an [`Kind::Ack`] frame's payload).
    pub fn report(&self) -> Report {
        let c = self.codes();
        Report {
            snr_db: c[0] as i8 - 32,
            dt_quarter_s: c[1],
            drift: c[2] as i8 - 32,
        }
    }

    /// A control word (a [`Kind::Ctrl`] frame's payload).
    pub fn control(&self) -> Control {
        Control {
            opcode: (self.payload >> 24) as u8 & 0x3F,
            arg: self.payload & 0xFF_FFFF,
        }
    }
}

/// The report in an ACK frame: how the sender hears the other side.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Report {
    /// -32..=31 dB (2500 Hz).
    pub snr_db: i8,
    /// Size of the time offset in quarter seconds, 0..=63 (the sign is not
    /// sent).
    pub dt_quarter_s: u8,
    /// Frequency drift, -32..=31. The document gives the field as drift
    /// plus 32 but also calls it hertz times ten; which unit is unclear, so
    /// it is passed on as the number sent less 32.
    pub drift: i8,
}

/// A control frame's opcode and 24-bit argument.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Control {
    pub opcode: u8,
    pub arg: u32,
}

/// Opcodes with a meaning in version 1; the others are to be ignored.
pub const OP_PING: u8 = 0;
pub const OP_TIME_SYNC: u8 = 1;
pub const OP_OTP_SYNC: u8 = 2;
pub const OP_SCRIPT_NEXT: u8 = 3;

/// CRC-8/AUTOSAR: polynomial x^8 + x^5 + x^3 + x^2 + x + 1 (0x2F), register
/// starting at all ones, the result inverted, bits most significant first.
pub fn crc8(data: &[u8]) -> u8 {
    let mut r = 0xFFu8;
    for &d in data {
        r ^= d;
        for _ in 0..8 {
            r = if r & 0x80 != 0 {
                (r << 1) ^ 0x2F
            } else {
                r << 1
            };
        }
    }
    !r
}

/// The CRC of b0..b41 of `bits` (the low 8 bits are ignored).
pub fn crc_of(bits: u64) -> u8 {
    let b = to_bytes(bits & !0xFF);
    crc8(&b[..6])
}

/// The 50 bits as seven bytes, b0 the top bit of the first; the last six
/// bits of the last byte are zero.
pub fn to_bytes(bits: u64) -> [u8; 7] {
    let v = (bits & ((1 << 50) - 1)) << 6;
    let mut o = [0u8; 7];
    for (i, b) in o.iter_mut().enumerate() {
        *b = (v >> (48 - 8 * i)) as u8;
    }
    o
}

/// The other way. The unused six bits are ignored.
pub fn from_bytes(b: &[u8; 7]) -> u64 {
    let mut v = 0u64;
    for &x in b {
        v = (v << 8) | x as u64;
    }
    v >> 6
}

/// What 50 decoded bits are.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Class {
    /// A version 1 MarsChat frame.
    MarsChat(Frame),
    /// A MarsChat frame of a later version (its first character code is
    /// 63, sent in clear): version 1 receivers drop it.
    Later,
    /// Not MarsChat: try it as a WSPR message.
    NotMarsChat,
}

/// Tell a MarsChat frame from anything else: the marker bit set and the
/// CRC right. A WSPR message passes this by chance about once in 256 when
/// its first bit is 1 (and then counts as MarsChat, as the document says).
pub fn classify(bits: u64) -> Class {
    if bits >> 49 & 1 == 0 || crc_of(bits) != (bits & 0xFF) as u8 {
        return Class::NotMarsChat;
    }
    let f = Frame {
        kind: Kind::from_bits((bits >> 47) as u8),
        seq: (bits >> 44) as u8 & 7,
        ack: (bits >> 41) as u8 & 7,
        flags: if bits >> 40 & 1 != 0 {
            FLAG_ENCRYPTED
        } else {
            0
        } | if bits >> 39 & 1 != 0 { FLAG_MORE } else { 0 }
            | if bits >> 38 & 1 != 0 {
                FLAG_CYRILLIC
            } else {
                0
            },
        payload: (bits >> 8) as u32 & 0x3FFF_FFFF,
    };
    if f.kind.is_text() && !f.encrypted() && f.codes()[0] == 63 {
        return Class::Later;
    }
    Class::MarsChat(f)
}

/// Shorthand: bits that are MarsChat of any version (to keep, not unpack
/// as WSPR).
pub fn is_marschat(bits: u64) -> bool {
    !matches!(classify(bits), Class::NotMarsChat)
}
