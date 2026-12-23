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
//!
//! Paragraphs: a sentence after a blank line or after a heading starts a
//! paragraph (so does a heading itself, and the first sentence of the
//! file). [`Book::paragraph`] tells whether the sentence last taken starts
//! one, and [`Book::back_paragraph`] skips back to a paragraph start.
//! [`Book::set_paused`] holds the next sentence back until playing goes
//! on. A place to resume ([`Mark`] plus its paragraph flag) can be saved as
//! [`MARK_BYTES`] bytes with a CRC ([`Mark::to_bytes`]). [`timing`] turns
//! the trainer's settings into the sidetone timing the book plays at.

use crate::chars::sendable;
use crate::settings::{f, Settings};
use crate::util::{crc32, Text};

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

/// Size of a saved [`Mark`].
pub const MARK_BYTES: usize = 20;
const MARK_MAGIC: [u8; 2] = *b"MB";
const MARK_VERSION: u8 = 1;

impl Mark {
    /// The mark as [`MARK_BYTES`] bytes: "MB", version, flags (bit 0: the
    /// sentence starts a paragraph), the start offset (8 bytes) and chapter
    /// (2 bytes) little-endian, two zero bytes and a CRC-32 of the first 16.
    pub fn to_bytes(&self, para: bool) -> [u8; MARK_BYTES] {
        let mut b = [0u8; MARK_BYTES];
        let crc = {
            let (body, _) = b.split_at_mut(16);
            if let Some(d) = body.get_mut(..4) {
                d.copy_from_slice(&[MARK_MAGIC[0], MARK_MAGIC[1], MARK_VERSION, u8::from(para)]);
            }
            if let Some(d) = body.get_mut(4..12) {
                d.copy_from_slice(&self.start.to_le_bytes());
            }
            if let Some(d) = body.get_mut(12..14) {
                d.copy_from_slice(&self.chapter.to_le_bytes());
            }
            crc32(body)
        };
        if let Some(d) = b.get_mut(16..) {
            d.copy_from_slice(&crc.to_le_bytes());
        }
        b
    }

    /// A mark saved by [`Mark::to_bytes`] and its paragraph flag. None for
    /// a short or damaged record, a newer version or unknown flags.
    pub fn from_bytes(data: &[u8]) -> Option<(Mark, bool)> {
        let b = data.get(..MARK_BYTES)?;
        let (body, tail) = b.split_at(16);
        if u32::from_le_bytes(tail.try_into().ok()?) != crc32(body) {
            return None;
        }
        let head = body.get(..4)?;
        let flags = *head.get(3)?;
        if head.get(..2)? != MARK_MAGIC || *head.get(2)? != MARK_VERSION || flags > 1 {
            return None;
        }
        if body.get(14..16)? != [0, 0] {
            return None;
        }
        let start = u64::from_le_bytes(body.get(4..12)?.try_into().ok()?);
        let chapter = u16::from_le_bytes(body.get(12..14)?.try_into().ok()?);
        Some((Mark { start, chapter }, flags == 1))
    }
}

/// Sidetone timing for the book, from the trainer's settings (the same
/// values the sidetone's `set_timing` takes, already in its ranges).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Timing {
    /// Overall speed, WPM.
    pub wpm: u16,
    /// Character speed, WPM: the Farnsworth speed when set, else `wpm`.
    pub char_wpm: u16,
    /// Weight, percent (50 is standard).
    pub weight: u16,
    /// Extra dits between characters and between words.
    pub extra_char_dits: u16,
    pub extra_word_dits: u16,
    pub pitch_hz: u16,
    /// Sidetone edge time, ms.
    pub rise_ms: u16,
    /// 0..=10.
    pub volume: u16,
}

