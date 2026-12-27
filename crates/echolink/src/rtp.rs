//! RTP (RFC 3550) packet coding for the EchoLink audio channel (UDP 5198).
//!
//! EchoLink carries its GSM 06.10 audio in RTP-style datagrams. The header
//! built and parsed here is the RFC 3550 fixed header (12 bytes), and the
//! payload type used for GSM is 3, the static assignment of RFC 3551
//! (encoding name GSM, 8000 Hz clock, one channel, 33-byte frames of 20 ms).
//! Both documents are public IETF standards; no program source was read.
//!
//! What is *standard* (and done here): the header layout, the GSM payload
//! type, the 8000 Hz timestamp clock, and that several 20 ms GSM frames are
//! concatenated in one packet (see [`crate::audio`]). What is *not* fully
//! published outside GPL code, and is therefore NOT invented here: whether
//! EchoLink sets any header bits differently from the RFC, and the exact
//! frames-per-packet count it expects. The parser is tolerant (it accepts
//! any payload type and reads whatever header length the CSRC count gives),
//! and the builder lets the caller choose the payload type and marker, so a
//! capture of your own account can settle the exact values without changing
//! this code. See `docs/cloud/rc1-22-echolink.md`.

/// The RTP fixed-header length in bytes (no CSRC list, no extension).
pub const FIXED_HEADER_LEN: usize = 12;

/// RTP version 2 (the only version RFC 3550 defines).
pub const VERSION: u8 = 2;

/// The RFC 3551 static payload type for GSM 06.10 full rate (8000 Hz).
pub const PT_GSM: u8 = 3;

/// A parsed RTP fixed header.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Header {
    /// Version (2 for valid RTP).
    pub version: u8,
    /// Padding flag.
    pub padding: bool,
    /// Header-extension flag.
    pub extension: bool,
    /// CSRC count (0..=15).
    pub csrc_count: u8,
    /// Marker bit (EchoLink's exact use is unconfirmed; carried as read).
    pub marker: bool,
    /// Payload type (3 = GSM).
    pub payload_type: u8,
    /// 16-bit sequence number.
    pub sequence: u16,
    /// 32-bit media timestamp (8000 Hz for GSM).
    pub timestamp: u32,
    /// Synchronisation source identifier.
    pub ssrc: u32,
}

impl Header {
    /// A GSM voice header with the given sequence, timestamp and SSRC and no
    /// optional fields set.
    pub fn gsm(sequence: u16, timestamp: u32, ssrc: u32) -> Self {
        Header {
            version: VERSION,
            padding: false,
            extension: false,
            csrc_count: 0,
            marker: false,
            payload_type: PT_GSM,
            sequence,
            timestamp,
            ssrc,
        }
    }

    /// The on-the-wire length of this header, including the CSRC list.
    pub fn len(&self) -> usize {
        FIXED_HEADER_LEN + (self.csrc_count as usize) * 4
    }

    /// Always false: an RTP header is never empty.
    pub fn is_empty(&self) -> bool {
        false
    }
}

/// Why [`parse`] rejected a datagram.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ParseError {
    /// Fewer than 12 bytes: not even a fixed header.
    TooShort,
    /// The version field was not 2.
    BadVersion,
    /// The CSRC list runs past the end of the datagram.
    Truncated,
}

/// Parse an RTP datagram into its header and the payload that follows.
///
/// Tolerant by design: any payload type and marker are accepted and
/// reported as read; only a wrong version or a length that cannot hold the
/// claimed header is rejected. A header extension, if flagged, is left in
/// the returned payload slice (its 4-byte prelude plus the extension words),
/// because EchoLink is not known to use one and this code does not guess its
/// length.
pub fn parse(buf: &[u8]) -> Result<(Header, &[u8]), ParseError> {
    if buf.len() < FIXED_HEADER_LEN {
        return Err(ParseError::TooShort);
    }
    let b0 = match buf.first() {
        Some(&b) => b,
        None => return Err(ParseError::TooShort),
    };
    let version = b0 >> 6;
    if version != VERSION {
        return Err(ParseError::BadVersion);
    }
    let padding = (b0 & 0x20) != 0;
    let extension = (b0 & 0x10) != 0;
    let csrc_count = b0 & 0x0F;
    let b1 = match buf.get(1) {
        Some(&b) => b,
        None => return Err(ParseError::TooShort),
    };
    let marker = (b1 & 0x80) != 0;
    let payload_type = b1 & 0x7F;
    let sequence = be16(buf.get(2..4))?;
    let timestamp = be32(buf.get(4..8))?;
    let ssrc = be32(buf.get(8..12))?;
    let header = Header {
        version,
        padding,
        extension,
        csrc_count,
        marker,
        payload_type,
        sequence,
        timestamp,
        ssrc,
    };
    let hlen = header.len();
    let payload = match buf.get(hlen..) {
        Some(p) => p,
        None => return Err(ParseError::Truncated),
    };
    Ok((header, payload))
}

/// Why [`build`] could not write a datagram.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum BuildError {
    /// The output slice is smaller than header + payload.
    OutputTooSmall,
}

/// Write `header` and `payload` into `out`, returning the datagram length.
///
/// The CSRC count is forced to 0 (no CSRC list is written); callers that
/// need mixers' CSRCs are not supported here, which EchoLink does not need.
pub fn build(out: &mut [u8], header: &Header, payload: &[u8]) -> Result<usize, BuildError> {
    let total = FIXED_HEADER_LEN + payload.len();
    if out.len() < total {
        return Err(BuildError::OutputTooSmall);
    }
    let mut b0 = (VERSION << 6) & 0xC0;
    if header.padding {
        b0 |= 0x20;
    }
    if header.extension {
        b0 |= 0x10;
    }
    // CSRC count written as 0 regardless of the struct.
    let mut b1 = header.payload_type & 0x7F;
    if header.marker {
        b1 |= 0x80;
    }
    put(out, 0, b0);
    put(out, 1, b1);
    put16(out, 2, header.sequence);
    put32(out, 4, header.timestamp);
    put32(out, 8, header.ssrc);
    if let Some(dst) = out.get_mut(FIXED_HEADER_LEN..total) {
        dst.copy_from_slice(payload);
    }
    Ok(total)
}

fn be16(s: Option<&[u8]>) -> Result<u16, ParseError> {
    match s {
        Some([a, b]) => Ok(((*a as u16) << 8) | (*b as u16)),
        _ => Err(ParseError::Truncated),
    }
}

fn be32(s: Option<&[u8]>) -> Result<u32, ParseError> {
    match s {
        Some([a, b, c, d]) => {
            Ok(((*a as u32) << 24) | ((*b as u32) << 16) | ((*c as u32) << 8) | (*d as u32))
        }
        _ => Err(ParseError::Truncated),
    }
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
