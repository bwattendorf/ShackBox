//! Callsigns: a validity check, and picking calls out of decoded words.
//!
//! A word counts as a sighting of a call only when it is a valid call AND
//! stands where calls stand in CW: after DE, CQ, TEST or QRZ, before K,
//! KN, BK, AR, SK or TU, or next to a copy of itself ("W1AW W1AW"). Each
//! word is counted once however many of those it meets, so one busted
//! copy is one sighting.

/// Longest token kept (longer words are not calls).
pub const TOKEN_MAX: usize = 12;
/// Longest callsign reported (the base call, without /P and the like).
pub const CALL_MAX: usize = 10;

/// Is `s` a plausible amateur callsign (upper case, no portable part)?
///
/// The shape: a prefix of 1 to 3 characters with at least one letter, one
/// digit (the last digit in the call), then a suffix of 1 to 4 letters.
/// So W1AW, K1A, 2E0ABC, VK2XYZ, 9A1AA pass; 5NN, 599, 73, TU, CQ, QRP,
/// W1, R2D2 and 1ABC do not.
pub fn is_call(s: &[u8]) -> bool {
    if s.len() < 3 || s.len() > 7 {
        return false;
    }
    if !s
        .iter()
        .all(|c| c.is_ascii_uppercase() || c.is_ascii_digit())
    {
        return false;
    }
    let d = match s.iter().rposition(|c| c.is_ascii_digit()) {
        Some(d) => d,
        None => return false,
    };
    let (pre, suf) = (&s[..d], &s[d + 1..]);
    (1..=3).contains(&pre.len())
        && pre.iter().any(|c| c.is_ascii_uppercase())
        && (1..=4).contains(&suf.len())
        && suf.iter().all(|c| c.is_ascii_uppercase())
}

/// The call in a word, as a range: the word itself, or for "W1AW/P",
/// "VE3/W1AW" and the like the longest '/'-separated part that is a call.
pub fn base_call(tok: &[u8]) -> Option<core::ops::Range<usize>> {
    if tok.len() > TOKEN_MAX {
        return None;
    }
    let mut best: Option<core::ops::Range<usize>> = None;
    let mut start = 0;
    for i in 0..=tok.len() {
        if i == tok.len() || tok[i] == b'/' {
            let part = &tok[start..i];
            let longer = best.as_ref().is_none_or(|b| part.len() > b.len());
            if is_call(part) && longer {
                best = Some(start..i);
            }
            start = i + 1;
        }
    }
    best
}

/// One decoded word.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Token {
    b: [u8; TOKEN_MAX],
    n: u8,
    /// Longer than TOKEN_MAX: kept only as "some word".
    long: bool,
}

impl Token {
    pub const EMPTY: Token = Token {
        b: [0; TOKEN_MAX],
        n: 0,
        long: false,
    };

    pub fn bytes(&self) -> &[u8] {
        &self.b[..self.n as usize]
    }

    fn is(&self, w: &[u8]) -> bool {
        !self.long && self.bytes() == w
    }

    fn any_of(&self, ws: &[&[u8]]) -> bool {
        ws.iter().any(|w| self.is(w))
    }

    fn push(&mut self, s: &[u8]) {
        for &c in s {
            if (self.n as usize) < TOKEN_MAX {
                self.b[self.n as usize] = c;
                self.n += 1;
            } else {
                self.long = true;
            }
        }
    }
}

/// Words that come before a call.
const BEFORE: &[&[u8]] = &[b"DE", b"CQ", b"TEST", b"QRZ", b"QRZ?"];
/// Words that come after one. The decoder prints AR as '+' and KN as '('
/// (same patterns), and BK and SK in angle brackets.
const AFTER: &[&[u8]] = &[
    b"K", b"KN", b"(", b"BK", b"<BK>", b"AR", b"+", b"SK", b"<SK>", b"TU",
];

/// A sighting: the call found in a word.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Sighting {
    pub call: [u8; CALL_MAX],
    pub len: u8,
}

impl Sighting {
    pub fn bytes(&self) -> &[u8] {
        &self.call[..self.len as usize]
    }
}

/// Words from one decoder, with the two before the newest kept for context.
#[derive(Clone, Copy, Debug)]
pub struct Words {
    cur: Token,
    p1: Token, // the last complete word
    p2: Token, // the one before
}

impl Default for Words {
    fn default() -> Self {
        Self::new()
    }
}