/// The timing the book plays at: speed, character speed (Farnsworth when
/// set; it is never below the speed), weight, extra spacing, pitch, edge
/// time and volume from the trainer's settings.
pub fn timing(s: &Settings) -> Timing {
    let wpm = s.get(f::WPM);
    let cw = s.get(f::CHAR_WPM);
    Timing {
        wpm,
        char_wpm: if cw == 0 { wpm } else { cw.max(wpm) },
        weight: s.get(f::WEIGHT),
        extra_char_dits: s.get(f::EXTRA_CHAR_GAP),
        extra_word_dits: s.get(f::EXTRA_WORD_GAP),
        pitch_hz: s.get(f::PITCH_HZ),
        rise_ms: s.get(f::TONE_RISE_MS),
        volume: s.get(f::VOLUME),
    }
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
    /// The ready sentence starts a paragraph.
    ready_para: bool,
    /// The sentence being collected starts a paragraph.
    cur_para: bool,
    /// The next sentence to start begins a paragraph.
    para_pending: bool,
    /// The sentence last taken starts a paragraph.
    last_para: bool,
    paused: bool,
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
    hist_para: [bool; HISTORY],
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
            ready_para: false,
            cur_para: false,
            para_pending: true,
            last_para: false,
            paused: false,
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
            history: [Mark {
                start: 0,
                chapter: 0,
            }; HISTORY],
            hist_para: [false; HISTORY],
            hist_len: 0,
            resumed_at: None,
        }
    }

    /// Start (or resume) at byte `start` of the file, in chapter `chapter`:
    /// the caller then pushes the file from that offset. A resume point is
    /// always a sentence start, so it begins cleanly. The first sentence
    /// counts as a paragraph start only at offset 0 (or when it is a
    /// heading); use [`Book::start_at_para`] with a saved flag otherwise.
    pub fn start_at(&mut self, start: u64, chapter: u16) {
        self.start_at_para(start, chapter, start == 0);
    }

    /// [`Book::start_at`] saying whether the sentence there starts a
    /// paragraph (as saved with the mark). Pause and history are kept.
    pub fn start_at_para(&mut self, start: u64, chapter: u16, para: bool) {
        let hist = (self.history, self.hist_para, self.hist_len, self.paused);
        *self = Book::new();
        self.pos = start;
        self.chapter = chapter;
        self.para_pending = para;
        (self.history, self.hist_para, self.hist_len, self.paused) = hist;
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

    /// The sentence that is ready, if any (None while paused: it waits).
    pub fn take(&mut self) -> Option<Sentence> {
        if self.paused {
            return None;
        }
        let s = self.ready.take()?;
        self.last_para = self.ready_para;
        if self.hist_len == HISTORY {
            self.history.copy_within(1.., 0);
            self.hist_para.copy_within(1.., 0);
            self.hist_len -= 1;
        }
        if let (Some(h), Some(p)) = (
            self.history.get_mut(self.hist_len),
            self.hist_para.get_mut(self.hist_len),
        ) {
            *h = Mark {
                start: s.start,
                chapter: s.chapter,
            };
            *p = self.last_para;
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

    /// Pause (true) or go on (false). While paused, [`Book::take`] gives
    /// nothing and pushing stops at the next sentence; the place, history
    /// and skipping back work as usual.
    pub fn set_paused(&mut self, paused: bool) {
        self.paused = paused;
    }

    pub fn paused(&self) -> bool {
        self.paused
    }

    /// The sentence last taken starts a paragraph.
    pub fn paragraph(&self) -> bool {
        self.last_para
    }

    /// Where to resume to play the last taken sentence again, with its
    /// paragraph flag: the place to save when playing stops.
    pub fn current(&self) -> Option<(Mark, bool)> {
        let i = self.hist_len.checked_sub(1)?;
        Some((*self.history.get(i)?, *self.hist_para.get(i)?))
    }

    /// Skip back a paragraph: inside a paragraph (the last taken sentence
    /// does not start one), to the start of that paragraph; at a
    /// paragraph's first sentence, to the start of the previous paragraph.
    /// Returns the mark and its paragraph flag (resume with
    /// [`Book::start_at_para`]). When that start is further back than the
    /// [`HISTORY`] sentences remembered, the oldest remembered sentence is
    /// given instead; None only when nothing has been taken.
    pub fn back_paragraph(&self) -> Option<(Mark, bool)> {
        let last = self.hist_len.checked_sub(1)?;
        let from_para = *self.hist_para.get(last)?;
        // Inside: look from this sentence back; at a start: from the one
        // before it.
        let search_end = if from_para { last } else { last + 1 };
        let found = (0..search_end)
            .rev()
            .find(|&i| self.hist_para.get(i).copied().unwrap_or(false));
        let i = found.unwrap_or(0);
        Some((*self.history.get(i)?, *self.hist_para.get(i)?))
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
        self.para_pending = true;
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
            if self.heading_line || self.newlines >= 2 {
                self.para_pending = true;
            }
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
            self.cur_para = self.para_pending || self.cur_heading;
            self.para_pending = false;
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
                self.cur_para = false;
            }
            _ => {
                // One word longer than a sentence: cut it.
                self.end_sentence();
                self.cur_start = at;
                self.cur_para = false;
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
        self.ready_para = self.cur_para;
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
        Chapters {
            starts: [Mark {
                start: 0,
                chapter: 0,
            }; Self::MAX],
            n: 0,
        }
    }

    /// Forget every chapter.
    pub fn clear(&mut self) {
        self.n = 0;
    }

    /// Note a sentence; headings are remembered (up to [`Chapters::MAX`]).
    pub fn note(&mut self, s: &Sentence) {
        if s.heading {
            if let Some(m) = self.starts.get_mut(self.n) {
                *m = Mark {
                    start: s.start,
                    chapter: s.chapter,
                };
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
        self.starts
            .get(..self.n)?
            .iter()
            .find(|m| m.chapter == chapter)
            .copied()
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
        let m = Mark {
            start: all[3].start,
            chapter: all[3].chapter,
        };
        let mut r = Book::new();
        r.start_at(m.start, m.chapter);
        let rest = read(&TEXT.as_bytes()[m.start as usize..], 7, &mut r);
        assert_eq!(rest, all[3..]);
        // Resuming right at a heading keeps its chapter number.
        for k in [0usize, 1, 5, 6, 7] {
            let m = Mark {
                start: all[k].start,
                chapter: all[k].chapter,
            };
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
        assert_eq!(
            b.back(0),
            Some(Mark {
                start: all[7].start,
                chapter: 2
            })
        );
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
            assert!(
                words[s.start as usize..].starts_with(s.text.as_str().split(' ').next().unwrap())
            );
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

    /// Read a text and give each sentence with its paragraph flag.
    fn read_para(text: &[u8], chunk: usize, book: &mut Book) -> Vec<(String, bool)> {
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
                    out.push((s.text.as_str().to_string(), book.paragraph()));
                }
            }
        }
        book.finish();
        while let Some(s) = book.take() {
            out.push((s.text.as_str().to_string(), book.paragraph()));
            book.finish();
        }
        out
    }

    const PARAS: &str =
        "Title\n\nOne a. One b.\nOne c.\n\n  Two a. Two b.\r\n\r\nCHAPTER 2\nThree a. Three b.\n";

    #[test]
    fn paragraph_starts_are_marked() {
        let mut b = Book::new();
        let v = read_para(PARAS.as_bytes(), 4096, &mut b);
        let want = [
            ("TITLE", true),
            ("ONE A.", true),
            ("ONE B.", false),
            ("ONE C.", false),
            ("TWO A.", true),
            ("TWO B.", false),
            ("CHAPTER 2", true),
            ("THREE A.", true),
            ("THREE B.", false),
        ];
        let got: Vec<(&str, bool)> = v.iter().map(|(t, p)| (t.as_str(), *p)).collect();
        assert_eq!(got, want);
        for chunk in 1..12 {
            let mut c = Book::new();
            assert_eq!(
                read_para(PARAS.as_bytes(), chunk, &mut c),
                v,
                "chunk {chunk}"
            );
        }
        // The old tests' sentences are unchanged by paragraph tracking.
        let mut d = Book::new();
        let texts: Vec<String> = read_para(TEXT.as_bytes(), 9, &mut d)
            .into_iter()
            .map(|x| x.0)
            .collect();
        assert_eq!(texts.len(), 8);
    }

    #[test]
    fn skip_back_a_paragraph() {
        let mut b = Book::new();
        let all = read(PARAS.as_bytes(), 4096, &mut Book::new());
        // Take sentences one at a time and check back_paragraph at each.
        let mut v = Vec::new();
        let mut at = 0;
        let text = PARAS.as_bytes();
        let check = |b: &Book, v: &[Sentence]| {
            let last = v.len() - 1;
            let paras = [true, true, false, false, true, false, true, true, false];
            let (m, p) = b.back_paragraph().unwrap();
            let target = if paras[last] {
                (0..last).rev().find(|&i| paras[i]).unwrap_or(0)
            } else {
                (0..=last).rev().find(|&i| paras[i]).unwrap()
            };
            assert_eq!(m.start, all[target].start, "after sentence {last}");
            assert_eq!(m.chapter, all[target].chapter);
            assert!(p);
        };
        assert_eq!(b.back_paragraph(), None);
        while at < text.len() {
            let n = b.push(&text[at..]);
            at += n;
            if let Some(s) = b.take() {
                v.push(s);
                check(&b, &v);
            }
        }
        b.finish();
        if let Some(s) = b.take() {
            v.push(s);
            check(&b, &v);
        }
        assert_eq!(v, all);
        // Resuming at a paragraph start with its flag replays from there
        // with the same flags.
        let (m, p) = b.back_paragraph().unwrap();
        let mut r = Book::new();
        r.start_at_para(m.start, m.chapter, p);
        let rest = read_para(&text[m.start as usize..], 3, &mut r);
        let whole = read_para(text, 3, &mut Book::new());
        let k = all.iter().position(|s| s.start == m.start).unwrap();
        assert_eq!(rest, whole[k..]);
        // Further back than remembered: the oldest remembered sentence.
        let long: String = "Word word word. ".repeat(40);
        let mut l = Book::new();
        let v = read(long.as_bytes(), 50, &mut l);
        assert_eq!(l.back_paragraph().unwrap().0, l.back(HISTORY - 1).unwrap());
        assert!(v.len() > HISTORY);
    }

    #[test]
    fn pause_holds_the_next_sentence() {
        let mut b = Book::new();
        let text = b"One. Two. Three.";
        let n = b.push(text);
        assert_eq!(b.take().unwrap().text.as_str(), "ONE.");
        b.set_paused(true);
        assert!(b.paused());
        let n2 = b.push(&text[n..]);
        assert!(b.take().is_none(), "paused: nothing given");
        assert_eq!(b.push(&text[n + n2..]), 0, "it waits with a sentence ready");
        assert_eq!(b.back(0).unwrap().start, 0, "the place is kept");
        b.set_paused(false);
        assert_eq!(b.take().unwrap().text.as_str(), "TWO.");
        // A pause survives a resume.
        b.set_paused(true);
        b.start_at(5, 0);
        assert!(b.paused());
    }

    #[test]
    fn mark_bytes_round_trip_and_refuse_damage() {
        for (m, p) in [
            (
                Mark {
                    start: 0,
                    chapter: 0,
                },
                true,
            ),
            (
                Mark {
                    start: 123_456_789_012,
                    chapter: 77,
                },
                false,
            ),
            (
                Mark {
                    start: u64::MAX,
                    chapter: u16::MAX,
                },
                true,
            ),
        ] {
            let b = m.to_bytes(p);
            assert_eq!(Mark::from_bytes(&b), Some((m, p)));
            for i in 0..MARK_BYTES {
                for bit in 0..8 {
                    let mut d = b;
                    d[i] ^= 1 << bit;
                    assert_eq!(Mark::from_bytes(&d), None, "byte {i} bit {bit}");
                }
            }
            for n in 0..MARK_BYTES {
                assert_eq!(Mark::from_bytes(&b[..n]), None);
            }
        }
        let reseal = |mut d: [u8; MARK_BYTES]| {
            let c = crc32(&d[..16]);
            d[16..].copy_from_slice(&c.to_le_bytes());
            d
        };
        let b = Mark {
            start: 9,
            chapter: 1,
        }
        .to_bytes(false);
        let mut newer = b;
        newer[2] = MARK_VERSION + 1;
        assert_eq!(Mark::from_bytes(&reseal(newer)), None);
        let mut flags = b;
        flags[3] = 2;
        assert_eq!(Mark::from_bytes(&reseal(flags)), None);
        assert!(Mark::from_bytes(&reseal(b)).is_some());
        // The current place of a book round-trips into a resume.
        let mut bk = Book::new();
        let all = read(PARAS.as_bytes(), 8, &mut bk);
        let (m, p) = bk.current().unwrap();
        assert_eq!(m.start, all.last().unwrap().start);
        assert_eq!(Mark::from_bytes(&m.to_bytes(p)), Some((m, p)));
    }

    #[test]
    fn timing_follows_the_settings_and_fits_the_sidetone() {
        let mut s = Settings::new();
        let t = timing(&s);
        assert_eq!(
            (t.wpm, t.char_wpm),
            (s.get(f::WPM), s.get(f::WPM)),
            "Farnsworth off"
        );
        s.set(f::WPM, 12).unwrap();
        s.set(f::CHAR_WPM, 25).unwrap();
        s.set(f::EXTRA_WORD_GAP, 7).unwrap();
        s.set(f::WEIGHT, 60).unwrap();
        let t2 = timing(&s);
        assert_eq!(
            (t2.wpm, t2.char_wpm, t2.extra_word_dits, t2.weight),
            (12, 25, 7, 60)
        );
        assert_eq!(t2.pitch_hz, s.get(f::PITCH_HZ));
        // Every allowed setting gives values the sidetone accepts.
        let mut tone = cw::sidetone::Sidetone::new(8000, 600, 20, 1000).unwrap();
        let mut r = crate::util::Rng::new(4);
        for _ in 0..500 {
            let mut s = Settings::new();
            let wpm = r.range(5, 60) as u16;
            s.set(f::WPM, wpm).unwrap();
            let cwpm = if r.below(2) == 0 {
                0
            } else {
                r.range(wpm as u32, 60) as u16
            };
            s.set(f::CHAR_WPM, cwpm).unwrap();
            s.set(f::WEIGHT, r.range(25, 75) as u16).unwrap();
            s.set(f::EXTRA_CHAR_GAP, r.range(0, 42) as u16).unwrap();
            s.set(f::EXTRA_WORD_GAP, r.range(0, 98) as u16).unwrap();
            let t = timing(&s);
            assert!(t.char_wpm >= t.wpm);
            assert!(tone.set_timing(
                t.wpm as u32,
                t.char_wpm as u32,
                t.weight as u32,
                t.extra_char_dits as u32,
                t.extra_word_dits as u32
            ));
        }
    }
}
