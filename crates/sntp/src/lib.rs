//! SNTP version 4 client, packet side only: build the request datagram and
//! read the server's reply, with the round-trip delay and clock offset, the
//! kiss-of-death codes, the leap indicator, a sanity check against GPS time
//! and the 2036 era rollover. No sockets and no network code: the firmware
//! owns the UDP socket and the clock; this crate turns a 48-byte datagram
//! into fields and back, and does the arithmetic.
//!
//! Sources, read and cited, never any program's source code:
//! - RFC 4330, "Simple Network Time Protocol (SNTP) Version 4" (2006):
//!   the 48-byte format (section 4), the client's on-wire protocol and the
//!   delay/offset formulae (section 5), the kiss-of-death codes (section 8),
//!   and the bit-0 era convention (section 3).
//! - RFC 5905, "Network Time Protocol Version 4" (2010): the header
//!   layout (section 7.3), the field meanings and the on-wire timestamp
//!   arithmetic (section 8), and the kiss-code registry (section 7.4).
//!
//! All of the wording, the field tables and the constants here are rebuilt
//! from the rules those documents describe, in our own words; nothing is
//! copied verbatim.
//!
//! NTP timestamps are 64-bit, unsigned 32.32 fixed point: the high 32 bits
//! count seconds since 1900-01-01 00:00:00 UTC (the prime epoch), the low
//! 32 bits are the fraction of a second in units of 2^-32 s. Differences
//! between two timestamps are signed 32.32 durations ([`Duration`]). The
//! seconds field wraps every 2^32 s (about 136 years); the first wrap
//! ("era 1") begins 2036-02-07 06:28:16 UTC.
//!
//! `no_std`, no allocation, no floating point. Integer arithmetic only, so
//! the C interface passes no float by value.
#![cfg_attr(not(test), no_std)]
#![forbid(unsafe_code)]

/// Length of an NTP/SNTP datagram, bytes (RFC 4330 section 4; the optional
/// authenticator that would follow is not built).
pub const PACKET_LEN: usize = 48;

/// Seconds from the NTP prime epoch (1900-01-01) to the Unix epoch
/// (1970-01-01): 70 years including 17 leap days.
pub const UNIX_TO_NTP: u64 = 2_208_988_800;

/// Unix time, seconds, at the start of NTP era 1 (2036-02-07 06:28:16 UTC),
/// which is 2^32 seconds after the prime epoch. Used by the bit-0 era
/// convention in [`Timestamp::to_unix_secs_era`].
pub const ERA1_UNIX_BASE: i64 = 2_085_978_496;

/// The protocol version this client speaks.
pub const VERSION: u8 = 4;

/// The first byte of a request we build: leap 0 (no warning, in the top two
/// bits), version 4, mode 3 (client). RFC 4330 section 4: a client sets the
/// leap indicator, the version number and the mode.
pub const REQUEST_FIRST_BYTE: u8 = (VERSION << 3) | (Mode::Client as u8);

/// Reading a datagram failed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// Fewer than [`PACKET_LEN`] bytes.
    Short,
}

/// Leap indicator (RFC 5905 section 7.3): a warning of a leap second at the
/// end of the current UTC day, or that the server's clock is not
/// synchronised.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Leap {
    /// No warning.
    NoWarning,
    /// The last minute of the day has 61 seconds.
    AddSecond,
    /// The last minute of the day has 59 seconds.
    SubSecond,
    /// The clock is not synchronised (alarm). A reply with this must not be
    /// trusted for time.
    Unsynchronised,
}

impl Leap {
    /// From the two-bit field.
    #[must_use]
    pub fn from_bits(b: u8) -> Leap {
        match b & 0b11 {
            0 => Leap::NoWarning,
            1 => Leap::AddSecond,
            2 => Leap::SubSecond,
            _ => Leap::Unsynchronised,
        }
    }

    /// The two-bit field value.
    #[must_use]
    pub fn bits(self) -> u8 {
        match self {
            Leap::NoWarning => 0,
            Leap::AddSecond => 1,
            Leap::SubSecond => 2,
            Leap::Unsynchronised => 3,
        }
    }
}

