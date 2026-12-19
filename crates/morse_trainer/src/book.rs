//! Morse audiobook: a plain-text book (.TXT, UTF-8 or ASCII) streamed from
//! the card in pieces of any size, given back one sentence at a time with
//! its chapter and its byte offset in the file, so playing can stop and
//! resume at a sentence, skip back, or jump to a chapter.
//!
//! Sentences end at `.`, `?` or `!` followed by white space (closing quotes
//! and brackets go with the sentence), at a blank line, at the end of a
//! heading line, or at [`MAX_SENTENCE`] characters (split at the last
//! space). A line starting with "CHAPTER" (any case), `#`, or a form feed
//! starts a new chapter. Letters are given in upper case; curly quotes,
//! dashes and the ellipsis become `'` `"` `-` `...`; any other character
//! Morse cannot send is skipped. PDF and EPUB are not read here: they are
//! turned into text on the PC side first.

use crate::chars::sendable;
use crate::util::Text;

/// Longest sentence given out, bytes.
pub const MAX_SENTENCE: usize = 200;
/// Sentence starts remembered for skipping back.
pub const HISTORY: usize = 16;

/// A sentence to play.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Sentence {
    pub text: Text<{ MAX_SENTENCE + 8 }>,
    /// 0 before the first heading.
    pub chapter: u16,
    /// Byte offset in the file of its first character.
    pub start: u64,
    /// This is a chapter heading.
    pub heading: bool,
}

/// Where to resume: a sentence's start and chapter.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Mark {
    pub start: u64,
    pub chapter: u16,
}

const PREFIX: usize = 7; // "CHAPTER"

pub struct Book {
    pos: u64,
    chapter: u16,
    cur: Text<{ MAX_SENTENCE + 8 }>,
    cur_start: u64,
    cur_heading: bool,
    /// Offset and length of `cur` at its last space (for a long split).
    last_space: Option<(u64, usize)>,
    ready: Option<Sentence>,
    /// Bytes at the start of a line held until we know if it is a heading.
    held: [u8; PREFIX],
    held_len: usize,
    held_start: u64,
    at_line_start: bool,
    /// Inside a heading line.
    heading_line: bool,
    space: bool,
    newlines: u8,
    end_punct: bool,
    utf: [u8; 4],
    utf_len: usize,
    utf_need: usize,
    utf_at: u64,
    history: [Mark; HISTORY],
    hist_len: usize,
    /// Resumed at this offset: a heading found right there is already
    /// counted in the chapter given.
    resumed_at: Option<u64>,
}

impl Default for Book {
    fn default() -> Self {
        Self::new()
    }
}

impl Book {
    pub const fn new() -> Self {
        Book {
            pos: 0,
            chapter: 0,
            cur: Text::new(),
            cur_start: 0,
            cur_heading: false,
            last_space: None,
            ready: None,
            held: [0; PREFIX],
            held_len: 0,
            held_start: 0,
            at_line_start: true,
            heading_line: false,
            space: false,
            newlines: 0,
            end_punct: false,
            utf: [0; 4],
            utf_len: 0,
            utf_need: 0,
            utf_at: 0,
            history: [Mark { start: 0, chapter: 0 }; HISTORY],
            hist_len: 0,
            resumed_at: None,
        }
    }

    /// Start (or resume) at byte `start` of the file, in chapter `chapter`:
    /// the caller then pushes the file from that offset. A resume point is
    /// always a sentence start, so it begins cleanly.
    pub fn start_at(&mut self, start: u64, chapter: u16) {
        let hist = (self.history, self.hist_len);
        *self = Book::new();
        self.pos = start;
        self.chapter = chapter;
        (self.history, self.hist_len) = hist;
        // A mark at a heading already counts that chapter; chapter 0
        // means a fresh start, where a heading right there is new.
        self.resumed_at = (chapter > 0).then_some(start);
    }

    /// Bytes pushed so far, as an offset in the file.
    pub fn position(&self) -> u64 {
        self.pos
    }

    /// Feed the next bytes of the file. Returns how many were used: it stops
    /// as soon as a sentence is ready ([`Book::take`]); push the rest after.
    pub fn push(&mut self, data: &[u8]) -> usize {
        let mut used = 0;
        for &b in data {
            if self.ready.is_some() {
                break;
            }
            let at = self.pos;
            self.pos += 1;
            used += 1;
            self.byte(b, at);
        }
        used
    }

    /// The end of the file: give out what is left.
    pub fn finish(&mut self) {
        if self.held_len > 0 {
            self.release_held();
        }
        if self.ready.is_none() {
            self.end_sentence();
        }
    }

