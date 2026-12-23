//! A streaming reader for one HTTP/1.1 answer, fed in pieces of any size
//! (one byte at a time works): the status line, the headers this crate
//! needs, and the body with its framing undone (`Content-Length`,
//! `Transfer-Encoding: chunked`, or up to the close). No allocation; the
//! state is a few hundred bytes ([`Response`]); the body goes out through
//! a callback as it arrives and is never held here.
//!
//! Strict where it matters: folded header lines (obs-fold), a header name
//! with a space before the colon, control characters, two different
//! `Content-Length`s, `Content-Length` together with `Transfer-Encoding`,
//! any transfer or content coding other than `chunked` / `identity`, and
//! bad or huge chunk sizes are all refused. Lines may end in CRLF or a bare
//! LF (RFC 9112 lets a reader accept that); a lone CR is refused.

use crate::request;

/// The whole header section (status line included) may not be longer.
pub const MAX_HEAD: u32 = 16 * 1024;
/// The body as sent (before any reduction) may not be longer. The largest
/// answer the planner asks for (the NWS station list) is about 110 kB.
pub const MAX_BODY: u32 = 1024 * 1024;
/// A chunk's extensions and a trailer line together may not be longer.
pub const MAX_CHUNK_LINE: u32 = 1024;
/// Hex digits in one chunk size, leading zeros included.
pub const MAX_CHUNK_DIGITS: u8 = 16;
/// Interim (1xx) answers before the real one.
pub const MAX_INTERIM: u8 = 4;

