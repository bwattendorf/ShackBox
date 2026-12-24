//! The reflector host list for the ShackBox hotspot:
//! `\SHACKBOX\CONFIG\REFLECT.CSV`, the operator's own list of where
//! reflectors are, because the old `XRFnnn.xreflector.net` names no longer
//! resolve (seen on the radio 2026-12-23) and no single domain covers the
//! XRF reflectors now. The user types each host today; this list lets them
//! name one instead. A typed host with a dot always wins; a bare name is
//! looked up.
//!
//! This is the PC-testable twin of the firmware's reader
//! (`firmware/src/app/refl_list.c`): the same format, re-derived in Rust so
//! the web page and PC tools can read and check the file the same way the
//! radio does. It is pure: text in, records out; no card, no clock, no
//! heap, no network. The firmware owns the SD card and the link.
//!
//! One reflector a line:
//!
//! ```text
//! NAME,HOST[,PORT][,NETWORK]
//! ```
//!
//! - `NAME`: 1..=[`NAME_MAX`] letters, digits, `-` or `_` (`XRF757`,
//!   `M17-M17`), matched case-insensitively.
//! - `HOST`: a name or IPv4 (letters, digits, `.`, `-`, 1..=[`HOST_MAX`]),
//!   checked like the firmware's `dextra_host_ok`: no `..`, no leading or
//!   trailing `.` or `-`, no `.-`, no `-` straight after a `.`.
//! - `PORT`: 1..=65535, or empty for the network's own default.
//! - `NETWORK`: `DEXTRA`, `DMR`, `YSF` or `M17` (any case), or empty for
//!   any network. A third field that is a network word with no fourth
//!   field is the network (`REFLECTOR,ysf.example.net,YSF`).
//!
//! Spaces around a field are dropped; a trailing `\r` is ignored. A line
//! starting with `#`, an empty line, and a header row whose first field is
//! `NAME` are skipped. Any other line that does not read is a bad line:
//! skipped and counted. In a lookup the first line that fits wins.
//!
//! `no_std`, no allocation, no floating point.

#![no_std]
#![forbid(unsafe_code)]

/// Longest reflector name kept (bytes).
pub const NAME_MAX: usize = 16;
/// Longest host kept (bytes). Matches the firmware's `DEXTRA_HOST_MAX`.
pub const HOST_MAX: usize = 39;
/// REFLECT.CSV is read at most this many bytes by the firmware (~150
/// lines); a larger file is not read. Here so a builder or checker can
/// warn before the radio would drop the file.
pub const LIST_MAX: usize = 8192;

/// The network a line names, or [`Net::Any`] for an empty network field.
///
/// The numbering is the firmware's `enum hs_net` so the two agree:
/// `Any` is `HSN_OFF`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Net {
    /// Any network (`HSN_OFF`): the entry fits whatever network is asked.
    Any,
    Dmr,
    Ysf,
    M17,
    /// DExtra / D-STAR XRF.
    Dextra,
}

impl Net {
    /// The network word, or `""` for [`Net::Any`].
    pub const fn word(self) -> &'static str {
        match self {
            Net::Dextra => "DEXTRA",
            Net::Dmr => "DMR",
            Net::Ysf => "YSF",
            Net::M17 => "M17",
            Net::Any => "",
        }
    }

    /// A field's text to a network, or `None` if it is not a network word.
    /// An empty field is [`Net::Any`].
    fn parse(t: &[u8]) -> Option<Net> {
        if t.is_empty() {
            return Some(Net::Any);
        }
        let eq = |w: &[u8]| t.eq_ignore_ascii_case(w);
        if eq(b"DEXTRA") {
            Some(Net::Dextra)
        } else if eq(b"DMR") {
            Some(Net::Dmr)
        } else if eq(b"YSF") {
            Some(Net::Ysf)
        } else if eq(b"M17") {
            Some(Net::M17)
        } else {
            None
        }
    }
}

/// A reflector read from one line.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Entry {
    name: [u8; NAME_MAX],
    name_len: u8,
    host: [u8; HOST_MAX],
    host_len: u8,
    /// The port, or 0 for the network's own default.
    pub port: u16,
    /// The network this entry is for, or [`Net::Any`].
    pub net: Net,
}

impl Entry {
    fn empty() -> Entry {
        Entry {
            name: [0; NAME_MAX],
            name_len: 0,
            host: [0; HOST_MAX],
            host_len: 0,
            port: 0,
            net: Net::Any,
        }
    }

    /// The reflector name, as written.
    pub fn name(&self) -> &str {
        as_str(&self.name, self.name_len)
    }

