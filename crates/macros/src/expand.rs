//! Tokens and their expansion (see the crate docs for the token list).

use crate::{Mode, PROSIGNS};

/// A date and time, UTC, from the radio's clock or GPS.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Utc {
    pub year: u16,
    pub month: u8,
    pub day: u8,
    pub hour: u8,
    pub minute: u8,
}

impl Utc {
    /// True for a real date (2000..=2099, the days of each month) and time.
    pub fn valid(&self) -> bool {
        let leap = self.year.is_multiple_of(4);
        let days = match self.month {
            1 | 3 | 5 | 7 | 8 | 10 | 12 => 31,
            4 | 6 | 9 | 11 => 30,
            2 if leap => 29,
            2 => 28,
            _ => return false,
        };
        (2000..=2099).contains(&self.year)
            && (1..=days).contains(&self.day)
            && self.hour < 24
            && self.minute < 60
    }
}

/// The station and the contact the tokens come from. Any text may be
/// empty; a token whose value is empty is an error when it is used.
#[derive(Clone, Copy, Debug, Default)]
pub struct Context<'a> {
    pub mycall: &'a [u8],
    pub myname: &'a [u8],
    pub qth: &'a [u8],
    pub grid: &'a [u8],
    pub call: &'a [u8],
    pub name: &'a [u8],
    pub rst: &'a [u8],
    /// Contest serial number; 0 means none (`<SERIAL>` is then empty).
    pub serial: u32,
    /// `None` without a set clock (`<UTC>` and `<DATE>` are then empty).
    pub utc: Option<Utc>,
}

/// Why a macro could not be used. Offsets are bytes into the template.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// `<...>` at this offset names no token (or a prosign outside CW).
    UnknownToken(usize),
    /// A `<` without its `>`, or a lone `>`, at this offset.
    Bracket(usize),
    /// The token at this offset has no value in the context.
    Empty(usize),
    /// The mode cannot send the character at this offset, or one in the
    /// value of the token there.
    NotSendable(usize),
    /// Longer than the mode's limit or the output buffer.
    TooLong,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Token {
    MyCall,
    MyName,
    Qth,
    Grid,
    Call,
    Name,
    Rst,
    Serial,
    Utc,
    Date,
    Nl,
}

const TOKENS: [(&[u8], Token); 11] = [
    (b"MYCALL", Token::MyCall),
    (b"MYNAME", Token::MyName),
    (b"QTH", Token::Qth),
    (b"GRID", Token::Grid),
    (b"CALL", Token::Call),
    (b"NAME", Token::Name),
    (b"RST", Token::Rst),
    (b"SERIAL", Token::Serial),
    (b"UTC", Token::Utc),
    (b"DATE", Token::Date),
    (b"NL", Token::Nl),
];

fn token(name: &[u8]) -> Option<Token> {
    TOKENS
        .iter()
        .find(|(n, _)| n.eq_ignore_ascii_case(name))
        .map(|&(_, t)| t)
}

fn prosign(name: &[u8]) -> bool {
    PROSIGNS
        .iter()
        .any(|p| p.as_bytes().eq_ignore_ascii_case(name))
}

fn trim(s: &[u8]) -> &[u8] {
    let a = s
        .iter()
        .position(|c| !c.is_ascii_whitespace())
        .unwrap_or(s.len());
    let b = s
        .iter()
        .rposition(|c| !c.is_ascii_whitespace())
        .map_or(a, |b| b + 1);
    s.get(a..b).unwrap_or(&[])
}

/// Output: counts queue places against the mode's limit and, when there is
/// a buffer, writes.
struct Out<'a> {
    mode: Mode,
    buf: Option<&'a mut [u8]>,
    n: usize,
    cost: usize,
}

impl Out<'_> {
    fn put(&mut self, c: u8) -> Result<(), Error> {
        self.cost += self.mode.cost(&[c]);
        if self.cost > self.mode.max_len() {
            return Err(Error::TooLong);
        }
        if let Some(b) = self.buf.as_deref_mut() {
            *b.get_mut(self.n).ok_or(Error::TooLong)? = c;
        }
        self.n += 1;
        Ok(())
    }
}

