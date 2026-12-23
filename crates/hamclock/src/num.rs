//! Decimal numbers as text (JSON's grammar, plus a leading `+`) to scaled
//! integers, without floating point: `scaled(b"1.67", 2)` is 167,
//! `scaled(b"1.6e-07", 10)` is 1600.

/// True if `text` is a number in that grammar (whatever its size).
pub fn valid(text: &[u8]) -> bool {
    parts(text).is_some()
}

/// `text` times 10^`pow10`, rounded to the nearest (halves away from zero).
/// `None` for anything that is not a number in that grammar, or a
/// result outside `i64`.
pub fn scaled(text: &[u8], pow10: i32) -> Option<i64> {
    let (neg, mant, exp) = parts(text)?;
    let shift = exp + i64::from(pow10);
    let mag: u64 = if mant == 0 {
        0
    } else if shift >= 0 {
        let mut v = mant;
        for _ in 0..shift {
            v = v.checked_mul(10)?;
        }
        v
    } else if shift < -19 {
        0
    } else {
        let d = 10u64.pow(u32::try_from(-shift).ok()?);
        let q = mant / d;
        let r = mant % d;
        if r >= d - r {
            q + 1
        } else {
            q
        }
    };
    let v = i64::try_from(mag).ok()?;
    Some(if neg { -v } else { v })
}

/// Sign, up to 18 significant digits and the power of ten they are
/// multiplied by.
fn parts(text: &[u8]) -> Option<(bool, u64, i64)> {
    let mut i = 0;
    let neg = match text.first() {
        Some(b'-') => {
            i = 1;
            true
        }
        Some(b'+') => {
            i = 1;
            false
        }
        _ => false,
    };
    // Up to 18 significant digits kept in `mant`; the rest only move the
    // exponent (or are dropped after the point: below any scale used here).
    let mut mant: u64 = 0;
    let mut sig = 0u32;
    let mut exp: i64 = 0;
    let mut digits = 0;
    while let Some(&c) = text.get(i).filter(|c| c.is_ascii_digit()) {
        if sig < 18 {
            if mant != 0 || c != b'0' {
                mant = mant * 10 + u64::from(c - b'0');
                sig += u32::from(mant != 0);
            }
        } else {
            exp += 1;
        }
        digits += 1;
        i += 1;
    }
    if digits == 0 {
        return None;
    }
    if text.get(i) == Some(&b'.') {
        i += 1;
        let mut fd = 0;
        while let Some(&c) = text.get(i).filter(|c| c.is_ascii_digit()) {
            if sig < 18 {
                mant = mant * 10 + u64::from(c - b'0');
                sig += u32::from(mant != 0);
                exp -= 1;
            }
            fd += 1;
            i += 1;
        }
        if fd == 0 {
            return None;
        }
        digits += fd;
    }
    if digits == 0 {
        return None;
    }
    if matches!(text.get(i), Some(b'e' | b'E')) {
        i += 1;
        let eneg = match text.get(i) {
            Some(b'-') => {
                i += 1;
                true
            }
            Some(b'+') => {
                i += 1;
                false
            }
            _ => false,
        };
        let mut e: i64 = 0;
        let mut ed = 0;
        while let Some(&c) = text.get(i).filter(|c| c.is_ascii_digit()) {
            e = (e * 10 + i64::from(c - b'0')).min(100_000);
            ed += 1;
            i += 1;
        }
        if ed == 0 {
            return None;
        }
        exp += if eneg { -e } else { e };
    }
    if i != text.len() {
        return None;
    }
    Some((neg, mant, exp))
}

#[cfg(test)]
mod tests {
    use super::scaled;

    #[test]
    fn plain_decimals() {
        assert_eq!(scaled(b"1.67", 2), Some(167));
        assert_eq!(scaled(b"0.33", 2), Some(33));
        assert_eq!(scaled(b"86.0", 1), Some(860));
        assert_eq!(scaled(b"86", 1), Some(860));
        assert_eq!(scaled(b"-1.00", 2), Some(-100));
        assert_eq!(scaled(b"+5", 0), Some(5));
        assert_eq!(scaled(b"0", 3), Some(0));
        assert_eq!(scaled(b"-0.0", 3), Some(0));
    }

    #[test]
    fn rounding_is_to_nearest_halves_away() {
        assert_eq!(scaled(b"1.25", 1), Some(13));
        assert_eq!(scaled(b"1.24", 1), Some(12));
        assert_eq!(scaled(b"-1.25", 1), Some(-13));
        assert_eq!(scaled(b"0.666", 2), Some(67));
    }

    #[test]
    fn exponents() {
        assert_eq!(scaled(b"1.6470343666696863e-07", 10), Some(1647));
        assert_eq!(scaled(b"9.999999717180685e-10", 10), Some(10));
        assert_eq!(scaled(b"1E2", 0), Some(100));
        assert_eq!(scaled(b"2.5e+1", 0), Some(25));
        assert_eq!(scaled(b"1e-30", 2), Some(0));
    }

    #[test]
    fn long_digit_runs() {
        assert_eq!(scaled(b"12345678901234567890", -10), Some(1_234_567_890));
        assert_eq!(scaled(b"0.000000000000000000000012", 24), Some(12));
    }

    #[test]
    fn junk_is_refused() {
        for t in [
            &b""[..],
            b"-",
            b".",
            b"1.",
            b".5",
            b"1e",
            b"1e+",
            b"abc",
            b"1.2.3",
            b"1 ",
            b"--1",
            b"0x10",
            b"1,5",
        ] {
            assert_eq!(scaled(t, 2), None, "{:?}", core::str::from_utf8(t));
        }
        assert_eq!(scaled(b"1e30", 0), None, "too big");
        assert_eq!(scaled(b"99999999999999999999", 0), None);
    }
}
