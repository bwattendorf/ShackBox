//! APRS messages, acknowledgements, bulletins and announcements: parse and
//! build the `:` data type.
//!
//! Rules rebuilt in our own words from the APRS Protocol Reference 1.0.1
//! (29 Aug 2000), chapter 13 (telemetry definition messages) and chapter
//! 14 (messages, bulletins and announcements), and from WB4APR's
//! "Reply-ACK Mechanism" (aprs.org/aprs11/replyacks.txt, Dec 1999), part
//! of the APRS 1.1 addendum. See docs/PROVENANCE.md.
//!
//! The info field is `:` + a 9-character addressee padded with spaces +
//! `:` + text. A message may end in `{` and a message number of 1 to 5
//! letters or digits. With the reply-ack scheme the number field is
//! `{MM}` (the sender understands reply-acks, nothing to acknowledge) or
//! `{MM}AA` (and AA acknowledges our message AA). An acknowledgement is
//! the text `ack` + the number field as received; a rejection is `rej` +
//! the same.
//!
//! Nothing here allocates or panics; every length is fixed.

/// The addressee field is always this long (padded with spaces).
pub const ADDRESSEE_LEN: usize = 9;
/// Longest message or bulletin text (spec 1.0.1, chapter 14).
pub const TEXT_MAX: usize = 67;
/// Longest message number.
pub const ID_MAX: usize = 5;
/// Longest info field this module builds: `:` + 9 + `:` + 67 text +
/// `{MMMMM}AAAAA`.
pub const INFO_MAX: usize = 1 + ADDRESSEE_LEN + 1 + TEXT_MAX + 1 + ID_MAX + 1 + ID_MAX;

/// A message number: 1 to 5 ASCII letters or digits. Compared exactly
/// (the spec does not fold case, and an ack must echo the number).
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Id {
    b: [u8; ID_MAX],
    n: u8,
}

impl Id {
    /// A number from its characters; None unless 1..=5 letters or digits.
    pub fn new(s: &[u8]) -> Option<Id> {
        if s.is_empty() || s.len() > ID_MAX || !s.iter().all(u8::is_ascii_alphanumeric) {
            return None;
        }
        let mut id = Id::default();
        for (d, &c) in id.b.iter_mut().zip(s) {
            *d = c;
        }
        id.n = s.len() as u8;
        Some(id)
    }

    pub fn as_bytes(&self) -> &[u8] {
        self.b.get(..self.n as usize).unwrap_or(&[])
    }
}

/// The reply-ack part of a number field.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Reply {
    /// The old form: no `}` at all (`{MM`).
    None,
    /// `{MM}`: the sender understands reply-acks, nothing to acknowledge.
    Capable,
    /// `{MM}AA`: also acknowledges our message AA.
    Ack(Id),
}

/// Which telemetry definition message (chapter 13).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Telemetry {
    Parm,
    Unit,
    Eqns,
    Bits,
}

/// What a `:` info field is.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Kind<'a> {
    /// A message to the addressee (or to a group such as ALL or QST).
    Message {
        text: &'a [u8],
        id: Option<Id>,
        reply: Reply,
    },
    /// Acknowledges message `id` (`reply` is whatever followed `}`).
    Ack { id: Id, reply: Reply },
    /// Refuses message `id`.
    Rej { id: Id, reply: Reply },
    /// `BLN0`..`BLN9`; `group` is empty for a general bulletin, else the
    /// group name (`BLN4WX`), up to 5 characters.
    Bulletin {
        line: u8,
        group: &'a [u8],
        text: &'a [u8],
    },
    /// `BLNA`..`BLNZ`.
    Announcement { letter: u8, text: &'a [u8] },
    /// `NWS-xxxxx`: a weather service bulletin. `name` is after `NWS-`.
    /// Never acknowledged; any `{...}` at its end is a reference only and
    /// stays in the text.
    Nws { name: &'a [u8], text: &'a [u8] },
    /// `PARM.`, `UNIT.`, `EQNS.` or `BITS.`: telemetry definitions,
    /// addressed to the station sending the telemetry. Not for display.
    Telemetry { which: Telemetry, text: &'a [u8] },
}

/// A parsed `:` info field.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Message<'a> {
    /// The addressee with its padding removed, as received.
    pub addressee: &'a [u8],
    pub kind: Kind<'a>,
}

/// Is `s` a reply field: empty or 1..=5 letters/digits?
fn reply_field(s: &[u8]) -> Option<Reply> {
    if s.is_empty() {
        return Some(Reply::Capable);
    }
    Id::new(s).map(Reply::Ack)
}

