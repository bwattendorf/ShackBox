//! RTCP (RFC 3550) packet coding for the EchoLink control channel (UDP 5199).
//!
//! EchoLink uses RTCP to carry a station's identity (its callsign and a
//! short description) in an SDES CNAME item, and BYE to end a transmission.
//! The packet layout here is the RFC 3550 one: the common header (version,
//! padding, count, packet type, length-in-words), SDES chunks of typed
//! items, and the BYE packet. All of that is the public IETF standard.
//!
//! What EchoLink puts *inside* the SDES text (how it formats the callsign
//! and description) is a convention reverse-engineered by third parties and
//! not published outside GPL code, so it is NOT invented here: the builder
//! takes the CNAME text the caller supplies, and the parser hands back the
//! CNAME text as it finds it. Settle the exact text convention from a
//! capture of your own account; this module does not need to change for it.

/// RTCP packet types (RFC 3550 section 12.1).
pub mod pt {
    /// Sender report.
    pub const SR: u8 = 200;
    /// Receiver report.
    pub const RR: u8 = 201;
    /// Source description.
    pub const SDES: u8 = 202;
    /// Goodbye.
    pub const BYE: u8 = 203;
    /// Application-defined.
    pub const APP: u8 = 204;
}

/// SDES item types (RFC 3550 section 6.5).
pub mod sdes {
    /// End of the item list in a chunk.
    pub const END: u8 = 0;
    /// Canonical name.
    pub const CNAME: u8 = 1;
    /// User name.
    pub const NAME: u8 = 2;
    /// Location.
    pub const LOC: u8 = 5;
    /// Tool / application name and version.
    pub const TOOL: u8 = 6;
}

/// RTP version 2.
pub const VERSION: u8 = 2;

/// Why [`parse_header`] rejected bytes.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ParseError {
    /// Fewer than 4 bytes: no common header.
    TooShort,
    /// The version field was not 2.
    BadVersion,
    /// The length field runs past the end.
    Truncated,
}

/// The RTCP common header.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Common {
    /// Reception-report / source / subtype count (low 5 bits of byte 0).
    pub count: u8,
    /// Packet type (see [`pt`]).
    pub packet_type: u8,
    /// Payload length in bytes (not counting the 4-byte common header).
    pub payload_len: usize,
}

/// Parse one RTCP common header, returning it and the payload that follows
/// (exactly `payload_len` bytes). Compound packets are walked by calling
/// this again on the bytes after the payload.
pub fn parse_header(buf: &[u8]) -> Result<(Common, &[u8], &[u8]), ParseError> {
    if buf.len() < 4 {
        return Err(ParseError::TooShort);
    }
    let b0 = match buf.first() {
        Some(&b) => b,
        None => return Err(ParseError::TooShort),
    };
    if b0 >> 6 != VERSION {
        return Err(ParseError::BadVersion);
    }
    let count = b0 & 0x1F;
    let packet_type = match buf.get(1) {
        Some(&b) => b,
        None => return Err(ParseError::TooShort),
    };
    let words = match (buf.get(2), buf.get(3)) {
        (Some(&a), Some(&b)) => ((a as usize) << 8) | (b as usize),
        _ => return Err(ParseError::TooShort),
    };
    let payload_len = words * 4;
    let end = 4 + payload_len;
    let payload = match buf.get(4..end) {
        Some(p) => p,
        None => return Err(ParseError::Truncated),
    };
    let rest = buf.get(end..).unwrap_or(&[]);
    Ok((
        Common {
            count,
            packet_type,
            payload_len,
        },
        payload,
        rest,
    ))
}

/// Find the first SDES CNAME text in a (possibly compound) RTCP datagram,
/// copying up to `out.len()` bytes into `out` and returning how many.
/// Returns `None` if there is no SDES CNAME.
pub fn find_cname(buf: &[u8], out: &mut [u8]) -> Option<usize> {
    let mut rest = buf;
    while !rest.is_empty() {
        let (h, payload, after) = parse_header(rest).ok()?;
        if h.packet_type == pt::SDES {
            if let Some(n) = cname_in_sdes(payload, out) {
                return Some(n);
            }
        }
        rest = after;
    }
    None
}

