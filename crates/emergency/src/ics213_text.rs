//! A plain-text layout of the ICS-213 General Message that can be read
//! back: for a Winlink message body, a packet BBS message and the card.
//!
//! [`build`] writes one `LABEL: value` line a field between a start line
//! and an end line; the message and the reply follow their label on lines
//! of their own and end with `END MESSAGE` / `END REPLY`, their lines kept
//! as they are. [`parse`] reads it back into the same form. Our own
//! layout, ShackBox to ShackBox (or a person reading it): it is not any
//! other program's form format.
//!
//! ```text
//! ICS-213 GENERAL MESSAGE
//! INCIDENT: Test County Flood Exercise
//! TO NAME: Jane Example
//! TO POSITION: EOC Logistics Chief
//! FROM NAME: W1BAW
//! FROM POSITION: Shelter 2 Radio Operator
//! SUBJECT: Supplies needed at Shelter 2
//! DATE: 2026-12-17
//! TIME: 1553
//! MESSAGE:
//! Shelter 2 has 85 residents. Need:
//! 40 cots
//! END MESSAGE
//! END ICS-213
//! ```
//!
//! Empty optional fields are left out. Every label line is at most 80
//! characters (the longest label, 20, plus the longest value, 60); message
//! and reply lines at most the `body_width` given (40..=120), printable
//! ASCII only, so the text fits the BBS's 120-character, printable-only
//! lines. [`wrap_body`] makes a long body fit first. Trailing spaces on
//! body lines are not sent (and are dropped when read).

use crate::ics213::{Block, FormError, Ics213, MESSAGE_MAX, NAME_MAX};
use crate::text::{trim, valid_date, Body, Out, Text, TextError};

/// The first line.
pub const START: &[u8] = b"ICS-213 GENERAL MESSAGE";
/// The last line.
pub const END: &[u8] = b"END ICS-213";
const END_MESSAGE: &[u8] = b"END MESSAGE";
const END_REPLY: &[u8] = b"END REPLY";

/// The field labels, in the order written.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Label {
    Incident,
    ToName,
    ToPosition,
    FromName,
    FromPosition,
    Subject,
    Date,
    Time,
    Message,
    ApprovedName,
    ApprovedPosition,
    ApprovedSignature,
    Reply,
    RepliedName,
    RepliedPosition,
    RepliedSignature,
    ReplyDate,
    ReplyTime,
}

const LABELS: [(Label, &[u8]); 18] = [
    (Label::Incident, b"INCIDENT"),
    (Label::ToName, b"TO NAME"),
    (Label::ToPosition, b"TO POSITION"),
    (Label::FromName, b"FROM NAME"),
    (Label::FromPosition, b"FROM POSITION"),
    (Label::Subject, b"SUBJECT"),
    (Label::Date, b"DATE"),
    (Label::Time, b"TIME"),
    (Label::Message, b"MESSAGE"),
    (Label::ApprovedName, b"APPROVED NAME"),
    (Label::ApprovedPosition, b"APPROVED POSITION"),
    (Label::ApprovedSignature, b"APPROVED SIGNATURE"),
    (Label::Reply, b"REPLY"),
    (Label::RepliedName, b"REPLIED NAME"),
    (Label::RepliedPosition, b"REPLIED POSITION"),
    (Label::RepliedSignature, b"REPLIED SIGNATURE"),
    (Label::ReplyDate, b"REPLY DATE"),
    (Label::ReplyTime, b"REPLY TIME"),
];

impl Label {
    /// Every label, in the order written.
    pub const ALL: [Label; 18] = [
        Label::Incident,
        Label::ToName,
        Label::ToPosition,
        Label::FromName,
        Label::FromPosition,
        Label::Subject,
        Label::Date,
        Label::Time,
        Label::Message,
        Label::ApprovedName,
        Label::ApprovedPosition,
        Label::ApprovedSignature,
        Label::Reply,
        Label::RepliedName,
        Label::RepliedPosition,
        Label::RepliedSignature,
        Label::ReplyDate,
        Label::ReplyTime,
    ];

