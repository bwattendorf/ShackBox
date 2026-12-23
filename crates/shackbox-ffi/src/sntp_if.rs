//! C interface for the SNTP v4 client packet side (see
//! `include/shackbox_sntp.h`). The firmware owns the UDP socket and the
//! clock; these calls build the request bytes, read a reply into a C
//! struct, run the on-wire validity checks, and do the delay/offset and
//! Unix-time arithmetic. Integers and pointers only (no float by value);
//! the calls are pure, so they need no state and are safe to call from any
//! task.

use core::ffi::c_int;
use sntp::{Mode, Reject, Reply, Short, Timestamp};

/// A decoded reply (C: `struct sbx_sntp_reply`). All fields are integers;
/// the four timestamps and the two "short" values are the raw wire forms.
#[repr(C)]
#[derive(Clone, Copy)]
pub struct CReply {
    /// Leap indicator, 0..3.
    pub leap: i32,
    /// Protocol version.
    pub version: i32,
    /// Mode, 0..7.
    pub mode: i32,
    /// Stratum, 0..255.
    pub stratum: i32,
    /// Poll interval, log2 seconds.
    pub poll: i32,
    /// Clock precision, log2 seconds.
    pub precision: i32,
    /// Root delay, raw 16.16 seconds.
    pub root_delay: u32,
    /// Root dispersion, raw 16.16 seconds.
    pub root_dispersion: u32,
    /// Reference identifier (four bytes).
    pub ref_id: [u8; 4],
    /// Reference timestamp (NTP 64-bit).
    pub reference: u64,
    /// Originate timestamp (the request's transmit time, echoed).
    pub originate: u64,
    /// Receive timestamp.
    pub receive: u64,
    /// Transmit timestamp.
    pub transmit: u64,
}

impl CReply {
    fn as_reply(&self) -> Reply {
        Reply {
            leap: sntp::Leap::from_bits(self.leap as u8),
            version: self.version as u8,
            mode: Mode::from_bits(self.mode as u8),
            stratum: self.stratum as u8,
            poll: self.poll as i8,
            precision: self.precision as i8,
            root_delay: Short(self.root_delay),
            root_dispersion: Short(self.root_dispersion),
            ref_id: self.ref_id,
            reference: Timestamp(self.reference),
            originate: Timestamp(self.originate),
            receive: Timestamp(self.receive),
            transmit: Timestamp(self.transmit),
        }
    }
}

fn from_reply(r: &Reply) -> CReply {
    let mode = match r.mode {
        Mode::Reserved => 0,
        Mode::SymActive => 1,
        Mode::SymPassive => 2,
        Mode::Client => 3,
        Mode::Server => 4,
        Mode::Broadcast => 5,
        Mode::Control => 6,
        Mode::Private => 7,
    };
    CReply {
        leap: r.leap.bits() as i32,
        version: r.version as i32,
        mode,
        stratum: r.stratum as i32,
        poll: r.poll as i32,
        precision: r.precision as i32,
        root_delay: r.root_delay.0,
        root_dispersion: r.root_dispersion.0,
        ref_id: r.ref_id,
        reference: r.reference.0,
        originate: r.originate.0,
        receive: r.receive.0,
        transmit: r.transmit.0,
    }
}

/// Build a client request into `out` (`len` bytes), setting `transmit` (the
/// client's current time as an NTP timestamp) so the server echoes it.
/// Returns the number of bytes written (48), or -1 if `out` is null or too
/// short.
///
/// # Safety
/// `out` points to at least `len` writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_sntp_request(out: *mut u8, len: u32, transmit: u64) -> c_int {
    if out.is_null() {
        return -1;
    }
    let buf = unsafe { core::slice::from_raw_parts_mut(out, len as usize) };
    match sntp::build_request(buf, Timestamp(transmit)) {
        Some(n) => n as c_int,
        None => -1,
    }
}

/// Parse a received datagram (`buf`, `len` bytes) into `*out`. Returns 0, or
/// -1 if a pointer is null or the datagram is shorter than 48 bytes.
///
/// # Safety
/// `buf` points to `len` readable bytes; `out` points to one
/// `struct sbx_sntp_reply`.
#[no_mangle]
pub unsafe extern "C" fn sbx_sntp_parse(buf: *const u8, len: u32, out: *mut CReply) -> c_int {
    if buf.is_null() || out.is_null() {
        return -1;
    }
    let bytes = unsafe { core::slice::from_raw_parts(buf, len as usize) };
    match sntp::parse(bytes) {
        Ok(r) => {
            unsafe { *out = from_reply(&r) };
            0
        }
        Err(_) => -1,
    }
}