impl Words {
    pub const fn new() -> Self {
        Words {
            cur: Token::EMPTY,
            p1: Token::EMPTY,
            p2: Token::EMPTY,
        }
    }

    /// Text from the decoder: a character (or a prosign) or " " between
    /// words. A word that is a call in context comes back once its
    /// following word is known.
    pub fn feed(&mut self, t: &str) -> Option<Sighting> {
        if t == " " {
            self.complete()
        } else {
            self.cur.push(t.as_bytes());
            None
        }
    }

    /// The signal has gone: judge the words still waiting, with nothing
    /// after the last. Up to two sightings.
    pub fn flush(&mut self) -> [Option<Sighting>; 2] {
        let a = self.complete();
        let b = judge(&self.p2, &self.p1, None);
        *self = Words::new();
        [a, b]
    }

    fn complete(&mut self) -> Option<Sighting> {
        if self.cur.n == 0 && !self.cur.long {
            return None;
        }
        let s = judge(&self.p2, &self.p1, Some(&self.cur));
        self.p2 = self.p1;
        self.p1 = self.cur;
        self.cur = Token::EMPTY;
        s
    }
}

fn judge(before: &Token, w: &Token, after: Option<&Token>) -> Option<Sighting> {
    if w.long || w.n == 0 {
        return None;
    }
    let r = base_call(w.bytes())?;
    let ctx =
        before.any_of(BEFORE) || before == w || after.is_some_and(|a| a.any_of(AFTER) || a == w);
    if !ctx || r.len() > CALL_MAX {
        return None;
    }
    let mut call = [0u8; CALL_MAX];
    call[..r.len()].copy_from_slice(&w.bytes()[r.clone()]);
    Some(Sighting {
        call,
        len: r.len() as u8,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn call_shapes() {
        for c in [
            "W1AW", "K1A", "2E0ABC", "VK2XYZ", "9A1AA", "JA1ABC", "N0X", "DL1ABCD",
        ] {
            assert!(is_call(c.as_bytes()), "{c}");
        }
        for c in [
            "5NN", "599", "73", "TU", "CQ", "QRP", "W1", "R2D2", "1ABC", "W1ABCDE", "ABCD1EF",
            "w1aw", "W1A*", "",
        ] {
            assert!(!is_call(c.as_bytes()), "{c}");
        }
    }

    #[test]
    fn portable_parts() {
        assert_eq!(base_call(b"W1AW/P"), Some(0..4));
        assert_eq!(base_call(b"VE3/W1ABC"), Some(4..9));
        assert_eq!(base_call(b"W1AW/QRP"), Some(0..4));
        assert_eq!(base_call(b"/"), None);
        assert_eq!(base_call(b"QRP/P"), None);
    }

    fn run(text: &str) -> Vec<String> {
        let mut w = Words::new();
        let mut out = Vec::new();
        let mut keep = |s: Option<Sighting>| {
            if let Some(s) = s {
                out.push(String::from_utf8(s.bytes().to_vec()).unwrap_or_default());
            }
        };
        for word in text.split(' ') {
            for c in word.chars() {
                let mut b = [0u8; 4];
                keep(w.feed(c.encode_utf8(&mut b)));
            }
            keep(w.feed(" "));
        }
        for s in w.flush() {
            keep(s);
        }
        out
    }

    #[test]
    fn calls_in_context_counted_once_per_word() {
        assert_eq!(run("CQ CQ DE W1ABC W1ABC K"), ["W1ABC", "W1ABC"]);
        assert_eq!(run("CQ TEST K1XX"), ["K1XX"]);
        assert_eq!(run("TU W2AA"), Vec::<String>::new());
        assert_eq!(run("QRZ? DE N0CALL"), ["N0CALL"]);
        assert_eq!(run("DE W1ABX K"), ["W1ABX"]); // one copy, one sighting
        assert_eq!(run("UR 5NN TU"), Vec::<String>::new());
        assert_eq!(run("VK2XYZ +"), ["VK2XYZ"]);
        assert_eq!(run("DE W1AW/P W1AW/P ("), ["W1AW", "W1AW"]);
        // A call with no context word is not taken.
        assert_eq!(run("NAME BOB W1ABC QTH"), Vec::<String>::new());
        assert_eq!(run("DE W1A*C"), Vec::<String>::new());
        assert_eq!(run("DE ABCDEFGHIJKLMNOP"), Vec::<String>::new());
    }
}