/// A number field after `{` (or after `ack`/`rej`): `MM`, `MM}` or
/// `MM}AA`.
fn number_field(s: &[u8]) -> Option<(Id, Reply)> {
    match s.iter().position(|&c| c == b'}') {
        Some(i) => {
            let mm = Id::new(s.get(..i)?)?;
            let aa = reply_field(s.get(i + 1..)?)?;
            Some((mm, aa))
        }
        None => Some((Id::new(s)?, Reply::None)),
    }
}

fn trim_end(s: &[u8]) -> &[u8] {
    let n = s.iter().rposition(|&c| c != b' ').map_or(0, |i| i + 1);
    s.get(..n).unwrap_or(&[])
}

/// Drop a trailing CR and/or LF (some stations end lines with them).
fn chomp(mut s: &[u8]) -> &[u8] {
    while let Some((&c, rest)) = s.split_last() {
        if c == b'\r' || c == b'\n' {
            s = rest;
        } else {
            break;
        }
    }
    s
}

/// Parse an APRS info field of data type `:`. None for anything that is
/// not a well-formed message field (wrong length, no second colon, empty
/// addressee). Never panics, whatever the bytes.
pub fn parse(info: &[u8]) -> Option<Message<'_>> {
    if info.first() != Some(&b':') || info.get(1 + ADDRESSEE_LEN) != Some(&b':') {
        return None;
    }
    let raw = info.get(1..1 + ADDRESSEE_LEN)?;
    if raw.iter().any(|&c| !(0x20..0x7F).contains(&c) || c == b':') {
        return None;
    }
    let addressee = trim_end(raw);
    if addressee.is_empty() {
        return None;
    }
    let body = chomp(info.get(2 + ADDRESSEE_LEN..)?);
    Some(Message {
        addressee,
        kind: kind(addressee, body),
    })
}

fn kind<'a>(addressee: &'a [u8], body: &'a [u8]) -> Kind<'a> {
    // Telemetry definitions (chapter 13).
    for (tag, which) in [
        (&b"PARM."[..], Telemetry::Parm),
        (b"UNIT.", Telemetry::Unit),
        (b"EQNS.", Telemetry::Eqns),
        (b"BITS.", Telemetry::Bits),
    ] {
        if let Some(text) = body.strip_prefix(tag) {
            return Kind::Telemetry { which, text };
        }
    }
    // Bulletins and announcements.
    if let Some(rest) = addressee.strip_prefix(b"BLN") {
        match rest.split_first() {
            Some((&d, group)) if d.is_ascii_digit() && group.len() <= 5 => {
                return Kind::Bulletin {
                    line: d,
                    group,
                    text: body,
                };
            }
            Some((&l, [])) if l.is_ascii_uppercase() => {
                return Kind::Announcement {
                    letter: l,
                    text: body,
                };
            }
            _ => {}
        }
    }
    if let Some(name) = addressee.strip_prefix(b"NWS-") {
        return Kind::Nws { name, text: body };
    }
    // ack / rej: the whole rest must be a number field.
    for (tag, rej) in [(&b"ack"[..], false), (b"rej", true)] {
        if let Some(rest) = body.strip_prefix(tag) {
            if let Some((id, reply)) = number_field(rest) {
                return if rej {
                    Kind::Rej { id, reply }
                } else {
                    Kind::Ack { id, reply }
                };
            }
        }
    }
    // A message, with a number field after the last '{' if it is one.
    if let Some(i) = body.iter().rposition(|&c| c == b'{') {
        if let (Some(text), Some(field)) = (body.get(..i), body.get(i + 1..)) {
            if let Some((id, reply)) = number_field(field) {
                return Kind::Message {
                    text,
                    id: Some(id),
                    reply,
                };
            }
        }
    }
    Kind::Message {
        text: body,
        id: None,
        reply: Reply::None,
    }
}

/// Why a field could not be built.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum BuildError {
    /// Addressee empty, longer than 9, or with a space, colon or control
    /// character.
    Addressee,
    /// Text empty.
    Empty,
    /// Text longer than 67 characters.
    TooLong,
    /// A character the spec forbids in this text (`|`, `~`, `{` in a
    /// message; `|`, `~` in a bulletin) or a non-printable one.
    Forbidden(u8),
    /// Bad bulletin line, group or announcement letter.
    Bulletin,
    /// The output buffer is too small.
    Space,
}

struct Out<'a> {
    buf: &'a mut [u8],
    n: usize,
}