/// Round-trip delay in microseconds from the four NTP timestamps (t1 client
/// send, t2 server receive, t3 server transmit, t4 client receive).
#[no_mangle]
pub extern "C" fn sbx_sntp_delay_us(t1: u64, t2: u64, t3: u64, t4: u64) -> i64 {
    sntp::delay(Timestamp(t1), Timestamp(t2), Timestamp(t3), Timestamp(t4)).as_micros()
}

/// Clock offset in microseconds (positive: the client is behind the server);
/// arguments as for [`sbx_sntp_delay_us`].
#[no_mangle]
pub extern "C" fn sbx_sntp_offset_us(t1: u64, t2: u64, t3: u64, t4: u64) -> i64 {
    sntp::offset(Timestamp(t1), Timestamp(t2), Timestamp(t3), Timestamp(t4)).as_micros()
}

/// An NTP timestamp to Unix seconds, by the RFC 4330 era convention (correct
/// through the 2036 rollover).
#[no_mangle]
pub extern "C" fn sbx_sntp_to_unix(ntp: u64) -> i64 {
    Timestamp(ntp).to_unix_secs_era()
}

/// A Unix time (seconds, UTC) and a 2^-32-second fraction to an NTP
/// timestamp (the seconds field folds into 32 bits as on the wire).
#[no_mangle]
pub extern "C" fn sbx_sntp_from_unix(unix: i64, frac: u32) -> u64 {
    Timestamp::from_unix(unix, frac).0
}

/// Whether a reply may be used, given the transmit timestamp the request
/// carried (`sent_transmit`). 0 usable; -1 not a server reply; -2 bad
/// version; -3 bogus (originate does not echo the request); -4 zero
/// transmit time; -5 kiss-of-death (see `sbx_sntp_kiss`); -6 unsynchronised;
/// -7 reserved stratum; -8 a null pointer.
///
/// # Safety
/// `reply` points to one `struct sbx_sntp_reply`.
#[no_mangle]
pub unsafe extern "C" fn sbx_sntp_check(reply: *const CReply, sent_transmit: u64) -> c_int {
    let Some(c) = (unsafe { reply.as_ref() }) else {
        return -8;
    };
    match sntp::check(&c.as_reply(), Timestamp(sent_transmit)) {
        Ok(()) => 0,
        Err(Reject::BadMode) => -1,
        Err(Reject::BadVersion) => -2,
        Err(Reject::Bogus) => -3,
        Err(Reject::ZeroTransmit) => -4,
        Err(Reject::KissOfDeath(_)) => -5,
        Err(Reject::Unsynchronised) => -6,
        Err(Reject::ReservedStratum) => -7,
    }
}

/// The kiss-of-death code of a reply. Returns -1 when it is not a
/// kiss-of-death packet (stratum not 0); otherwise the kind (0 other,
/// 1 DENY, 2 RSTR, 3 RATE) and, when `code4` is not null, writes the four
/// code bytes to it. Kinds 1 and 2 mean stop querying this server.
///
/// # Safety
/// `reply` points to one `struct sbx_sntp_reply`; `code4`, when not null,
/// points to four writable bytes.
#[no_mangle]
pub unsafe extern "C" fn sbx_sntp_kiss(reply: *const CReply, code4: *mut u8) -> c_int {
    let Some(c) = (unsafe { reply.as_ref() }) else {
        return -1;
    };
    let Some(k) = c.as_reply().kiss() else {
        return -1;
    };
    if !code4.is_null() {
        let out = unsafe { core::slice::from_raw_parts_mut(code4, 4) };
        out.copy_from_slice(&k.code());
    }
    match k {
        sntp::Kiss::Deny => 1,
        sntp::Kiss::Restrict => 2,
        sntp::Kiss::Rate => 3,
        sntp::Kiss::Other(_) => 0,
    }
}

/// The server's transmit time minus a known-good GPS Unix time, in seconds
/// (a large magnitude means the server time should not be trusted).
///
/// # Safety
/// `reply` points to one `struct sbx_sntp_reply`.
#[no_mangle]
pub unsafe extern "C" fn sbx_sntp_gps_skew_s(reply: *const CReply, gps_unix: i64) -> i64 {
    let Some(c) = (unsafe { reply.as_ref() }) else {
        return i64::MAX;
    };
    sntp::gps_skew_secs(&c.as_reply(), gps_unix)
}
