//! MQTT 3.1.1 control packets (OASIS Standard), QoS 0 only.
//!
//! Every packet is a 1-byte fixed header (4-bit type, 4-bit flags), then
//! the "remaining length" as a variable byte integer (1..4 bytes), then
//! the variable header and payload. Strings are a 2-byte big-endian length
//! then the UTF-8 bytes. All multi-byte integers are big-endian.
//!
//! The encoders here write one packet into the caller's buffer and return
//! its length. [`decode`] reads one whole packet from the front of a
//! buffer, or reports that more bytes are needed.

/// Control packet types (the high nibble of the fixed header).
mod ty {
    pub const CONNECT: u8 = 1;
    pub const CONNACK: u8 = 2;
    pub const PUBLISH: u8 = 3;
    pub const SUBSCRIBE: u8 = 8;
    pub const SUBACK: u8 = 9;
    pub const UNSUBSCRIBE: u8 = 10;
    pub const UNSUBACK: u8 = 11;
    pub const PINGREQ: u8 = 12;
    pub const PINGRESP: u8 = 13;
    pub const DISCONNECT: u8 = 14;
}

/// Protocol level 4 is MQTT 3.1.1.
pub const PROTOCOL_LEVEL: u8 = 4;
/// The largest remaining length a 4-byte variable integer can hold.
pub const MAX_REMAINING: usize = 268_435_455;
/// The largest string a 2-byte length field can hold.
pub const MAX_STRING: usize = 65_535;

/// Failures encoding or decoding a packet.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Error {
    /// The output buffer cannot hold the packet.
    TooSmall,
    /// A string is longer than 65535 bytes, or a body longer than the
    /// 4-byte remaining length allows.
    TooLong,
    /// The bytes are not a packet we understand (bad length prefix,
    /// truncated string, a QoS other than 0 on a PUBLISH, a reserved
    /// flag set wrong, a non-UTF-8 topic).
    Malformed,
}

/// Write the fixed-header byte and the remaining length, then return the
/// offset where the body starts. The body must already be measured.
fn write_header(buf: &mut [u8], first: u8, remaining: usize) -> Result<usize, Error> {
    if remaining > MAX_REMAINING {
        return Err(Error::TooLong);
    }
    let vlen = varint_len(remaining);
    let total = 1 + vlen + remaining;
    if buf.len() < total {
        return Err(Error::TooSmall);
    }
    *buf.get_mut(0).ok_or(Error::TooSmall)? = first;
    let mut n = remaining;
    let mut i = 1;
    loop {
        let mut byte = (n % 128) as u8;
        n /= 128;
        if n > 0 {
            byte |= 0x80;
        }
        *buf.get_mut(i).ok_or(Error::TooSmall)? = byte;
        i += 1;
        if n == 0 {
            break;
        }
    }
    Ok(i)
}

/// Bytes a remaining length of `n` needs as a variable byte integer.
const fn varint_len(n: usize) -> usize {
    if n < 128 {
        1
    } else if n < 16_384 {
        2
    } else if n < 2_097_152 {
        3
    } else {
        4
    }
}

fn put_str(buf: &mut [u8], at: usize, s: &[u8]) -> Result<usize, Error> {
    if s.len() > MAX_STRING {
        return Err(Error::TooLong);
    }
    let end = at + 2 + s.len();
    let region = buf.get_mut(at..end).ok_or(Error::TooSmall)?;
    let (lenb, body) = region.split_at_mut(2);
    lenb.copy_from_slice(&(s.len() as u16).to_be_bytes());
    body.copy_from_slice(s);
    Ok(end)
}

/// A CONNECT packet: protocol 3.1.1, clean session, no will, no user or
/// password. `client_id` may be empty (the broker then assigns one, with
/// clean session). `keep_alive` is in seconds (0 turns keep-alive off).
pub fn connect(buf: &mut [u8], client_id: &str, keep_alive: u16) -> Result<usize, Error> {
    let id = client_id.as_bytes();
    if id.len() > MAX_STRING {
        return Err(Error::TooLong);
    }
    // variable header: "MQTT" (6) + level (1) + flags (1) + keep-alive (2)
    // payload: client id (2 + len)
    let remaining = 10 + 2 + id.len();
    let body = write_header(buf, ty::CONNECT << 4, remaining)?;
    let mut p = put_str(buf, body, b"MQTT")?;
    *buf.get_mut(p).ok_or(Error::TooSmall)? = PROTOCOL_LEVEL;
    p += 1;
    *buf.get_mut(p).ok_or(Error::TooSmall)? = 0x02; // clean session
    p += 1;
    let ka = buf.get_mut(p..p + 2).ok_or(Error::TooSmall)?;
    ka.copy_from_slice(&keep_alive.to_be_bytes());
    p += 2;
    put_str(buf, p, id)
}