    /// The sentence that is ready, if any.
    pub fn take(&mut self) -> Option<Sentence> {
        let s = self.ready.take()?;
        if self.hist_len == HISTORY {
            self.history.copy_within(1.., 0);
            self.hist_len -= 1;
        }
        if let Some(h) = self.history.get_mut(self.hist_len) {
            *h = Mark { start: s.start, chapter: s.chapter };
            self.hist_len += 1;
        }
        // Text held back while the sentence waited is handled now.
        if self.held_len > 0 && !self.at_line_start {
            self.release_held();
        }
        Some(s)
    }

    /// Where to resume to play the sentence `n` back from the last one
    /// taken (0 = that one again), or None when not remembered.
    pub fn back(&self, n: usize) -> Option<Mark> {
        self.hist_len
            .checked_sub(n + 1)
            .and_then(|i| self.history.get(i).copied())
    }

    fn byte(&mut self, b: u8, at: u64) {
        // UTF-8 sequences: collect, then map.
        if self.utf_need > 0 {
            if b & 0xC0 == 0x80 {
                if let Some(s) = self.utf.get_mut(self.utf_len) {
                    *s = b;
                    self.utf_len += 1;
                }
                if self.utf_len == self.utf_need {
                    self.utf_need = 0;
                    let at = self.utf_at;
                    self.unicode(at);
                }
                return;
            }
            self.utf_need = 0; // broken sequence: drop it
        }
        if b >= 0x80 {
            self.utf_need = match b {
                0xC0..=0xDF => 2,
                0xE0..=0xEF => 3,
                0xF0..=0xF7 => 4,
                _ => 0,
            };
            self.utf[0] = b;
            self.utf_len = 1;
            self.utf_at = at;
            return;
        }
        if self.at_line_start {
            self.line_start_byte(b, at);
            return;
        }
        self.ascii(b, at);
    }

    fn unicode(&mut self, at: u64) {
        let u = &self.utf;
        let cp = match self.utf_len {
            2 => (u[0] as u32 & 0x1F) << 6 | (u[1] as u32 & 0x3F),
            3 => (u[0] as u32 & 0x0F) << 12 | (u[1] as u32 & 0x3F) << 6 | (u[2] as u32 & 0x3F),
            _ => 0,
        };
        let s = match cp {
            0x2018 | 0x2019 | 0x00B4 => "'",
            0x201C | 0x201D | 0x00AB | 0x00BB => "\"",
            0x2010..=0x2015 => "-",
            0x2026 => "...",
            0x00A0 => " ",
            _ => "",
        };
        if self.at_line_start && !s.is_empty() {
            // Not a heading start: let the held bytes through first.
            self.release_held();
            self.at_line_start = false;
        }
        for c in s.bytes() {
            self.ascii(c, at);
        }
        // An ellipsis trails off; it does not end the sentence.
        if cp == 0x2026 {
            self.end_punct = false;
        }
    }

    fn line_start_byte(&mut self, b: u8, at: u64) {
        if self.held_len == 0 {
            match b {
                b' ' | b'\t' | b'\r' => return, // indentation
                b'\n' => {
                    self.ascii(b, at);
                    return;
                }
                0x0C | b'#' => {
                    self.begin_heading(at);
                    self.at_line_start = false;
                    return;
                }
                _ => self.held_start = at,
            }
        }
        if let Some(s) = self.held.get_mut(self.held_len) {
            *s = b;
            self.held_len += 1;
        }
        let word = b"CHAPTER";
        let so_far = self.held.get(..self.held_len).unwrap_or(&[]);
        let matches = so_far
            .iter()
            .zip(word.iter())
            .all(|(x, y)| x.to_ascii_uppercase() == *y);
        if !matches {
            self.at_line_start = false;
            self.release_held();
        } else if self.held_len == PREFIX {
            self.at_line_start = false;
            self.begin_heading(self.held_start);
            self.release_held();
        }
    }

    fn release_held(&mut self) {
        let n = self.held_len;
        let held = self.held;
        let start = self.held_start;
        self.held_len = 0;
        for (k, &c) in held.iter().take(n).enumerate() {
            self.ascii(c, start + k as u64);
        }
    }

    fn begin_heading(&mut self, at: u64) {
        self.end_sentence();
        if self.resumed_at != Some(at) {
            self.chapter = self.chapter.saturating_add(1);
        }
        self.heading_line = true;
        self.cur_heading = true;
    }

