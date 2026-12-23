//! The caller's sign-in token: request headers, and masked text.
//!
//! The token is the operator's own (from SOTA's sign-in, which the
//! firmware would do only once the SOTA team allows ShackBox to connect).
//! It is passed in for each request and **never stored** here: nothing in
//! [`crate::queue`] or [`crate::spot`] holds it. Nothing this crate prints
//! for a screen or a log contains it ([`mask`]).
//!
//! The header pair (a `Bearer` authorization and an `id_token` header,
//! both carrying the token) is what a post on SOTA's public reflector
//! describes; SOTA's documentation page could not be read to confirm it
//! (see `docs/PROVENANCE.md`). Check it before any use.

use crate::text::Out;

/// Longest token taken.
pub const TOKEN_MAX: usize = 4096;

/// Why a token was refused.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum AuthError {
    /// Empty, too long, or a byte outside visible ASCII (a space, CR or LF
    /// would let it change the request).
    BadToken,
    /// The output buffer is too small.
    TooSmall,
}

impl AuthError {
    /// A negative code for the C interface.
    pub fn code(self) -> i32 {
        match self {
            AuthError::BadToken => -20,
            AuthError::TooSmall => -15,
        }
    }
}

/// True if `t` can go in a header: 1..=4096 bytes, each 0x21..=0x7E.
pub fn token_ok(t: &[u8]) -> bool {
    !t.is_empty() && t.len() <= TOKEN_MAX && t.iter().all(|b| (0x21..=0x7E).contains(b))
}

/// The two header lines ("Authorization: Bearer T\r\n" and
/// "id_token: T\r\n") into `buf`; their length. For the request only:
/// never show or log what this writes.
pub fn write_headers(token: &[u8], buf: &mut [u8]) -> Result<usize, AuthError> {
    if !token_ok(token) {
        return Err(AuthError::BadToken);
    }
    let mut o = Out::new(buf);
    o.put(b"Authorization: Bearer ");
    o.put(token);
    o.put(b"\r\nid_token: ");
    o.put(token);
    o.put(b"\r\n");
    o.done().ok_or(AuthError::TooSmall)
}

/// What a screen shows for a token: "(none)" when empty, else "********"
/// (always eight stars: not even its length or last characters).
pub fn mask(token: &[u8], buf: &mut [u8]) -> Result<usize, AuthError> {
    let mut o = Out::new(buf);
    o.put(if token.is_empty() {
        b"(none)"
    } else {
        b"********"
    });
    o.done().ok_or(AuthError::TooSmall)
}