/// A SUBSCRIBE packet for one topic filter at QoS 0. `packet_id` must not
/// be zero (the spec requires a non-zero identifier).
pub fn subscribe(buf: &mut [u8], packet_id: u16, topic: &str) -> Result<usize, Error> {
    if packet_id == 0 {
        return Err(Error::Malformed);
    }
    let t = topic.as_bytes();
    if t.len() > MAX_STRING {
        return Err(Error::TooLong);
    }
    // variable header: packet id (2); payload: topic (2 + len) + qos (1)
    let remaining = 2 + 2 + t.len() + 1;
    // SUBSCRIBE's fixed-header flags are reserved and must be 0b0010.
    let body = write_header(buf, (ty::SUBSCRIBE << 4) | 0x2, remaining)?;
    let idb = buf.get_mut(body..body + 2).ok_or(Error::TooSmall)?;
    idb.copy_from_slice(&packet_id.to_be_bytes());
    let p = put_str(buf, body + 2, t)?;
    *buf.get_mut(p).ok_or(Error::TooSmall)? = 0; // requested QoS 0
    Ok(p + 1)
}

/// An UNSUBSCRIBE packet for one topic filter.
pub fn unsubscribe(buf: &mut [u8], packet_id: u16, topic: &str) -> Result<usize, Error> {
    if packet_id == 0 {
        return Err(Error::Malformed);
    }
    let t = topic.as_bytes();
    if t.len() > MAX_STRING {
        return Err(Error::TooLong);
    }
    let remaining = 2 + 2 + t.len();
    let body = write_header(buf, (ty::UNSUBSCRIBE << 4) | 0x2, remaining)?;
    let idb = buf.get_mut(body..body + 2).ok_or(Error::TooSmall)?;
    idb.copy_from_slice(&packet_id.to_be_bytes());
    let end = put_str(buf, body + 2, t)?;
    Ok(end)
}

/// A PUBLISH packet at QoS 0 (no packet identifier, DUP 0). `retain` sets
/// the retain bit. ShackBox only subscribes, so this is for completeness
/// and tests.
pub fn publish(buf: &mut [u8], topic: &str, payload: &[u8], retain: bool) -> Result<usize, Error> {
    let t = topic.as_bytes();
    if t.len() > MAX_STRING {
        return Err(Error::TooLong);
    }
    let remaining = 2 + t.len() + payload.len();
    let first = (ty::PUBLISH << 4) | u8::from(retain);
    let body = write_header(buf, first, remaining)?;
    let p = put_str(buf, body, t)?;
    let end = p + payload.len();
    buf.get_mut(p..end)
        .ok_or(Error::TooSmall)?
        .copy_from_slice(payload);
    Ok(end)
}

/// A PINGREQ packet (`C0 00`).
pub fn pingreq(buf: &mut [u8]) -> Result<usize, Error> {
    write_header(buf, ty::PINGREQ << 4, 0)
}

/// A DISCONNECT packet (`E0 00`).
pub fn disconnect(buf: &mut [u8]) -> Result<usize, Error> {
    write_header(buf, ty::DISCONNECT << 4, 0)
}

/// One decoded incoming packet (the kinds a subscriber sees), borrowing
/// from the input buffer.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Incoming<'a> {
    /// CONNACK: `session_present` and the return code (0 = accepted).
    ConnAck { session_present: bool, code: u8 },
    /// SUBACK: the packet id and the granted-QoS/failure byte (0x80 =
    /// failure).
    SubAck { packet_id: u16, code: u8 },
    /// UNSUBACK with its packet id.
    UnsubAck { packet_id: u16 },
    /// An application message. `payload` may be empty.
    Publish {
        topic: &'a str,
        payload: &'a [u8],
        retain: bool,
    },
    /// PINGRESP (the keep-alive answer).
    PingResp,
}