    /// The label as written.
    pub fn text(self) -> &'static [u8] {
        LABELS
            .iter()
            .find(|(l, _)| *l == self)
            .map(|(_, t)| *t)
            .unwrap_or(b"")
    }

    /// Which block of the form the label belongs to.
    pub fn block(self) -> Block {
        match self {
            Label::Incident => Block::Incident,
            Label::ToName | Label::ToPosition => Block::To,
            Label::FromName | Label::FromPosition => Block::From,
            Label::Subject => Block::Subject,
            Label::Date => Block::Date,
            Label::Time => Block::Time,
            Label::Message => Block::Message,
            Label::ApprovedName | Label::ApprovedPosition | Label::ApprovedSignature => {
                Block::ApprovedBy
            }
            Label::Reply => Block::Reply,
            _ => Block::RepliedBy,
        }
    }

    /// The label for `s`, any case, spaces around it ignored.
    pub fn parse(s: &[u8]) -> Option<Label> {
        let s = trim(s);
        LABELS
            .iter()
            .find(|(_, t)| t.eq_ignore_ascii_case(s))
            .map(|(l, _)| *l)
    }
}

/// Writing choices.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct BuildOpts {
    /// Longest message or reply line, 40..=120.
    pub body_width: u8,
    /// CR LF line ends (true) or LF.
    pub crlf: bool,
}

impl Default for BuildOpts {
    fn default() -> Self {
        BuildOpts {
            body_width: 80,
            crlf: true,
        }
    }
}

/// Why [`build`] refused.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum BuildError {
    /// The form itself (see [`Ics213::validate`]).
    Form(FormError),
    /// `body_width` outside 40..=120.
    Width,
    /// A message or reply line is longer than `body_width` (use
    /// [`wrap_body`]).
    LineTooLong(Block),
    /// A message or reply line reads as an end line (`END MESSAGE`,
    /// `END REPLY` or `END ICS-213`, any case) and would cut it short.
    ReservedLine(Block),
    /// The buffer is too small.
    NoRoom,
}

/// Why [`parse`] refused, with the 1-based line of the input where that
/// applies (0 when it does not).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct ParseError {
    pub line: u32,
    pub kind: ParseErrorKind,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum ParseErrorKind {
    /// No `ICS-213 GENERAL MESSAGE` line.
    NoStart,
    /// The text ends before `END ICS-213` (or inside a message or reply).
    NoEnd,
    /// A line that is neither `LABEL: value` nor in a message or reply.
    NotALabel,
    /// A label this layout does not have.
    UnknownLabel,
    /// The same label twice.
    Repeated,
    /// A value too long for its field, or not printable ASCII.
    Value(TextError),
    /// A date or time that cannot be read.
    BadDateTime,
    /// Read, but the form is not complete or consistent.
    Form(FormError),
}

fn bad(line: u32, kind: ParseErrorKind) -> ParseError {
    ParseError { line, kind }
}

fn is_reserved(line: &[u8], end_of_block: &[u8]) -> bool {
    let t = trim(line);
    t.eq_ignore_ascii_case(end_of_block) || t.eq_ignore_ascii_case(END)
}

fn rtrim(mut s: &[u8]) -> &[u8] {
    while let [rest @ .., b' ' | b'\t'] = s {
        s = rest;
    }
    s
}

