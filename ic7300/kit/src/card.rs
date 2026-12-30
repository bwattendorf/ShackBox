//! Files on the radio's SD card, from the app's thread only.

use crate::sys;
use crate::text::Text;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum CardError {
    /// No card, or the radio does not have it ready.
    Missing,
    /// The file opened and did not take everything: full, or a bad card.
    Full,
    /// The file is there already ([`create`]).
    Exists,
}

/// The radio's own folder. The SDK takes "IC-705" for it on every radio and
/// puts the files in `\IC-7300` on this one.
fn path(name: &str) -> Text<48> {
    let mut p = Text::new();
    p.put("C:\\IC-705\\").put(name);
    p
}

fn write(h: i32, b: &[u8]) -> bool {
    sys::file_write(h, b) == b.len() as i32
}

/// Add `line` to the end of a file, made if it is not there.
pub fn append(name: &str, line: &[u8]) -> Result<(), CardError> {
    let p = path(name);
    let mut h = sys::file_open(p.with_nul(), 2);
    if h < 0 {
        h = sys::file_open(p.with_nul(), 1);
    }
    if h < 0 {
        return Err(CardError::Missing);
    }
    let ok = write(h, line);
    let closed = sys::file_close(h) >= 0;
    if ok && closed {
        Ok(())
    } else {
        Err(CardError::Full)
    }
}

/// Write a new file with what `body` gives it, piece by piece; `body` stops
/// when a piece is refused.
pub fn create(
    name: &str,
    body: impl FnOnce(&mut dyn FnMut(&[u8]) -> bool),
) -> Result<(), CardError> {
    let p = path(name);
    let h = sys::file_open(p.with_nul(), 1);
    if h < 0 {
        // A file that is there can be opened to add to.
        let there = sys::file_open(p.with_nul(), 2);
        if there >= 0 {
            sys::file_close(there);
            return Err(CardError::Exists);
        }
        return Err(CardError::Missing);
    }
    let mut ok = true;
    body(&mut |b| {
        ok = ok && write(h, b);
        ok
    });
    let closed = sys::file_close(h) >= 0;
    if ok && closed {
        Ok(())
    } else {
        Err(CardError::Full)
    }
}

/// Add a line to a log, with the date, the time and the dial before it.
pub fn log(name: &str, k: &crate::Clock, hz: u32, line: &str) -> Result<(), CardError> {
    let mut l = Text::<128>::new();
    l.zeros(k.year as u32, 4).byte(b'-').two(k.month as u32);
    l.byte(b'-').two(k.day as u32).byte(b' ');
    l.two(k.hour as u32).byte(b':').two(k.min as u32).byte(b' ');
    l.freq(hz).byte(b' ').put(line).put("\r\n");
    append(name, l.as_bytes())
}
