//! The TCP framing: a mark, the length (16 bits, low byte first), the frame.
//! `<` from us to the board, `>` from the board to us.

use crate::FRAME_MAX;

const TO_BOARD: u8 = b'<';
const FROM_BOARD: u8 = b'>';
pub const HEAD: usize = 3;

/// A frame for the board, built in place.
#[derive(Clone, Copy, Debug)]
pub struct Out {
    b: [u8; HEAD + FRAME_MAX],
    n: usize,
}

impl Default for Out {
    fn default() -> Out {
        Out::new()
    }
}

impl Out {
    pub const fn new() -> Out {
        Out {
            b: [0; HEAD + FRAME_MAX],
            n: 0,
        }
    }

    /// The frame made of @parts; false (and nothing to send) if it is too long.
    pub fn set(&mut self, parts: &[&[u8]]) -> bool {
        let len: usize = parts.iter().map(|p| p.len()).sum();
        self.n = 0;
        if len == 0 || len > FRAME_MAX {
            return false;
        }
        self.b[..HEAD].copy_from_slice(&[TO_BOARD, len as u8, (len >> 8) as u8]);
        let mut at = HEAD;
        for p in parts {
            self.b[at..at + p.len()].copy_from_slice(p);
            at += p.len();
        }
        self.n = at;
        true
    }

    /// The bytes for the socket.
    pub fn bytes(&self) -> &[u8] {
        &self.b[..self.n]
    }
}

/// The board's stream back into frames, however TCP cut it.
#[derive(Clone, Copy, Debug)]
pub struct Reader {
    b: [u8; HEAD + FRAME_MAX],
    n: usize,
    /// A length no board sends: the stream is not MeshCore's.
    pub bad: bool,
}

impl Default for Reader {
    fn default() -> Reader {
        Reader::new()
    }
}

impl Reader {
    pub const fn new() -> Reader {
        Reader {
            b: [0; HEAD + FRAME_MAX],
            n: 0,
            bad: false,
        }
    }

    /// The next byte; true: [`Reader::frame`] is whole (until the next byte).
    pub fn push(&mut self, c: u8) -> bool {
        if self.bad {
            return false;
        }
        if self.n >= HEAD && self.n == HEAD + self.len() {
            self.n = 0;
        }
        self.b[self.n] = c;
        self.n += 1;
        if self.b[0] != FROM_BOARD || (self.n == HEAD && !(1..=FRAME_MAX).contains(&self.len())) {
            self.bad = true;
            return false;
        }
        self.n >= HEAD && self.n == HEAD + self.len()
    }

    fn len(&self) -> usize {
        usize::from(self.b[1]) | usize::from(self.b[2]) << 8
    }

    pub fn frame(&self) -> &[u8] {
        self.b.get(HEAD..self.n).unwrap_or(&[])
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn out_and_back() {
        let mut o = Out::new();
        assert!(o.set(&[&[1], &[2, 3]]));
        assert_eq!(o.bytes(), [b'<', 3, 0, 1, 2, 3]);
        assert!(!o.set(&[]) && o.bytes().is_empty());
        assert!(o.set(&[&[7; FRAME_MAX]]) && !o.set(&[&[7; FRAME_MAX], &[1]]));

        let mut r = Reader::new();
        let mut got = Vec::new();
        for c in [b'>', 2, 0, 9, 8, b'>', 1, 0, 7] {
            if r.push(c) {
                got.push(r.frame().to_vec());
            }
        }
        assert_eq!(got, [vec![9, 8], vec![7]]);
    }

    #[test]
    fn not_meshcore() {
        for s in [&b"HTTP"[..], &[b'>', 0, 0], &[b'>', 177, 0], &[b'>', 1, 1]] {
            let mut r = Reader::new();
            assert!(!s.iter().any(|&c| r.push(c)));
            assert!(r.bad && !r.push(b'>'));
        }
    }
}
