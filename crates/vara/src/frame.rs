//! What a decoded frame says, as vara-by-ear reads it.
//!
//! A data frame's bytes are a field, a control byte and the two-byte
//! checksum. The control byte says whether the payload fills the field
//! (else it ends at the last 0x14 before the field's end), whether the
//! field's last byte offers the next level, and whether the payload is
//! text-compressed. The first data frame of a connection is a header: the
//! caller's packed callsign, a zero and a flags byte with its top bit set.
//! The frame after a CQ (row 15) carries only a packed callsign and the
//! bandwidth the caller is on.

use crate::format::{
    callsign_bandwidth, callsign_char, CTRL_COMPRESSED, CTRL_FULL, CTRL_NEXT, END_MARK,
};

/// A callsign as text ("W1BAW-7"), up to 10 bytes.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Call {
    pub text: [u8; 10],
    pub len: u8,
}

impl Call {
    pub fn as_bytes(&self) -> &[u8] {
        &self.text[..self.len as usize]
    }

    fn push(&mut self, c: u8) {
        if (self.len as usize) < self.text.len() {
            self.text[self.len as usize] = c;
            self.len += 1;
        }
    }

    fn push_number(&mut self, n: u8) {
        if n >= 10 {
            self.push(b'0' + n / 10);
        }
        self.push(b'0' + n % 10);
    }
}

/// Seven 6-bit characters and an 8th code from six bytes.
fn codes(six: &[u8]) -> Option<[u8; 8]> {
    let b = six.get(..6)?;
    let bits = b.iter().fold(0u64, |a, &x| (a << 8) | x as u64);
    let mut out = [0u8; 8];
    for (i, o) in out.iter_mut().enumerate() {
        *o = ((bits >> (42 - 6 * i)) & 0x3F) as u8;
    }
    Some(out)
}

fn letters(c: &[u8; 8]) -> Call {
    let mut call = Call::default();
    for &x in &c[..7] {
        if let Some(ch) = callsign_char(x) {
            call.push(ch);
        }
    }
    call
}

/// The callsign frame after a CQ: (callsign, bandwidth in Hz if known).
pub fn callsign_frame(bytes: &[u8]) -> Option<(Call, Option<u16>)> {
    let c = codes(bytes)?;
    let mut call = letters(&c);
    let ssid = c[7] & 0x0F;
    if ssid != 0 {
        call.push(b'-');
        call.push_number(ssid);
    }
    Some((call, callsign_bandwidth(c[7] >> 4)))
}

/// A connection header's details.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Header {
    pub caller: Call,
    pub offered_level: u8,
    pub registered: bool,
    /// 0 off, 1 text, 2 files, 3 unknown.
    pub compression: u8,
    pub encryption: u8,
}

/// A data frame's parts.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Data<'a> {
    pub control: u8,
    pub payload: &'a [u8],
    pub full: bool,
    pub compressed: bool,
    pub next_level: Option<u8>,
    pub header: Option<Header>,
}

/// Split a data frame (checksum included) into its parts.
pub fn data(frame: &[u8]) -> Option<Data<'_>> {
    let n = frame.len().checked_sub(3)?;
    let (field, control) = (&frame[..n], frame[n]);
    let full = control & CTRL_FULL != 0;
    let has_next = control & CTRL_NEXT != 0;
    let compressed = control & CTRL_COMPRESSED != 0;
    let limit = n.saturating_sub(has_next as usize);
    let mut payload = &field[..limit];
    if !full {
        payload = match payload.iter().rposition(|&b| b == END_MARK) {
            Some(end) => &payload[..end],
            None => &[],
        };
    }
    let next_level = if has_next {
        field.last().copied()
    } else {
        None
    };
    let mut header = None;
    if payload.len() == 8 && has_next && !compressed && payload[6] == 0 && payload[7] & 0x80 != 0 {
        if let Some(c) = codes(&payload[..6]) {
            let mut caller = letters(&c);
            match c[7] & 0x1F {
                0 => {}
                16 => caller.push_suffix(b'T'),
                17 => caller.push_suffix(b'R'),
                18 => caller.push_suffix(b'X'),
                19 => caller.push_suffix(b'L'),
                s => {
                    caller.push(b'-');
                    caller.push_number(s);
                }
            }
            let flags = payload[7];
            header = Some(Header {
                caller,
                offered_level: next_level.unwrap_or(0),
                registered: flags & 1 != 0,
                compression: (flags >> 1) & 3,
                encryption: (flags >> 4) & 3,
            });
        }
    }
    Some(Data {
        control,
        payload,
        full,
        compressed,
        next_level,
        header,
    })
}