/// Protocol mode, the low three bits of the first byte (RFC 5905
/// section 7.3). A unicast client sends [`Mode::Client`] and expects a
/// reply in [`Mode::Server`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Mode {
    /// 0: reserved.
    Reserved,
    /// 1: symmetric active.
    SymActive,
    /// 2: symmetric passive.
    SymPassive,
    /// 3: client.
    Client,
    /// 4: server.
    Server,
    /// 5: broadcast.
    Broadcast,
    /// 6: NTP control message.
    Control,
    /// 7: reserved for private use.
    Private,
}

impl Mode {
    /// From the three-bit field.
    #[must_use]
    pub fn from_bits(b: u8) -> Mode {
        match b & 0b111 {
            0 => Mode::Reserved,
            1 => Mode::SymActive,
            2 => Mode::SymPassive,
            3 => Mode::Client,
            4 => Mode::Server,
            5 => Mode::Broadcast,
            6 => Mode::Control,
            _ => Mode::Private,
        }
    }
}

/// An NTP 64-bit timestamp: unsigned 32.32 fixed point, seconds since
/// 1900-01-01 in the high half, the fraction of a second (units of
/// 2^-32 s) in the low half.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, PartialOrd, Ord)]
pub struct Timestamp(pub u64);

impl Timestamp {
    /// Zero (the NTP "no time" value; a reply carrying it in the transmit
    /// field has no usable time).
    pub const ZERO: Timestamp = Timestamp(0);

    /// From a seconds count (since 1900) and a 2^-32-second fraction.
    #[must_use]
    pub fn from_parts(secs: u32, frac: u32) -> Timestamp {
        Timestamp(((secs as u64) << 32) | (frac as u64))
    }

    /// Seconds since the prime epoch (the field as sent; wraps every era).
    #[must_use]
    pub fn seconds(self) -> u32 {
        (self.0 >> 32) as u32
    }

    /// The 2^-32-second fraction field.
    #[must_use]
    pub fn fraction(self) -> u32 {
        self.0 as u32
    }

    /// The fraction as whole milliseconds (0..=999).
    #[must_use]
    pub fn fraction_millis(self) -> u32 {
        // frac / 2^32 * 1000; i64 is ample (frac < 2^32).
        ((self.fraction() as i64 * 1000) >> 32) as u32
    }

    /// A timestamp from a Unix time (seconds, UTC) and a 2^-32-second
    /// fraction. The seconds field folds into 32 bits, so this is correct
    /// across era boundaries (the value simply wraps as the field does).
    #[must_use]
    pub fn from_unix(unix: i64, frac: u32) -> Timestamp {
        let secs = (unix as i128 + UNIX_TO_NTP as i128) as u64 as u32;
        Timestamp::from_parts(secs, frac)
    }

    /// Unix seconds assuming era 0 (dates 1900..2036): the raw seconds field
    /// minus the epoch difference. Use [`Timestamp::to_unix_secs_era`] when
    /// the date could be 2036 or later.
    #[must_use]
    pub fn to_unix_secs(self) -> i64 {
        self.seconds() as i64 - UNIX_TO_NTP as i64
    }

    /// Unix seconds by the RFC 4330 section 3 era convention: if the top bit
    /// of the seconds field is set the date is taken as 1968..2036 (era 0),
    /// otherwise 2036..2104 (era 1). This keeps the 32-bit field useful
    /// across the 2036 rollover for a clock that is already roughly right.
    #[must_use]
    pub fn to_unix_secs_era(self) -> i64 {
        let s = self.seconds();
        if s & 0x8000_0000 != 0 {
            // Era 0: 1968..2036.
            s as i64 - UNIX_TO_NTP as i64
        } else {
            // Era 1: 2036..2104.
            s as i64 + ERA1_UNIX_BASE
        }
    }
}

/// A signed time difference in units of 2^-32 seconds (a 32.32 fixed-point
/// duration). The round-trip delay and clock offset are reported this way;
/// 68 years either side fit.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, PartialOrd, Ord)]
pub struct Duration(pub i64);