    /// The host (a name or IPv4).
    pub fn host(&self) -> &str {
        as_str(&self.host, self.host_len)
    }
}

/// The host and port chosen, with where the host came from.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Pick {
    host: [u8; HOST_MAX],
    host_len: u8,
    /// The port from the list, or 0 for the network's own (and 0 for a
    /// typed host).
    pub port: u16,
    /// Where the host came from.
    pub from: From,
}

impl Pick {
    /// The host chosen, or `""` when [`Pick::from`] is [`From::None`].
    pub fn host(&self) -> &str {
        as_str(&self.host, self.host_len)
    }
}

/// Where [`pick`] got the host.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum From {
    /// Nothing typed and the name was not in the list: no host.
    None,
    /// The host as the operator typed it.
    Typed,
    /// From the list ([`Entry`]).
    List,
}

/// The result of reading one line.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum LineResult {
    /// A reflector entry.
    Entry(Entry),
    /// A line to skip: empty, a comment (`#`) or a header row.
    Skip,
    /// A line that does not read: counted as bad.
    Bad,
}

/// A `&[u8]` of `len` valid-ASCII bytes to `&str`. Every byte stored in a
/// name or host passed [`is_alnum`], `.`, `-` or `_`, so it is ASCII; on
/// the impossible chance it is not, the empty string is returned rather
/// than a panic.
fn as_str(buf: &[u8], len: u8) -> &str {
    let n = (len as usize).min(buf.len());
    core::str::from_utf8(&buf[..n]).unwrap_or_default()
}

fn is_alnum(c: u8) -> bool {
    c.is_ascii_alphanumeric()
}

fn is_space(c: u8) -> bool {
    c == b' ' || c == b'\t' || c == b'\r'
}

/// A name or IPv4 as the firmware's `dextra_host_ok` accepts it.
fn host_ok(h: &[u8]) -> bool {
    if h.is_empty() || h.len() > HOST_MAX {
        return false;
    }
    let mut prev = b'.';
    for &c in h {
        if !is_alnum(c) && c != b'.' && c != b'-' {
            return false;
        }
        if c == b'.' && (prev == b'.' || prev == b'-') {
            return false;
        }
        if c == b'-' && prev == b'.' {
            return false;
        }
        prev = c;
    }
    prev != b'.' && prev != b'-'
}

fn name_ok(t: &[u8]) -> bool {
    if t.is_empty() || t.len() > NAME_MAX {
        return false;
    }
    t.iter().all(|&c| is_alnum(c) || c == b'-' || c == b'_')
}

/// A port field to `Some(port)`: `Some(0)` for an empty field (the
/// network's own), `Some(1..=65535)` for a number, `None` for anything
/// else.
fn port_of(t: &[u8]) -> Option<u16> {
    if t.is_empty() {
        return Some(0);
    }
    if t.len() > 5 {
        return None;
    }
    let mut v: u32 = 0;
    for &c in t {
        if !c.is_ascii_digit() {
            return None;
        }
        v = v * 10 + u32::from(c - b'0');
    }
    if (1..=65535).contains(&v) {
        Some(v as u16)
    } else {
        None
    }
}

fn copy_into(dst: &mut [u8], src: &[u8]) -> u8 {
    let n = src.len().min(dst.len());
    dst[..n].copy_from_slice(&src[..n]);
    n as u8
}

/// Read one line (no trailing `\n`; a trailing `\r` is allowed) into a
/// [`LineResult`].
pub fn line(l: &[u8]) -> LineResult {
    // Skip leading space; an empty or comment line is skipped.
    let mut i = 0;
    while i < l.len() && is_space(l[i]) {
        i += 1;
    }
    if i == l.len() || l[i] == b'#' {
        return LineResult::Skip;
    }

    // Split into at most four fields at ',', trimming spaces around each.
    // A fifth field is a bad line.
    const FIELDS: usize = 4;
    let mut f: [&[u8]; FIELDS] = [b""; FIELDS];
    let mut k = 0;
    loop {
        if k == FIELDS {
            return LineResult::Bad;
        }
        while i < l.len() && is_space(l[i]) {
            i += 1;
        }
        let a = i;
        while i < l.len() && l[i] != b',' {
            i += 1;
        }
        let mut b = i;
        while b > a && is_space(l[b - 1]) {
            b -= 1;
        }
        f[k] = &l[a..b];
        k += 1;
        if i == l.len() {
            break;
        }
        i += 1; // the ','
    }

    // A header row.
    if f[0].eq_ignore_ascii_case(b"NAME") {
        return LineResult::Skip;
    }
    if k < 2 || !name_ok(f[0]) || !host_ok(f[1]) {
        return LineResult::Bad;
    }

    let mut e = Entry::empty();
    e.name_len = copy_into(&mut e.name, f[0]);
    e.host_len = copy_into(&mut e.host, f[1]);
    e.net = Net::Any;

    // NAME,HOST,NETWORK: a third field that is a network word (and no
    // fourth field).
    if k == 3 && !f[2].is_empty() {
        if let Some(n) = Net::parse(f[2]) {
            if n != Net::Any {
                e.net = n;
                return LineResult::Entry(e);
            }
        }
    }
    // Otherwise the third field is a port.
    if k >= 3 {
        match port_of(f[2]) {
            Some(p) => e.port = p,
            None => return LineResult::Bad,
        }
    }
    // The fourth field, if any, is the network.
    if k == 4 {
        match Net::parse(f[3]) {
            Some(n) => e.net = n,
            None => return LineResult::Bad,
        }
    }
    LineResult::Entry(e)
}

