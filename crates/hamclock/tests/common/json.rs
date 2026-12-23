//! A small strict JSON parser written for these tests (independent of the
//! crate's writers): RFC 8259 grammar for the numbers and strings the
//! documents can hold; `None` on any error, duplicate keys included.

#[derive(Debug, Clone, PartialEq)]
pub enum J {
    Null,
    Bool(bool),
    Num(String),
    Str(String),
    Arr(Vec<J>),
    Obj(Vec<(String, J)>),
}

impl J {
    pub fn get(&self, k: &str) -> Option<&J> {
        match self {
            J::Obj(m) => m.iter().find(|(n, _)| n == k).map(|(_, v)| v),
            _ => None,
        }
    }
    pub fn s(&self, k: &str) -> &str {
        match self.get(k) {
            Some(J::Str(s)) => s,
            o => panic!("{k}: {o:?}"),
        }
    }
    pub fn n(&self, k: &str) -> &str {
        match self.get(k) {
            Some(J::Num(s)) => s,
            o => panic!("{k}: {o:?}"),
        }
    }
    pub fn arr(&self, k: &str) -> &[J] {
        match self.get(k) {
            Some(J::Arr(a)) => a,
            o => panic!("{k}: {o:?}"),
        }
    }
}

/// Strict JSON (RFC 8259) for what the feed can hold; `None` on any error.
pub fn parse(s: &str) -> Option<J> {
    struct P<'a>(&'a [u8], usize);
    impl P<'_> {
        fn ws(&mut self) {
            while matches!(self.0.get(self.1), Some(b' ' | b'\n' | b'\r' | b'\t')) {
                self.1 += 1;
            }
        }
        fn lit(&mut self, l: &str) -> Option<()> {
            self.0[self.1..]
                .starts_with(l.as_bytes())
                .then(|| self.1 += l.len())
        }
        fn string(&mut self) -> Option<String> {
            (*self.0.get(self.1)? == b'"').then_some(())?;
            self.1 += 1;
            let mut o = String::new();
            loop {
                let c = *self.0.get(self.1)?;
                self.1 += 1;
                match c {
                    b'"' => return Some(o),
                    b'\\' => {
                        let e = *self.0.get(self.1)?;
                        self.1 += 1;
                        match e {
                            b'"' | b'\\' | b'/' => o.push(e as char),
                            _ => return None,
                        }
                    }
                    0..=0x1f | 0x80.. => return None,
                    c => o.push(c as char),
                }
            }
        }
        fn number(&mut self) -> Option<String> {
            let st = self.1;
            let d = |p: &mut Self| {
                let s = p.1;
                while p.0.get(p.1).is_some_and(u8::is_ascii_digit) {
                    p.1 += 1;
                }
                p.1 - s
            };
            if self.0.get(self.1) == Some(&b'-') {
                self.1 += 1;
            }
            if self.0.get(self.1) == Some(&b'0') {
                self.1 += 1;
            } else if d(self) == 0 {
                return None;
            }
            if self.0.get(self.1) == Some(&b'.') {
                self.1 += 1;
                if d(self) == 0 {
                    return None;
                }
            }
            String::from_utf8(self.0[st..self.1].to_vec()).ok()
        }
        fn value(&mut self) -> Option<J> {
            self.ws();
            let v = match *self.0.get(self.1)? {
                b'{' => {
                    self.1 += 1;
                    let mut m = Vec::new();
                    self.ws();
                    if self.0.get(self.1) == Some(&b'}') {
                        self.1 += 1;
                        return Some(J::Obj(m));
                    }
                    loop {
                        self.ws();
                        let k = self.string()?;
                        self.ws();
                        (*self.0.get(self.1)? == b':').then_some(())?;
                        self.1 += 1;
                        let v = self.value()?;
                        if m.iter().any(|(n, _)| *n == k) {
                            return None; // duplicate key
                        }
                        m.push((k, v));
                        self.ws();
                        match *self.0.get(self.1)? {
                            b',' => self.1 += 1,
                            b'}' => {
                                self.1 += 1;
                                break J::Obj(m);
                            }
                            _ => return None,
                        }
                    }
                }
                b'[' => {
                    self.1 += 1;
                    let mut a = Vec::new();
                    self.ws();
                    if self.0.get(self.1) == Some(&b']') {
                        self.1 += 1;
                        return Some(J::Arr(a));
                    }
                    loop {
                        a.push(self.value()?);
                        self.ws();
                        match *self.0.get(self.1)? {
                            b',' => self.1 += 1,
                            b']' => {
                                self.1 += 1;
                                break J::Arr(a);
                            }
                            _ => return None,
                        }
                    }
                }
                b'"' => J::Str(self.string()?),
                b't' => self.lit("true").map(|_| J::Bool(true))?,
                b'f' => self.lit("false").map(|_| J::Bool(false))?,
                b'n' => self.lit("null").map(|_| J::Null)?,
                _ => J::Num(self.number()?),
            };
            Some(v)
        }
    }
    let mut p = P(s.as_bytes(), 0);
    let v = p.value()?;
    p.ws();
    (p.1 == s.len()).then_some(v)
}
