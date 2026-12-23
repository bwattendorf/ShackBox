//! A small streaming JSON reader: bytes in, in pieces of any size, and a
//! [`Sink`] told about each container opened and closed and each scalar
//! value with the key it sits under. Nothing is kept but the open
//! containers, the current key at each level and the value being read, so
//! a list of megabytes goes through a few hundred bytes of state.
//!
//! Limits: [`DEPTH_MAX`] levels (deeper is an error), keys longer than
//! [`KEY_MAX`] never match anything, values longer than [`VAL_MAX`] are
//! cut (and flagged). `\uXXXX` escapes outside printable ASCII become `?`.

pub const DEPTH_MAX: usize = 8;
pub const KEY_MAX: usize = 24;
pub const VAL_MAX: usize = 64;

/// Stands for a key too long to keep: matches no real key.
const LONG_KEY: &[u8] = b"\x00";

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    Str,
    Num,
    True,
    False,
    Null,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum JsonError {
    /// Not JSON.
    Syntax,
    /// Nested deeper than [`DEPTH_MAX`].
    TooDeep,
    /// The text ended inside a value.
    Truncated,
}

/// What the reader reports. `depth` counts the containers open, the one
/// being opened or closed included; `key` is the key the value has in its
/// object (empty in an array or at the top).
pub trait Sink {
    fn open(&mut self, depth: usize, key: &[u8], array: bool);
    fn close(&mut self, depth: usize, array: bool);
    fn scalar(&mut self, depth: usize, key: &[u8], kind: Kind, value: &[u8], cut: bool);
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum St {
    /// A value (the top one, or after `:` or `,` in an array).
    Value,
    /// A value or `]` (just after `[`).
    ValueOrEnd,
    /// A key or `}` (just after `{`).
    KeyOrEnd,
    /// A key (after `,` in an object).
    Key,
    Colon,
    /// `,` or the end of the container.
    After,
    Str,
    Lit,
    /// The top value is complete: only white space may follow.
    End,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Esc {
    No,
    Backslash,
    /// Hex digits of `\u` read so far.
    Hex(u8),
}

pub struct Parser {
    st: St,
    err: Option<JsonError>,
    depth: usize,
    arr: [bool; DEPTH_MAX],
    keys: [[u8; KEY_MAX]; DEPTH_MAX],
    klen: [u8; DEPTH_MAX],
    klong: [bool; DEPTH_MAX],
    in_key: bool,
    esc: Esc,
    code: u32,
    buf: [u8; VAL_MAX],
    blen: usize,
    bcut: bool,
}

impl Default for Parser {
    fn default() -> Self {
        Parser::new()
    }
}

impl Parser {
    pub const fn new() -> Parser {
        Parser {
            st: St::Value,
            err: None,
            depth: 0,
            arr: [false; DEPTH_MAX],
            keys: [[0; KEY_MAX]; DEPTH_MAX],
            klen: [0; DEPTH_MAX],
            klong: [false; DEPTH_MAX],
            in_key: false,
            esc: Esc::No,
            code: 0,
            buf: [0; VAL_MAX],
            blen: 0,
            bcut: false,
        }
    }

    /// Read more text. After an error every call returns it again.
    pub fn feed<S: Sink>(&mut self, data: &[u8], sink: &mut S) -> Result<(), JsonError> {
        if let Some(e) = self.err {
            return Err(e);
        }
        for &b in data {
            if let Err(e) = self.byte(b, sink) {
                self.err = Some(e);
                return Err(e);
            }
        }
        Ok(())
    }

    /// The text is over: Ok only if one whole top-level value was read.
    pub fn finish(&self) -> Result<(), JsonError> {
        match (self.err, self.st) {
            (Some(e), _) => Err(e),
            (None, St::End) => Ok(()),
            _ => Err(JsonError::Truncated),
        }
    }

    fn key_here(&self) -> ([u8; KEY_MAX], usize) {
        let mut k = [0u8; KEY_MAX];
        if self.depth == 0 {
            return (k, 0);
        }
        let i = self.depth - 1;
        if self.arr.get(i).copied().unwrap_or(true) {
            return (k, 0);
        }
        if self.klong.get(i).copied().unwrap_or(false) {
            k[0] = LONG_KEY[0];
            return (k, 1);
        }
        let n = self.klen.get(i).map_or(0, |&n| n as usize);
        if let (Some(d), Some(s)) = (k.get_mut(..n), self.keys.get(i).and_then(|r| r.get(..n))) {
            d.copy_from_slice(s);
        }
        (k, n)
    }

    fn after_value(&mut self) {
        self.st = if self.depth == 0 { St::End } else { St::After };
    }

    fn open<S: Sink>(&mut self, array: bool, sink: &mut S) -> Result<(), JsonError> {
        if self.depth >= DEPTH_MAX {
            return Err(JsonError::TooDeep);
        }
        let (k, n) = self.key_here();
        if let Some(a) = self.arr.get_mut(self.depth) {
            *a = array;
        }
        if let Some(l) = self.klen.get_mut(self.depth) {
            *l = 0;
        }
        self.depth += 1;
        sink.open(self.depth, k.get(..n).unwrap_or(&[]), array);
        self.st = if array { St::ValueOrEnd } else { St::KeyOrEnd };
        Ok(())
    }

    fn close<S: Sink>(&mut self, array: bool, sink: &mut S) -> Result<(), JsonError> {
        if self.depth == 0 || self.arr.get(self.depth - 1).copied() != Some(array) {
            return Err(JsonError::Syntax);
        }
        sink.close(self.depth, array);
        self.depth -= 1;
        self.after_value();
        Ok(())
    }

    fn push(&mut self, b: u8) {
        if let Some(s) = self.buf.get_mut(self.blen) {
            *s = b;
            self.blen += 1;
        } else {
            self.bcut = true;
        }
    }

    fn start_text(&mut self, key: bool) {
        self.in_key = key;
        self.blen = 0;
        self.bcut = false;
        self.esc = Esc::No;
        self.st = St::Str;
    }

    fn byte<S: Sink>(&mut self, b: u8, sink: &mut S) -> Result<(), JsonError> {
        let ws = matches!(b, b' ' | b'\t' | b'\r' | b'\n');
        match self.st {
            St::Value | St::ValueOrEnd => {
                if ws {
                    return Ok(());
                }
                match b {
                    b']' if self.st == St::ValueOrEnd => self.close(true, sink)?,
                    b'{' => self.open(false, sink)?,
                    b'[' => self.open(true, sink)?,
                    b'"' => self.start_text(false),
                    b'-' | b'0'..=b'9' | b't' | b'f' | b'n' => {
                        self.blen = 0;
                        self.bcut = false;
                        self.push(b);
                        self.st = St::Lit;
                    }
                    _ => return Err(JsonError::Syntax),
                }
            }
            St::KeyOrEnd | St::Key => {
                if ws {
                    return Ok(());
                }
                match b {
                    b'}' if self.st == St::KeyOrEnd => self.close(false, sink)?,
                    b'"' => self.start_text(true),
                    _ => return Err(JsonError::Syntax),
                }
            }
            St::Colon => {
                if ws {
                    return Ok(());
                }
                if b != b':' {
                    return Err(JsonError::Syntax);
                }
                self.st = St::Value;
            }
            St::After => {
                if ws {
                    return Ok(());
                }
                let top_array = self.arr.get(self.depth.wrapping_sub(1)).copied();
                match (b, top_array) {
                    (b',', Some(true)) => self.st = St::Value,
                    (b',', Some(false)) => self.st = St::Key,
                    (b']', _) => self.close(true, sink)?,
                    (b'}', _) => self.close(false, sink)?,
                    _ => return Err(JsonError::Syntax),
                }
            }
            St::End => {
                if !ws {
                    return Err(JsonError::Syntax);
                }
            }
            St::Str => self.string_byte(b, sink)?,
            St::Lit => {
                if b.is_ascii_alphanumeric() || matches!(b, b'+' | b'-' | b'.') {
                    self.push(b);
                } else {
                    self.end_lit(sink)?;
                    return self.byte(b, sink);
                }
            }
        }
        Ok(())
    }

    fn string_byte<S: Sink>(&mut self, b: u8, sink: &mut S) -> Result<(), JsonError> {
        match self.esc {
            Esc::No => match b {
                b'"' => self.end_text(sink),
                b'\\' => self.esc = Esc::Backslash,
                0..=0x1F => return Err(JsonError::Syntax),
                _ => self.push(b),
            },
            Esc::Backslash => {
                self.esc = Esc::No;
                let c = match b {
                    b'"' | b'\\' | b'/' => b,
                    b'b' | b'f' | b'n' | b'r' | b't' => b' ',
                    b'u' => {
                        self.esc = Esc::Hex(0);
                        self.code = 0;
                        return Ok(());
                    }
                    _ => return Err(JsonError::Syntax),
                };
                self.push(c);
            }
            Esc::Hex(n) => {
                let d = match b {
                    b'0'..=b'9' => b - b'0',
                    b'a'..=b'f' => b - b'a' + 10,
                    b'A'..=b'F' => b - b'A' + 10,
                    _ => return Err(JsonError::Syntax),
                };
                self.code = (self.code << 4) | u32::from(d);
                if n == 3 {
                    self.esc = Esc::No;
                    let c = if (0x20..0x7F).contains(&self.code) {
                        self.code as u8
                    } else {
                        b'?'
                    };
                    self.push(c);
                } else {
                    self.esc = Esc::Hex(n + 1);
                }
            }
        }
        Ok(())
    }

    fn end_text<S: Sink>(&mut self, sink: &mut S) {
        if self.in_key {
            let i = self.depth.wrapping_sub(1);
            let n = self.blen.min(KEY_MAX);
            if let (Some(d), Some(s)) = (
                self.keys.get_mut(i).and_then(|r| r.get_mut(..n)),
                self.buf.get(..n),
            ) {
                d.copy_from_slice(s);
            }
            if let Some(l) = self.klen.get_mut(i) {
                *l = n as u8;
            }
            if let Some(l) = self.klong.get_mut(i) {
                *l = self.bcut || self.blen > KEY_MAX;
            }
            self.st = St::Colon;
        } else {
            let (k, kn) = self.key_here();
            sink.scalar(
                self.depth,
                k.get(..kn).unwrap_or(&[]),
                Kind::Str,
                self.buf.get(..self.blen).unwrap_or(&[]),
                self.bcut,
            );
            self.after_value();
        }
    }

    fn end_lit<S: Sink>(&mut self, sink: &mut S) -> Result<(), JsonError> {
        let v = self.buf.get(..self.blen).unwrap_or(&[]);
        let kind = match v {
            b"true" => Kind::True,
            b"false" => Kind::False,
            b"null" => Kind::Null,
            _ => {
                let first_ok = matches!(v.first(), Some(b'-' | b'0'..=b'9'));
                let digit = v.iter().any(u8::is_ascii_digit);
                let chars_ok = v
                    .iter()
                    .all(|c| c.is_ascii_digit() || matches!(c, b'+' | b'-' | b'.' | b'e' | b'E'));
                if !(first_ok && digit && chars_ok) {
                    return Err(JsonError::Syntax);
                }
                Kind::Num
            }
        };
        let (k, kn) = self.key_here();
        sink.scalar(self.depth, k.get(..kn).unwrap_or(&[]), kind, v, self.bcut);
        self.after_value();
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::string::String;
    use std::vec::Vec;

    #[derive(Default)]
    struct Log(Vec<String>);
    impl Sink for Log {
        fn open(&mut self, d: usize, k: &[u8], a: bool) {
            self.0.push(format!(
                "open {d} {} {}",
                String::from_utf8_lossy(k),
                if a { "[" } else { "{" }
            ));
        }
        fn close(&mut self, d: usize, a: bool) {
            self.0
                .push(format!("close {d} {}", if a { "]" } else { "}" }));
        }
        fn scalar(&mut self, d: usize, k: &[u8], kind: Kind, v: &[u8], cut: bool) {
            self.0.push(format!(
                "{d} {}={:?}:{}{}",
                String::from_utf8_lossy(k),
                kind,
                String::from_utf8_lossy(v),
                if cut { "+" } else { "" }
            ));
        }
    }

    fn run(t: &[u8]) -> (Vec<String>, Result<(), JsonError>) {
        let mut p = Parser::new();
        let mut l = Log::default();
        let r = p.feed(t, &mut l).and_then(|_| p.finish());
        (l.0, r)
    }

    #[test]
    fn events_in_order() {
        let (ev, r) =
            run(br#" {"a": [1, -2.5e3, "x\"y\u0041\u00e9", true, null, {}], "b": {"c": false}} "#);
        assert_eq!(r, Ok(()));
        assert_eq!(
            ev,
            [
                "open 1  {",
                "open 2 a [",
                "2 =Num:1",
                "2 =Num:-2.5e3",
                "2 =Str:x\"yA?",
                "2 =True:true",
                "2 =Null:null",
                "open 3  {",
                "close 3 }",
                "close 2 ]",
                "open 2 b {",
                "2 c=False:false",
                "close 2 }",
                "close 1 }",
            ]
        );
    }

    #[test]
    fn escaped_slashes_as_in_dotnet_dates() {
        let (ev, r) = run(br#"{"T":"\/Date(1796576100000)\/"}"#);
        assert_eq!(r, Ok(()));
        assert_eq!(ev[1], "1 T=Str:/Date(1796576100000)/");
    }

    #[test]
    fn same_events_for_every_split() {
        let t = br#"{"Gateways":[{"Callsign":"N0GATE-10","Latitude":41.5,"GatewayChannels":[{"Frequency":145050000}]}],"x":"long value long value long value long value long value long value long value"}"#;
        let (whole, r) = run(t);
        assert_eq!(r, Ok(()));
        assert!(
            whole.iter().any(|e| e.ends_with('+')),
            "the long value is cut and flagged"
        );
        for cut in 0..=t.len() {
            let mut p = Parser::new();
            let mut l = Log::default();
            p.feed(&t[..cut], &mut l).unwrap();
            p.feed(&t[cut..], &mut l).unwrap();
            assert_eq!(p.finish(), Ok(()));
            assert_eq!(l.0, whole, "cut {cut}");
        }
    }

    #[test]
    fn bad_text_is_refused() {
        for t in [
            &b"{"[..],
            b"{\"a\" 1}",
            b"{\"a\":1,}",
            b"[1 2]",
            b"[1,]x",
            b"{\"a\":tru}",
            b"{\"a\":-}",
            b"{\"a\":\"\x01\"}",
            b"{\"a\":\"\\q\"}",
            b"{\"a\":\"\\u12g4\"}",
            b"{]",
            b"[}",
            b"{} {}",
            b"",
            b"[[[[[[[[[1]]]]]]]]]",
        ] {
            let (_, r) = run(t);
            assert!(r.is_err(), "{:?}", String::from_utf8_lossy(t));
        }
        let (_, r) = run(b"[[[[[[[[1]]]]]]]]");
        assert_eq!(r, Ok(()), "eight levels are fine");
        let (_, r) = run(b"[[[[[[[[[1]]]]]]]]]");
        assert_eq!(r, Err(JsonError::TooDeep));
    }

    #[test]
    fn long_keys_match_nothing() {
        let (ev, r) = run(br#"{"ThisKeyIsMuchLongerThanTwentyFour":1,"ok":2}"#);
        assert_eq!(r, Ok(()));
        assert_eq!(ev[1], "1 \u{0}=Num:1");
        assert_eq!(ev[2], "1 ok=Num:2");
    }

    #[test]
    fn errors_stick() {
        let mut p = Parser::new();
        let mut l = Log::default();
        assert!(p.feed(b"{x", &mut l).is_err());
        assert!(p.feed(b"}", &mut l).is_err());
        assert!(p.finish().is_err());
    }

    #[test]
    fn random_bytes_never_panic() {
        let mut x = 12345u64;
        for _ in 0..3000 {
            let mut p = Parser::new();
            let mut l = Log::default();
            let n = (x % 300) as usize;
            let mut v = Vec::new();
            for _ in 0..n {
                x = x
                    .wrapping_mul(6364136223846793005)
                    .wrapping_add(1442695040888963407);
                const ALPHA: &[u8] = b"{}[]\",:\\ u0aZ1-e.tn\x00\xff";
                v.push(ALPHA[(x >> 40) as usize % ALPHA.len()]);
            }
            let _ = p.feed(&v, &mut l);
            let _ = p.finish();
        }
    }
}
