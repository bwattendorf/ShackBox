//! Framing for the digital-voice *reflector networks* a ShackBox hotspot
//! links to over Wi-Fi: the packets that log in, keep the link alive and
//! unlink, the way the reflector's answers are read, and a shared
//! connect / keep-alive / timeout / reconnect / give-up state machine with
//! its timers ([`link`]).
//!
//! This crate is **framing only**. It never opens a socket, never reads the
//! clock and never transmits: the firmware owns the UDP socket, passes the
//! current tick in, sends the bytes a builder returns and hands every
//! datagram to a parser. Nothing here keys the radio; RF keying stays behind
//! the firmware's transmit switch, power cap, SWR trip and watchdog.
//!
//! Modules, one network each:
//! - [`p25`]: the P25 reflector network (UDP 41000).
//! - [`nxdn`]: the NXDN reflector network (UDP 41400).
//! - [`ysf`]: the YSF reflector network (UDP 42000) and FCS room names.
//! - [`dstar`]: D-STAR reflector *addressing* for DPlus (REF, UDP 20001),
//!   DCS (UDP 30051) and DExtra (XRF, UDP 30001): reflector-name and module
//!   validation and the reflectors' DNS host names. The DPlus and DCS link
//!   *handshakes* are **not** built here: see the crate's docs/cloud note.
//!
//! Passwords: none of the networks framed here use one (P25, NXDN, YSF, FCS
//! and the open D-STAR reflectors all accept a client by its callsign
//! alone), so no function in this crate takes, stores or emits a password or
//! token. The DMR networks that do need one (BrandMeister and the like) are
//! not part of this crate.
//!
//! Sources are cited per module and gathered in `docs/PROVENANCE.md`. Only
//! published protocol descriptions were read; no reflector or gateway source
//! code (MMDVMHost, P25Reflector, NXDNReflector, YSFReflector/YSFClients,
//! DMRGateway, DMR2YSF, ircDDBGateway, Pi-Star, WPSD, OP25, DSD) was read.
#![cfg_attr(not(test), no_std)]

pub mod dstar;
pub mod link;
pub mod nxdn;
pub mod p25;
pub mod voice;
pub mod ysf;

/// A callsign could not be put into a fixed reflector-protocol field.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum CallError {
    /// No characters, or only spaces.
    Empty,
    /// Longer than the field (10 for P25/NXDN/YSF, 8 for D-STAR).
    TooLong,
    /// A character the field does not allow.
    BadChar,
}

/// Upper-case an ASCII letter; leave everything else as it is.
const fn up(c: u8) -> u8 {
    if c.is_ascii_lowercase() {
        c - b'a' + b'A'
    } else {
        c
    }
}

/// A character allowed in a reflector-network callsign field: a letter, a
/// digit, `/` or `-` (upper-cased on the way in). Space padding is added by
/// the field writers, never by the caller, so a space here is rejected.
const fn call_char_ok(c: u8) -> bool {
    matches!(c, b'A'..=b'Z' | b'a'..=b'z' | b'0'..=b'9' | b'/' | b'-')
}

/// Write `call` into `out` as an `N`-byte field, upper-cased and padded with
/// spaces on the right, the layout P25, NXDN and YSF use for the 10-byte
/// callsign and D-STAR uses for its 8-byte call field. Returns the number of
/// non-space characters written, or a [`CallError`]; on an error `out` is
/// left all spaces so a half-built field never goes on the wire.
fn write_call<const N: usize>(call: &str, out: &mut [u8; N]) -> Result<usize, CallError> {
    *out = [b' '; N];
    let bytes = call.as_bytes();
    let mut n = 0usize;
    for &c in bytes {
        if c == b' ' {
            continue;
        }
        if !call_char_ok(c) {
            *out = [b' '; N];
            return Err(CallError::BadChar);
        }
        if n == N {
            *out = [b' '; N];
            return Err(CallError::TooLong);
        }
        out[n] = up(c);
        n += 1;
    }
    if n == 0 {
        return Err(CallError::Empty);
    }
    Ok(n)
}

/// A 10-byte, space-padded, upper-case callsign field (P25, NXDN, YSF).
pub fn call10(call: &str, out: &mut [u8; 10]) -> Result<(), CallError> {
    write_call(call, out).map(|_| ())
}

/// An 8-byte, space-padded, upper-case callsign field (D-STAR).
pub fn call8(call: &str, out: &mut [u8; 8]) -> Result<(), CallError> {
    write_call(call, out).map(|_| ())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn call10_pads_and_uppercases() {
        let mut f = [0u8; 10];
        call10("w1aw", &mut f).unwrap();
        assert_eq!(&f, b"W1AW      ");
    }

    #[test]
    fn call8_full_width_has_no_padding() {
        let mut f = [0u8; 8];
        call8("kc1abcd", &mut f).unwrap();
        assert_eq!(&f, b"KC1ABCD ");
        call8("kc1abcde", &mut f).unwrap();
        assert_eq!(&f, b"KC1ABCDE");
    }

    #[test]
    fn call_rejects_empty_long_and_bad() {
        let mut f = [0u8; 10];
        assert_eq!(call10("", &mut f), Err(CallError::Empty));
        assert_eq!(&f, b"          ");
        assert_eq!(call10("   ", &mut f), Err(CallError::Empty));
        assert_eq!(call10("ABCDEFGHIJK", &mut f), Err(CallError::TooLong));
        assert_eq!(&f, b"          ", "a rejected field is left all spaces");
        assert_eq!(call10("W1AW!", &mut f), Err(CallError::BadChar));
        assert_eq!(&f, b"          ");
        let mut e = [0u8; 8];
        assert_eq!(call8("KC1ABCDEF", &mut e), Err(CallError::TooLong));
    }

    #[test]
    fn call_allows_slash_and_dash() {
        let mut f = [0u8; 10];
        call10("w1aw/p", &mut f).unwrap();
        assert_eq!(&f, b"W1AW/P    ");
    }
}