    fn ascii(&mut self, b: u8, at: u64) {
        if b == b'\n' {
            self.newlines = self.newlines.saturating_add(1);
            self.at_line_start = true;
            self.space = !self.cur.is_empty();
            if self.heading_line || self.newlines >= 2 || self.end_punct {
                self.heading_line = false;
                self.end_sentence();
            }
            return;
        }
        if b.is_ascii_whitespace() || b == 0x0C {
            self.space = !self.cur.is_empty();
            if self.end_punct {
                self.end_sentence();
            }
            return;
        }
        self.newlines = 0;
        if !sendable(b) {
            return;
        }
        let c = b.to_ascii_uppercase();
        // A closing quote or bracket right after the end of a sentence
        // belongs to it.
        let closer = matches!(c, b'"' | b'\'' | b')');
        if self.end_punct && !closer {
            self.end_punct = false;
        }
        if self.cur.is_empty() {
            self.cur_start = at;
            self.space = false;
        }
        if self.space {
            if self.cur.len() + 2 > MAX_SENTENCE {
                self.split_long(at);
            }
            if !self.cur.is_empty() {
                self.last_space = Some((at, self.cur.len()));
                self.cur.push(b' ');
            } else {
                self.cur_start = at;
            }
            self.space = false;
        }
        if self.cur.len() >= MAX_SENTENCE {
            self.split_long(at);
            if self.cur.is_empty() {
                self.cur_start = at;
            }
        }
        self.cur.push(c);
        if matches!(c, b'.' | b'?' | b'!') {
            self.end_punct = true;
        }
    }

    /// The sentence is too long: give out up to its last space and keep the
    /// rest for the next one.
    fn split_long(&mut self, at: u64) {
        match self.last_space {
            Some((off, len)) if len > 0 => {
                let mut rest = Text::<{ MAX_SENTENCE + 8 }>::new();
                for &c in self.cur.as_bytes().get(len + 1..).unwrap_or(&[]) {
                    rest.push(c);
                }
                self.cur.truncate(len);
                self.end_sentence();
                self.cur = rest;
                self.cur_start = off;
            }
            _ => {
                // One word longer than a sentence: cut it.
                self.end_sentence();
                self.cur_start = at;
            }
        }
    }

    fn end_sentence(&mut self) {
        self.end_punct = false;
        self.last_space = None;
        if self.cur.is_empty() {
            return;
        }
        self.ready = Some(Sentence {
            text: self.cur,
            chapter: self.chapter,
            start: self.cur_start,
            heading: self.cur_heading,
        });
        self.cur.clear();
        self.cur_heading = false;
    }
}

/// Chapter starts found while reading a book once through, for "go to
/// chapter n".
#[derive(Clone, Copy, Debug)]
pub struct Chapters {
    starts: [Mark; Chapters::MAX],
    n: usize,
}

impl Default for Chapters {
    fn default() -> Self {
        Self::new()
    }
}

impl Chapters {
    pub const MAX: usize = 128;

    pub const fn new() -> Self {
        Chapters { starts: [Mark { start: 0, chapter: 0 }; Self::MAX], n: 0 }
    }

    /// Forget every chapter.
    pub fn clear(&mut self) {
        self.n = 0;
    }

    /// Note a sentence; headings are remembered (up to [`Chapters::MAX`]).
    pub fn note(&mut self, s: &Sentence) {
        if s.heading {
            if let Some(m) = self.starts.get_mut(self.n) {
                *m = Mark { start: s.start, chapter: s.chapter };
                self.n += 1;
            }
        }
    }

    pub fn len(&self) -> usize {
        self.n
    }

    pub fn is_empty(&self) -> bool {
        self.n == 0
    }