/// Write `form` in the layout. Checks the form first.
pub fn build(form: &Ics213, opts: BuildOpts, out: &mut [u8]) -> Result<usize, BuildError> {
    form.validate().map_err(BuildError::Form)?;
    if !(40..=120).contains(&opts.body_width) {
        return Err(BuildError::Width);
    }
    let width = usize::from(opts.body_width);
    for (body, block, end) in [
        (&form.message, Block::Message, END_MESSAGE),
        (&form.reply, Block::Reply, END_REPLY),
    ] {
        for line in body.lines() {
            if rtrim(line).len() > width {
                return Err(BuildError::LineTooLong(block));
            }
            if is_reserved(line, end) {
                return Err(BuildError::ReservedLine(block));
            }
        }
    }
    let nl: &[u8] = if opts.crlf { b"\r\n" } else { b"\n" };
    let mut o = Out::new(out);
    let line = |o: &mut Out, s: &[u8]| {
        o.bytes(s);
        o.bytes(nl);
    };
    let field = |o: &mut Out, l: Label, v: &[u8]| {
        if !v.is_empty() {
            o.bytes(l.text());
            o.bytes(b": ");
            o.bytes(v);
            o.bytes(nl);
        }
    };
    let body = |o: &mut Out, l: Label, b: &Body<MESSAGE_MAX>, end: &[u8]| {
        o.bytes(l.text());
        o.bytes(b":");
        o.bytes(nl);
        for ln in b.lines() {
            o.bytes(rtrim(ln));
            o.bytes(nl);
        }
        o.bytes(end);
        o.bytes(nl);
    };
    line(&mut o, START);
    field(&mut o, Label::Incident, form.incident.as_bytes());
    field(&mut o, Label::ToName, form.to.name.as_bytes());
    field(&mut o, Label::ToPosition, form.to.position.as_bytes());
    field(&mut o, Label::FromName, form.from.name.as_bytes());
    field(&mut o, Label::FromPosition, form.from.position.as_bytes());
    field(&mut o, Label::Subject, form.subject.as_bytes());
    let mut d = [0u8; 10];
    field(&mut o, Label::Date, date_text(form.date, &mut d));
    let mut t = [0u8; 4];
    field(&mut o, Label::Time, hhmm_text(form.time, &mut t));
    body(&mut o, Label::Message, &form.message, END_MESSAGE);
    field(
        &mut o,
        Label::ApprovedName,
        form.approved_by.name.as_bytes(),
    );
    field(
        &mut o,
        Label::ApprovedPosition,
        form.approved_by.position.as_bytes(),
    );
    field(
        &mut o,
        Label::ApprovedSignature,
        form.approved_sig.as_bytes(),
    );
    if !form.reply.is_blank() {
        body(&mut o, Label::Reply, &form.reply, END_REPLY);
        field(&mut o, Label::RepliedName, form.replied_by.name.as_bytes());
        field(
            &mut o,
            Label::RepliedPosition,
            form.replied_by.position.as_bytes(),
        );
        field(&mut o, Label::RepliedSignature, form.replied_sig.as_bytes());
        let mut d = [0u8; 10];
        field(&mut o, Label::ReplyDate, date_text(form.reply_date, &mut d));
        let mut t = [0u8; 4];
        field(&mut o, Label::ReplyTime, hhmm_text(form.reply_time, &mut t));
    }
    line(&mut o, END);
    o.done().ok_or(BuildError::NoRoom)
}

fn date_text(d: u32, buf: &mut [u8; 10]) -> &[u8] {
    let mut o = Out::new(buf);
    o.number(d / 10_000, 4);
    o.bytes(b"-");
    o.number(d / 100 % 100, 2);
    o.bytes(b"-");
    o.number(d % 100, 2);
    let n = o.len();
    buf.get(..n).unwrap_or(&[])
}

fn hhmm_text(t: u16, buf: &mut [u8; 4]) -> &[u8] {
    let mut o = Out::new(buf);
    o.number(u32::from(t), 4);
    let n = o.len();
    buf.get(..n).unwrap_or(&[])
}

fn digits(s: &[u8]) -> Option<u32> {
    if s.is_empty() || s.len() > 9 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    Some(s.iter().fold(0u32, |n, &b| n * 10 + u32::from(b - b'0')))
}