impl Duration {
    /// Whole seconds, rounded toward negative infinity.
    #[must_use]
    pub fn as_seconds(self) -> i64 {
        self.0 >> 32
    }

    /// Milliseconds, rounded toward negative infinity. i128 inside so the
    /// multiply cannot overflow.
    #[must_use]
    pub fn as_millis(self) -> i64 {
        ((self.0 as i128 * 1000) >> 32) as i64
    }

    /// Microseconds, rounded toward negative infinity.
    #[must_use]
    pub fn as_micros(self) -> i64 {
        ((self.0 as i128 * 1_000_000) >> 32) as i64
    }
}

/// An NTP "short" value: unsigned 16.16 fixed-point seconds, used for the
/// root delay and root dispersion fields.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Short(pub u32);

impl Short {
    /// Microseconds (the full 16.16 range reaches about 65536 s, so u64).
    #[must_use]
    pub fn as_micros(self) -> u64 {
        (self.0 as u64 * 1_000_000) >> 16
    }
}

/// A kiss-of-death code: a server with stratum 0 puts a four-character
/// ASCII code in the reference-identifier field (RFC 4330 section 8,
/// RFC 5905 section 7.4). The common ones are classified; the raw four
/// bytes are always kept.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kiss {
    /// `DENY`: access denied; the client must stop sending to this server.
    Deny,
    /// `RSTR`: access denied by restriction; stop sending.
    Restrict,
    /// `RATE`: the client is polling too fast; slow down (do not stop).
    Rate,
    /// Any other code, kept verbatim.
    Other([u8; 4]),
}

impl Kiss {
    /// The four-byte code.
    #[must_use]
    pub fn from_ref_id(id: [u8; 4]) -> Kiss {
        match &id {
            b"DENY" => Kiss::Deny,
            b"RSTR" => Kiss::Restrict,
            b"RATE" => Kiss::Rate,
            _ => Kiss::Other(id),
        }
    }

    /// The four-byte code as sent.
    #[must_use]
    pub fn code(self) -> [u8; 4] {
        match self {
            Kiss::Deny => *b"DENY",
            Kiss::Restrict => *b"RSTR",
            Kiss::Rate => *b"RATE",
            Kiss::Other(c) => c,
        }
    }

    /// Whether the client must stop querying this server (`DENY`, `RSTR`).
    /// `RATE` and unknown codes mean back off, not stop.
    #[must_use]
    pub fn must_stop(self) -> bool {
        matches!(self, Kiss::Deny | Kiss::Restrict)
    }
}

/// A reply, every header field decoded (RFC 5905 section 7.3). The four
/// timestamps are the reference clock's last update, the client's request
/// send time echoed back (originate), and the server's receive and transmit
/// times.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Reply {
    /// Leap indicator.
    pub leap: Leap,
    /// Protocol version (3 or 4 from a server we can use).
    pub version: u8,
    /// Mode (4, server, for a unicast reply).
    pub mode: Mode,
    /// Stratum: 0 kiss-of-death, 1 primary (a reference clock), 2..=15
    /// secondary, 16 unsynchronised, 17..=255 reserved.
    pub stratum: u8,
    /// Poll interval, log2 seconds (signed).
    pub poll: i8,
    /// Clock precision, log2 seconds (signed).
    pub precision: i8,
    /// Total round-trip delay to the reference clock.
    pub root_delay: Short,
    /// Total dispersion to the reference clock.
    pub root_dispersion: Short,
    /// Reference identifier: a kiss code at stratum 0, a four-character
    /// source name at stratum 1 (e.g. `GPS`), an IPv4 address or a hash at
    /// higher strata.
    pub ref_id: [u8; 4],
    /// Time the server's clock was last set.
    pub reference: Timestamp,
    /// The request's transmit time, echoed back (T1).
    pub originate: Timestamp,
    /// Time the request reached the server (T2).
    pub receive: Timestamp,
    /// Time the reply left the server (T3).
    pub transmit: Timestamp,
}

