//! Times as the NWS writes them (ISO 8601 with a UTC offset) to seconds
//! since 1970 UTC.

use hamclock::time::unix;

fn digits(b: &[u8]) -> Option<u32> {
    if b.is_empty() || b.len() > 9 || !b.iter().all(u8::is_ascii_digit) {
        return None;
    }
    Some(b.iter().fold(0u32, |a, &c| a * 10 + u32::from(c - b'0')))
}

fn part(t: &[u8], a: usize, b: usize) -> Option<u32> {
    digits(t.get(a..b)?)
}

/// `2026-12-20T18:00:00-05:00`, `...+01:00`, `...Z`, with or without
/// seconds and fractional seconds (`2026-12-20T23:51:00.123+00:00`).
/// `None` for anything else.
pub fn parse_iso(t: &[u8]) -> Option<u32> {
    if t.get(4) != Some(&b'-')
        || t.get(7) != Some(&b'-')
        || !matches!(t.get(10), Some(b'T' | b' '))
        || t.get(13) != Some(&b':')
    {
        return None;
    }
    let y = i32::try_from(part(t, 0, 4)?).ok()?;
    let (mo, d, h, mi) = (
        part(t, 5, 7)?,
        part(t, 8, 10)?,
        part(t, 11, 13)?,
        part(t, 14, 16)?,
    );
    let mut rest = t.get(16..)?;
    let mut s = 0;
    if let Some(r) = rest.strip_prefix(b":") {
        s = digits(r.get(0..2)?)?;
        rest = r.get(2..)?;
        if let Some(f) = rest.strip_prefix(b".") {
            let n = f.iter().take_while(|c| c.is_ascii_digit()).count();
            if n == 0 {
                return None;
            }
            rest = f.get(n..)?;
        }
    }
    let off: i64 = match rest {
        b"" | b"Z" => 0,
        [sign @ (b'+' | b'-'), oh1, oh2, b':', om1, om2]
        | [sign @ (b'+' | b'-'), oh1, oh2, om1, om2] => {
            let oh = digits(&[*oh1, *oh2])?;
            let om = digits(&[*om1, *om2])?;
            if oh > 23 || om > 59 {
                return None;
            }
            let v = i64::from(oh * 3600 + om * 60);
            if *sign == b'-' {
                -v
            } else {
                v
            }
        }
        _ => return None,
    };
    let local = i64::from(unix(y, mo, d, h, mi, s)?);
    u32::try_from(local - off).ok()
}

/// SWPC's `DateStamp` (`2026-12-19`) and `TimeStamp` (`17:19:00`), UTC.
pub fn parse_date_time(date: &[u8], time: &[u8]) -> Option<u32> {
    if date.len() != 10 || date.get(4) != Some(&b'-') || date.get(7) != Some(&b'-') {
        return None;
    }
    let y = i32::try_from(part(date, 0, 4)?).ok()?;
    let (mo, d) = (part(date, 5, 7)?, part(date, 8, 10)?);
    let (h, mi, s) = if time.is_empty() {
        (0, 0, 0)
    } else {
        if time.len() != 8 || time.get(2) != Some(&b':') || time.get(5) != Some(&b':') {
            return None;
        }
        (part(time, 0, 2)?, part(time, 3, 5)?, part(time, 6, 8)?)
    };
    unix(y, mo, d, h, mi, s)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn offsets_move_to_utc() {
        let utc = parse_iso(b"2026-12-20T23:00:00Z").unwrap();
        assert_eq!(parse_iso(b"2026-12-20T18:00:00-05:00"), Some(utc));
        assert_eq!(parse_iso(b"2026-12-21T00:00:00+01:00"), Some(utc));
        assert_eq!(parse_iso(b"2026-12-20T23:00:00+00:00"), Some(utc));
        assert_eq!(parse_iso(b"2026-12-20T23:00:00.250+00:00"), Some(utc));
        assert_eq!(parse_iso(b"2026-12-20T23:00Z"), Some(utc));
        assert_eq!(parse_iso(b"2026-12-20T23:00:00"), Some(utc));
        // 2026-12-20 00:00 UTC is 20807 days after 1970-01-01.
        assert_eq!(parse_iso(b"2026-12-20T00:00:00Z"), Some(20_807 * 86_400));
    }

    #[test]
    fn junk_is_refused() {
        for bad in [
            &b""[..],
            b"2026-12-20",
            b"2026-13-20T00:00:00Z",
            b"2026-12-20T25:00:00Z",
            b"2026-12-20T00:00:00-5:00",
            b"2026-12-20T00:00:00+24:00",
            b"2026-12-20T00:00:00ZZ",
            b"2026-12-20T00:00:00.Z",
            b"x026-12-20T00:00:00Z",
        ] {
            assert_eq!(parse_iso(bad), None, "{:?}", core::str::from_utf8(bad));
        }
        // Before 1970 after the offset.
        assert_eq!(parse_iso(b"1970-01-01T00:00:00+01:00"), None);
    }

    #[test]
    fn swpc_stamps() {
        assert_eq!(
            parse_date_time(b"2026-12-20", b"00:00:00"),
            parse_iso(b"2026-12-20T00:00:00Z")
        );
        assert_eq!(
            parse_date_time(b"2026-12-19", b"17:19:00"),
            parse_iso(b"2026-12-19T17:19:00Z")
        );
        assert_eq!(
            parse_date_time(b"2026-12-19", b""),
            parse_iso(b"2026-12-19T00:00:00Z")
        );
        assert_eq!(parse_date_time(b"2026-12-19", b"17:19"), None);
        assert_eq!(parse_date_time(b"2026/12/19", b"17:19:00"), None);
    }
}
