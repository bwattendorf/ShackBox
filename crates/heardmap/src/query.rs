//! Build the query string the firmware sends to each source. No request
//! is made here: the function fills a caller-lent byte buffer with the
//! request target (path and query) and returns its length.
//!
//! The host is a separate constant so the firmware knows where to open the
//! socket; the two go together.

use crate::callsign::{normalize, MAX_CALL};

/// wspr.live query host (HTTPS). The target from [`wspr_live`] goes after it.
pub const WSPR_HOST: &str = "db1.wspr.live";
/// PSKReporter retrieve host (HTTPS). The target from [`pskreporter`] goes after it.
pub const PSK_HOST: &str = "retrieve.pskreporter.info";

/// A bounded writer over a caller-lent buffer. Every append is checked; if
/// anything would overflow, `ok` goes false and the result is `None`.
struct Writer<'a> {
    buf: &'a mut [u8],
    pos: usize,
    ok: bool,
}

impl<'a> Writer<'a> {
    fn new(buf: &'a mut [u8]) -> Writer<'a> {
        Writer {
            buf,
            pos: 0,
            ok: true,
        }
    }

    fn byte(&mut self, b: u8) {
        match self.buf.get_mut(self.pos) {
            Some(slot) => {
                *slot = b;
                self.pos += 1;
            }
            None => self.ok = false,
        }
    }

    fn raw(&mut self, s: &[u8]) {
        for &b in s {
            self.byte(b);
        }
    }

    /// Append a decimal (unsigned).
    fn dec(&mut self, mut n: u64) {
        let mut tmp = [0u8; 20];
        let mut i = tmp.len();
        loop {
            i -= 1;
            if let Some(slot) = tmp.get_mut(i) {
                *slot = b'0' + (n % 10) as u8;
            }
            n /= 10;
            if n == 0 {
                break;
            }
        }
        self.raw(tmp.get(i..).unwrap_or(&[]));
    }

    /// Append a value percent-encoded for a URL (everything but the
    /// RFC 3986 unreserved set is escaped).
    fn enc(&mut self, s: &[u8]) {
        for &b in s {
            if b.is_ascii_alphanumeric() || matches!(b, b'-' | b'_' | b'.' | b'~') {
                self.byte(b);
            } else {
                const HEX: &[u8; 16] = b"0123456789ABCDEF";
                self.byte(b'%');
                self.byte(HEX[(b >> 4) as usize]);
                self.byte(HEX[(b & 0x0F) as usize]);
            }
        }
    }

    fn finish(self) -> Option<usize> {
        if self.ok {
            Some(self.pos)
        } else {
            None
        }
    }
}

/// Build the wspr.live request target (`/?query=...`) asking who heard
/// `call` in the last `hours` (1..=168), newest first, up to `limit`
/// (1..=1000) rows, in `FORMAT JSONEachRow`.
///
/// Returns the number of bytes written to `out`, or `None` if `call` is
/// not a plain callsign, the numbers are out of range, or `out` is too
/// small. The SQL carries nothing but our own call (see [`crate::callsign`]),
/// so no value can break out of the string literal.
pub fn wspr_live(call: &[u8], hours: u32, limit: u32, out: &mut [u8]) -> Option<usize> {
    if !(1..=168).contains(&hours) || !(1..=1000).contains(&limit) {
        return None;
    }
    let mut c = [0u8; MAX_CALL];
    let n = normalize(call, &mut c)?;
    let call = c.get(..n)?;

    // The SQL, before URL-encoding. Only our call is interpolated.
    let mut w = Writer::new(out);
    w.raw(b"/?query=");
    // SELECT toUnixTimestamp(time) AS t,rx_sign,rx_loc,snr,band,frequency
    //   FROM wspr.rx WHERE tx_sign='CALL'
    //   AND time>now()-toIntervalHour(H)
    //   ORDER BY time DESC LIMIT N FORMAT JSONEachRow
    w.enc(b"SELECT toUnixTimestamp(time) AS t,rx_sign,rx_loc,snr,band,frequency FROM wspr.rx WHERE tx_sign='");
    w.enc(call);
    w.enc(b"' AND time>now()-toIntervalHour(");
    // the number inside the SQL, still URL-encoded as plain digits
    enc_dec(&mut w, u64::from(hours));
    w.enc(b") ORDER BY time DESC LIMIT ");
    enc_dec(&mut w, u64::from(limit));
    w.enc(b" FORMAT JSONEachRow");
    w.finish()
}

/// Append a decimal through the encoder (digits need no escaping, but go
/// through `enc` so the encoded form is exact).
fn enc_dec(w: &mut Writer<'_>, mut n: u64) {
    let mut tmp = [0u8; 20];
    let mut i = tmp.len();
    loop {
        i -= 1;
        if let Some(slot) = tmp.get_mut(i) {
            *slot = b'0' + (n % 10) as u8;
        }
        n /= 10;
        if n == 0 {
            break;
        }
    }
    w.enc(tmp.get(i..).unwrap_or(&[]));
}

/// Build the PSKReporter retrieve request target
/// (`/query?senderCallsign=...`) asking who heard `call` in the last
/// `seconds_back` (1..=86400; the interface's own cap is 24 hours), up to
/// `limit` (1..=1000) reception reports. `appcontact` (an e-mail or short
/// identifier the site asks heavy users to give) is added when not empty.
///
/// Returns the bytes written to `out`, or `None` on a bad call, bad
/// numbers or a short buffer.
pub fn pskreporter(
    call: &[u8],
    seconds_back: u32,
    limit: u32,
    appcontact: &[u8],
    out: &mut [u8],
) -> Option<usize> {
    if !(1..=86_400).contains(&seconds_back) || !(1..=1000).contains(&limit) {
        return None;
    }
    let mut c = [0u8; MAX_CALL];
    let n = normalize(call, &mut c)?;
    let call = c.get(..n)?;

    let mut w = Writer::new(out);
    w.raw(b"/query?senderCallsign=");
    w.enc(call);
    w.raw(b"&flowStartSeconds=-");
    w.dec(u64::from(seconds_back));
    w.raw(b"&rronly=1&rptlimit=");
    w.dec(u64::from(limit));
    if !appcontact.is_empty() {
        w.raw(b"&appcontact=");
        w.enc(appcontact);
    }
    w.finish()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn s(out: &[u8], n: usize) -> &str {
        core::str::from_utf8(out.get(..n).unwrap()).unwrap()
    }

    #[test]
    fn wspr_query_shape() {
        let mut out = [0u8; 300];
        let n = wspr_live(b"w1baw", 6, 100, &mut out).unwrap();
        let q = s(&out, n);
        assert!(q.starts_with("/?query="));
        // Call upper-cased and inside the SQL string literal (encoded).
        assert!(q.contains("tx_sign%3D%27W1BAW%27"), "{q}");
        assert!(
            q.contains("toIntervalHour(6)") || q.contains("toIntervalHour%286%29"),
            "{q}"
        );
        assert!(
            q.contains("LIMIT%20100") || q.contains("LIMIT+100") || q.contains("LIMIT%20100"),
            "{q}"
        );
        assert!(q.contains("JSONEachRow"));
    }

    #[test]
    fn psk_query_shape() {
        let mut out = [0u8; 300];
        let n = pskreporter(b"W1BAW", 3600, 100, b"shackbox@example", &mut out).unwrap();
        let q = s(&out, n);
        assert!(q.starts_with("/query?senderCallsign=W1BAW"));
        assert!(q.contains("flowStartSeconds=-3600"));
        assert!(q.contains("rronly=1"));
        assert!(q.contains("rptlimit=100"));
        assert!(q.contains("appcontact=shackbox%40example"));
    }

    #[test]
    fn bad_input_refused() {
        let mut out = [0u8; 300];
        assert!(wspr_live(b"W1BAW'; DROP", 6, 100, &mut out).is_none());
        assert!(wspr_live(b"W1BAW", 0, 100, &mut out).is_none());
        assert!(wspr_live(b"W1BAW", 6, 0, &mut out).is_none());
        assert!(wspr_live(b"W1BAW", 6, 2000, &mut out).is_none());
        assert!(pskreporter(b"bad call", 3600, 100, b"", &mut out).is_none());
        assert!(pskreporter(b"W1BAW", 100_000, 100, b"", &mut out).is_none());
        // Short buffer.
        let mut tiny = [0u8; 8];
        assert!(wspr_live(b"W1BAW", 6, 100, &mut tiny).is_none());
    }

    #[test]
    fn appcontact_optional() {
        let mut out = [0u8; 300];
        let n = pskreporter(b"W1BAW", 3600, 50, b"", &mut out).unwrap();
        assert!(!s(&out, n).contains("appcontact"));
    }
}
