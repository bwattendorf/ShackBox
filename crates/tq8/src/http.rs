//! A `multipart/form-data` body builder for one file part named `upfile`
//! of type `application/octet-stream` (the one POST the ARRL logbook
//! service takes, B4.2), and a reader for the reply's two HTML comments.
//! No network here: the firmware and the host tool send the bytes. The
//! caller supplies the boundary (random bytes, hex or similar); nothing
//! random is generated in this no_std crate.

use crate::{Error, Result};

/// The `Content-Type` header value for a request with this boundary.
/// Writes into `out`, returns the length.
pub fn content_type(boundary: &str, out: &mut [u8]) -> Result<usize> {
    write_all(
        out,
        &[b"multipart/form-data; boundary=", boundary.as_bytes()],
    )
}

/// The bytes before the file content: the boundary line and the part
/// headers. `filename` should be a plain name (no quotes or CR/LF).
pub fn part_header(boundary: &str, filename: &str, out: &mut [u8]) -> Result<usize> {
    if filename
        .bytes()
        .any(|b| b == b'"' || b == b'\r' || b == b'\n')
    {
        return Err(Error::BadInput);
    }
    write_all(
        out,
        &[
            b"--",
            boundary.as_bytes(),
            b"\r\nContent-Disposition: form-data; name=\"upfile\"; filename=\"",
            filename.as_bytes(),
            b"\"\r\nContent-Type: application/octet-stream\r\n\r\n",
        ],
    )
}

/// The bytes after the file content: CRLF then the closing boundary.
pub fn part_trailer(boundary: &str, out: &mut [u8]) -> Result<usize> {
    write_all(out, &[b"\r\n--", boundary.as_bytes(), b"--\r\n"])
}

/// Build the whole multipart body around `content` into `out`; returns the
/// length.
pub fn build(boundary: &str, filename: &str, content: &[u8], out: &mut [u8]) -> Result<usize> {
    let mut n = part_header(boundary, filename, out)?;
    n += copy(out.get_mut(n..).ok_or(Error::OutputTooSmall)?, content)?;
    n += part_trailer(boundary, out.get_mut(n..).ok_or(Error::OutputTooSmall)?)?;
    Ok(n)
}

/// What the ARRL logbook service's HTML reply says.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct UploadReply<'a> {
    /// Some(true) accepted, Some(false) rejected, None if not found.
    pub accepted: Option<bool>,
    /// The `.UPLMESSAGE.` text, if present.
    pub message: Option<&'a [u8]>,
}

/// Read the two HTML comments the service returns:
/// `<!-- .UPL. accepted -->` / `<!-- .UPL. rejected -->` and
/// `<!-- .UPLMESSAGE. ... -->`.
pub fn parse_reply(html: &[u8]) -> UploadReply<'_> {
    let accepted = match between(html, b"<!-- .UPL. ", b" -->") {
        Some(v) if eq(v, b"accepted") => Some(true),
        Some(v) if eq(v, b"rejected") => Some(false),
        _ => None,
    };
    let message = between(html, b"<!-- .UPLMESSAGE. ", b" -->");
    UploadReply { accepted, message }
}

fn eq(a: &[u8], b: &[u8]) -> bool {
    a == b
}

/// The bytes between the first `start` and the next `end` after it.
fn between<'a>(hay: &'a [u8], start: &[u8], end: &[u8]) -> Option<&'a [u8]> {
    let s = find(hay, 0, start)?;
    let from = s + start.len();
    let e = find(hay, from, end)?;
    hay.get(from..e)
}

fn find(hay: &[u8], from: usize, needle: &[u8]) -> Option<usize> {
    if needle.is_empty() || from > hay.len() {
        return None;
    }
    let end = hay.len().checked_sub(needle.len())?;
    let mut i = from;
    while i <= end {
        if hay.get(i..i + needle.len()) == Some(needle) {
            return Some(i);
        }
        i += 1;
    }
    None
}

fn write_all(out: &mut [u8], parts: &[&[u8]]) -> Result<usize> {
    let mut n = 0;
    for p in parts {
        n += copy(out.get_mut(n..).ok_or(Error::OutputTooSmall)?, p)?;
    }
    Ok(n)
}

fn copy(out: &mut [u8], src: &[u8]) -> Result<usize> {
    out.get_mut(..src.len())
        .ok_or(Error::OutputTooSmall)?
        .copy_from_slice(src);
    Ok(src.len())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn multipart_shape() {
        let mut out = [0u8; 256];
        let n = build("BOUND123", "T261225A.tq8", b"FILE", &mut out).unwrap();
        let s = core::str::from_utf8(&out[..n]).unwrap();
        assert_eq!(
            s,
            "--BOUND123\r\n\
             Content-Disposition: form-data; name=\"upfile\"; filename=\"T261225A.tq8\"\r\n\
             Content-Type: application/octet-stream\r\n\r\n\
             FILE\r\n--BOUND123--\r\n"
        );
    }

    #[test]
    fn content_type_header() {
        let mut out = [0u8; 64];
        let n = content_type("abc", &mut out).unwrap();
        assert_eq!(&out[..n], b"multipart/form-data; boundary=abc");
    }

    #[test]
    fn bad_filename_refused() {
        let mut out = [0u8; 64];
        assert!(matches!(
            part_header("b", "a\"b", &mut out),
            Err(Error::BadInput)
        ));
    }

    #[test]
    fn reply_accepted() {
        let html = b"<html><!-- .UPL. accepted -->\n<!-- .UPLMESSAGE. 3 QSOs added -->";
        let r = parse_reply(html);
        assert_eq!(r.accepted, Some(true));
        assert_eq!(r.message, Some(&b"3 QSOs added"[..]));
    }

    #[test]
    fn reply_rejected() {
        let html = b"junk <!-- .UPL. rejected --> more <!-- .UPLMESSAGE. bad cert --> end";
        let r = parse_reply(html);
        assert_eq!(r.accepted, Some(false));
        assert_eq!(r.message, Some(&b"bad cert"[..]));
    }

    #[test]
    fn reply_missing() {
        let r = parse_reply(b"<html>nothing here</html>");
        assert_eq!(r.accepted, None);
        assert_eq!(r.message, None);
    }
}