/// A date as `YYYY-MM-DD`, `YYYYMMDD` or the paper form's month/day/year
/// (`MM/DD/YYYY`, one-digit month and day allowed). `YYYYMMDD` if it is a
/// real date.
pub fn parse_date(s: &[u8]) -> Option<u32> {
    let s = trim(s);
    let d = if s.len() == 8 && s.iter().all(u8::is_ascii_digit) {
        digits(s)?
    } else if let [y @ .., b'-', m1, m2, b'-', d1, d2] = s {
        digits(y)? * 10_000 + digits(&[*m1, *m2])? * 100 + digits(&[*d1, *d2])?
    } else {
        let mut it = s.split(|&b| b == b'/');
        let (m, d, y) = (it.next()?, it.next()?, it.next()?);
        if it.next().is_some() || m.len() > 2 || d.len() > 2 || y.len() != 4 {
            return None;
        }
        digits(y)? * 10_000 + digits(m)? * 100 + digits(d)?
    };
    valid_date(d).then_some(d)
}

/// A 24-hour time as `HHMM` or `HH:MM`.
pub fn parse_time(s: &[u8]) -> Option<u16> {
    let s = trim(s);
    let t = match s {
        [h1, h2, b':', m1, m2] | [h1, h2, m1, m2] => digits(&[*h1, *h2, *m1, *m2])?,
        _ => return None,
    };
    let t = u16::try_from(t).ok()?;
    (t < 2400 && t % 100 < 60).then_some(t)
}

/// Read the layout from `src` (CR LF or LF). Lines before the start line
/// (a Winlink or BBS header, a greeting) and after the end line are
/// ignored. `form` is overwritten only when the whole text reads and the
/// form checks.
pub fn parse(src: &[u8], form: &mut Ics213) -> Result<(), ParseError> {
    let mut f = Ics213::EMPTY;
    let mut seen = [false; LABELS.len()];
    let mut lines = src
        .split(|&b| b == b'\n')
        .map(|l| l.strip_suffix(b"\r").unwrap_or(l))
        .zip(1u32..);
    let mut started = false;
    for (l, _) in lines.by_ref() {
        if trim(l).eq_ignore_ascii_case(START) {
            started = true;
            break;
        }
    }
    if !started {
        return Err(bad(0, ParseErrorKind::NoStart));
    }
    let mut last = 0u32;
    while let Some((l, n)) = lines.next() {
        last = n;
        if trim(l).eq_ignore_ascii_case(END) {
            return match f.validate() {
                Ok(()) => {
                    *form = f;
                    Ok(())
                }
                Err(e) => Err(bad(0, ParseErrorKind::Form(e))),
            };
        }
        if trim(l).is_empty() {
            continue;
        }
        let Some(colon) = l.iter().position(|&b| b == b':') else {
            return Err(bad(n, ParseErrorKind::NotALabel));
        };
        let (name, rest) = l.split_at(colon);
        let value = trim(rest.get(1..).unwrap_or(&[]));
        let label = Label::parse(name).ok_or(bad(n, ParseErrorKind::UnknownLabel))?;
        let idx = LABELS.iter().position(|(x, _)| *x == label).unwrap_or(0);
        if let Some(s) = seen.get_mut(idx) {
            if *s {
                return Err(bad(n, ParseErrorKind::Repeated));
            }
            *s = true;
        }
        let set = |t: &mut Text<NAME_MAX>| {
            t.try_set(value)
                .map_err(|e| bad(n, ParseErrorKind::Value(e)))
        };
        match label {
            Label::Incident => set(&mut f.incident)?,
            Label::ToName => set(&mut f.to.name)?,
            Label::ToPosition => set(&mut f.to.position)?,
            Label::FromName => set(&mut f.from.name)?,
            Label::FromPosition => set(&mut f.from.position)?,
            Label::ApprovedName => set(&mut f.approved_by.name)?,
            Label::ApprovedPosition => set(&mut f.approved_by.position)?,
            Label::ApprovedSignature => set(&mut f.approved_sig)?,
            Label::RepliedName => set(&mut f.replied_by.name)?,
            Label::RepliedPosition => set(&mut f.replied_by.position)?,
            Label::RepliedSignature => set(&mut f.replied_sig)?,
            Label::Subject => f
                .subject
                .try_set(value)
                .map_err(|e| bad(n, ParseErrorKind::Value(e)))?,
            Label::Date | Label::ReplyDate => {
                let d = parse_date(value).ok_or(bad(n, ParseErrorKind::BadDateTime))?;
                if label == Label::Date {
                    f.date = d;
                } else {
                    f.reply_date = d;
                }
            }
            Label::Time | Label::ReplyTime => {
                let t = parse_time(value).ok_or(bad(n, ParseErrorKind::BadDateTime))?;
                if label == Label::Time {
                    f.time = t;
                } else {
                    f.reply_time = t;
                }
            }
            Label::Message | Label::Reply => {
                if !value.is_empty() {
                    return Err(bad(n, ParseErrorKind::NotALabel));
                }
                let end = if label == Label::Message {
                    END_MESSAGE
                } else {
                    END_REPLY
                };
                let mut buf = [0u8; MESSAGE_MAX];
                let mut o = Out::new(&mut buf);
                let mut closed = false;
                let mut first = true;
                for (bl, bn) in lines.by_ref() {
                    last = bn;
                    if trim(bl).eq_ignore_ascii_case(end) {
                        closed = true;
                        break;
                    }
                    if trim(bl).eq_ignore_ascii_case(END) {
                        return Err(bad(bn, ParseErrorKind::NoEnd));
                    }
                    if !first {
                        o.bytes(b"\n");
                    }
                    o.bytes(rtrim(bl));
                    first = false;
                }
                if !closed {
                    return Err(bad(last, ParseErrorKind::NoEnd));
                }
                let len = o
                    .done()
                    .ok_or(bad(last, ParseErrorKind::Value(TextError::TooLong)))?;
                let text = buf.get(..len).unwrap_or(&[]);
                let target = if label == Label::Message {
                    &mut f.message
                } else {
                    &mut f.reply
                };
                target
                    .try_set(text)
                    .map_err(|e| bad(n, ParseErrorKind::Value(e)))?;
            }
        }
    }
    Err(bad(last, ParseErrorKind::NoEnd))
}

