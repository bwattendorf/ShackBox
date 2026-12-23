//! A streaming JSON reducer: reads a JSON document fed in pieces of any
//! size and writes a smaller, still valid JSON document into a fixed
//! buffer, keeping only the object members whose names are on a list
//! (at any depth; array elements are always kept). Whitespace outside
//! strings is dropped and long strings are cut. The readers in
//! [`crate::nws`] and [`crate::swpc`] then read the result as they read a
//! whole answer.
//!
//! So a 106 kB NWS station list becomes about 6 kB, and a big alert list
//! keeps its events and headlines without their descriptions, polygons
//! and zone lists. Memory: the output buffer (the caller's) and
//! [`Reducer`] itself (about 120 bytes). No allocation, no recursion;
//! nesting limited to [`MAX_DEPTH`].
//!
//! Input that is not JSON, or nests too deep, or does not fit the buffer
//! once reduced, is refused ([`Error`]); the reducer never panics.

/// Deepest nesting accepted (the `hamclock` reader's limit too).
pub const MAX_DEPTH: u8 = 32;
/// A kept string's content is cut to this many bytes (escapes count as
/// written; an escape is never split). The longest string any reader
/// keeps is 104 bytes, and URLs longer than that are refused by the
/// readers, so a cut URL is never taken for a whole one.
pub const STR_CAP: u16 = 256;
/// Member names longer than this are never on a list: their values go.
const KEY_CAP: usize = 40;
/// Numbers, `true`, `false` and `null` longer than this are refused.
const LIT_CAP: usize = 48;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// Not JSON.
    Syntax,
    /// Nested deeper than [`MAX_DEPTH`].
    TooDeep,
    /// The reduced document does not fit the buffer.
    Full,
    /// The document ended before its last value was complete.
    Incomplete,
}

/// Which member names are kept.
#[derive(Clone, Copy, Debug)]
pub struct Keep {
    pub names: &'static [&'static [u8]],
    /// Also keep names that are small integers (`"-1"`, `"0"` ... `"99"`):
    /// SWPC's `noaa-scales.json` names its days so.
    pub small_numbers: bool,
}