impl Reply {
    /// Whether this is a kiss-of-death packet (stratum 0).
    #[must_use]
    pub fn is_kod(self) -> bool {
        self.stratum == 0
    }

    /// The kiss-of-death code, when this is one.
    #[must_use]
    pub fn kiss(self) -> Option<Kiss> {
        if self.is_kod() {
            Some(Kiss::from_ref_id(self.ref_id))
        } else {
            None
        }
    }

    /// The server's transmit time as Unix seconds, by the era convention.
    #[must_use]
    pub fn transmit_unix(self) -> i64 {
        self.transmit.to_unix_secs_era()
    }
}

/// Why a reply cannot be used (RFC 4330 section 5 lists the client's
/// on-wire checks).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Reject {
    /// Not a server-mode reply.
    BadMode,
    /// A version this client does not speak (not 3 or 4).
    BadVersion,
    /// The originate timestamp does not echo the request's transmit time:
    /// the reply is spoofed, duplicated or stale.
    Bogus,
    /// The transmit timestamp is zero: the server has no time to give.
    ZeroTransmit,
    /// Stratum 0: a kiss-of-death packet, with its code.
    KissOfDeath(Kiss),
    /// Stratum 16 (unsynchronised) or the leap indicator says the clock is
    /// not synchronised.
    Unsynchronised,
    /// Stratum 17..=255: reserved, not usable.
    ReservedStratum,
}

/// Build a client request datagram into `out`. The transmit timestamp (the
/// client's current time, T1) is written so the server echoes it as the
/// originate timestamp; the reply is matched against it to reject spoofed or
/// stale packets. Returns the number of bytes written, or `None` if `out`
/// is shorter than [`PACKET_LEN`].
#[must_use]
pub fn build_request(out: &mut [u8], transmit: Timestamp) -> Option<usize> {
    let pkt = out.get_mut(..PACKET_LEN)?;
    pkt.iter_mut().for_each(|b| *b = 0);
    *pkt.get_mut(0)? = REQUEST_FIRST_BYTE;
    pkt.get_mut(40..48)?
        .copy_from_slice(&transmit.0.to_be_bytes());
    Some(PACKET_LEN)
}

/// Build a client request as a fixed array (the transmit timestamp set as in
/// [`build_request`]).
#[must_use]
pub fn request(transmit: Timestamp) -> [u8; PACKET_LEN] {
    let mut buf = [0u8; PACKET_LEN];
    // build_request only fails on a short buffer; this one is exactly right.
    let _ = build_request(&mut buf, transmit);
    buf
}

fn be32(b: &[u8], off: usize) -> Result<u32, Error> {
    let s: [u8; 4] = b
        .get(off..off + 4)
        .ok_or(Error::Short)?
        .try_into()
        .map_err(|_| Error::Short)?;
    Ok(u32::from_be_bytes(s))
}

fn be64(b: &[u8], off: usize) -> Result<u64, Error> {
    let s: [u8; 8] = b
        .get(off..off + 8)
        .ok_or(Error::Short)?
        .try_into()
        .map_err(|_| Error::Short)?;
    Ok(u64::from_be_bytes(s))
}

/// Parse a received datagram into its header fields. Only the length is
/// checked here; whether the reply may be *used* is [`check`].
pub fn parse(buf: &[u8]) -> Result<Reply, Error> {
    if buf.len() < PACKET_LEN {
        return Err(Error::Short);
    }
    let b0 = *buf.first().ok_or(Error::Short)?;
    let stratum = *buf.get(1).ok_or(Error::Short)?;
    let poll = *buf.get(2).ok_or(Error::Short)? as i8;
    let precision = *buf.get(3).ok_or(Error::Short)? as i8;
    let root_delay = Short(be32(buf, 4)?);
    let root_dispersion = Short(be32(buf, 8)?);
    let ref_id: [u8; 4] = buf
        .get(12..16)
        .ok_or(Error::Short)?
        .try_into()
        .map_err(|_| Error::Short)?;
    Ok(Reply {
        leap: Leap::from_bits(b0 >> 6),
        version: (b0 >> 3) & 0b111,
        mode: Mode::from_bits(b0),
        stratum,
        poll,
        precision,
        root_delay,
        root_dispersion,
        ref_id,
        reference: Timestamp(be64(buf, 16)?),
        originate: Timestamp(be64(buf, 24)?),
        receive: Timestamp(be64(buf, 32)?),
        transmit: Timestamp(be64(buf, 40)?),
    })
}