/// Re-wrap `src` so no line is longer than `width` (40..=120), keeping its
/// own line breaks and blank lines; the result goes to `body`. For a body
/// typed or received with long lines, before [`build`]. Refused (body
/// unchanged) if the width is out of range or the result does not fit.
pub fn wrap_body(src: &[u8], width: u8, body: &mut Body<MESSAGE_MAX>) -> Result<(), TextError> {
    if !(40..=120).contains(&width) {
        return Err(TextError::TooLong);
    }
    let mut buf = [0u8; MESSAGE_MAX];
    let n =
        crate::wrap::wrap(src, usize::from(width), 0, b"\n", &mut buf).ok_or(TextError::TooLong)?;
    let text = buf.get(..n).unwrap_or(&[]);
    // wrap() ends every line with LF; the body keeps no final one.
    body.try_set(text.strip_suffix(b"\n").unwrap_or(text))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::ics213::Problem;

    fn set<const N: usize>(t: &mut Text<N>, s: &str) {
        assert!(t.try_set(s.as_bytes()).is_ok(), "{s}");
    }
    fn setb(t: &mut Body<MESSAGE_MAX>, s: &str) {
        assert!(t.try_set(s.as_bytes()).is_ok(), "{s}");
    }

    fn form() -> Ics213 {
        let mut f = Ics213::default();
        set(&mut f.incident, "Test County Flood Exercise");
        set(&mut f.to.name, "Jane Example");
        set(&mut f.to.position, "EOC Logistics Chief");
        set(&mut f.from.name, "W1BAW");
        set(&mut f.from.position, "Shelter 2 Radio Operator");
        set(&mut f.subject, "Supplies needed at Shelter 2");
        f.date = 20261217;
        f.time = 1553;
        setb(
            &mut f.message,
            "Shelter 2 has 85 residents. Need by 2000 local:\n\
             - 40 cots\n- 200 bottles of water\n- one generator\n\n\
             Elm Street is flooded; use the north entrance.",
        );
        f
    }

    fn full() -> Ics213 {
        let mut f = form();
        set(&mut f.approved_by.name, "John Sample");
        set(&mut f.approved_by.position, "Shelter Manager");
        set(&mut f.approved_sig, "/s/ J. Sample");
        setb(
            &mut f.reply,
            "Cots and water on the way, ETA 1900.\nGenerator tomorrow.",
        );
        set(&mut f.replied_by.name, "Jane Example");
        set(&mut f.replied_by.position, "EOC Logistics Chief");
        set(&mut f.replied_sig, "/s/ Jane Example");
        f.reply_date = 20261218;
        f.reply_time = 905;
        f
    }

    fn b(f: &Ics213, opts: BuildOpts) -> Vec<u8> {
        let mut buf = vec![0u8; 8192];
        match build(f, opts, &mut buf) {
            Ok(n) => buf[..n].to_vec(),
            Err(e) => panic!("{e:?}"),
        }
    }

    fn p(src: &[u8]) -> Result<Ics213, ParseError> {
        let mut f = Ics213::EMPTY;
        parse(src, &mut f).map(|()| f)
    }

    #[test]
    fn round_trips() {
        for f in [form(), full()] {
            for crlf in [true, false] {
                for body_width in [48u8, 80, 120] {
                    let s = b(&f, BuildOpts { body_width, crlf });
                    assert_eq!(p(&s), Ok(f), "{}", String::from_utf8_lossy(&s));
                    // Every label line within 80, body lines within the width.
                    for line in s.split(|&c| c == b'\n') {
                        assert!(line.len() <= 81, "{line:?}");
                        assert!(line
                            .iter()
                            .all(|c| (0x20..=0x7E).contains(c) || *c == b'\r'));
                    }
                }
            }
        }
    }

    #[test]
    fn layout_is_as_documented() {
        let s = String::from_utf8(b(
            &full(),
            BuildOpts {
                body_width: 80,
                crlf: false,
            },
        ))
        .unwrap_or_default();
        let want = "ICS-213 GENERAL MESSAGE\n\
INCIDENT: Test County Flood Exercise\n\
TO NAME: Jane Example\n\
TO POSITION: EOC Logistics Chief\n\
FROM NAME: W1BAW\n\
FROM POSITION: Shelter 2 Radio Operator\n\
SUBJECT: Supplies needed at Shelter 2\n\
DATE: 2026-12-17\n\
TIME: 1553\n\
MESSAGE:\n\
Shelter 2 has 85 residents. Need by 2000 local:\n\
- 40 cots\n- 200 bottles of water\n- one generator\n\n\
Elm Street is flooded; use the north entrance.\n\
END MESSAGE\n\
APPROVED NAME: John Sample\n\
APPROVED POSITION: Shelter Manager\n\
APPROVED SIGNATURE: /s/ J. Sample\n\
REPLY:\n\
Cots and water on the way, ETA 1900.\nGenerator tomorrow.\n\
END REPLY\n\
REPLIED NAME: Jane Example\n\
REPLIED POSITION: EOC Logistics Chief\n\
REPLIED SIGNATURE: /s/ Jane Example\n\
REPLY DATE: 2026-12-18\n\
REPLY TIME: 0905\n\
END ICS-213\n";
        assert_eq!(s, want);
    }

    #[test]
    fn longest_values_round_trip() {
        let mut f = full();
        let n40 = "N".repeat(40);
        for t in [
            &mut f.incident,
            &mut f.to.name,
            &mut f.to.position,
            &mut f.from.name,
            &mut f.from.position,
            &mut f.approved_by.name,
            &mut f.approved_by.position,
            &mut f.approved_sig,
            &mut f.replied_by.name,
            &mut f.replied_by.position,
            &mut f.replied_sig,
        ] {
            set(t, &n40);
        }
        set(&mut f.subject, &"S".repeat(60));
        // A long body: the most lines that fit, each at the width.
        let line = "W".repeat(47);
        let body = vec![line.as_str(); MESSAGE_MAX / 48].join("\n");
        setb(&mut f.message, &body);
        setb(&mut f.reply, &body);
        let s = b(
            &f,
            BuildOpts {
                body_width: 48,
                crlf: true,
            },
        );
        for l in s.split(|&c| c == b'\n') {
            assert!(l.len() <= 81);
        }
        assert_eq!(p(&s), Ok(f));
    }

    #[test]
    fn reads_leniently_around_the_form() {
        let src = b"Date: Thu, 17 Dec 2026\r\nFrom: W1BAW\r\n\r\nPlease see below.\r\n\
            ics-213 general message\r\n\
            to name:   Jane Example  \r\n\
            From Name: W1BAW\r\n\
            subject: Supplies\r\n\
            date: 12/17/2026\r\n\
            TIME: 15:53\r\n\
            \r\n\
            Message:\r\n\
            Line one   \r\n\
            end message\r\n\
            END ICS-213\r\n\
            73 de W1BAW\r\n";
        let f = match p(src) {
            Ok(f) => f,
            Err(e) => panic!("{e:?}"),
        };
        assert_eq!(f.to.name.as_str(), "Jane Example");
        assert_eq!(f.date, 20261217);
        assert_eq!(f.time, 1553);
        assert_eq!(f.message.as_str(), "Line one");
        assert_eq!(parse_date(b"2026-12-17"), Some(20261217));
        assert_eq!(parse_date(b"20261217"), Some(20261217));
        assert_eq!(parse_date(b"1/2/2027"), Some(20270102));
        assert_eq!(parse_date(b"2/30/2027"), None);
        assert_eq!(parse_date(b"12/17/26"), None);
        assert_eq!(parse_time(b"2400"), None);
        assert_eq!(parse_time(b"0960"), None);
        assert_eq!(parse_time(b"9:05"), None);
    }

    #[test]
    fn parse_errors_name_the_line() {
        let good = b(
            &form(),
            BuildOpts {
                body_width: 80,
                crlf: false,
            },
        );
        let good = String::from_utf8(good).unwrap_or_default();
        let e = |s: &str| p(s.as_bytes()).err();
        assert_eq!(e("hello\n"), Some(bad(0, ParseErrorKind::NoStart)));
        let cut = good.replace("END ICS-213\n", "");
        assert!(matches!(
            e(&cut),
            Some(ParseError {
                kind: ParseErrorKind::NoEnd,
                ..
            })
        ));
        let no_end_msg = good.replace("END MESSAGE\n", "");
        assert!(matches!(
            e(&no_end_msg),
            Some(ParseError {
                kind: ParseErrorKind::NoEnd,
                ..
            })
        ));
        let unknown = good.replace("SUBJECT:", "TOPIC:");
        assert_eq!(e(&unknown), Some(bad(7, ParseErrorKind::UnknownLabel)));
        let twice = good.replace("TIME: 1553\n", "TIME: 1553\nTIME: 1554\n");
        assert_eq!(e(&twice), Some(bad(10, ParseErrorKind::Repeated)));
        let nolabel = good.replace("TIME: 1553\n", "TIME 1553\n");
        assert_eq!(e(&nolabel), Some(bad(9, ParseErrorKind::NotALabel)));
        let baddate = good.replace("2026-12-17", "2026-13-17");
        assert_eq!(e(&baddate), Some(bad(8, ParseErrorKind::BadDateTime)));
        let long = good.replace("Supplies needed at Shelter 2", &"S".repeat(61));
        assert_eq!(
            e(&long),
            Some(bad(7, ParseErrorKind::Value(TextError::TooLong)))
        );
        let nosubj = good.replace("SUBJECT: Supplies needed at Shelter 2\n", "");
        assert!(matches!(
            e(&nosubj),
            Some(ParseError {
                kind: ParseErrorKind::Form(FormError {
                    block: Block::Subject,
                    problem: Problem::Missing
                }),
                ..
            })
        ));
        // The form handed in is untouched on an error.
        let mut f = full();
        assert!(parse(nosubj.as_bytes(), &mut f).is_err());
        assert_eq!(f, full());
    }

    #[test]
    fn build_refusals() {
        let mut buf = [0u8; 4096];
        let mut f = form();
        setb(&mut f.message, &"L".repeat(81));
        assert_eq!(
            build(&f, BuildOpts::default(), &mut buf),
            Err(BuildError::LineTooLong(Block::Message))
        );
        setb(&mut f.message, "first\n  end message \nlast");
        assert_eq!(
            build(&f, BuildOpts::default(), &mut buf),
            Err(BuildError::ReservedLine(Block::Message))
        );
        setb(&mut f.message, "first\nEND ICS-213");
        assert_eq!(
            build(&f, BuildOpts::default(), &mut buf),
            Err(BuildError::ReservedLine(Block::Message))
        );
        let f = form();
        for w in [39u8, 121] {
            assert_eq!(
                build(
                    &f,
                    BuildOpts {
                        body_width: w,
                        crlf: true
                    },
                    &mut buf
                ),
                Err(BuildError::Width)
            );
        }
        let n = match build(&f, BuildOpts::default(), &mut buf) {
            Ok(n) => n,
            Err(e) => panic!("{e:?}"),
        };
        let mut small = vec![0u8; n - 1];
        assert_eq!(
            build(&f, BuildOpts::default(), &mut small),
            Err(BuildError::NoRoom)
        );
        let mut g = form();
        g.subject = Text::new();
        assert!(matches!(
            build(&g, BuildOpts::default(), &mut buf),
            Err(BuildError::Form(_))
        ));
    }

    #[test]
    fn wrap_body_then_build_round_trips() {
        let mut f = form();
        let long = "Water is needed at the north shelter before dark. ".repeat(12);
        let src = format!("{long}\n\nThanks.");
        assert!(wrap_body(src.as_bytes(), 60, &mut f.message).is_ok());
        let s = b(
            &f,
            BuildOpts {
                body_width: 60,
                crlf: true,
            },
        );
        assert_eq!(p(&s), Ok(f));
        let a: Vec<&str> = f.message.as_str().split_whitespace().collect();
        let b2: Vec<&str> = src.split_whitespace().collect();
        assert_eq!(a, b2);
        assert_eq!(wrap_body(b"x", 30, &mut f.message), Err(TextError::TooLong));
    }

    #[test]
    fn junk_never_panics() {
        // Deterministic random bytes and mutations of a good layout.
        let good = b(&full(), BuildOpts::default());
        let mut seed = 0x2545_F491_4F6C_DD1Du64;
        let mut next = || {
            seed ^= seed << 13;
            seed ^= seed >> 7;
            seed ^= seed << 17;
            seed
        };
        for _ in 0..20_000 {
            let mut v = good.clone();
            for _ in 0..(next() % 6) {
                let i = (next() as usize) % v.len().max(1);
                match next() % 4 {
                    0 if !v.is_empty() => v[i] = next() as u8,
                    0 => {}
                    1 if !v.is_empty() => {
                        v.remove(i);
                    }
                    1 => {}
                    2 => v.insert(i, b"\n:"[(next() % 2) as usize]),
                    _ => v.truncate(i),
                }
            }
            let mut f = Ics213::EMPTY;
            let _ = parse(&v, &mut f);
        }
        for len in 0..300 {
            let v: Vec<u8> = (0..len).map(|_| next() as u8).collect();
            let mut f = Ics213::EMPTY;
            assert!(parse(&v, &mut f).is_err());
        }
    }

    #[test]
    fn labels_map_to_blocks() {
        for ((l, t), a) in LABELS.into_iter().zip(Label::ALL) {
            assert_eq!(l, a);
            assert_eq!(Label::parse(t), Some(l));
            assert_eq!(l.text(), t);
        }
        assert_eq!(Label::ReplyTime.block(), Block::RepliedBy);
        assert_eq!(Label::ApprovedSignature.block(), Block::ApprovedBy);
    }
}
