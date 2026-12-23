//! A small JSON reader for the solar files: walk an array's elements and an
//! object's members, values as slices of the input. No allocation, no
//! recursion, nesting checked to [`MAX_DEPTH`]. Strings are given raw
//! (between the quotes, escapes not undone): keys and values compared here
//! never contain escapes. Anything that is not JSON ends the walk with
//! `failed` set.

/// Deepest nesting accepted.
pub const MAX_DEPTH: usize = 32;

/// One value, borrowed from the input.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Val<'a> {
    /// The text between the quotes, escapes left as written.
    Str(&'a [u8]),
    /// A number's text.
    Num(&'a [u8]),
    Bool(bool),
    Null,
    /// An array, brackets included (walk it with [`Elems`]).
    Arr(&'a [u8]),
    /// An object, braces included (walk it with [`Members`]).
    Obj(&'a [u8]),
}

impl<'a> Val<'a> {
    /// A number, or a string holding one (older SWPC files quote numbers),
    /// times 10^`pow10`.
    pub fn scaled(self, pow10: i32) -> Option<i64> {
        match self {
            Val::Num(t) | Val::Str(t) => crate::num::scaled(t, pow10),
            _ => None,
        }
    }

    pub fn str(self) -> Option<&'a [u8]> {
        match self {
            Val::Str(s) => Some(s),
            _ => None,
        }
    }
}

fn ws(b: &[u8], mut i: usize) -> usize {
    while matches!(b.get(i), Some(b' ' | b'\t' | b'\r' | b'\n')) {
        i += 1;
    }
    i
}

/// The end (one past the closing quote) of a string starting at `i` (the
/// opening quote).
fn string_end(b: &[u8], i: usize) -> Option<usize> {
    let mut j = i + 1;
    loop {
        match *b.get(j)? {
            b'"' => return Some(j + 1),
            b'\\' => match *b.get(j + 1)? {
                b'"' | b'\\' | b'/' | b'b' | b'f' | b'n' | b'r' | b't' => j += 2,
                b'u' => {
                    if !b.get(j + 2..j + 6)?.iter().all(u8::is_ascii_hexdigit) {
                        return None;
                    }
                    j += 6;
                }
                _ => return None,
            },
            c if c < 0x20 => return None,
            _ => j += 1,
        }
    }
}

fn number_end(b: &[u8], i: usize) -> usize {
    let mut j = i;
    while matches!(
        b.get(j),
        Some(b'0'..=b'9' | b'-' | b'+' | b'.' | b'e' | b'E')
    ) {
        j += 1;
    }
    j
}

/// One value starting at `i` (after white space); returns it and the index
/// after it.
pub fn value(b: &[u8], i: usize) -> Option<(Val<'_>, usize)> {
    let i = ws(b, i);
    match *b.get(i)? {
        b'"' => {
            let e = string_end(b, i)?;
            Some((Val::Str(&b[i + 1..e - 1]), e))
        }
        b'{' | b'[' => {
            let e = container_end(b, i)?;
            let v = &b[i..e];
            Some((
                if b[i] == b'{' {
                    Val::Obj(v)
                } else {
                    Val::Arr(v)
                },
                e,
            ))
        }
        b't' if b[i..].starts_with(b"true") => Some((Val::Bool(true), i + 4)),
        b'f' if b[i..].starts_with(b"false") => Some((Val::Bool(false), i + 5)),
        b'n' if b[i..].starts_with(b"null") => Some((Val::Null, i + 4)),
        b'-' | b'0'..=b'9' => {
            let e = number_end(b, i);
            let t = &b[i..e];
            crate::num::valid(t).then_some((Val::Num(t), e))
        }
        _ => None,
    }
}

/// The end of the array or object at `i`: brackets matched by kind,
/// strings skipped, nesting limited. Values inside are checked when walked.
fn container_end(b: &[u8], i: usize) -> Option<usize> {
    let mut stack = [0u8; MAX_DEPTH];
    let mut depth = 0;
    let mut j = i;
    loop {
        match *b.get(j)? {
            c @ (b'{' | b'[') => {
                *stack.get_mut(depth)? = if c == b'{' { b'}' } else { b']' };
                depth += 1;
                j += 1;
            }
            c @ (b'}' | b']') => {
                depth -= 1;
                if stack[depth] != c {
                    return None;
                }
                j += 1;
                if depth == 0 {
                    return Some(j);
                }
            }
            b'"' => j = string_end(b, j)?,
            _ => j += 1,
        }
    }
}

/// The elements of an array (`Val::Arr`'s text).
pub struct Elems<'a> {
    b: &'a [u8],
    i: usize,
    first: bool,
    done: bool,
    /// The walk stopped on something that is not JSON.
    pub failed: bool,
}

impl<'a> Elems<'a> {
    /// Walk the array `text` (a whole document or a `Val::Arr`). A text that
    /// is not an array fails at once.
    pub fn new(text: &'a [u8]) -> Self {
        let i = ws(text, 0);
        let ok = text.get(i) == Some(&b'[');
        Elems {
            b: text,
            i: i + 1,
            first: true,
            done: !ok,
            failed: !ok,
        }
    }

    fn fail(&mut self) -> Option<Val<'a>> {
        self.failed = true;
        self.done = true;
        None
    }
}

impl<'a> Iterator for Elems<'a> {
    type Item = Val<'a>;
    fn next(&mut self) -> Option<Val<'a>> {
        if self.done {
            return None;
        }
        let mut i = ws(self.b, self.i);
        if self.b.get(i) == Some(&b']') {
            self.done = true;
            return None;
        }
        if !self.first {
            if self.b.get(i) != Some(&b',') {
                return self.fail();
            }
            i += 1;
        }
        self.first = false;
        match value(self.b, i) {
            Some((v, e)) => {
                self.i = e;
                Some(v)
            }
            None => self.fail(),
        }
    }
}