/// Write `n` as decimal with at least `min` digits into `buf`; returns the
/// digits.
fn decimal(mut n: u32, min: usize, buf: &mut [u8; 10]) -> &[u8] {
    let mut k = buf.len();
    while k > 0 && (n > 0 || buf.len() - k < min) {
        k -= 1;
        if let Some(d) = buf.get_mut(k) {
            *d = b'0' + (n % 10) as u8;
        }
        n /= 10;
    }
    buf.get(k..).unwrap_or(&[])
}

/// Put a token's value. `at` is the token's offset for errors.
fn put_token(o: &mut Out, t: Token, ctx: &Context, at: usize) -> Result<(), Error> {
    let mut num = [0u8; 10];
    let mut stamp = [0u8; 10];
    let (text, upper): (&[u8], bool) = match t {
        Token::MyCall => (ctx.mycall, true),
        Token::MyName => (ctx.myname, false),
        Token::Qth => (ctx.qth, false),
        Token::Grid => (ctx.grid, false),
        Token::Call => (ctx.call, true),
        Token::Name => (ctx.name, false),
        Token::Rst => (ctx.rst, false),
        Token::Nl => (b"\n", false),
        Token::Serial if ctx.serial == 0 => (&[], false),
        Token::Serial => (decimal(ctx.serial, 3, &mut num), false),
        Token::Utc | Token::Date => match ctx.utc.filter(Utc::valid) {
            None => (&[], false),
            Some(u) => {
                let mut k = 0;
                let mut push = |v: u32, w: usize, sep: Option<u8>| {
                    let mut d = [0u8; 10];
                    for &c in decimal(v, w, &mut d).iter().chain(sep.iter()) {
                        if let Some(s) = stamp.get_mut(k) {
                            *s = c;
                        }
                        k += 1;
                    }
                };
                if t == Token::Utc {
                    push(u.hour.into(), 2, None);
                    push(u.minute.into(), 2, None);
                } else {
                    push(u.year.into(), 4, Some(b'-'));
                    push(u.month.into(), 2, Some(b'-'));
                    push(u.day.into(), 2, None);
                }
                (stamp.get(..k).unwrap_or(&[]), false)
            }
        },
    };
    let text = if t == Token::Nl { text } else { trim(text) };
    if text.is_empty() {
        return Err(Error::Empty(at));
    }
    for &c in text {
        let c = if upper { c.to_ascii_uppercase() } else { c };
        if !o.mode.sendable(c) {
            return Err(Error::NotSendable(at));
        }
        o.put(c)?;
    }
    Ok(())
}

/// The one walk over a template: with a context it writes the values,
/// without one it checks only what does not depend on them.
fn walk(mode: Mode, t: &[u8], ctx: Option<&Context>, o: &mut Out) -> Result<(), Error> {
    let mut i = 0;
    while let Some(&c) = t.get(i) {
        match c {
            b'<' | b'>' if t.get(i + 1) == Some(&c) => {
                if !mode.sendable(c) {
                    return Err(Error::NotSendable(i));
                }
                o.put(c)?;
                i += 2;
            }
            b'>' => return Err(Error::Bracket(i)),
            b'<' => {
                let len = t
                    .get(i + 1..)
                    .and_then(|r| r.iter().position(|&c| c == b'>'))
                    .ok_or(Error::Bracket(i))?;
                let name = t.get(i + 1..i + 1 + len).ok_or(Error::Bracket(i))?;
                if let Some(tok) = token(name) {
                    match ctx {
                        Some(ctx) => put_token(o, tok, ctx, i)?,
                        None if tok == Token::Nl && !mode.sendable(b'\n') => {
                            return Err(Error::NotSendable(i))
                        }
                        None => {}
                    }
                } else if mode == Mode::Cw && prosign(name) {
                    o.put(b'<')?;
                    for &p in name {
                        o.put(p.to_ascii_uppercase())?;
                    }
                    o.put(b'>')?;
                } else {
                    return Err(Error::UnknownToken(i));
                }
                i += len + 2;
            }
            _ => {
                if !mode.sendable(c) {
                    return Err(Error::NotSendable(i));
                }
                o.put(c)?;
                i += 1;
            }
        }
    }
    Ok(())
}

