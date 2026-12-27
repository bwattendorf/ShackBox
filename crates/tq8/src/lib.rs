//! `tq8`: sign contacts and write the signed log file the ARRL logbook
//! service takes, with the ham's own certificate kept sealed on the card.
//! Works with LoTW; the crate is named `tq8` and never uses the ARRL's
//! marks, as TQSL's BSD-style licence asks of a derived product
//! (docs/LOGGING_DESIGN.md B4.1).
//!
//! `no_std`, no heap, no floats. Every buffer is fixed or lent by the
//! caller. No network: the host tool and the firmware do the I/O.
//!
//! Modules:
//! - [`sha1`]: SHA-1 (FIPS 180-4) and HMAC-SHA-1 (RFC 2104);
//! - [`pbkdf2`]: PBKDF2 (RFC 8018) with HMAC-SHA-1 and HMAC-SHA-256, and
//!   the PKCS #12 key derivation (RFC 7292 appendix B) with SHA-1/SHA-256;
//! - [`aes`]: AES-256 and CBC both ways (FIPS 197, NIST SP 800-38A);
//! - [`bignum`] and [`rsa`]: a fixed-size big integer, the RSA private
//!   operation with CRT, the public one, and PKCS #1 v1.5 for SHA-1, with
//!   every signature checked against the public key before it is returned;
//! - [`der`]: a strict DER reader;
//! - [`p12`]: a PKCS #12 reader for what OpenSSL writes by default;
//! - [`cert`]: the certificate's fields and the ARRL's extensions;
//! - [`filekind`]: what kind of file this is, for a plain message;
//! - [`seal`]: the radio's own sealed store for a private key;
//! - [`writer`]: the signed `.tq8` writer, streamed to a sink;
//! - [`gzip`]: a gzip wrapper of stored blocks (RFC 1952);
//! - [`base64`]: base64 both ways;
//! - [`http`]: a multipart body builder and the upload reply reader;
//! - [`secret`]: a type that holds a secret, prints as `***` and is wiped.
//!
//! SHA-256 and HMAC-SHA-256 are reused from `webptt` (the same code
//! `crates/awards` keeps privately); see its re-exports in [`sha256`].
#![cfg_attr(not(test), no_std)]
#![forbid(unsafe_code)]

pub mod aes;
pub mod bignum;
pub mod cert;
pub mod der;
pub mod pbkdf2;
pub mod rsa;
pub mod seal;
pub mod secret;
pub mod sha1;

/// SHA-256 and HMAC-SHA-256, reused from `webptt`.
pub mod sha256 {
    pub use webptt::sha256::{hmac as hmac_sha256, sha256, Sha256};
}

pub mod p12;

pub mod base64;
pub mod filekind;
pub mod gzip;
pub mod http;
pub mod writer;

/// Where the `.tq8` writer sends its bytes a block at a time (a file on the
/// PC, the card on the radio). A real implementation returns an error if
/// the write fails; the writer stops and reports it.
pub trait Sink {
    fn put(&mut self, data: &[u8]) -> Result<()>;
}

/// One error code for every refusal, so the C side and the host tool name
/// the same thing. Negative numbers; `Ok` is 0 for the C side.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// A length, index or structure that cannot be right.
    BadInput,
    /// A DER value that is not what was expected there.
    BadDer,
    /// The password does not open the file, or the file is damaged.
    WrongPassword,
    /// The file opens with an empty password (two ways OpenSSL writes one).
    NoPassword,
    /// A non-ASCII password (the radio's keyboard cannot type it).
    NonAsciiPassword,
    /// The old (Apple Keychain) `.p12`: 3DES key bag, 40-bit RC2 certs.
    OldFormatP12,
    /// Not a PKCS #12 file at all.
    NotP12,
    /// A signature did not check against the public key: no bytes returned.
    SignCheckFailed,
    /// A call sign that is not a call sign.
    BadCall,
    /// The QSO date is outside the certificate's QSO range.
    DateOutOfRange,
    /// The certificate is expired or not yet valid for the date given.
    CertNotValidNow,
    /// `PROP_MODE` is not one the logbook service knows.
    BadPropMode,
    /// `SAT` without a satellite name, or a name without `SAT`.
    SatMismatch,
    /// A mode the map does not know.
    UnknownMode,
    /// A sealed-store round count below the floor.
    RoundsTooLow,
    /// A buffer the caller lent is too small for the result.
    OutputTooSmall,
    /// A number too big for the fixed-size big integer.
    NumberTooBig,
    /// The caller asked for no more (the operator's STOP).
    Stopped,
    /// No certificate here belongs to the private key.
    NotTheKeysCert,
}

/// Asked now and then during the long sums (a password's rounds): `false`
/// ends them with [`Error::Stopped`].
pub type Go<'a> = &'a dyn Fn() -> bool;

/// Never stopped.
pub fn always() -> bool {
    true
}

/// A fixed, stable integer for each [`Error`], for the C interface and the
/// host tool. Never reused or renumbered.
impl Error {
    pub const fn code(self) -> i32 {
        match self {
            Error::BadInput => -1,
            Error::BadDer => -2,
            Error::WrongPassword => -3,
            Error::NoPassword => -4,
            Error::NonAsciiPassword => -5,
            Error::OldFormatP12 => -6,
            Error::NotP12 => -7,
            Error::SignCheckFailed => -8,
            Error::BadCall => -9,
            Error::DateOutOfRange => -10,
            Error::CertNotValidNow => -11,
            Error::BadPropMode => -12,
            Error::SatMismatch => -13,
            Error::UnknownMode => -14,
            Error::RoundsTooLow => -15,
            Error::OutputTooSmall => -16,
            Error::NumberTooBig => -17,
            Error::Stopped => -18,
            Error::NotTheKeysCert => -19,
        }
    }
}

pub type Result<T> = core::result::Result<T, Error>;
