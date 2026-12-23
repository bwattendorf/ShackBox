//! Passwords, session keys and API keys. A [`Secret`] never prints its
//! value (`Debug` and `Display` show `***`), is wiped when dropped or
//! cleared, and is compared without an early exit.

use core::fmt;

/// Up to `N` bytes of a secret: printable ASCII only (what the services
/// accept in a query), never empty once set.
pub struct Secret<const N: usize> {
    buf: [u8; N],
    len: usize,
}

impl<const N: usize> Default for Secret<N> {
    fn default() -> Self {
        Secret {
            buf: [0; N],
            len: 0,
        }
    }
}

impl<const N: usize> Secret<N> {
    pub fn new() -> Self {
        Self::default()
    }

    /// The secret from `s`, or None if it is empty, too long or holds a
    /// character outside printable ASCII (a space included: no service
    /// key or password field in these APIs is sent with one).
    pub fn parse(s: &str) -> Option<Self> {
        let b = s.as_bytes();
        if b.is_empty() || b.len() > N || !b.iter().all(|c| c.is_ascii_graphic()) {
            return None;
        }
        let mut t = Self::new();
        t.buf.get_mut(..b.len())?.copy_from_slice(b);
        t.len = b.len();
        Some(t)
    }

    pub fn is_set(&self) -> bool {
        self.len != 0
    }

    /// The value, for building a request only. Never log or show it.
    pub fn expose(&self) -> &str {
        core::str::from_utf8(self.buf.get(..self.len).unwrap_or(&[])).unwrap_or("")
    }

    /// Wipe it.
    pub fn clear(&mut self) {
        for b in self.buf.iter_mut() {
            // SAFETY: `b` is a valid, aligned &mut u8. Volatile so the wipe
            // is not removed as a dead store.
            unsafe { core::ptr::write_volatile(b, 0) };
        }
        self.len = 0;
    }

    /// Equal to `other`, looked at in full whatever the first difference.
    pub fn same_as(&self, other: &str) -> bool {
        let o = other.as_bytes();
        let mut diff = u8::from(o.len() != self.len);
        for (i, &b) in self.buf.iter().enumerate() {
            let mask = 0u8.wrapping_sub(u8::from(i < self.len));
            diff |= (b ^ o.get(i).copied().unwrap_or(0)) & mask;
        }
        diff == 0
    }
}

impl<const N: usize> Drop for Secret<N> {
    fn drop(&mut self) {
        self.clear();
    }
}

impl<const N: usize> fmt::Debug for Secret<N> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(if self.is_set() {
            "Secret(***)"
        } else {
            "Secret(unset)"
        })
    }
}

impl<const N: usize> fmt::Display for Secret<N> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(if self.is_set() { "***" } else { "" })
    }
}

/// A login: the user name (the operator's call or account name; not
/// secret, but kept with the password) and the password.
#[derive(Default)]
pub struct Login {
    pub user: crate::text::Text<32>,
    pub pass: Secret<64>,
}

impl Login {
    pub fn new(user: &str, pass: &str) -> Option<Login> {
        let u = user.trim();
        if u.is_empty() || u.len() > 32 || !u.bytes().all(|c| c.is_ascii_graphic()) {
            return None;
        }
        Some(Login {
            user: crate::text::Text::from_str_lossy(u),
            pass: Secret::parse(pass)?,
        })
    }

    pub fn is_set(&self) -> bool {
        !self.user.is_empty() && self.pass.is_set()
    }
}

impl fmt::Debug for Login {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.debug_struct("Login")
            .field("user", &self.user)
            .field("pass", &self.pass)
            .finish()
    }
}

/// A session key or id from a login (QRZ's `Key`, HamQTH's `session_id`).
pub type SessionKey = Secret<64>;
/// An API key (aprs.fi).
pub type ApiKey = Secret<64>;

#[cfg(test)]
mod tests {
    extern crate std;
    use super::*;
    use std::format;

    #[test]
    fn debug_and_display_never_show_the_value() {
        let s = Secret::<16>::parse("hunter2xyz").expect("valid");
        assert_eq!(format!("{s:?}"), "Secret(***)");
        assert_eq!(format!("{s}"), "***");
        let l = Login::new("N0CALL", "made-up-pass").expect("valid");
        let d = format!("{l:?}");
        assert!(d.contains("N0CALL") && !d.contains("made-up-pass"), "{d}");
        assert_eq!(format!("{:?}", Secret::<4>::new()), "Secret(unset)");
    }

    #[test]
    fn refuses_empty_long_and_unprintable() {
        assert!(Secret::<4>::parse("").is_none());
        assert!(Secret::<4>::parse("abcde").is_none());
        assert!(Secret::<8>::parse("ab cd").is_none());
        assert!(Secret::<8>::parse("ab\ncd").is_none());
        assert!(Secret::<8>::parse("caf\u{e9}").is_none());
        assert!(Login::new("", "x").is_none());
        assert!(Login::new("N0CALL", "").is_none());
    }

    #[test]
    fn clear_wipes_and_compare_is_exact() {
        let mut s = Secret::<16>::parse("abc123").expect("valid");
        assert!(s.same_as("abc123"));
        assert!(!s.same_as("abc124"));
        assert!(!s.same_as("abc12"));
        assert!(!s.same_as("abc1234"));
        assert_eq!(s.expose(), "abc123");
        s.clear();
        assert!(!s.is_set());
        assert_eq!(s.expose(), "");
        assert!(s.buf.iter().all(|&b| b == 0));
    }
}
