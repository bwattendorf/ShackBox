//! The ETSI fixed-point basic operations used by GSM 06.10.
//!
//! These reproduce the behaviour defined in clause 5.1 of the ETSI/3GPP
//! Full Rate speech transcoding standard (GSM 06.10 / 3GPP TS 46.010),
//! "Data representation and arithmetic operations": 16-bit (`i16`) and
//! 32-bit (`i32`) saturating integer arithmetic. They are written from the
//! specification's description of each operation, not copied from any
//! implementation.
//!
//! Every operation saturates on overflow instead of wrapping, so no call
//! here can panic on an arithmetic overflow even in a debug build: each one
//! does its work in a wider type and clamps the result.

/// Clamp a 32-bit value into the 16-bit range (saturating).
#[inline]
pub fn sat16(x: i32) -> i16 {
    if x > 32767 {
        32767
    } else if x < -32768 {
        -32768
    } else {
        x as i16
    }
}

/// Clamp a 64-bit value into the 32-bit range (saturating).
#[inline]
pub fn sat32(x: i64) -> i32 {
    if x > i32::MAX as i64 {
        i32::MAX
    } else if x < i32::MIN as i64 {
        i32::MIN
    } else {
        x as i32
    }
}

/// 16-bit saturating add.
#[inline]
pub fn add(a: i16, b: i16) -> i16 {
    sat16(a as i32 + b as i32)
}

/// 16-bit saturating subtract.
#[inline]
pub fn sub(a: i16, b: i16) -> i16 {
    sat16(a as i32 - b as i32)
}

/// 16-bit absolute value; `abs(-32768)` saturates to 32767.
#[inline]
pub fn abs_s(a: i16) -> i16 {
    if a == -32768 {
        32767
    } else if a < 0 {
        -a
    } else {
        a
    }
}

/// Fractional multiply: `(a*b) >> 15`, with the `-1.0 * -1.0` case
/// saturated to 32767.
#[inline]
pub fn mult(a: i16, b: i16) -> i16 {
    if a == -32768 && b == -32768 {
        return 32767;
    }
    sat16((a as i32 * b as i32) >> 15)
}

/// Rounded fractional multiply: `(a*b + 16384) >> 15`, with the
/// `-1.0 * -1.0` case saturated to 32767.
#[inline]
pub fn mult_r(a: i16, b: i16) -> i16 {
    if a == -32768 && b == -32768 {
        return 32767;
    }
    sat16(((a as i32 * b as i32) + 16384) >> 15)
}

/// 32-bit saturating add.
#[inline]
pub fn l_add(a: i32, b: i32) -> i32 {
    sat32(a as i64 + b as i64)
}

/// 32-bit saturating subtract.
#[inline]
pub fn l_sub(a: i32, b: i32) -> i32 {
    sat32(a as i64 - b as i64)
}

/// 32-bit fractional multiply: `(a*b) << 1`, with the `-1.0 * -1.0` case
/// saturated to `i32::MAX`.
#[inline]
pub fn l_mult(a: i16, b: i16) -> i32 {
    if a == -32768 && b == -32768 {
        return i32::MAX;
    }
    (a as i32 * b as i32) << 1
}

/// Multiply-accumulate: `acc + L_mult(a, b)` (saturating).
#[inline]
pub fn l_mac(acc: i32, a: i16, b: i16) -> i32 {
    l_add(acc, l_mult(a, b))
}

/// Count the left shifts needed to normalise a 32-bit value so that its
/// magnitude fills bit 30 (ETSI `norm`). `norm(0)` is 0.
#[inline]
pub fn norm(l: i32) -> i16 {
    if l == 0 {
        return 0;
    }
    if l == -1 {
        return 31;
    }
    let mut v = l;
    if v < 0 {
        v = !v;
    }
    let mut c = 0i16;
    while v < 0x4000_0000 {
        v <<= 1;
        c += 1;
    }
    c
}

/// 16-bit left shift with saturation; a negative count shifts right.
#[inline]
pub fn shl(a: i16, n: i16) -> i16 {
    if n < 0 {
        return shr(a, -n);
    }
    if n >= 16 {
        return if a > 0 {
            32767
        } else if a < 0 {
            -32768
        } else {
            0
        };
    }
    sat16((a as i32) << n)
}

/// 16-bit arithmetic right shift; a negative count shifts left.
#[inline]
pub fn shr(a: i16, n: i16) -> i16 {
    if n < 0 {
        return shl(a, -n);
    }
    if n >= 16 {
        return if a < 0 { -1 } else { 0 };
    }
    (a as i32 >> n) as i16
}

/// 32-bit left shift with saturation; a negative count shifts right.
#[inline]
pub fn l_shl(a: i32, n: i16) -> i32 {
    if n < 0 {
        return l_shr(a, -n);
    }
    let mut a = a;
    let mut n = n;
    while n > 0 {
        a = sat32(a as i64 * 2);
        n -= 1;
    }
    a
}

/// 32-bit arithmetic right shift; a negative count shifts left.
#[inline]
pub fn l_shr(a: i32, n: i16) -> i32 {
    if n < 0 {
        return l_shl(a, -n);
    }
    if n >= 32 {
        return if a < 0 { -1 } else { 0 };
    }
    a >> n
}

/// Fractional division `num / denom` in Q15, for `0 <= num <= denom` and
/// `denom > 0` (ETSI `div`). The 15-step shift-and-subtract loop returns
/// 32767 when the two arguments are equal.
#[inline]
pub fn div_s(num: i16, denom: i16) -> i16 {
    if num == 0 {
        return 0;
    }
    if num >= denom {
        return 32767;
    }
    let denom = denom as i32;
    let mut num = num as i32;
    let mut ans = 0i32;
    let mut i = 0;
    while i < 15 {
        ans <<= 1;
        num <<= 1;
        if num >= denom {
            num -= denom;
            ans += 1;
        }
        i += 1;
    }
    ans as i16
}