fn cname_in_sdes(mut payload: &[u8], out: &mut [u8]) -> Option<usize> {
    // Each chunk: 4-byte SSRC, then items until a 0 type byte, then 32-bit
    // padding. We only need the first CNAME.
    // Skip the SSRC of the first chunk.
    payload = payload.get(4..)?;
    let mut i = 0usize;
    while let Some(&t) = payload.get(i) {
        if t == sdes::END {
            break;
        }
        let len = *payload.get(i + 1)? as usize;
        let text = payload.get(i + 2..i + 2 + len)?;
        if t == sdes::CNAME {
            let n = len.min(out.len());
            out.get_mut(..n)?.copy_from_slice(text.get(..n)?);
            return Some(n);
        }
        i += 2 + len;
    }
    None
}

/// Why [`build_sdes_cname`] or [`build_bye`] could not write.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum BuildError {
    /// The output slice is too small for the packet.
    OutputTooSmall,
    /// A text field is longer than 255 bytes (the SDES length is one byte).
    TextTooLong,
}

/// Write a minimal SDES packet with one chunk carrying one CNAME item, and
/// return its length. The chunk is padded with 0 bytes to a 32-bit
/// boundary as RFC 3550 requires.
pub fn build_sdes_cname(out: &mut [u8], ssrc: u32, cname: &[u8]) -> Result<usize, BuildError> {
    if cname.len() > 255 {
        return Err(BuildError::TextTooLong);
    }
    // SSRC(4) + type(1)+len(1)+text + END(1), padded to /4.
    let unpadded = 4 + 2 + cname.len() + 1;
    let padded = unpadded.div_ceil(4) * 4;
    let total = 4 + padded;
    if out.len() < total {
        return Err(BuildError::OutputTooSmall);
    }
    // Zero the whole packet first so padding bytes are 0.
    if let Some(z) = out.get_mut(..total) {
        for b in z.iter_mut() {
            *b = 0;
        }
    }
    let words = (padded / 4) as u16;
    put(out, 0, ((VERSION << 6) & 0xC0) | 1); // SC = 1 chunk
    put(out, 1, pt::SDES);
    put16(out, 2, words);
    put32(out, 4, ssrc);
    put(out, 8, sdes::CNAME);
    put(out, 9, cname.len() as u8);
    if let Some(dst) = out.get_mut(10..10 + cname.len()) {
        dst.copy_from_slice(cname);
    }
    // The END byte and padding are already 0.
    Ok(total)
}

/// Write a BYE packet for one SSRC with an optional reason, returning its
/// length.
pub fn build_bye(out: &mut [u8], ssrc: u32, reason: &[u8]) -> Result<usize, BuildError> {
    if reason.len() > 255 {
        return Err(BuildError::TextTooLong);
    }
    // header(4) + SSRC(4) + (reason ? 1 + len : 0), padded to /4.
    let body = 4 + if reason.is_empty() {
        0
    } else {
        1 + reason.len()
    };
    let padded = body.div_ceil(4) * 4;
    let total = 4 + padded;
    if out.len() < total {
        return Err(BuildError::OutputTooSmall);
    }
    if let Some(z) = out.get_mut(..total) {
        for b in z.iter_mut() {
            *b = 0;
        }
    }
    let words = (padded / 4) as u16;
    put(out, 0, ((VERSION << 6) & 0xC0) | 1); // SC = 1 source
    put(out, 1, pt::BYE);
    put16(out, 2, words);
    put32(out, 4, ssrc);
    if !reason.is_empty() {
        put(out, 8, reason.len() as u8);
        if let Some(dst) = out.get_mut(9..9 + reason.len()) {
            dst.copy_from_slice(reason);
        }
    }
    Ok(total)
}

fn put(out: &mut [u8], i: usize, v: u8) {
    if let Some(p) = out.get_mut(i) {
        *p = v;
    }
}

fn put16(out: &mut [u8], i: usize, v: u16) {
    put(out, i, (v >> 8) as u8);
    put(out, i + 1, (v & 0xFF) as u8);
}

fn put32(out: &mut [u8], i: usize, v: u32) {
    put(out, i, (v >> 24) as u8);
    put(out, i + 1, (v >> 16) as u8);
    put(out, i + 2, (v >> 8) as u8);
    put(out, i + 3, (v & 0xFF) as u8);
}
