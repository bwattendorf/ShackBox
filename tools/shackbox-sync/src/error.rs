//! The one error type of the companion.

use std::fmt;

#[derive(Debug)]
pub enum Error {
    /// A file or network error.
    Io(std::io::Error),
    /// The link closed before the exchange was finished.
    Closed,
    /// The other side broke the protocol (bad frame, bad tag, replay,
    /// malformed contacts). The connection is dropped; nothing from the
    /// bad frame is kept.
    Protocol(String),
    /// The other side said no (wrong code, not paired, another radio).
    Refused(String),
    /// A setting or secret is missing or wrong.
    Config(String),
    /// The PC's own files are not as written.
    Store(String),
}

impl fmt::Display for Error {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Error::Io(e) => write!(f, "i/o: {e}"),
            Error::Closed => write!(f, "the link closed"),
            Error::Protocol(s) => write!(f, "protocol: {s}"),
            Error::Refused(s) => write!(f, "refused: {s}"),
            Error::Config(s) => write!(f, "settings: {s}"),
            Error::Store(s) => write!(f, "files: {s}"),
        }
    }
}

impl std::error::Error for Error {}

impl From<std::io::Error> for Error {
    fn from(e: std::io::Error) -> Self {
        Error::Io(e)
    }
}