/// The round-trip delay and the clock offset from the four timestamps
/// (RFC 4330 section 5, RFC 5905 section 8):
///
/// - `t1` the client sent the request, `t2` the server received it, `t3` the
///   server sent the reply, `t4` the client received it.
/// - delay `d = (t4 - t1) - (t3 - t2)`.
/// - offset `o = ((t2 - t1) + (t3 - t4)) / 2` (how far the client's clock is
///   behind the server's: positive means the client is slow).
///
/// Each difference is taken as a signed 32.32 duration with wrapping
/// subtraction, so an era boundary between two timestamps is handled and no
/// overflow can panic.
#[must_use]
pub fn delay(t1: Timestamp, t2: Timestamp, t3: Timestamp, t4: Timestamp) -> Duration {
    let out = (t4.0 as i64).wrapping_sub(t1.0 as i64);
    let srv = (t3.0 as i64).wrapping_sub(t2.0 as i64);
    Duration(out.wrapping_sub(srv))
}

/// Clock offset; see [`delay`].
#[must_use]
pub fn offset(t1: Timestamp, t2: Timestamp, t3: Timestamp, t4: Timestamp) -> Duration {
    let a = (t2.0 as i64).wrapping_sub(t1.0 as i64);
    let b = (t3.0 as i64).wrapping_sub(t4.0 as i64);
    // Arithmetic halving of the (possibly wrapping) sum; for real offsets
    // this is the exact average and it can never overflow or panic.
    Duration(a.wrapping_add(b) >> 1)
}

/// Both at once.
#[must_use]
pub fn timing(t1: Timestamp, t2: Timestamp, t3: Timestamp, t4: Timestamp) -> (Duration, Duration) {
    (delay(t1, t2, t3, t4), offset(t1, t2, t3, t4))
}

/// Whether a reply may be used, given the transmit timestamp the client put
/// in its request. Returns `Ok(())` if the reply is a usable server time, or
/// the reason it is not (a kiss-of-death packet comes back as
/// [`Reject::KissOfDeath`]). RFC 4330 section 5.
pub fn check(reply: &Reply, sent_transmit: Timestamp) -> Result<(), Reject> {
    if reply.mode != Mode::Server {
        return Err(Reject::BadMode);
    }
    if reply.version != 3 && reply.version != 4 {
        return Err(Reject::BadVersion);
    }
    // Anti-spoof: the server must echo the exact time we sent.
    if reply.originate != sent_transmit {
        return Err(Reject::Bogus);
    }
    if reply.transmit == Timestamp::ZERO {
        return Err(Reject::ZeroTransmit);
    }
    match reply.stratum {
        0 => return Err(Reject::KissOfDeath(Kiss::from_ref_id(reply.ref_id))),
        16 => return Err(Reject::Unsynchronised),
        17..=255 => return Err(Reject::ReservedStratum),
        _ => {}
    }
    if reply.leap == Leap::Unsynchronised {
        return Err(Reject::Unsynchronised);
    }
    Ok(())
}

/// How far the server's transmit time is from a known-good GPS time, in
/// seconds (server minus GPS). A large magnitude means the server's time, or
/// the matched reply, should not be trusted even though the packet checks
/// out. Uses the era convention for the server time.
#[must_use]
pub fn gps_skew_secs(reply: &Reply, gps_unix: i64) -> i64 {
    reply.transmit_unix() - gps_unix
}

/// Whether the server's transmit time is within `max_skew_secs` of GPS time.
/// `max_skew_secs` is treated as a magnitude.
#[must_use]
pub fn plausible_against_gps(reply: &Reply, gps_unix: i64, max_skew_secs: i64) -> bool {
    gps_skew_secs(reply, gps_unix).abs() <= max_skew_secs.abs()
}