/// Check a template for `mode`: brackets, token names, the characters
/// written in it and its length without the values. Tokens' values are not
/// known yet, so a template that passes can still fail to expand.
pub fn check(mode: Mode, template: &[u8]) -> Result<(), Error> {
    walk(
        mode,
        template,
        None,
        &mut Out {
            mode,
            buf: None,
            n: 0,
            cost: 0,
        },
    )
}

/// Fill in `template` for `mode` from `ctx` into `out`; returns the bytes
/// written. On an error `out` holds nothing usable (the length is not
/// returned) and nothing is half-sent: this only makes text.
pub fn expand(mode: Mode, template: &[u8], ctx: &Context, out: &mut [u8]) -> Result<usize, Error> {
    let mut o = Out {
        mode,
        buf: Some(out),
        n: 0,
        cost: 0,
    };
    walk(mode, template, Some(ctx), &mut o)?;
    Ok(o.n)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::ALL;

    fn ctx() -> Context<'static> {
        Context {
            mycall: b"n0call",
            myname: b"Al",
            qth: b"Springfield",
            grid: b"JJ00",
            call: b"k1abc",
            name: b"Bo",
            rst: b"599",
            serial: 7,
            utc: Some(Utc {
                year: 2026,
                month: 3,
                day: 4,
                hour: 5,
                minute: 6,
            }),
        }
    }

    fn ex(mode: Mode, t: &str) -> Result<String, Error> {
        let mut b = [0u8; 300];
        let n = expand(mode, t.as_bytes(), &ctx(), &mut b)?;
        Ok(String::from_utf8(b[..n].to_vec()).unwrap())
    }

    #[test]
    fn every_token_fills_in() {
        assert_eq!(
            ex(
                Mode::Psk,
                "<call> de <MYCALL> <MyName> <QTH> <GRID> <NAME> <RST> <SERIAL> <UTC>z <DATE><NL>"
            )
            .unwrap(),
            "K1ABC de N0CALL Al Springfield JJ00 Bo 599 007 0506z 2026-03-04\n"
        );
    }

    #[test]
    fn brackets_escape_and_errors_point_at_the_place() {
        assert_eq!(ex(Mode::Psk, "<<3 >>").unwrap(), "<3 >");
        assert_eq!(ex(Mode::Psk, "hi <FOO> x"), Err(Error::UnknownToken(3)));
        assert_eq!(ex(Mode::Psk, "hi <CALL"), Err(Error::Bracket(3)));
        assert_eq!(ex(Mode::Psk, "a > b"), Err(Error::Bracket(2)));
        // Baudot has no < at all.
        assert_eq!(ex(Mode::Rtty, "a <<"), Err(Error::NotSendable(2)));
        assert_eq!(ex(Mode::Rtty, "a % b"), Err(Error::NotSendable(2)));
        assert_eq!(ex(Mode::Hell, "A;B"), Err(Error::NotSendable(1)));
    }

    #[test]
    fn empty_values_are_errors_not_gaps() {
        let mut b = [0u8; 64];
        let c = Context {
            call: b"  ",
            serial: 0,
            utc: None,
            ..ctx()
        };
        assert_eq!(
            expand(Mode::Cw, b"TU <CALL>", &c, &mut b),
            Err(Error::Empty(3))
        );
        assert_eq!(
            expand(Mode::Cw, b"NR <SERIAL>", &c, &mut b),
            Err(Error::Empty(3))
        );
        assert_eq!(expand(Mode::Cw, b"<UTC>", &c, &mut b), Err(Error::Empty(0)));
        assert_eq!(
            expand(Mode::Cw, b"<DATE>", &c, &mut b),
            Err(Error::Empty(0))
        );
        let bad = Context {
            utc: Some(Utc {
                year: 2026,
                month: 2,
                day: 30,
                hour: 1,
                minute: 1,
            }),
            ..ctx()
        };
        assert_eq!(
            expand(Mode::Cw, b"<DATE>", &bad, &mut b),
            Err(Error::Empty(0))
        );
    }

    #[test]
    fn a_value_the_mode_cannot_send_is_refused_at_its_token() {
        let mut b = [0u8; 64];
        let c = Context {
            name: b"Zo\xc3\xab",
            ..ctx()
        };
        assert_eq!(
            expand(Mode::Psk, b"hi <NAME>", &c, &mut b),
            Err(Error::NotSendable(3))
        );
        let c = Context {
            qth: b"Bay #3",
            ..ctx()
        };
        assert!(expand(Mode::Rtty, b"<QTH>", &c, &mut b).is_ok());
        assert_eq!(
            expand(Mode::Hell, b"<QTH>", &c, &mut b),
            Err(Error::NotSendable(0))
        );
        assert_eq!(
            expand(Mode::Cw, b"A<NL>B", &ctx(), &mut b),
            Err(Error::NotSendable(1))
        );
        assert_eq!(check(Mode::Hell, b"A<NL>B"), Err(Error::NotSendable(1)));
    }

    #[test]
    fn prosigns_pass_through_in_cw_only() {
        assert_eq!(ex(Mode::Cw, "<call> 73 <sk>").unwrap(), "K1ABC 73 <SK>");
        assert_eq!(ex(Mode::Psk, "73 <SK>"), Err(Error::UnknownToken(3)));
        assert_eq!(check(Mode::Cw, b"<KN> <BT> <AR> <BK> <AS> <SOS>"), Ok(()));
    }

    #[test]
    fn the_limit_is_the_modes_and_the_buffers() {
        for m in ALL {
            let fits = "E".repeat(m.max_len());
            assert_eq!(ex(m, &fits).map(|s| s.len()), Ok(m.max_len()), "{m:?}");
            assert_eq!(ex(m, &(fits.clone() + "E")), Err(Error::TooLong), "{m:?}");
            assert_eq!(
                check(m, (fits + "E").as_bytes()),
                Err(Error::TooLong),
                "{m:?}"
            );
        }
        // CR LF: 125 line feeds fill RTTY's 250.
        assert!(ex(Mode::Rtty, &"<NL>".repeat(125)).is_ok());
        assert_eq!(ex(Mode::Rtty, &"<NL>".repeat(126)), Err(Error::TooLong));
        assert!(ex(Mode::Psk, &"<NL>".repeat(250)).is_ok());
        let mut small = [0u8; 4];
        assert_eq!(
            expand(Mode::Psk, b"<MYCALL>", &ctx(), &mut small),
            Err(Error::TooLong)
        );
    }

    #[test]
    fn check_agrees_with_expand_whenever_the_values_are_good() {
        let ts = [
            "<CALL> de <MYCALL> k",
            "<<",
            "<FOO>",
            "<CALL",
            "x > y",
            "A<NL>",
            "73 <SK>",
            "a;b",
            "%",
        ];
        for m in ALL {
            for t in ts {
                let c = check(m, t.as_bytes());
                let e = ex(m, t).map(|_| ());
                assert_eq!(c, e, "{m:?} {t:?}");
            }
        }
    }

    #[test]
    fn utc_validity() {
        let ok = Utc {
            year: 2028,
            month: 2,
            day: 29,
            hour: 23,
            minute: 59,
        };
        assert!(ok.valid());
        assert!(!Utc { year: 2027, ..ok }.valid());
        assert!(!Utc { hour: 24, ..ok }.valid());
        assert!(!Utc { minute: 60, ..ok }.valid());
        assert!(!Utc { month: 13, ..ok }.valid());
        assert!(!Utc { day: 0, ..ok }.valid());
        assert!(!Utc::default().valid());
    }

    #[test]
    fn serials_have_at_least_three_digits() {
        let mut b = [0u8; 16];
        for (s, want) in [
            (1u32, "001"),
            (42, "042"),
            (999, "999"),
            (1234, "1234"),
            (u32::MAX, "4294967295"),
        ] {
            let c = Context { serial: s, ..ctx() };
            let n = expand(Mode::Cw, b"<SERIAL>", &c, &mut b).unwrap();
            assert_eq!(&b[..n], want.as_bytes());
        }
    }
}