impl Call {
    fn push_suffix(&mut self, c: u8) {
        self.push(b'-');
        self.push(c);
    }
}

/// Whether a decoded frame's padding is tidy: not full, and after the
/// payload's 0x14 and the byte after it, only zeros up to the field's end.
/// Only the true whitening leaves it so (vara-by-ear's test).
pub fn padding_tidy(frame: &[u8]) -> bool {
    let Some(n) = frame.len().checked_sub(3) else {
        return false;
    };
    let (field, control) = (&frame[..n], frame[n]);
    if control & CTRL_FULL != 0 {
        return false;
    }
    let limit = n.saturating_sub((control & CTRL_NEXT != 0) as usize);
    match field[..limit].iter().rposition(|&b| b == END_MARK) {
        Some(end) => field
            .get(end + 2..limit)
            .is_none_or(|rest| rest.iter().all(|&b| b == 0)),
        None => false,
    }
}

/// Pack a callsign ("W1BAW-7") and bandwidth code into the six bytes of a
/// callsign frame (for tests and synthetic signals).
pub fn pack_callsign(call: &[u8], ssid: u8, band_code: u8) -> Option<[u8; 6]> {
    if call.len() > 7 || ssid > 15 || band_code > 3 {
        return None;
    }
    let mut bits = 0u64;
    for i in 0..7 {
        let code = match call.get(i) {
            Some(&c @ b'A'..=b'Z') => c - b'A' + 1,
            Some(&c @ b'0'..=b'9') => c - b'0' + 27,
            Some(_) => return None,
            None => 0,
        };
        bits = (bits << 6) | code as u64;
    }
    bits = (bits << 6) | ((band_code << 4) | ssid) as u64;
    let b = bits.to_be_bytes();
    let mut out = [0u8; 6];
    out.copy_from_slice(&b[2..8]);
    Some(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn callsign_frames_round_trip() {
        let six = pack_callsign(b"W1BAW", 7, 1);
        let (call, bw) = six.and_then(|s| callsign_frame(&s)).unwrap_or_default();
        assert_eq!(call.as_bytes(), b"W1BAW-7");
        assert_eq!(bw, Some(500));
        let (call, bw) = pack_callsign(b"K9X", 0, 2)
            .and_then(|s| callsign_frame(&s))
            .unwrap_or_default();
        assert_eq!(call.as_bytes(), b"K9X");
        assert_eq!(bw, Some(2300));
        assert!(pack_callsign(b"w1baw", 0, 1).is_none());
        assert!(callsign_frame(&[1, 2]).is_none());
    }

    #[test]
    fn payload_ends_at_the_mark_and_padding_is_checked() {
        // "HI" 0x14 counter 0 0 | control | crc crc
        let f = [b'H', b'I', 0x14, 0x81, 0, 0, 0x00, 0xAA, 0xBB];
        let d = data(&f);
        assert_eq!(d.map(|d| d.payload), Some(&b"HI"[..]));
        assert!(padding_tidy(&f));
        let g = [b'H', b'I', 0x14, 0x81, 0, 5, 0x00, 0xAA, 0xBB];
        assert!(!padding_tidy(&g));
        // Full: the whole field is payload, no padding to judge.
        let h = [1, 2, 3, CTRL_FULL, 0, 0];
        assert_eq!(data(&h).map(|d| d.payload), Some(&[1u8, 2, 3][..]));
        assert!(!padding_tidy(&h));
        assert!(data(&[1, 2]).is_none());
    }

    #[test]
    fn connection_header_is_recognised() {
        let six = pack_callsign(b"N0CALL", 3, 0).unwrap_or_default();
        let mut f = [0u8; 15];
        f[..6].copy_from_slice(&six);
        f[6] = 0;
        f[7] = 0x80 | 0x02 | 1; // text compression, registered
        f[8] = END_MARK;
        f[11] = 9; // next level offered
        f[12] = CTRL_NEXT;
        let d = data(&f);
        let h = d.and_then(|d| d.header);
        assert_eq!(h.map(|h| h.caller.as_bytes() == b"N0CALL-3"), Some(true));
        assert_eq!(
            h.map(|h| (h.offered_level, h.registered, h.compression)),
            Some((9, true, 1))
        );
    }
}