/// Decode the variable byte integer at `from`. `Ok(Some((value, bytes)))`,
/// `Ok(None)` if more bytes are needed, `Err` if it runs past 4 bytes.
fn decode_varint(b: &[u8], from: usize) -> Result<Option<(usize, usize)>, Error> {
    let mut value: usize = 0;
    let mut mult: usize = 1;
    let mut i = 0;
    loop {
        if i >= 4 {
            return Err(Error::Malformed);
        }
        let Some(&byte) = b.get(from + i) else {
            return Ok(None);
        };
        value += usize::from(byte & 0x7F) * mult;
        i += 1;
        if byte & 0x80 == 0 {
            return Ok(Some((value, i)));
        }
        mult *= 128;
    }
}

fn read_str(b: &[u8], at: usize) -> Result<(&[u8], usize), Error> {
    let lenb = b.get(at..at + 2).ok_or(Error::Malformed)?;
    let len = usize::from(u16::from_be_bytes([
        *lenb.first().ok_or(Error::Malformed)?,
        *lenb.get(1).ok_or(Error::Malformed)?,
    ]));
    let s = b.get(at + 2..at + 2 + len).ok_or(Error::Malformed)?;
    Ok((s, at + 2 + len))
}

/// Read one whole packet from the front of `buf`.
///
/// `Ok(Some((packet, consumed)))`: a whole packet of `consumed` bytes;
/// drop those and call again for the next. `Ok(None)`: `buf` does not yet
/// hold a whole packet; keep the bytes and add more. `Err(Malformed)`: the
/// bytes are not a packet we accept (the caller should drop the
/// connection). Only the five [`Incoming`] kinds are returned; any other
/// valid packet type is an `Err` (a subscriber should never see one).
pub fn decode(buf: &[u8]) -> Result<Option<(Incoming<'_>, usize)>, Error> {
    let Some(&first) = buf.first() else {
        return Ok(None);
    };
    let kind = first >> 4;
    let flags = first & 0x0F;
    let Some((remaining, vlen)) = decode_varint(buf, 1)? else {
        return Ok(None);
    };
    let header = 1 + vlen;
    let total = header + remaining;
    if buf.len() < total {
        return Ok(None);
    }
    let body = buf.get(header..total).ok_or(Error::Malformed)?;

    let packet = match kind {
        n if n == ty::CONNACK => {
            if flags != 0 || body.len() != 2 {
                return Err(Error::Malformed);
            }
            let ack = *body.first().ok_or(Error::Malformed)?;
            if ack & 0xFE != 0 {
                return Err(Error::Malformed); // only bit 0 is defined
            }
            Incoming::ConnAck {
                session_present: ack & 1 != 0,
                code: *body.get(1).ok_or(Error::Malformed)?,
            }
        }
        n if n == ty::SUBACK => {
            if flags != 0 || body.len() != 3 {
                return Err(Error::Malformed);
            }
            let id = u16::from_be_bytes([
                *body.first().ok_or(Error::Malformed)?,
                *body.get(1).ok_or(Error::Malformed)?,
            ]);
            Incoming::SubAck {
                packet_id: id,
                code: *body.get(2).ok_or(Error::Malformed)?,
            }
        }
        n if n == ty::UNSUBACK => {
            if flags != 0 || body.len() != 2 {
                return Err(Error::Malformed);
            }
            let id = u16::from_be_bytes([
                *body.first().ok_or(Error::Malformed)?,
                *body.get(1).ok_or(Error::Malformed)?,
            ]);
            Incoming::UnsubAck { packet_id: id }
        }
        n if n == ty::PUBLISH => {
            // DUP must be 0 and QoS must be 0 (we subscribe at QoS 0); the
            // low bit is retain.
            let qos = (flags >> 1) & 0x3;
            if flags & 0x08 != 0 || qos != 0 {
                return Err(Error::Malformed);
            }
            let (topic, after) = read_str(body, 0)?;
            let topic = core::str::from_utf8(topic).map_err(|_| Error::Malformed)?;
            let payload = body.get(after..).ok_or(Error::Malformed)?;
            Incoming::Publish {
                topic,
                payload,
                retain: flags & 1 != 0,
            }
        }
        n if n == ty::PINGRESP => {
            if flags != 0 || !body.is_empty() {
                return Err(Error::Malformed);
            }
            Incoming::PingResp
        }
        _ => return Err(Error::Malformed),
    };
    Ok(Some((packet, total)))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn varint_lengths() {
        assert_eq!(varint_len(0), 1);
        assert_eq!(varint_len(127), 1);
        assert_eq!(varint_len(128), 2);
        assert_eq!(varint_len(16_383), 2);
        assert_eq!(varint_len(16_384), 3);
        assert_eq!(varint_len(2_097_152), 4);
    }
}