impl Keep {
    fn keeps(&self, k: &[u8]) -> bool {
        if self.names.contains(&k) {
            return true;
        }
        let digits = k.strip_prefix(b"-").unwrap_or(k);
        self.small_numbers
            && !digits.is_empty()
            && digits.len() <= 2
            && digits.iter().all(u8::is_ascii_digit)
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum St {
    /// A value is expected (top level, after `:`, after `,` in an array).
    Value,
    /// After `[`: a value or `]`.
    ArrFirst,
    /// After `{`: a name or `}`.
    ObjFirst,
    /// After `,` in an object: a name.
    ObjKey,
    /// Inside a member name.
    Key,
    KeyEsc,
    KeyHex(u8),
    /// After a name: `:`.
    Colon,
    /// Inside a string value.
    Str,
    StrEsc,
    StrHex(u8),
    /// Inside a number or `true`/`false`/`null`.
    Lit,
    /// After a value: `,`, a closing bracket, or (top level) the end.
    After,
    /// The top-level value is complete; only whitespace may follow.
    End,
    Failed(Error),
}

/// The reducer's state. The output buffer is the caller's and is passed
/// to every call (always the same one).
#[derive(Clone, Copy, Debug)]
pub struct Reducer {
    keep: Keep,
    st: St,
    depth: u8,
    /// Bit d: the container at depth d+1 is an array.
    arrays: u32,
    /// Bit d: something was written in the container at depth d+1.
    wrote: u32,
    /// A dropped value began at this depth (0: nothing is being dropped;
    /// the top level, depth 0, is never dropped).
    drop_at: u8,
    /// The value after the current name is dropped.
    drop_next: bool,
    key: [u8; KEY_CAP],
    key_len: u8,
    key_long: bool,
    lit: [u8; LIT_CAP],
    lit_len: u8,
    str_len: u16,
    str_cut: bool,
    /// Escape bytes held until the escape is complete.
    esc: [u8; 6],
    esc_len: u8,
    /// Bytes written to the output.
    len: usize,
}

const fn bit(depth: u8) -> u32 {
    // depth is 1..=MAX_DEPTH here.
    1u32 << ((depth.saturating_sub(1)) & 31)
}

fn valid_literal(l: &[u8]) -> bool {
    if matches!(l, b"true" | b"false" | b"null") {
        return true;
    }
    // -?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?
    let mut i = usize::from(l.first() == Some(&b'-'));
    let digits = |i: &mut usize| {
        let s = *i;
        while l.get(*i).is_some_and(u8::is_ascii_digit) {
            *i += 1;
        }
        *i - s
    };
    let start = i;
    let n = digits(&mut i);
    if n == 0 || (n > 1 && l.get(start) == Some(&b'0')) {
        return false;
    }
    if l.get(i) == Some(&b'.') {
        i += 1;
        if digits(&mut i) == 0 {
            return false;
        }
    }
    if matches!(l.get(i), Some(b'e' | b'E')) {
        i += 1;
        if matches!(l.get(i), Some(b'+' | b'-')) {
            i += 1;
        }
        if digits(&mut i) == 0 {
            return false;
        }
    }
    i == l.len()
}

fn is_ws(c: u8) -> bool {
    matches!(c, b' ' | b'\t' | b'\r' | b'\n')
}

fn lit_char(c: u8) -> bool {
    c.is_ascii_alphanumeric() || matches!(c, b'-' | b'+' | b'.')
}

impl Reducer {
    pub const fn new(keep: Keep) -> Self {
        Reducer {
            keep,
            st: St::Value,
            depth: 0,
            arrays: 0,
            wrote: 0,
            drop_at: 0,
            drop_next: false,
            key: [0; KEY_CAP],
            key_len: 0,
            key_long: false,
            lit: [0; LIT_CAP],
            lit_len: 0,
            str_len: 0,
            str_cut: false,
            esc: [0; 6],
            esc_len: 0,
            len: 0,
        }
    }

    /// Bytes of reduced JSON written so far.
    pub fn len(&self) -> usize {
        self.len
    }

    pub fn is_empty(&self) -> bool {
        self.len == 0
    }

    /// The error that stopped the reducer, if any.
    pub fn error(&self) -> Option<Error> {
        match self.st {
            St::Failed(e) => Some(e),
            _ => None,
        }
    }

    /// The whole document has been read.
    pub fn complete(&self) -> bool {
        self.st == St::End
    }

    fn dropping(&self) -> bool {
        self.drop_at != 0
    }

    fn put(&mut self, out: &mut [u8], b: &[u8]) -> Result<(), Error> {
        if self.dropping() {
            return Ok(());
        }
        let end = self.len.checked_add(b.len()).ok_or(Error::Full)?;
        out.get_mut(self.len..end)
            .ok_or(Error::Full)?
            .copy_from_slice(b);
        self.len = end;
        Ok(())
    }

    fn in_array(&self) -> bool {
        self.depth > 0 && self.arrays & bit(self.depth) != 0
    }

    /// A value starts: drop it if its name was not kept; write the comma
    /// before an array element that follows another.
    fn value_start(&mut self, out: &mut [u8]) -> Result<(), Error> {
        if self.drop_next {
            self.drop_next = false;
            if !self.dropping() {
                self.drop_at = self.depth;
            }
        }
        if self.in_array() && !self.dropping() {
            if self.wrote & bit(self.depth) != 0 {
                self.put(out, b",")?;
            }
            self.wrote |= bit(self.depth);
        }
        Ok(())
    }

    /// A value ended at the current depth.
    fn value_end(&mut self) {
        if self.dropping() && self.depth == self.drop_at {
            self.drop_at = 0;
        }
        self.st = if self.depth == 0 { St::End } else { St::After };
    }

    fn open(&mut self, out: &mut [u8], c: u8) -> Result<(), Error> {
        self.value_start(out)?;
        if self.depth >= MAX_DEPTH {
            return Err(Error::TooDeep);
        }
        self.put(out, &[c])?;
        self.depth += 1;
        let b = bit(self.depth);
        self.wrote &= !b;
        if c == b'[' {
            self.arrays |= b;
            self.st = St::ArrFirst;
        } else {
            self.arrays &= !b;
            self.st = St::ObjFirst;
        }
        Ok(())
    }

    fn close(&mut self, out: &mut [u8], c: u8) -> Result<(), Error> {
        let want = if self.in_array() { b']' } else { b'}' };
        if self.depth == 0 || c != want {
            return Err(Error::Syntax);
        }
        self.put(out, &[c])?;
        self.depth -= 1;
        self.value_end();
        Ok(())
    }

    /// A value where one is expected.
    fn value(&mut self, out: &mut [u8], c: u8) -> Result<(), Error> {
        match c {
            b'{' | b'[' => self.open(out, c),
            b'"' => {
                self.value_start(out)?;
                self.put(out, b"\"")?;
                self.str_len = 0;
                self.str_cut = false;
                self.st = St::Str;
                Ok(())
            }
            _ if c == b'-' || c.is_ascii_digit() || matches!(c, b't' | b'f' | b'n') => {
                self.value_start(out)?;
                self.lit_len = 0;
                self.push_lit(c)?;
                self.st = St::Lit;
                Ok(())
            }
            _ => Err(Error::Syntax),
        }
    }

    fn push_lit(&mut self, c: u8) -> Result<(), Error> {
        let s = self
            .lit
            .get_mut(usize::from(self.lit_len))
            .ok_or(Error::Syntax)?;
        *s = c;
        self.lit_len += 1;
        Ok(())
    }

    fn end_lit(&mut self, out: &mut [u8]) -> Result<(), Error> {
        let lit = self.lit;
        let l = lit.get(..usize::from(self.lit_len)).unwrap_or(&[]);
        if !valid_literal(l) {
            return Err(Error::Syntax);
        }
        self.put(out, l)?;
        self.value_end();
        Ok(())
    }

    /// A string value's content byte (or a whole escape), cut at
    /// [`STR_CAP`].
    fn str_bytes(&mut self, out: &mut [u8], b: &[u8]) -> Result<(), Error> {
        if self.str_cut {
            return Ok(());
        }
        let n = u16::try_from(b.len()).unwrap_or(u16::MAX);
        if self.str_len.saturating_add(n) > STR_CAP {
            self.str_cut = true;
            return Ok(());
        }
        self.str_len += n;
        self.put(out, b)
    }

    fn key_start(&mut self) {
        self.key_len = 0;
        self.key_long = false;
        self.st = St::Key;
    }

    fn key_byte(&mut self, c: u8) {
        if let Some(k) = self.key.get_mut(usize::from(self.key_len)) {
            *k = c;
            self.key_len += 1;
        } else {
            self.key_long = true;
        }
    }

    /// The name is complete: write it (and the comma before it) if kept.
    fn key_end(&mut self, out: &mut [u8]) -> Result<(), Error> {
        self.st = St::Colon;
        let key = self.key;
        let k = key.get(..usize::from(self.key_len)).unwrap_or(&[]);
        if self.dropping() || self.key_long || !self.keep.keeps(k) {
            self.drop_next = true;
            return Ok(());
        }
        if self.wrote & bit(self.depth) != 0 {
            self.put(out, b",")?;
        }
        self.wrote |= bit(self.depth);
        self.put(out, b"\"")?;
        self.put(out, k)?;
        self.put(out, b"\":")
    }

    fn byte(&mut self, out: &mut [u8], c: u8) -> Result<(), Error> {
        match self.st {
            St::Value => match c {
                _ if is_ws(c) => Ok(()),
                _ => self.value(out, c),
            },
            St::ArrFirst => match c {
                _ if is_ws(c) => Ok(()),
                b']' => self.close(out, c),
                _ => self.value(out, c),
            },
            St::ObjFirst | St::ObjKey => match c {
                _ if is_ws(c) => Ok(()),
                b'"' => {
                    self.key_start();
                    Ok(())
                }
                b'}' if self.st == St::ObjFirst => self.close(out, c),
                _ => Err(Error::Syntax),
            },
            St::Key => match c {
                b'"' => self.key_end(out),
                b'\\' => {
                    // Names with escapes are never on a list, but the
                    // escape is still checked.
                    self.key_long = true;
                    self.st = St::KeyEsc;
                    Ok(())
                }
                0..=0x1f => Err(Error::Syntax),
                _ => {
                    self.key_byte(c);
                    Ok(())
                }
            },
            St::KeyEsc => match c {
                b'"' | b'\\' | b'/' | b'b' | b'f' | b'n' | b'r' | b't' => {
                    self.st = St::Key;
                    Ok(())
                }
                b'u' => {
                    self.st = St::KeyHex(0);
                    Ok(())
                }
                _ => Err(Error::Syntax),
            },
            St::KeyHex(n) => {
                if !c.is_ascii_hexdigit() {
                    return Err(Error::Syntax);
                }
                self.st = if n >= 3 { St::Key } else { St::KeyHex(n + 1) };
                Ok(())
            }
            St::Colon => match c {
                _ if is_ws(c) => Ok(()),
                b':' => {
                    self.st = St::Value;
                    Ok(())
                }
                _ => Err(Error::Syntax),
            },
            St::Str => match c {
                b'"' => {
                    self.put(out, b"\"")?;
                    self.value_end();
                    Ok(())
                }
                b'\\' => {
                    self.esc = [b'\\', 0, 0, 0, 0, 0];
                    self.esc_len = 1;
                    self.st = St::StrEsc;
                    Ok(())
                }
                0..=0x1f => Err(Error::Syntax),
                _ => self.str_bytes(out, &[c]),
            },
            St::StrEsc => match c {
                b'"' | b'\\' | b'/' | b'b' | b'f' | b'n' | b'r' | b't' => {
                    self.st = St::Str;
                    self.str_bytes(out, &[b'\\', c])
                }
                b'u' => {
                    if let Some(e) = self.esc.get_mut(1) {
                        *e = b'u';
                    }
                    self.esc_len = 2;
                    self.st = St::StrHex(0);
                    Ok(())
                }
                _ => Err(Error::Syntax),
            },
            St::StrHex(n) => {
                if !c.is_ascii_hexdigit() {
                    return Err(Error::Syntax);
                }
                if let Some(e) = self.esc.get_mut(usize::from(self.esc_len)) {
                    *e = c;
                }
                self.esc_len += 1;
                if n >= 3 {
                    self.st = St::Str;
                    let esc = self.esc;
                    return self.str_bytes(out, &esc);
                }
                self.st = St::StrHex(n + 1);
                Ok(())
            }
            St::Lit => {
                if lit_char(c) {
                    return self.push_lit(c);
                }
                self.end_lit(out)?;
                // The byte after the literal belongs to what follows.
                self.byte(out, c)
            }
            St::After => match c {
                _ if is_ws(c) => Ok(()),
                b',' => {
                    self.st = if self.in_array() {
                        St::Value
                    } else {
                        St::ObjKey
                    };
                    Ok(())
                }
                b']' | b'}' => self.close(out, c),
                _ => Err(Error::Syntax),
            },
            St::End => match c {
                _ if is_ws(c) => Ok(()),
                _ => Err(Error::Syntax),
            },
            St::Failed(e) => Err(e),
        }
    }

    /// Feed bytes of the document; the reduced document grows in `out`.
    pub fn feed(&mut self, out: &mut [u8], data: &[u8]) -> Result<(), Error> {
        if let St::Failed(e) = self.st {
            return Err(e);
        }
        for &c in data {
            if let Err(e) = self.byte(out, c) {
                self.st = St::Failed(e);
                return Err(e);
            }
        }
        Ok(())
    }

    /// The document has ended: the length of the reduced document in
    /// `out`, or why it is not a whole document.
    pub fn finish(&mut self, out: &mut [u8]) -> Result<usize, Error> {
        if self.st == St::Lit && self.depth == 0 {
            // A top-level number ends with the document.
            if let Err(e) = self.end_lit(out) {
                self.st = St::Failed(e);
                return Err(e);
            }
        }
        match self.st {
            St::End => Ok(self.len),
            St::Failed(e) => Err(e),
            _ => {
                self.st = St::Failed(Error::Incomplete);
                Err(Error::Incomplete)
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    const K: Keep = Keep {
        names: &[b"a", b"b", b"keep"],
        small_numbers: false,
    };

    fn reduce_in(keep: Keep, doc: &[u8], step: usize, cap: usize) -> Result<String, Error> {
        let mut out = vec![0u8; cap];
        let mut r = Reducer::new(keep);
        for p in doc.chunks(step.max(1)) {
            r.feed(&mut out, p)?;
        }
        let n = r.finish(&mut out)?;
        Ok(String::from_utf8_lossy(&out[..n]).into_owned())
    }

    fn reduce(doc: &str) -> Result<String, Error> {
        reduce_in(K, doc.as_bytes(), doc.len(), 4096)
    }

    #[test]
    fn keeps_listed_members_at_any_depth() {
        let doc = r#" { "a" : 1, "x": {"a": [1, {"b": "s", "y": null}], "z": 2}, "b": [ {"x": 1, "keep": true}, "t", -1.5e3 ],
            "drop": {"keep": 1}, "keep": {"z": [1,2], "a": {}} } "#;
        let want = r#"{"a":1,"b":[{"keep":true},"t",-1.5e3],"keep":{"a":{}}}"#;
        for step in 1..=doc.len() {
            assert_eq!(
                reduce_in(K, doc.as_bytes(), step, 4096).as_deref(),
                Ok(want),
                "step {step}"
            );
        }
    }

    #[test]
    fn the_result_is_valid_json_with_commas_right() {
        // Dropped first, middle and last members.
        assert_eq!(
            reduce(r#"{"x":1,"a":2,"y":3,"b":4,"z":5}"#).as_deref(),
            Ok(r#"{"a":2,"b":4}"#)
        );
        assert_eq!(reduce(r#"{"x":1}"#).as_deref(), Ok("{}"));
        assert_eq!(
            reduce(r#"[{"x":1},{"a":[]},[],{}]"#).as_deref(),
            Ok(r#"[{},{"a":[]},[],{}]"#)
        );
        assert_eq!(reduce(r#""top""#).as_deref(), Ok(r#""top""#));
        assert_eq!(reduce("  12  ").as_deref(), Ok("12"));
        assert_eq!(reduce("12").as_deref(), Ok("12"));
    }

    #[test]
    fn strings_are_cut_without_splitting_escapes() {
        let long = format!(r#"["{}"]"#, "\\u0041".repeat(100));
        let out = reduce(&long).unwrap();
        // 42 whole escapes fit in 256 bytes; the string is closed.
        assert_eq!(out, format!(r#"["{}"]"#, "\\u0041".repeat(42)));
        let long = format!(r#"{{"a":"{}","b":1}}"#, "x".repeat(10_000));
        assert_eq!(
            reduce(&long).unwrap(),
            format!(r#"{{"a":"{}","b":1}}"#, "x".repeat(STR_CAP as usize))
        );
        assert_eq!(
            reduce(r#"["a\"b\\c\/\n"]"#).as_deref(),
            Ok(r#"["a\"b\\c\/\n"]"#)
        );
    }

    #[test]
    fn small_number_names() {
        let k = Keep {
            names: &[b"R"],
            small_numbers: true,
        };
        let doc = br#"{"-1":{"R":1,"T":2},"0":{"R":3},"100":{"R":4},"x":5}"#;
        assert_eq!(
            reduce_in(k, doc, 1, 100).as_deref(),
            Ok(r#"{"-1":{"R":1},"0":{"R":3}}"#)
        );
    }

    #[test]
    fn refused() {
        for bad in [
            "",
            "{",
            "[1,]",
            "[,1]",
            "{\"a\":}",
            "{\"a\" 1}",
            "{,}",
            "{\"a\":1,}",
            "[1 2]",
            "01",
            "1.",
            "-",
            "1e",
            "+1",
            "tru",
            "nulll",
            "[}",
            "{]",
            "]",
            "\"abc",
            "\"a\x01b\"",
            "\"\\x\"",
            "\"\\u12g4\"",
            "{\"\\q\":1}",
            "{1:2}",
            "[1]x",
            "[1] [2]",
            "{\"a\":1}}",
        ] {
            assert!(reduce(bad).is_err(), "{bad:?}");
        }
        assert_eq!(reduce(&"[".repeat(33)), Err(Error::TooDeep));
        assert_eq!(
            reduce(&format!("{}{}", "[".repeat(32), "]".repeat(32))).as_deref(),
            Ok(format!("{}{}", "[".repeat(32), "]".repeat(32)).as_str())
        );
        assert_eq!(
            reduce(&format!("[{}]", "1".repeat(100))),
            Err(Error::Syntax)
        );
        assert_eq!(
            reduce_in(K, br#"{"a":[1,2,3,4,5]}"#, 3, 8),
            Err(Error::Full)
        );
        // Deep inside a dropped value is still checked.
        assert_eq!(reduce(r#"{"x":[1,{"y":[2,]}],"a":1}"#), Err(Error::Syntax));
        assert_eq!(
            reduce(&format!(r#"{{"x":{}}}"#, "[".repeat(40))),
            Err(Error::TooDeep)
        );
    }

    #[test]
    fn fuzz_never_panics_and_output_is_json_when_accepted() {
        let seed =
            br#"{"a":[1,2.5,-3e2,true,false,null,"s\u0041\n"],"x":{"b":{"keep":[{}]}},"b":"z"}"#;
        let mut rng = 0x1234_5678_u32;
        let mut next = || {
            rng ^= rng << 13;
            rng ^= rng >> 17;
            rng ^= rng << 5;
            rng
        };
        for _ in 0..20_000 {
            let mut d = seed.to_vec();
            for _ in 0..(next() % 4 + 1) {
                let i = next() as usize % d.len();
                match next() % 3 {
                    0 => d[i] = next() as u8,
                    1 => {
                        d.remove(i);
                    }
                    _ => d.insert(i, b"{}[]\",:\\0e-"[next() as usize % 11]),
                }
                if d.is_empty() {
                    break;
                }
            }
            let mut out = vec![0u8; 512];
            let mut r = Reducer::new(K);
            let step = (next() % 7 + 1) as usize;
            if d.chunks(step)
                .try_for_each(|p| r.feed(&mut out, p))
                .is_err()
            {
                continue;
            }
            if let Ok(n) = r.finish(&mut out) {
                // Accepted output is itself accepted, and unchanged.
                let mut v = Reducer::new(K);
                let mut o = vec![0u8; 512];
                v.feed(&mut o, &out[..n]).unwrap();
                assert_eq!(v.finish(&mut o).unwrap(), n);
                assert_eq!(o[..n], out[..n]);
            }
        }
    }
}
