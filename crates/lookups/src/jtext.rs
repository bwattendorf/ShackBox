//! JSON helpers over hamclock's walker ([`hamclock::jscan`]): a string
//! value with its escapes undone, and numbers as scaled integers.

use crate::text::Text;
use hamclock::jscan::Val;

/// A raw JSON string (between the quotes) with escapes undone, control
/// characters dropped, cut to fit. None for a bad escape.
pub fn unescape<const N: usize>(raw: &[u8]) -> Option<Text<N>> {
    let mut out = Text::new();
    let s = core::str::from_utf8(raw).ok()?;
    let mut it = s.chars();
    while let Some(c) = it.next() {
        let ch = if c == '\\' {
            match it.next()? {
                '"' => '"',
                '\\' => '\\',
                '/' => '/',
                'b' | 'f' | 'n' | 'r' | 't' => ' ',
                'u' => {
                    let hi = hex4(&mut it)?;
                    if (0xD800..0xDC00).contains(&hi) {
                        if it.next()? != '\\' || it.next()? != 'u' {
                            return None;
                        }
                        let lo = hex4(&mut it)?;
                        if !(0xDC00..0xE000).contains(&lo) {
                            return None;
                        }
                        char::from_u32(0x10000 + ((hi - 0xD800) << 10) + (lo - 0xDC00))?
                    } else {
                        char::from_u32(hi)?
                    }
                }
                _ => return None,
            }
        } else {
            c
        };
        if !ch.is_control() {
            out.push(ch);
        }
    }
    out.trim();
    Some(out)
}

fn hex4(it: &mut core::str::Chars<'_>) -> Option<u32> {
    let mut v = 0;
    for _ in 0..4 {
        v = v * 16 + it.next()?.to_digit(16)?;
    }
    Some(v)
}

/// A string member's text ("" when absent or null).
pub fn text<const N: usize>(v: Option<Val<'_>>) -> Text<N> {
    match v {
        Some(Val::Str(s)) => unescape(s).unwrap_or_default(),
        Some(Val::Num(s)) => unescape(s).unwrap_or_default(),
        _ => Text::new(),
    }
}

/// A number (or a string holding one: aprs.fi sends its numbers as
/// strings) times 10^`pow10`, if it fits an i32.
pub fn scaled(v: Option<Val<'_>>, pow10: i32) -> Option<i32> {
    i32::try_from(v?.scaled(pow10)?).ok()
}

/// The same as an unsigned 32-bit value.
pub fn unsigned(v: Option<Val<'_>>) -> Option<u32> {
    u32::try_from(v?.scaled(0)?).ok()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn escapes() {
        assert_eq!(
            unescape::<32>(br#"a\"b\\c\/d"#),
            Some(Text::from_str_lossy("a\"b\\c/d"))
        );
        assert_eq!(
            unescape::<32>(br"caf\u00e9"),
            Some(Text::from_str_lossy("caf\u{e9}"))
        );
        assert_eq!(
            unescape::<32>(br"\ud83d\ude00"),
            Some(Text::from_str_lossy("\u{1F600}"))
        );
        assert_eq!(unescape::<32>(br"x\ny"), Some(Text::from_str_lossy("x y")));
        assert!(unescape::<32>(br"\ud83d").is_none());
        assert!(unescape::<32>(br"\ud83dx").is_none());
        assert!(unescape::<32>(br"\q").is_none());
        assert!(unescape::<32>(br"\u12").is_none());
        assert!(unescape::<32>(b"\\").is_none());
    }

    #[test]
    fn numbers() {
        assert_eq!(scaled(Some(Val::Str(b"21.5")), 1), Some(215));
        assert_eq!(scaled(Some(Val::Num(b"-3")), 1), Some(-30));
        assert_eq!(scaled(Some(Val::Null), 1), None);
        assert_eq!(scaled(None, 1), None);
        assert_eq!(unsigned(Some(Val::Str(b"1798000000"))), Some(1_798_000_000));
        assert_eq!(unsigned(Some(Val::Str(b"-1"))), None);
    }
}