impl Out<'_> {
    fn put(&mut self, s: &[u8]) -> Result<(), BuildError> {
        let end = self.n.checked_add(s.len()).ok_or(BuildError::Space)?;
        let dst = self.buf.get_mut(self.n..end).ok_or(BuildError::Space)?;
        dst.copy_from_slice(s);
        self.n = end;
        Ok(())
    }
}

/// Write `:` + the addressee in upper case padded to 9 + `:`. Callsigns in
/// AX.25 are upper case, so we always send them so; received addressees
/// are compared without regard to case.
fn head(out: &mut Out, addressee: &[u8]) -> Result<(), BuildError> {
    if addressee.is_empty()
        || addressee.len() > ADDRESSEE_LEN
        || addressee
            .iter()
            .any(|&c| !(0x21..0x7F).contains(&c) || c == b':')
    {
        return Err(BuildError::Addressee);
    }
    let mut a = [b' '; ADDRESSEE_LEN];
    for (d, &c) in a.iter_mut().zip(addressee) {
        *d = c.to_ascii_uppercase();
    }
    out.put(b":")?;
    out.put(&a)?;
    out.put(b":")
}

fn check_text(text: &[u8], forbidden: &[u8]) -> Result<(), BuildError> {
    if text.is_empty() {
        return Err(BuildError::Empty);
    }
    if text.len() > TEXT_MAX {
        return Err(BuildError::TooLong);
    }
    if let Some(&c) = text
        .iter()
        .find(|&&c| !(0x20..0x7F).contains(&c) || forbidden.contains(&c))
    {
        return Err(BuildError::Forbidden(c));
    }
    Ok(())
}

fn put_number(out: &mut Out, id: &Id, reply: Reply) -> Result<(), BuildError> {
    out.put(id.as_bytes())?;
    match reply {
        Reply::None => Ok(()),
        Reply::Capable => out.put(b"}"),
        Reply::Ack(aa) => {
            out.put(b"}")?;
            out.put(aa.as_bytes())
        }
    }
}

/// Build a message: `:ADDRESSEE:text` and, with a number, `{MM` (or
/// `{MM}` / `{MM}AA` with the reply-ack form). Returns the length.
pub fn build_message(
    addressee: &[u8],
    text: &[u8],
    id: Option<&Id>,
    reply: Reply,
    out: &mut [u8],
) -> Result<usize, BuildError> {
    check_text(text, b"|~{")?;
    let mut o = Out { buf: out, n: 0 };
    head(&mut o, addressee)?;
    o.put(text)?;
    if let Some(id) = id {
        o.put(b"{")?;
        put_number(&mut o, id, reply)?;
    }
    Ok(o.n)
}

/// Build an acknowledgement (`rej` false) or a rejection of message `id`
/// from `addressee`. Echo the number field as it was received (`reply`
/// as parsed), so that old software, which keeps everything after `{` as
/// the number, still matches it.
pub fn build_ack(
    addressee: &[u8],
    id: &Id,
    reply: Reply,
    rej: bool,
    out: &mut [u8],
) -> Result<usize, BuildError> {
    let mut o = Out { buf: out, n: 0 };
    head(&mut o, addressee)?;
    o.put(if rej { b"rej" } else { b"ack" })?;
    put_number(&mut o, id, reply)?;
    Ok(o.n)
}

/// Build a bulletin: `line` `'0'..='9'`, `group` empty (general) or up to
/// 5 letters/digits.
pub fn build_bulletin(
    line: u8,
    group: &[u8],
    text: &[u8],
    out: &mut [u8],
) -> Result<usize, BuildError> {
    if !line.is_ascii_digit() || group.len() > 5 || !group.iter().all(u8::is_ascii_alphanumeric) {
        return Err(BuildError::Bulletin);
    }
    check_text(text, b"|~")?;
    let mut a = [0u8; ADDRESSEE_LEN];
    let mut n = 0;
    for &c in b"BLN".iter().chain(core::iter::once(&line)).chain(group) {
        if let Some(d) = a.get_mut(n) {
            *d = c;
            n += 1;
        }
    }
    let mut o = Out { buf: out, n: 0 };
    head(&mut o, a.get(..n).unwrap_or(&[]))?;
    o.put(text)?;
    Ok(o.n)
}

/// Build an announcement: `letter` `'A'..='Z'`.
pub fn build_announcement(letter: u8, text: &[u8], out: &mut [u8]) -> Result<usize, BuildError> {
    if !letter.is_ascii_uppercase() {
        return Err(BuildError::Bulletin);
    }
    check_text(text, b"|~")?;
    let mut o = Out { buf: out, n: 0 };
    head(&mut o, &[b'B', b'L', b'N', letter])?;
    o.put(text)?;
    Ok(o.n)
}