/// An iterator over the lines of a NUL-free text, split at `\n`.
struct Lines<'a> {
    rest: &'a [u8],
}

impl<'a> Iterator for Lines<'a> {
    type Item = &'a [u8];
    fn next(&mut self) -> Option<&'a [u8]> {
        if self.rest.is_empty() {
            return None;
        }
        match self.rest.iter().position(|&c| c == b'\n') {
            Some(p) => {
                let l = &self.rest[..p];
                self.rest = &self.rest[p + 1..];
                Some(l)
            }
            None => {
                let l = self.rest;
                self.rest = &self.rest[..0];
                Some(l)
            }
        }
    }
}

fn lines(text: &[u8]) -> Lines<'_> {
    Lines { rest: text }
}

/// Count the entries and the bad lines in a file's text.
pub fn count(text: &[u8]) -> (u32, u32) {
    let mut entries = 0;
    let mut bad = 0;
    for l in lines(text) {
        match line(l) {
            LineResult::Entry(_) => entries += 1,
            LineResult::Bad => bad += 1,
            LineResult::Skip => {}
        }
    }
    (entries, bad)
}

/// The first entry in `text` whose name matches `name` (case-insensitively)
/// and whose network is `net` or [`Net::Any`]. `None` for an empty `name`.
pub fn find(text: &[u8], name: &str, net: Net) -> Option<Entry> {
    if name.is_empty() {
        return None;
    }
    let want = name.as_bytes();
    for l in lines(text) {
        if let LineResult::Entry(e) = line(l) {
            if e.name().as_bytes().eq_ignore_ascii_case(want) && (e.net == Net::Any || e.net == net)
            {
                return Some(e);
            }
        }
    }
    None
}

/// The host to link to on network `net`, choosing as the firmware's
/// `refl_pick` does:
///
/// - A `typed` host containing `.` (a name or IPv4) always wins
///   ([`From::Typed`]).
/// - A `typed` value that is a bare name (no `.`, e.g. `M17-M17`, or
///   `XRF757` typed in DExtra's HOST) is looked up in the list by that
///   name; if it is not found it is kept as typed.
/// - On DExtra an empty `typed` means the reflector name (`name`, e.g.
///   `XRF757`) is looked up.
/// - On DMR/YSF/M17 an empty `typed` means there is no host: [`From::None`].
///
/// `name` is the DExtra reflector name; pass `""` when there is none.
pub fn pick(text: &[u8], net: Net, typed: &str, name: &str) -> Pick {
    let mut p = Pick {
        host: [0; HOST_MAX],
        host_len: 0,
        port: 0,
        from: From::None,
    };

    // The lookup key, and whether it came from the typed value (the
    // DMR/YSF/M17 bare-name case) rather than the reflector name.
    let key: &str;
    let key_from_typed: bool;
    if !typed.is_empty() {
        if typed.contains('.') {
            p.host_len = copy_into(&mut p.host, typed.as_bytes());
            p.from = From::Typed;
            return p;
        }
        key = typed; // a bare name to look up (DExtra's HOST too, #93)
        key_from_typed = true;
    } else if net != Net::Dextra {
        return p; // no name field there
    } else {
        key = name;
        key_from_typed = false;
    }

    if let Some(e) = find(text, key, net) {
        p.host_len = copy_into(&mut p.host, e.host().as_bytes());
        p.port = e.port;
        p.from = From::List;
        return p;
    }

    // A bare typed name not in the list is kept as typed.
    if key_from_typed {
        p.host_len = copy_into(&mut p.host, typed.as_bytes());
        p.from = From::Typed;
    }
    p
}