/// What went wrong with the answer itself (not its contents).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// Not `HTTP/1.x NNN ...`, or a status outside 100..=599, or 101.
    BadStatus,
    /// A header line that is not `name: value` with legal characters.
    BadHeader,
    /// A header line continued on the next line (obs-fold).
    Folded,
    /// The header section is longer than [`MAX_HEAD`].
    HeadTooBig,
    /// A bad `Content-Length`, two that differ, or one next to
    /// `Transfer-Encoding`.
    BadLength,
    /// A transfer or content coding we do not undo (gzip and the like).
    Unsupported,
    /// A bad chunk size line, a chunk not followed by its line end, or a
    /// bad trailer.
    BadChunk,
    /// The body is longer than [`MAX_BODY`].
    TooBig,
    /// More bytes after the answer was complete that are not allowed
    /// (only empty for a `Connection: close` answer).
    Cut,
    /// The body callback refused the body.
    Body,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Framing {
    /// No body (1xx, 204, 304).
    None,
    Length(u32),
    Chunked,
    /// Up to the close.
    Close,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum St {
    Status,
    /// Start of a header line (or the empty line ending the head).
    LineStart,
    Name,
    Value,
    /// A CR was seen; LF must follow. `next` says where to go.
    Lf(AfterLf),
    Body,
    ChunkSize,
    /// After the size digits: optional whitespace and `;ext`.
    ChunkExt,
    ChunkData,
    /// After a chunk's data: CR LF (or LF).
    ChunkEnd,
    /// Trailer lines after the last chunk.
    TrailerStart,
    Trailer,
    Done,
    Failed(Error),
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum AfterLf {
    Status,
    Header,
    HeadEnd,
    ChunkSize,
    ChunkEnd,
    TrailerLine,
    TrailerEnd,
}

/// The headers this crate uses; the others are only checked and skipped.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Hdr {
    Other,
    ContentLength,
    TransferEncoding,
    ContentEncoding,
    CacheControl,
    RetryAfter,
    Location,
    ContentType,
}

const NAME_CAP: usize = 32;
const VAL_CAP: usize = 256;
/// `Location` is kept up to this long; longer is marked as unusable.
pub const LOCATION_CAP: usize = VAL_CAP;

/// One answer being read.
#[derive(Clone, Debug)]
pub struct Response {
    st: St,
    head_len: u32,
    line: [u8; 40],
    line_len: u8,
    name: [u8; NAME_CAP],
    name_len: u8,
    name_long: bool,
    val: [u8; VAL_CAP],
    val_len: u16,
    val_long: bool,
    interim: u8,
    /// The status of the final answer.
    pub status: u16,
    content_length: Option<u32>,
    chunked: bool,
    te_seen: bool,
    /// `Cache-Control: max-age` (the smallest if there are several).
    pub max_age: Option<u32>,
    /// `Retry-After` as written (seconds or an HTTP date), if short.
    retry_after: [u8; 40],
    retry_after_len: u8,
    location: [u8; LOCATION_CAP],
    location_len: u16,
    /// A `Location` longer than [`LOCATION_CAP`] (or two of them).
    pub location_bad: bool,
    /// `Content-Type` starts with `application/problem+json`.
    pub problem: bool,
    framing: Framing,
    body_len: u32,
    chunk_left: u32,
    chunk_digits: u8,
    chunk_line: u32,
}

impl Default for Response {
    fn default() -> Self {
        Self::new()
    }
}

fn is_tchar(c: u8) -> bool {
    c.is_ascii_alphanumeric() || b"!#$%&'*+-.^_`|~".contains(&c)
}

fn is_field_char(c: u8) -> bool {
    c == b'\t' || c == b' ' || (0x21..=0x7e).contains(&c) || c >= 0x80
}

fn parse_u32(s: &[u8]) -> Option<u32> {
    if s.is_empty() || s.len() > 10 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    let v = s.iter().fold(0u64, |a, &c| a * 10 + u64::from(c - b'0'));
    u32::try_from(v).ok()
}

impl Response {
    pub const fn new() -> Self {
        Response {
            st: St::Status,
            head_len: 0,
            line: [0; 40],
            line_len: 0,
            name: [0; NAME_CAP],
            name_len: 0,
            name_long: false,
            val: [0; VAL_CAP],
            val_len: 0,
            val_long: false,
            interim: 0,
            status: 0,
            content_length: None,
            chunked: false,
            te_seen: false,
            max_age: None,
            retry_after: [0; 40],
            retry_after_len: 0,
            location: [0; LOCATION_CAP],
            location_len: 0,
            location_bad: false,
            problem: false,
            framing: Framing::None,
            body_len: 0,
            chunk_left: 0,
            chunk_digits: 0,
            chunk_line: 0,
        }
    }

    /// The head (status and headers) has been read.
    pub fn head_done(&self) -> bool {
        matches!(
            self.st,
            St::Body
                | St::ChunkSize
                | St::ChunkExt
                | St::ChunkData
                | St::ChunkEnd
                | St::TrailerStart
                | St::Trailer
                | St::Done
        )
    }

    /// The whole answer has been read (its framing says it is complete).
    pub fn complete(&self) -> bool {
        self.st == St::Done
    }

    /// The error that stopped reading, if any.
    pub fn error(&self) -> Option<Error> {
        match self.st {
            St::Failed(e) => Some(e),
            _ => None,
        }
    }

    /// Body bytes received so far (after the framing is undone).
    pub fn body_len(&self) -> u32 {
        self.body_len
    }

    /// `Location`, if one was given and fits.
    pub fn location(&self) -> Option<&[u8]> {
        if self.location_bad || self.location_len == 0 {
            return None;
        }
        self.location.get(..usize::from(self.location_len))
    }

    /// `Retry-After` in seconds from `now`: the seconds form, or an HTTP
    /// date (IMF-fixdate) turned into seconds from `now` (0 if passed).
    pub fn retry_after(&self, now: u32) -> Option<u32> {
        let v = self.retry_after.get(..usize::from(self.retry_after_len))?;
        if v.is_empty() {
            return None;
        }
        request::retry_after(v).or_else(|| request::http_date(v).map(|t| t.saturating_sub(now)))
    }

    /// The connection closed. Completes an answer that runs to the close;
    /// any other unfinished answer was cut short ([`Error::Cut`]).
    pub fn close(&mut self) -> Result<(), Error> {
        match self.st {
            St::Done => Ok(()),
            St::Failed(e) => Err(e),
            St::Body if self.framing == Framing::Close => {
                self.st = St::Done;
                Ok(())
            }
            _ => {
                self.st = St::Failed(Error::Cut);
                Err(Error::Cut)
            }
        }
    }

    /// The answer runs to the close (no length given): the caller cannot
    /// tell a whole body from a cut one by the framing.
    pub fn close_delimited(&self) -> bool {
        self.framing == Framing::Close
    }

    fn fail(&mut self, e: Error) -> Result<usize, Error> {
        self.st = St::Failed(e);
        Err(e)
    }

    /// Feed bytes. The body (framing undone) goes to `body` in pieces.
    /// Returns how many bytes of `data` were used: all of them, or fewer
    /// when the answer ended inside `data` (the rest is not part of it).
    pub fn feed<F: FnMut(&[u8]) -> bool>(
        &mut self,
        data: &[u8],
        body: &mut F,
    ) -> Result<usize, Error> {
        let mut i = 0;
        while let Some(&c) = data.get(i) {
            match self.st {
                St::Done => return Ok(i),
                St::Failed(e) => return Err(e),
                St::Body => {
                    // Copy as much as the framing allows at once.
                    let rest = data.get(i..).unwrap_or(&[]);
                    let take = match self.framing {
                        Framing::Length(n) => {
                            (n - self.body_len).min(u32::try_from(rest.len()).unwrap_or(u32::MAX))
                        }
                        _ => u32::try_from(rest.len()).unwrap_or(u32::MAX),
                    };
                    if self.body_len.saturating_add(take) > MAX_BODY {
                        return self.fail(Error::TooBig);
                    }
                    let piece = rest.get(..take as usize).unwrap_or(&[]);
                    if !body(piece) {
                        return self.fail(Error::Body);
                    }
                    self.body_len += take;
                    i += take as usize;
                    if let Framing::Length(n) = self.framing {
                        if self.body_len >= n {
                            self.st = St::Done;
                        }
                    }
                    continue;
                }
                St::ChunkData => {
                    let rest = data.get(i..).unwrap_or(&[]);
                    let take = self
                        .chunk_left
                        .min(u32::try_from(rest.len()).unwrap_or(u32::MAX));
                    if self.body_len.saturating_add(take) > MAX_BODY {
                        return self.fail(Error::TooBig);
                    }
                    if !body(rest.get(..take as usize).unwrap_or(&[])) {
                        return self.fail(Error::Body);
                    }
                    self.body_len += take;
                    self.chunk_left -= take;
                    i += take as usize;
                    if self.chunk_left == 0 {
                        self.st = St::ChunkEnd;
                    }
                    continue;
                }
                _ => {}
            }
            if !self.head_done() {
                self.head_len += 1;
                if self.head_len > MAX_HEAD {
                    return self.fail(Error::HeadTooBig);
                }
            }
            if let Err(e) = self.byte(c) {
                return self.fail(e);
            }
            i += 1;
        }
        match self.st {
            St::Failed(e) => Err(e),
            _ => Ok(i),
        }
    }

    /// Feed only head bytes (status line and headers, interim answers
    /// included): stops where the head ends, so the caller knows the
    /// status before any body byte. Returns the bytes used.
    pub fn feed_head(&mut self, data: &[u8]) -> Result<usize, Error> {
        let mut i = 0;
        while !self.head_done() {
            if let St::Failed(e) = self.st {
                return Err(e);
            }
            let Some(&c) = data.get(i) else { break };
            self.head_len += 1;
            if self.head_len > MAX_HEAD {
                return self.fail(Error::HeadTooBig);
            }
            if let Err(e) = self.byte(c) {
                return self.fail(e);
            }
            i += 1;
        }
        Ok(i)
    }

    fn byte(&mut self, c: u8) -> Result<(), Error> {
        match self.st {
            St::Status => match c {
                b'\r' => self.st = St::Lf(AfterLf::Status),
                b'\n' => self.status_line()?,
                _ => {
                    // The status line is kept only up to its first 40
                    // bytes (the reason phrase is not needed).
                    if let Some(s) = self.line.get_mut(usize::from(self.line_len)) {
                        *s = c;
                        self.line_len += 1;
                    } else if !is_field_char(c) {
                        return Err(Error::BadStatus);
                    }
                }
            },
            St::Lf(next) => {
                if c != b'\n' {
                    return Err(
                        if matches!(
                            next,
                            AfterLf::ChunkSize
                                | AfterLf::ChunkEnd
                                | AfterLf::TrailerLine
                                | AfterLf::TrailerEnd
                        ) {
                            Error::BadChunk
                        } else {
                            Error::BadHeader
                        },
                    );
                }
                match next {
                    AfterLf::Status => self.status_line()?,
                    AfterLf::Header => self.header_end()?,
                    AfterLf::HeadEnd => self.head_end()?,
                    AfterLf::ChunkSize => self.chunk_size_end()?,
                    AfterLf::ChunkEnd => self.st = St::ChunkSize,
                    AfterLf::TrailerLine => self.st = St::TrailerStart,
                    AfterLf::TrailerEnd => self.st = St::Done,
                }
            }
            St::LineStart => match c {
                b'\r' => self.st = St::Lf(AfterLf::HeadEnd),
                b'\n' => self.head_end()?,
                b' ' | b'\t' => return Err(Error::Folded),
                _ if is_tchar(c) => {
                    self.name_len = 0;
                    self.name_long = false;
                    self.val_len = 0;
                    self.val_long = false;
                    self.push_name(c);
                    self.st = St::Name;
                }
                _ => return Err(Error::BadHeader),
            },
            St::Name => match c {
                b':' => self.st = St::Value,
                _ if is_tchar(c) => self.push_name(c),
                _ => return Err(Error::BadHeader),
            },
            St::Value => match c {
                b'\r' => self.st = St::Lf(AfterLf::Header),
                b'\n' => self.header_end()?,
                _ if is_field_char(c) => {
                    if let Some(v) = self.val.get_mut(usize::from(self.val_len)) {
                        *v = c;
                        self.val_len += 1;
                    } else {
                        self.val_long = true;
                    }
                }
                _ => return Err(Error::BadHeader),
            },
            St::ChunkSize => match c {
                b'0'..=b'9' | b'a'..=b'f' | b'A'..=b'F' => {
                    // At most 7 significant hex digits (more is past
                    // MAX_BODY anyway). Leading zeros are not counted:
                    // api.weather.gov sends `0000C000`. The whole size is
                    // still bounded (MAX_CHUNK_DIGITS).
                    if self.chunk_digits >= MAX_CHUNK_DIGITS || self.chunk_left >= 0x0100_0000 {
                        return Err(Error::BadChunk);
                    }
                    let d = (c as char).to_digit(16).unwrap_or(0);
                    self.chunk_left = self.chunk_left * 16 + d;
                    self.chunk_digits += 1;
                }
                b';' | b' ' | b'\t' if self.chunk_digits > 0 => {
                    self.chunk_line = 0;
                    self.st = St::ChunkExt;
                }
                b'\r' if self.chunk_digits > 0 => self.st = St::Lf(AfterLf::ChunkSize),
                b'\n' if self.chunk_digits > 0 => self.chunk_size_end()?,
                _ => return Err(Error::BadChunk),
            },
            St::ChunkExt => {
                self.chunk_line += 1;
                if self.chunk_line > MAX_CHUNK_LINE {
                    return Err(Error::BadChunk);
                }
                match c {
                    b'\r' => self.st = St::Lf(AfterLf::ChunkSize),
                    b'\n' => self.chunk_size_end()?,
                    _ if is_field_char(c) => {}
                    _ => return Err(Error::BadChunk),
                }
            }
            St::ChunkEnd => match c {
                b'\r' => self.st = St::Lf(AfterLf::ChunkEnd),
                b'\n' => self.st = St::ChunkSize,
                _ => return Err(Error::BadChunk),
            },
            St::TrailerStart => match c {
                b'\r' => self.st = St::Lf(AfterLf::TrailerEnd),
                b'\n' => self.st = St::Done,
                b' ' | b'\t' => return Err(Error::Folded),
                _ if is_tchar(c) => {
                    self.chunk_line = 1;
                    self.st = St::Trailer;
                }
                _ => return Err(Error::BadChunk),
            },
            St::Trailer => {
                // Trailer fields are checked and ignored.
                self.chunk_line += 1;
                if self.chunk_line > MAX_CHUNK_LINE {
                    return Err(Error::BadChunk);
                }
                match c {
                    b'\r' => self.st = St::Lf(AfterLf::TrailerLine),
                    b'\n' => self.st = St::TrailerStart,
                    _ if is_field_char(c) => {}
                    _ => return Err(Error::BadChunk),
                }
            }
            // Handled in feed.
            St::Body | St::ChunkData | St::Done | St::Failed(_) => {}
        }
        Ok(())
    }

    fn push_name(&mut self, c: u8) {
        if let Some(n) = self.name.get_mut(usize::from(self.name_len)) {
            *n = c.to_ascii_lowercase();
            self.name_len += 1;
        } else {
            self.name_long = true;
        }
    }

    fn status_line(&mut self) -> Result<(), Error> {
        let l = self.line.get(..usize::from(self.line_len)).unwrap_or(&[]);
        let ok_version = l.starts_with(b"HTTP/1.1 ") || l.starts_with(b"HTTP/1.0 ");
        let code = l.get(9..12).and_then(parse_u32);
        let after = l.get(12);
        let Some(code) = code.filter(|c| {
            ok_version && (100..=599).contains(c) && matches!(after, None | Some(b' '))
        }) else {
            return Err(Error::BadStatus);
        };
        if code == 101 {
            return Err(Error::BadStatus);
        }
        self.status = code as u16;
        self.line_len = 0;
        self.st = St::LineStart;
        Ok(())
    }

    fn which(&self) -> Hdr {
        if self.name_long {
            return Hdr::Other;
        }
        match self.name.get(..usize::from(self.name_len)).unwrap_or(&[]) {
            b"content-length" => Hdr::ContentLength,
            b"transfer-encoding" => Hdr::TransferEncoding,
            b"content-encoding" => Hdr::ContentEncoding,
            b"cache-control" => Hdr::CacheControl,
            b"retry-after" => Hdr::RetryAfter,
            b"location" => Hdr::Location,
            b"content-type" => Hdr::ContentType,
            _ => Hdr::Other,
        }
    }

    fn header_end(&mut self) -> Result<(), Error> {
        self.st = St::LineStart;
        let h = self.which();
        if h == Hdr::Other {
            return Ok(());
        }
        let (long, raw) = (self.val_long, self.val);
        let v = raw
            .get(..usize::from(self.val_len))
            .unwrap_or(&[])
            .trim_ascii();
        match h {
            Hdr::ContentLength => {
                // `Content-Length: 5, 5` (a list of the same value) is
                // allowed by RFC 9110; anything else that is not one
                // number is refused.
                let mut n = None;
                for part in v.split(|&c| c == b',') {
                    let p = parse_u32(part.trim_ascii()).ok_or(Error::BadLength)?;
                    if n.is_some_and(|n| n != p) {
                        return Err(Error::BadLength);
                    }
                    n = Some(p);
                }
                let n = n.ok_or(Error::BadLength)?;
                if long || self.content_length.is_some_and(|c| c != n) {
                    return Err(Error::BadLength);
                }
                self.content_length = Some(n);
            }
            Hdr::TransferEncoding => {
                if self.te_seen || long || !v.eq_ignore_ascii_case(b"chunked") {
                    return Err(Error::Unsupported);
                }
                self.te_seen = true;
                self.chunked = true;
            }
            Hdr::ContentEncoding => {
                if long || !(v.is_empty() || v.eq_ignore_ascii_case(b"identity")) {
                    return Err(Error::Unsupported);
                }
            }
            Hdr::CacheControl => {
                if !long {
                    if let Some(m) = request::cache_control_max_age(v) {
                        self.max_age = Some(self.max_age.map_or(m, |o| o.min(m)));
                    }
                }
            }
            Hdr::RetryAfter => {
                if !long && v.len() <= self.retry_after.len() {
                    if let Some(d) = self.retry_after.get_mut(..v.len()) {
                        d.copy_from_slice(v);
                        self.retry_after_len = v.len() as u8;
                    }
                }
            }
            Hdr::Location => {
                if long || self.location_len != 0 || v.is_empty() {
                    self.location_bad = true;
                } else if let Some(d) = self.location.get_mut(..v.len()) {
                    d.copy_from_slice(v);
                    self.location_len = v.len() as u16;
                }
            }
            Hdr::ContentType => {
                self.problem = v.len() >= 24
                    && v.get(..24)
                        .is_some_and(|p| p.eq_ignore_ascii_case(b"application/problem+json"));
            }
            Hdr::Other => {}
        }
        Ok(())
    }

    fn head_end(&mut self) -> Result<(), Error> {
        if (100..200).contains(&self.status) {
            // An interim answer: the real one follows. Forget its headers.
            self.interim += 1;
            if self.interim > MAX_INTERIM {
                return Err(Error::BadStatus);
            }
            let (n, h) = (self.interim, self.head_len);
            *self = Response::new();
            self.interim = n;
            self.head_len = h;
            return Ok(());
        }
        if self.chunked && self.content_length.is_some() {
            return Err(Error::BadLength);
        }
        self.framing = if matches!(self.status, 204 | 304) {
            Framing::None
        } else if self.chunked {
            Framing::Chunked
        } else if let Some(n) = self.content_length {
            if n > MAX_BODY {
                return Err(Error::TooBig);
            }
            Framing::Length(n)
        } else {
            Framing::Close
        };
        self.st = match self.framing {
            Framing::None | Framing::Length(0) => St::Done,
            Framing::Length(_) | Framing::Close => St::Body,
            Framing::Chunked => St::ChunkSize,
        };
        Ok(())
    }

    fn chunk_size_end(&mut self) -> Result<(), Error> {
        self.chunk_digits = 0;
        if self.chunk_left == 0 {
            self.st = St::TrailerStart;
        } else {
            if self.body_len.saturating_add(self.chunk_left) > MAX_BODY {
                return Err(Error::TooBig);
            }
            self.st = St::ChunkData;
        }
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn read_all(r: &mut Response, data: &[u8], step: usize) -> (Result<usize, Error>, Vec<u8>) {
        let mut body = Vec::new();
        let mut used = 0;
        for piece in data.chunks(step.max(1)) {
            match r.feed(piece, &mut |b: &[u8]| {
                body.extend_from_slice(b);
                true
            }) {
                Ok(n) => {
                    used += n;
                    if n < piece.len() {
                        break;
                    }
                }
                Err(e) => return (Err(e), body),
            }
        }
        (Ok(used), body)
    }

    fn one(data: &[u8]) -> (Response, Result<usize, Error>, Vec<u8>) {
        let mut r = Response::new();
        let (res, b) = read_all(&mut r, data, data.len());
        (r, res, b)
    }

    #[test]
    fn content_length_and_headers() {
        let a = b"HTTP/1.1 200 OK\r\ncOnTeNt-LeNgTh: 5\r\nCache-Control: public, max-age=60\r\nRetry-After: 7\r\nContent-Type: application/problem+json; x=1\r\n\r\nhelloEXTRA";
        let (r, used, body) = one(a);
        assert_eq!(body, b"hello");
        assert!(r.complete());
        assert_eq!(used, Ok(a.len() - 5));
        assert_eq!(
            (r.status, r.max_age, r.retry_after(0), r.problem),
            (200, Some(60), Some(7), true)
        );
    }

    #[test]
    fn chunked_with_extensions_and_trailers() {
        let a = b"HTTP/1.1 200 OK\r\nTransfer-Encoding:  Chunked \r\n\r\n5;name=\"v\"\r\nhello\r\n0006\r\n world\r\n0\r\nX-Trailer: 1\r\n\r\n";
        for step in 1..=a.len() {
            let mut r = Response::new();
            let (res, body) = read_all(&mut r, a, step);
            assert_eq!(res, Ok(a.len()), "step {step}");
            assert_eq!(body, b"hello world");
            assert!(r.complete());
        }
    }

    /// api.weather.gov frames its chunked answers with 8 zero-padded hex
    /// digits (`0000C000`, seen 2026-12-23 on every station list): the
    /// radio's "the answer was not readable".
    #[test]
    fn zero_padded_chunk_sizes() {
        let a = b"HTTP/1.1 200 OK\r\nTransfer-Encoding:  chunked\r\n\r\n00000005\r\nhello\r\n0000000000000006\r\n world\r\n00000000\r\n\r\n";
        for step in 1..=a.len() {
            let mut r = Response::new();
            let (res, body) = read_all(&mut r, a, step);
            assert_eq!(res, Ok(a.len()), "step {step}");
            assert_eq!(body, b"hello world");
            assert!(r.complete());
        }
    }

    #[test]
    fn bare_lf_is_accepted_lone_cr_is_not() {
        let (r, _, body) = one(b"HTTP/1.1 200 OK\nContent-Length: 2\n\nok");
        assert!(r.complete());
        assert_eq!(body, b"ok");
        assert_eq!(
            one(b"HTTP/1.1 200 OK\rContent-Length: 2\r\n\r\nok").1,
            Err(Error::BadHeader)
        );
        assert_eq!(
            one(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\rok").1,
            Err(Error::BadChunk)
        );
    }

    #[test]
    fn refused_heads() {
        let bad = |a: &[u8]| one(a).1.err();
        assert_eq!(bad(b"HTTP/2 200 OK\r\n\r\n"), Some(Error::BadStatus));
        assert_eq!(bad(b"HTTP/1.1 2000 OK\r\n\r\n"), Some(Error::BadStatus));
        assert_eq!(bad(b"HTTP/1.1 099 OK\r\n\r\n"), Some(Error::BadStatus));
        assert_eq!(
            bad(b"HTTP/1.1 101 Switching\r\n\r\n"),
            Some(Error::BadStatus)
        );
        assert_eq!(
            bad(b"HTTP/1.1 200 OK\r\nX-A: 1\r\n  folded\r\n\r\n"),
            Some(Error::Folded)
        );
        assert_eq!(
            bad(b"HTTP/1.1 200 OK\r\nX-A : 1\r\n\r\n"),
            Some(Error::BadHeader)
        );
        assert_eq!(
            bad(b"HTTP/1.1 200 OK\r\nX-A: a\x01b\r\n\r\n"),
            Some(Error::BadHeader)
        );
        assert_eq!(
            bad(b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\nContent-Length: 3\r\n\r\nok"),
            Some(Error::BadLength)
        );
        assert_eq!(
            bad(b"HTTP/1.1 200 OK\r\nContent-Length: -1\r\n\r\n"),
            Some(Error::BadLength)
        );
        assert_eq!(
            bad(b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\nTransfer-Encoding: chunked\r\n\r\n"),
            Some(Error::BadLength)
        );
        assert_eq!(
            bad(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: gzip, chunked\r\n\r\n"),
            Some(Error::Unsupported)
        );
        assert_eq!(
            bad(b"HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\n\r\n"),
            Some(Error::Unsupported)
        );
        assert_eq!(
            bad(b"HTTP/1.1 200 OK\r\nContent-Length: 99999999\r\n\r\n"),
            Some(Error::TooBig)
        );
        // Same length twice (or as a list) is fine.
        let (r, _, _) =
            one(b"HTTP/1.1 200 OK\r\nContent-Length: 2, 2\r\nContent-Length: 2\r\n\r\nok");
        assert!(r.complete());
    }

    #[test]
    fn head_too_big() {
        let mut a = b"HTTP/1.1 200 OK\r\n".to_vec();
        while a.len() <= MAX_HEAD as usize {
            a.extend_from_slice(b"X-Pad: aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\r\n");
        }
        assert_eq!(one(&a).1, Err(Error::HeadTooBig));
    }

    #[test]
    fn bad_chunks() {
        let bad = |b: &[u8]| {
            let mut a = b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n".to_vec();
            a.extend_from_slice(b);
            one(&a).1.err()
        };
        assert_eq!(bad(b"g\r\n"), Some(Error::BadChunk));
        assert_eq!(bad(b"\r\n"), Some(Error::BadChunk));
        assert_eq!(bad(b"-1\r\n"), Some(Error::BadChunk));
        assert_eq!(bad(b"ffffffff\r\n"), Some(Error::BadChunk));
        assert_eq!(bad(b"fffffff\r\n"), Some(Error::TooBig));
        // Zero padding does not make a size bigger, nor hide one that is.
        assert_eq!(bad(b"0ffffffff\r\n"), Some(Error::BadChunk));
        assert_eq!(bad(b"000000000fffffff\r\n"), Some(Error::TooBig));
        assert_eq!(bad(b"00000000000000001\r\n"), Some(Error::BadChunk));
        assert_eq!(bad(b"2\r\nokX\r\n"), Some(Error::BadChunk));
        assert_eq!(bad(b"0\r\n folded: x\r\n\r\n"), Some(Error::Folded));
        let long_ext = [b"2;".as_slice(), &[b'a'; 2000], b"\r\n"].concat();
        assert_eq!(bad(&long_ext), Some(Error::BadChunk));
        // Many chunks adding up past MAX_BODY.
        let mut many = Vec::new();
        for _ in 0..(MAX_BODY / 0xFFFF + 2) {
            many.extend_from_slice(b"ffff\r\n");
            many.extend(core::iter::repeat_n(b'x', 0xFFFF));
            many.extend_from_slice(b"\r\n");
        }
        assert_eq!(bad(&many), Some(Error::TooBig));
    }

    #[test]
    fn cut_and_close() {
        let mut r = Response::new();
        let _ = read_all(
            &mut r,
            b"HTTP/1.1 200 OK\r\nContent-Length: 9\r\n\r\nshort",
            100,
        );
        assert!(!r.complete());
        assert_eq!(r.close(), Err(Error::Cut));
        let mut r = Response::new();
        let _ = read_all(&mut r, b"HTTP/1.1 200 OK\r\n\r\nto the close", 3);
        assert!(r.close_delimited() && !r.complete());
        assert_eq!(r.close(), Ok(()));
        let mut r = Response::new();
        let _ = read_all(
            &mut r,
            b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhel",
            3,
        );
        assert_eq!(r.close(), Err(Error::Cut));
        let mut r = Response::new();
        let _ = read_all(&mut r, b"HTTP/1.1 200 O", 3);
        assert_eq!(r.close(), Err(Error::Cut));
    }

    #[test]
    fn interim_answers_are_skipped() {
        let (r, _, body) = one(b"HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 103 Early\r\nLink: x\r\n\r\nHTTP/1.1 404 Not Found\r\nContent-Length: 1\r\n\r\nx");
        assert_eq!((r.status, body.as_slice()), (404, b"x".as_slice()));
        let mut a = Vec::new();
        for _ in 0..=MAX_INTERIM {
            a.extend_from_slice(b"HTTP/1.1 100 Continue\r\n\r\n");
        }
        assert_eq!(one(&a).1, Err(Error::BadStatus));
    }

    #[test]
    fn location_and_retry_after_date() {
        let (r, _, _) = one(
            b"HTTP/1.1 301 Moved\r\nLocation: /points/40.1235,-75.5\r\nContent-Length: 0\r\n\r\n",
        );
        assert_eq!(r.location(), Some(b"/points/40.1235,-75.5".as_slice()));
        let (r, _, _) =
            one(b"HTTP/1.1 301 Moved\r\nLocation: /a\r\nLocation: /b\r\nContent-Length: 0\r\n\r\n");
        assert_eq!(r.location(), None);
        let long = [
            b"HTTP/1.1 301 M\r\nLocation: /".as_slice(),
            &[b'a'; 400],
            b"\r\n\r\n",
        ]
        .concat();
        assert_eq!(one(&long).0.location(), None);
        // Wed, 21 Oct 2026 07:28:00 GMT = 1792567680.
        let (r, _, _) = one(b"HTTP/1.1 429 Too Many\r\nRetry-After: Wed, 21 Oct 2026 07:28:00 GMT\r\nContent-Length: 0\r\n\r\n");
        assert_eq!(r.retry_after(1_792_567_680 - 30), Some(30));
        assert_eq!(r.retry_after(1_792_567_680 + 30), Some(0));
        let (r, _, _) =
            one(b"HTTP/1.1 429 Too Many\r\nRetry-After: soon\r\nContent-Length: 0\r\n\r\n");
        assert_eq!(r.retry_after(0), None);
    }

    #[test]
    fn head_alone_then_body() {
        let a = b"HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
        let mut r = Response::new();
        let n = r.feed_head(a).unwrap();
        assert!(r.head_done() && r.status == 200);
        assert_eq!(&a[n..], b"ok");
        assert_eq!(r.feed_head(&a[n..]), Ok(0));
        let mut body = Vec::new();
        r.feed(&a[n..], &mut |b: &[u8]| {
            body.extend_from_slice(b);
            true
        })
        .unwrap();
        assert_eq!(body, b"ok");
        assert!(r.complete());
    }

    #[test]
    fn body_refused_by_the_callback() {
        let mut r = Response::new();
        let e = r.feed(
            b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok",
            &mut |_: &[u8]| false,
        );
        assert_eq!(e, Err(Error::Body));
        assert_eq!(r.error(), Some(Error::Body));
        // And it stays failed.
        assert_eq!(r.feed(b"more", &mut |_: &[u8]| true), Err(Error::Body));
    }
}
