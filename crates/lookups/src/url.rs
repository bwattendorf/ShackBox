//! Request paths (path and query) written into the caller's buffer, and a
//! log-safe copy of one.
//!
//! A request goes to `https://` + [`Service::host`] + the path, with the
//! header `User-Agent: ` [`crate::USER_AGENT`]. Most paths carry a
//! password, session key or API key in the query, so a path is sent over
//! TLS only and is never logged as it is: log [`redact`]'s copy.

use crate::Service;

/// Why a path could not be built. Nothing is left in the buffer then.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum BuildError {
    /// The buffer is too small.
    TooLong,
    /// An argument is empty, not a call sign, or not printable ASCII.
    BadArgument,
    /// That service has no such request.
    NotOffered,
}

impl BuildError {
    /// The C code (`SBX_LOOKUP_B_*`).
    pub fn code(self) -> i32 {
        match self {
            BuildError::TooLong => -1,
            BuildError::BadArgument => -2,
            BuildError::NotOffered => -3,
        }
    }
}

/// Writes a path into a buffer; on any error the whole buffer is wiped.
pub(crate) struct PathWriter<'a> {
    buf: &'a mut [u8],
    len: usize,
    err: Option<BuildError>,
}

impl<'a> PathWriter<'a> {
    pub fn new(buf: &'a mut [u8]) -> Self {
        PathWriter {
            buf,
            len: 0,
            err: None,
        }
    }

    pub fn fail(&mut self, e: BuildError) {
        if self.err.is_none() {
            self.err = Some(e);
        }
    }

    pub fn raw(&mut self, s: &str) {
        for &b in s.as_bytes() {
            self.byte(b);
        }
    }

    fn byte(&mut self, b: u8) {
        match self.buf.get_mut(self.len) {
            Some(d) => {
                *d = b;
                self.len += 1;
            }
            None => self.fail(BuildError::TooLong),
        }
    }

    /// `s` percent-encoded (RFC 3986 unreserved characters kept), refused
    /// if empty or outside printable ASCII.
    pub fn query_value(&mut self, s: &str) {
        const HEX: &[u8; 16] = b"0123456789ABCDEF";
        if s.is_empty() || !s.bytes().all(|c| c.is_ascii_graphic()) {
            self.fail(BuildError::BadArgument);
            return;
        }
        for c in s.bytes() {
            if c.is_ascii_alphanumeric() || matches!(c, b'-' | b'.' | b'_' | b'~') {
                self.byte(c);
            } else {
                self.byte(b'%');
                self.byte(HEX[usize::from(c >> 4)]);
                self.byte(HEX[usize::from(c & 15)]);
            }
        }
    }

    /// A decimal number.
    pub fn number(&mut self, mut v: u32) {
        let mut t = [0u8; 10];
        let mut n = 0;
        loop {
            if let Some(d) = t.get_mut(n) {
                *d = b'0' + (v % 10) as u8;
            }
            n += 1;
            v /= 10;
            if v == 0 || n >= t.len() {
                break;
            }
        }
        while n > 0 {
            n -= 1;
            self.byte(t.get(n).copied().unwrap_or(b'0'));
        }
    }

    /// The path's length, or the error (buffer wiped).
    pub fn finish(self) -> Result<usize, BuildError> {
        match self.err {
            None => Ok(self.len),
            Some(e) => {
                for b in self.buf.iter_mut() {
                    // SAFETY: valid &mut u8; volatile so a half-written
                    // secret is really wiped.
                    unsafe { core::ptr::write_volatile(b, 0) };
                }
                Err(e)
            }
        }
    }
}

/// The query parameter names that carry a secret, by service.
pub fn secret_params(svc: Service) -> &'static [&'static str] {
    match svc {
        Service::Qrz => &["password", "s"],
        Service::HamQth => &["p", "id"],
        Service::AprsFi => &["apikey"],
        Service::RadioId => &[],
    }
}

