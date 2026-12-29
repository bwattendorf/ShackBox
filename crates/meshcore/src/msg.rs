//! The board's replies and notices ([`parse`]) and our commands' codes.

use crate::{Text, NAME_MAX, TEXT_KEEP};

pub const APP_START: u8 = 1;
pub const SEND_TEXT: u8 = 2;
pub const SEND_CHANNEL_TEXT: u8 = 3;
pub const GET_CONTACTS: u8 = 4;
pub const SET_TIME: u8 = 6;
pub const NEXT_MESSAGE: u8 = 10;
pub const DEVICE_QUERY: u8 = 22;
pub const GET_CHANNEL: u8 = 31;

/// The protocol version we ask for: 3, messages with their SNR.
pub const PROTOCOL: u8 = 3;

/// The start of a node's public key: how messages name their sender.
pub type Key = [u8; 6];

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Contact {
    pub key: Key,
    /// 1 a person's node, 2 a repeater, 3 a room, 4 a sensor.
    pub kind: u8,
    pub name: Text<NAME_MAX>,
    /// Unix time of its last advert, by its own clock.
    pub advert: u32,
    /// Degrees x 1e6; both 0: not told.
    pub lat: i32,
    pub lon: i32,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Received {
    /// `Ok` a channel's number, `Err` the sender's key (a direct message).
    pub from: Result<u8, Key>,
    /// dB x 4, if told.
    pub snr4: Option<i8>,
    /// Unix time, by the sender's clock.
    pub time: u32,
    pub text: Text<TEXT_KEEP>,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Reply {
    Ok,
    Error(u8),
    ContactsStart,
    Contact(Contact),
    ContactsEnd,
    /// Our board: its name, the LoRa frequency in kHz.
    Me {
        name: Text<NAME_MAX>,
        khz: u32,
    },
    /// Handed to the mesh; the code its confirmation will carry (0: none comes).
    Sent {
        ack: u32,
    },
    Message(Received),
    /// A message of a kind not shown (data, a node's command line).
    Other,
    NoMore,
    /// `channels`: how many the board holds.
    Device {
        channels: u8,
    },
    Channel {
        index: u8,
        name: Text<NAME_MAX>,
    },
    /// Heard again: a node the board knows.
    Heard(Key),
    /// Heard for the first time.
    New(Contact),
    Confirmed {
        ack: u32,
    },
    Waiting,
    /// Not a frame we use, or one cut short.
    Unknown,
}

fn u32le(f: &[u8], at: usize) -> Option<u32> {
    Some(u32::from_le_bytes(f.get(at..at + 4)?.try_into().ok()?))
}

fn key(f: &[u8], at: usize) -> Option<Key> {
    f.get(at..at + 6)?.try_into().ok()
}

fn contact(f: &[u8]) -> Option<Contact> {
    // code, key 32, type, flags, path length, path 64, name 32, advert,
    // latitude, longitude, last change
    Some(Contact {
        key: key(f, 1)?,
        kind: *f.get(33)?,
        name: Text::from_wire(f.get(100..132)?),
        advert: u32le(f, 132)?,
        lat: u32le(f, 136)? as i32,
        lon: u32le(f, 140)? as i32,
    })
}

fn message(f: &[u8]) -> Option<Reply> {
    let v3 = f[0] >= 0x10;
    let snr4 = if v3 { Some(*f.get(1)? as i8) } else { None };
    let at = if v3 { 4 } else { 1 };
    let (from, at) = if f[0] & 1 == u8::from(v3) {
        (Ok(*f.get(at)?), at + 1) // 08, 11: a channel's
    } else {
        (Err(key(f, at)?), at + 6) // 07, 10: a direct one
    };
    // path length, text type, time, (signature,) text
    let kind = *f.get(at + 1)?;
    let time = u32le(f, at + 2)?;
    let text = match kind {
        0 => f.get(at + 6..)?,
        2 => f.get(at + 10..)?,
        _ => return Some(Reply::Other),
    };
    Some(Reply::Message(Received {
        from,
        snr4,
        time,
        text: Text::from_wire(text),
    }))
}

fn read(f: &[u8]) -> Option<Reply> {
    Some(match *f.first()? {
        0x00 => Reply::Ok,
        0x01 => Reply::Error(f.get(1).copied().unwrap_or(0)),
        0x02 => Reply::ContactsStart,
        0x03 => Reply::Contact(contact(f)?),
        0x04 => Reply::ContactsEnd,
        0x05 => Reply::Me {
            khz: u32le(f, 48)?,
            name: Text::from_wire(f.get(58..)?),
        },
        0x06 => Reply::Sent { ack: u32le(f, 2)? },
        0x07 | 0x08 | 0x10 | 0x11 => message(f)?,
        0x0A => Reply::NoMore,
        0x0D => Reply::Device {
            channels: f.get(3).copied().unwrap_or(1),
        },
        0x12 => Reply::Channel {
            index: *f.get(1)?,
            name: Text::from_wire(f.get(2..34)?),
        },
        0x1B => Reply::Other,
        0x80 => Reply::Heard(key(f, 1)?),
        0x82 => Reply::Confirmed { ack: u32le(f, 1)? },
        0x83 => Reply::Waiting,
        0x8A => Reply::New(contact(f)?),
        _ => return None,
    })
}

/// A frame from the board.
pub fn parse(f: &[u8]) -> Reply {
    read(f).unwrap_or(Reply::Unknown)
}