    /// Where chapter number `chapter` starts.
    pub fn find(&self, chapter: u16) -> Option<Mark> {
        self.starts.get(..self.n)?.iter().find(|m| m.chapter == chapter).copied()
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// Read a whole text, pushed `chunk` bytes at a time.
    fn read(text: &[u8], chunk: usize, book: &mut Book) -> Vec<Sentence> {
        let mut out = Vec::new();
        let mut at = 0;
        while at < text.len() {
            let end = (at + chunk).min(text.len());
            let mut piece = &text[at..end];
            while !piece.is_empty() {
                let n = book.push(piece);
                piece = &piece[n..];
                at += n;
                if let Some(s) = book.take() {
                    out.push(s);
                }
            }
        }
        book.finish();
        while let Some(s) = book.take() {
            out.push(s);
            book.finish();
        }
        out
    }

    const TEXT: &str = "A Tale\n\nCHAPTER 1\nIt was a calm night.  The sea was flat!\n\
Was it?  \u{201C}Yes,\u{201D} she said \u{2014} quietly; then left.\n\n\
Chapter 2\nThe end\u{2026} of #it.\n";

    #[test]
    fn sentences_chapters_and_mapping() {
        let mut b = Book::new();
        let v = read(TEXT.as_bytes(), 4096, &mut b);
        let texts: Vec<&str> = v.iter().map(|s| s.text.as_str()).collect();
        assert_eq!(
            texts,
            [
                "A TALE",
                "CHAPTER 1",
                "IT WAS A CALM NIGHT.",
                "THE SEA WAS FLAT!",
                "WAS IT?",
                "\"YES,\" SHE SAID - QUIETLY THEN LEFT.",
                "CHAPTER 2",
                "THE END... OF IT.",
            ]
        );
        let chapters: Vec<u16> = v.iter().map(|s| s.chapter).collect();
        assert_eq!(chapters, [0, 1, 1, 1, 1, 1, 2, 2]);
        assert!(v[1].heading && v[6].heading && !v[2].heading);
        // Each start offset points at the sentence's first character.
        for s in &v {
            let first = TEXT.as_bytes()[s.start as usize].to_ascii_uppercase();
            let want = s.text.as_bytes()[0];
            // A curly quote at the start maps to '"'.
            assert!(first == want || (want == b'"' && first == 0xE2), "{s:?}");
        }
    }

    #[test]
    fn any_chunk_size_gives_the_same_result() {
        let mut b = Book::new();
        let whole = read(TEXT.as_bytes(), 4096, &mut b);
        for chunk in 1..20 {
            let mut b = Book::new();
            assert_eq!(read(TEXT.as_bytes(), chunk, &mut b), whole, "chunk {chunk}");
        }
    }

    #[test]
    fn resume_and_skip_back() {
        let mut b = Book::new();
        let all = read(TEXT.as_bytes(), 64, &mut b);
        // Resume at the 4th sentence: the rest come out the same.
        let m = Mark { start: all[3].start, chapter: all[3].chapter };
        let mut r = Book::new();
        r.start_at(m.start, m.chapter);
        let rest = read(&TEXT.as_bytes()[m.start as usize..], 7, &mut r);
        assert_eq!(rest, all[3..]);
        // Resuming right at a heading keeps its chapter number.
        for k in [0usize, 1, 5, 6, 7] {
            let m = Mark { start: all[k].start, chapter: all[k].chapter };
            let mut r = Book::new();
            r.start_at(m.start, m.chapter);
            let rest = read(&TEXT.as_bytes()[m.start as usize..], 5, &mut r);
            assert_eq!(rest, all[k..], "from sentence {k}");
        }
        // A fresh start at offset 0 of a book that opens with a heading.
        let mut f = Book::new();
        f.start_at(0, 0);
        let v = read(b"CHAPTER ONE\nHi.", 3, &mut f);
        assert_eq!((v[0].chapter, v[0].heading, v[1].chapter), (1, true, 1));
        // Back: the last taken, then the one before.
        assert_eq!(b.back(0), Some(Mark { start: all[7].start, chapter: 2 }));
        assert_eq!(b.back(1).unwrap().start, all[6].start);
        assert_eq!(b.back(100), None);
        // Chapter list.
        let mut ch = Chapters::new();
        all.iter().for_each(|s| ch.note(s));
        assert_eq!(ch.len(), 2);
        assert_eq!(ch.find(2).unwrap().start, all[6].start);
        assert_eq!(ch.find(3), None);
    }

    #[test]
    fn long_sentences_split_at_a_space() {
        let words: String = (0..120).map(|i| format!("WORD{i} ")).collect();
        let mut b = Book::new();
        let v = read(words.as_bytes(), 33, &mut b);
        assert!(v.len() > 1);
        let joined: Vec<&str> = v.iter().flat_map(|s| s.text.as_str().split(' ')).collect();
        let want: Vec<String> = (0..120).map(|i| format!("WORD{i}")).collect();
        assert_eq!(joined, want);
        for s in &v {
            assert!(s.text.len() <= MAX_SENTENCE);
            assert!(words[s.start as usize..].starts_with(s.text.as_str().split(' ').next().unwrap()));
        }
        // One huge word is cut, not lost or a panic.
        let huge = "X".repeat(500);
        let mut b = Book::new();
        let v = read(huge.as_bytes(), 50, &mut b);
        assert_eq!(v.iter().map(|s| s.text.len()).sum::<usize>(), 500);
    }

    #[test]
    fn random_bytes_never_panic() {
        let mut r = crate::util::Rng::new(1);
        for _ in 0..300 {
            let n = r.below(3000) as usize;
            let data: Vec<u8> = (0..n).map(|_| r.next_u32() as u8).collect();
            let mut b = Book::new();
            for s in read(&data, 1 + r.below(100) as usize, &mut b) {
                assert!(s.text.len() <= MAX_SENTENCE);
                assert!(s.text.as_bytes().iter().all(|&c| c == b' ' || sendable(c)));
                assert!(s.start < n as u64);
            }
        }
    }
}
