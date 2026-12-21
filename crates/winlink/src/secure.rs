//! Winlink secure login. The gateway sends `;PQ: <challenge>`; the client
//! answers `;PR: <8 digits>`, made from MD5(challenge, password, salt): the
//! first four digest bytes read little-endian with the top two bits
//! cleared, written in decimal, the last eight digits kept (zero padded).
//!
//! The 64-byte salt is a fixed protocol constant every Winlink client must
//! use; it is taken from wl2k-go (MIT), which says it came from
//! paclink-unix (docs/PROVENANCE.md).
//!
//! The password is the operator's own: the caller lends it for one call and
//! nothing here keeps a copy (the MD5 state is cleared after use).

use crate::md5::Md5;

const SALT: [u8; 64] = [
    77, 197, 101, 206, 190, 249, 93, 200, 51, 243, 93, 237, 71, 94, 239, 138, //
    68, 108, 70, 185, 225, 137, 217, 16, 51, 122, 193, 48, 194, 195, 198, 175, //
    172, 169, 70, 84, 61, 62, 104, 186, 114, 52, 61, 168, 66, 129, 192, 208, //
    187, 249, 232, 193, 41, 113, 41, 45, 240, 16, 29, 228, 208, 228, 61, 20,
];

/// The eight ASCII digits answering `challenge` with `password`.
pub fn login_response(challenge: &[u8], password: &[u8]) -> [u8; 8] {
    let mut h = Md5::new();
    h.update(challenge);
    h.update(password);
    h.update(&SALT);
    let mut d = h.finish();
    let mut v = u32::from_le_bytes([d[0], d[1], d[2], d[3] & 0x3f]);
    crate::zero::wipe(&mut d);
    let mut out = [b'0'; 8];
    for o in out.iter_mut().rev() {
        *o = b'0' + (v % 10) as u8;
        v /= 10;
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The two cases in wl2k-go's fbb/secure_test.go (MIT); the password
    /// there is a made-up test word.
    #[test]
    fn wl2k_go_vectors() {
        assert_eq!(&login_response(b"23753528", b"FOOBAR"), b"72768415");
        assert_eq!(&login_response(b"23753528", b"FooBar"), b"95074758");
    }

    #[test]
    fn always_eight_digits() {
        for i in 0..200u32 {
            let c = format!("{:08}", i * 7919);
            let r = login_response(c.as_bytes(), b"TESTPASS");
            assert!(r.iter().all(u8::is_ascii_digit));
        }
    }
}