/// The members of an object (`Val::Obj`'s text): (raw key, value).
pub struct Members<'a> {
    b: &'a [u8],
    i: usize,
    first: bool,
    done: bool,
    pub failed: bool,
}

impl<'a> Members<'a> {
    pub fn new(text: &'a [u8]) -> Self {
        let i = ws(text, 0);
        let ok = text.get(i) == Some(&b'{');
        Members {
            b: text,
            i: i + 1,
            first: true,
            done: !ok,
            failed: !ok,
        }
    }

    fn fail(&mut self) -> Option<(&'a [u8], Val<'a>)> {
        self.failed = true;
        self.done = true;
        None
    }

    /// The value of the first member named `key` (walks a fresh copy).
    pub fn get(text: &'a [u8], key: &[u8]) -> Option<Val<'a>> {
        Members::new(text).find(|(k, _)| *k == key).map(|(_, v)| v)
    }
}

impl<'a> Iterator for Members<'a> {
    type Item = (&'a [u8], Val<'a>);
    fn next(&mut self) -> Option<Self::Item> {
        if self.done {
            return None;
        }
        let mut i = ws(self.b, self.i);
        if self.b.get(i) == Some(&b'}') {
            self.done = true;
            return None;
        }
        if !self.first {
            if self.b.get(i) != Some(&b',') {
                return self.fail();
            }
            i = ws(self.b, i + 1);
        }
        self.first = false;
        if self.b.get(i) != Some(&b'"') {
            return self.fail();
        }
        let Some(ke) = string_end(self.b, i) else {
            return self.fail();
        };
        let key = &self.b[i + 1..ke - 1];
        let c = ws(self.b, ke);
        if self.b.get(c) != Some(&b':') {
            return self.fail();
        }
        match value(self.b, c + 1) {
            Some((v, e)) => {
                self.i = e;
                Some((key, v))
            }
            None => self.fail(),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn walks_arrays_and_objects() {
        let doc = br#" [ {"a":1,"b":"x\"y","c":[1,[2]],"d":null,"e":true}, [ "k", -2.5e3 ] , 7 ] "#;
        let mut it = Elems::new(doc);
        let Some(Val::Obj(o)) = it.next() else {
            panic!()
        };
        let m: Vec<_> = Members::new(o).collect();
        assert_eq!(m.len(), 5);
        assert_eq!(m[0], (&b"a"[..], Val::Num(b"1")));
        assert_eq!(m[1], (&b"b"[..], Val::Str(br#"x\"y"#)));
        assert_eq!(m[2].1, Val::Arr(b"[1,[2]]"));
        assert_eq!(m[3].1, Val::Null);
        assert_eq!(m[4].1, Val::Bool(true));
        assert_eq!(Members::get(o, b"e"), Some(Val::Bool(true)));
        assert_eq!(Members::get(o, b"z"), None);
        let Some(Val::Arr(a)) = it.next() else {
            panic!()
        };
        let v: Vec<_> = Elems::new(a).collect();
        assert_eq!(v, [Val::Str(b"k"), Val::Num(b"-2.5e3")]);
        assert_eq!(it.next(), Some(Val::Num(b"7")));
        assert_eq!(it.next(), None);
        assert!(!it.failed);
        assert!(Elems::new(b"[]").next().is_none());
        assert!(Members::new(b"{ }").next().is_none());
    }

    #[test]
    fn broken_json_fails_and_never_panics() {
        for bad in [
            &b"[1,]"[..],
            b"[1 2]",
            b"{\"a\" 1}",
            b"[\"abc]",
            b"[{]",
            b"[[1}]",
            b"{\"a\":}",
            b"[tru]",
            b"[\"\\x\"]",
            b"[\"\\u12g4\"]",
            b"[1.2.3]",
            b"{a:1}",
            b"x",
        ] {
            let mut it = Elems::new(bad);
            let mut n = 0;
            while let Some(v) = it.next() {
                if let Val::Obj(o) = v {
                    let mut m = Members::new(o);
                    for _ in m.by_ref() {}
                    assert!(m.failed, "{:?}", core::str::from_utf8(bad));
                    it.failed = true;
                }
                n += 1;
                assert!(n < 10);
            }
            assert!(it.failed, "{:?}", core::str::from_utf8(bad));
        }
    }

    #[test]
    fn deep_nesting_is_refused() {
        // The document's own brackets plus MAX_DEPTH + 1 inside it.
        let mut deep = vec![b'['; MAX_DEPTH + 2];
        deep.extend(vec![b']'; MAX_DEPTH + 2]);
        let mut it = Elems::new(&deep);
        assert!(it.next().is_none() && it.failed);
        let mut ok = vec![b'['; MAX_DEPTH + 1];
        ok.extend(vec![b']'; MAX_DEPTH + 1]);
        let mut it = Elems::new(&ok);
        assert!(it.next().is_some() && !it.failed);
    }

    #[test]
    fn every_cut_of_a_document_ends_without_panic() {
        let doc =
            br#"[{"time_tag":"2026-12-17T22:00:00","Kp":1.67,"a":[1,2,{"x":"y"}]},["a","b"]]"#;
        for n in 0..doc.len() {
            let mut it = Elems::new(&doc[..n]);
            for v in it.by_ref() {
                if let Val::Obj(o) = v {
                    for _ in Members::new(o) {}
                }
            }
            assert!(it.failed, "cut at {n}");
        }
    }
}