/// A copy of `path` safe to log or show: every secret parameter's value
/// replaced by `***`. Returns the length written; the copy is cut (never
/// in the middle of a secret: a secret is never copied at all) if `out`
/// is too small.
pub fn redact(svc: Service, path: &[u8], out: &mut [u8]) -> usize {
    let mut n = 0;
    let mut put = |b: &[u8], n: &mut usize| {
        for &c in b {
            if let Some(d) = out.get_mut(*n) {
                *d = c;
                *n += 1;
            }
        }
    };
    let (head, query) = match path.iter().position(|&c| c == b'?') {
        Some(q) => (
            path.get(..=q).unwrap_or(path),
            path.get(q + 1..).unwrap_or(&[]),
        ),
        None => (path, &[][..]),
    };
    put(head, &mut n);
    let names = secret_params(svc);
    let mut i = 0;
    while i < query.len() {
        let rest = query.get(i..).unwrap_or(&[]);
        let j = rest
            .iter()
            .position(|&c| c == b'&' || c == b';')
            .unwrap_or(rest.len());
        let part = rest.get(..j).unwrap_or(&[]);
        match part.iter().position(|&c| c == b'=') {
            Some(eq) => {
                let name = part.get(..eq).unwrap_or(&[]);
                put(part.get(..=eq).unwrap_or(&[]), &mut n);
                if names.iter().any(|s| s.as_bytes() == name) {
                    put(b"***", &mut n);
                } else {
                    put(part.get(eq + 1..).unwrap_or(&[]), &mut n);
                }
            }
            None => put(part, &mut n),
        }
        // the separator the path used
        if let Some(&sep) = rest.get(j) {
            put(&[sep], &mut n);
        }
        i += j + 1;
    }
    n
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn percent_encoding_and_wipe_on_error() {
        let mut b = [0xAAu8; 64];
        let mut w = PathWriter::new(&mut b);
        w.raw("/x?a=");
        w.query_value("p&s=1;x/y z~");
        assert_eq!(
            w.finish(),
            Err(BuildError::BadArgument),
            "a space is refused"
        );
        assert!(b.iter().all(|&c| c == 0));

        let mut b = [0u8; 64];
        let mut w = PathWriter::new(&mut b);
        w.raw("/x?a=");
        w.query_value("p&s=1;x/y~");
        w.raw("&n=");
        w.number(16_776_415);
        let n = w.finish().expect("fits");
        assert_eq!(&b[..n], b"/x?a=p%26s%3D1%3Bx%2Fy~&n=16776415");

        let mut b = [0x55u8; 8];
        let mut w = PathWriter::new(&mut b);
        w.raw("/xml?password=");
        assert_eq!(w.finish(), Err(BuildError::TooLong));
        assert!(b.iter().all(|&c| c == 0));
    }

    #[test]
    fn number_edges() {
        for (v, s) in [(0u32, "0"), (7, "7"), (10, "10"), (u32::MAX, "4294967295")] {
            let mut b = [0u8; 16];
            let mut w = PathWriter::new(&mut b);
            w.number(v);
            let n = w.finish().expect("fits");
            assert_eq!(&b[..n], s.as_bytes());
        }
    }

    #[test]
    fn redact_hides_every_secret_and_keeps_the_rest() {
        let mut o = [0u8; 128];
        let p = b"/xml/current/?username=N0CALL;password=s3cr%26t;agent=ShackBox";
        let n = redact(Service::Qrz, p, &mut o);
        assert_eq!(
            &o[..n],
            b"/xml/current/?username=N0CALL;password=***;agent=ShackBox"
        );
        let p = b"/xml.php?id=abc123&callsign=K1ABC&prg=ShackBox";
        let n = redact(Service::HamQth, p, &mut o);
        assert_eq!(&o[..n], b"/xml.php?id=***&callsign=K1ABC&prg=ShackBox");
        let p = b"/api/get?name=K1ABC&what=loc&apikey=12345.abcdef&format=json";
        let n = redact(Service::AprsFi, p, &mut o);
        assert_eq!(
            &o[..n],
            b"/api/get?name=K1ABC&what=loc&apikey=***&format=json"
        );
        let p = b"/api/dmr/user/?id=3100001";
        let n = redact(Service::RadioId, p, &mut o);
        assert_eq!(&o[..n], p);
    }

    #[test]
    fn redact_into_a_small_buffer_never_copies_a_secret() {
        let p = b"/x?password=topsecretvalue";
        for size in 0..40 {
            let mut o = [0u8; 40];
            let n = redact(Service::Qrz, p, &mut o[..size]);
            assert!(n <= size);
            assert!(!o.windows(3).any(|w| w == b"top"));
        }
    }
}
