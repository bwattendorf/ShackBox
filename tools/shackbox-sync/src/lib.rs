//! ShackBox's PC companion for log sync (the "PC companion" of
//! `docs/LOGSYNC.md`), as a library the `shackbox-sync` program drives and
//! the tests call.
//!
//! - [`session`]: the PC side of the sync protocol over any byte stream:
//!   pairing with a one-time code, then sessions that pull the radio's new
//!   contacts, each stored once and acknowledged, and send confirmations
//!   back.
//! - [`store`]: the PC's files (the pulled log, the markers, the pairing
//!   key, confirmations waiting for the radio), written so that a crash or
//!   a dropped link never loses or doubles a contact.
//! - [`tqsl`]: the hand-off to the operator's own TQSL for LoTW, by its
//!   documented command line.
//! - [`upload`], [`http`]: Club Log, QRZ Logbook and eQSL requests, a dry
//!   run that prints them with every secret masked, and a real send (only
//!   when asked) through the system's `curl`.
//! - [`confirm`]: LoTW QSL reports applied to the pulled log; new
//!   confirmations queued for the radio.
//! - [`sim`]: a simulated radio for the tests (and for trying the program
//!   without a radio).
//!
//! Secrets (service passwords and keys, the pairing key) live only in the
//! operator's files outside the repo ([`config`]), are held in [`Secret`]
//! (whose `Debug` prints `***`), are never put on a command line, and are
//! masked in everything printed.

pub mod config;
pub mod confirm;
pub mod error;
pub mod http;
pub mod kv;
pub mod secret;
pub mod session;
pub mod sim;
pub mod store;
pub mod tqsl;
pub mod upload;

pub use error::Error;
pub use secret::Secret;

/// Fill `buf` from the operating system's random source.
pub fn random(buf: &mut [u8]) -> Result<(), Error> {
    getrandom::getrandom(buf).map_err(|e| Error::Io(std::io::Error::other(e.to_string())))
}

/// Lower-case hex of `b`.
pub fn hex(b: &[u8]) -> String {
    b.iter().map(|x| format!("{x:02x}")).collect()
}

/// Bytes from hex (either case); `None` if not hex of the right length.
pub fn unhex<const N: usize>(s: &str) -> Option<[u8; N]> {
    let s = s.as_bytes();
    if s.len() != N * 2 {
        return None;
    }
    let mut out = [0u8; N];
    for (o, pair) in out.iter_mut().zip(s.chunks_exact(2)) {
        let h = (*pair.first()? as char).to_digit(16)?;
        let l = (*pair.get(1)? as char).to_digit(16)?;
        *o = (h * 16 + l) as u8;
    }
    Some(out)
}
