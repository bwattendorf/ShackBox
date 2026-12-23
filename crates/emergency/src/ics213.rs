//! The ICS-213 General Message form.
//!
//! The blocks follow the public FEMA ICS 213 form (US government, public
//! domain; see docs/PROVENANCE.md): 1 Incident Name (optional), 2 To
//! (name and position), 3 From (name and position), 4 Subject, 5 Date,
//! 6 Time, 7 Message, 8 Approved by (name, position/title), 9 Reply,
//! 10 Replied by (name, position/title) with its date and time. Blocks 2
//! to 7 are required. The paper form's signature boxes (blocks 8 and 10)
//! cannot be carried in text; an optional typed signature (for example
//! "/s/ J. Example") stands in for them.
//!
//! The message and the reply may hold line breaks (a list of supplies, say):
//! they are kept as lines.
//!
//! [`Ics213::render`] writes plain text with every line at most a given
//! width, ready to send over packet later. **Nothing here sends it.**

use crate::text::{valid_date, Body, Out, Text};

pub const NAME_MAX: usize = 40;
pub const SUBJECT_MAX: usize = 60;
pub const MESSAGE_MAX: usize = 1000;

/// A name and a position (either may be empty; a required block needs at
/// least one).
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Person {
    pub name: Text<NAME_MAX>,
    pub position: Text<NAME_MAX>,
}

impl Person {
    pub const EMPTY: Person = Person {
        name: Text::new(),
        position: Text::new(),
    };

    pub fn is_empty(&self) -> bool {
        self.name.is_empty() && self.position.is_empty()
    }
}

/// The form.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Ics213 {
    /// 1. Incident name (optional).
    pub incident: Text<NAME_MAX>,
    /// 2. To.
    pub to: Person,
    /// 3. From.
    pub from: Person,
    /// 4. Subject.
    pub subject: Text<SUBJECT_MAX>,
    /// 5. Date, YYYYMMDD.
    pub date: u32,
    /// 6. Time, HHMM (24 hour).
    pub time: u16,
    /// 7. Message (lines kept).
    pub message: Body<MESSAGE_MAX>,
    /// 8. Approved by (optional).
    pub approved_by: Person,
    /// Block 8's typed signature (optional; needs a name or position in
    /// `approved_by`).
    pub approved_sig: Text<NAME_MAX>,
    /// 9. Reply (optional, lines kept).
    pub reply: Body<MESSAGE_MAX>,
    /// 10. Replied by: needed when there is a reply.
    pub replied_by: Person,
    /// Block 10's typed signature (optional, only with a reply).
    pub replied_sig: Text<NAME_MAX>,
    /// 10. Reply date, YYYYMMDD (needed with a reply).
    pub reply_date: u32,
    /// 10. Reply time, HHMM (needed with a reply).
    pub reply_time: u16,
}

/// Which block.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Block {
    Incident = 1,
    To = 2,
    From = 3,
    Subject = 4,
    Date = 5,
    Time = 6,
    Message = 7,
    ApprovedBy = 8,
    Reply = 9,
    RepliedBy = 10,
}

/// What is wrong with a block.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Problem {
    /// A required block is empty.
    Missing,
    /// A date or time that does not exist.
    Invalid,
    /// Replied-by block filled with no reply, or a reply with no
    /// replied-by.
    ReplyMismatch,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct FormError {
    pub block: Block,
    pub problem: Problem,
}

/// Rendering choices.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct RenderOpts {
    /// Longest line, 40..=120 characters.
    pub width: u8,
    /// CR LF line ends (true) or LF.
    pub crlf: bool,
}

impl Default for RenderOpts {
    fn default() -> Self {
        RenderOpts {
            width: 64,
            crlf: true,
        }
    }
}

/// Why rendering failed.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum RenderError {
    Form(FormError),
    /// Width outside 40..=120.
    Width,
    /// The buffer is too small.
    NoRoom,
}

fn valid_hhmm(t: u16) -> bool {
    t < 2400 && t % 100 < 60
}

impl Ics213 {
    /// An empty form (also `Default`), usable in a `static`.
    pub const EMPTY: Ics213 = Ics213 {
        incident: Text::new(),
        to: Person::EMPTY,
        from: Person::EMPTY,
        subject: Text::new(),
        date: 0,
        time: 0,
        message: Body::new(),
        approved_by: Person::EMPTY,
        approved_sig: Text::new(),
        reply: Body::new(),
        replied_by: Person::EMPTY,
        replied_sig: Text::new(),
        reply_date: 0,
        reply_time: 0,
    };

    /// The first problem, block by block.
    pub fn validate(&self) -> Result<(), FormError> {
        let err = |block, problem| Err(FormError { block, problem });
        if self.to.is_empty() {
            return err(Block::To, Problem::Missing);
        }
        if self.from.is_empty() {
            return err(Block::From, Problem::Missing);
        }
        if self.subject.is_empty() {
            return err(Block::Subject, Problem::Missing);
        }
        if !valid_date(self.date) {
            return err(Block::Date, Problem::Invalid);
        }
        if !valid_hhmm(self.time) {
            return err(Block::Time, Problem::Invalid);
        }
        if self.message.is_blank() {
            return err(Block::Message, Problem::Missing);
        }
        if !self.approved_sig.is_empty() && self.approved_by.is_empty() {
            return err(Block::ApprovedBy, Problem::Missing);
        }
        let has_reply = !self.reply.is_blank();
        if has_reply {
            if self.replied_by.is_empty() {
                return err(Block::RepliedBy, Problem::Missing);
            }
            if !valid_date(self.reply_date) || !valid_hhmm(self.reply_time) {
                return err(Block::RepliedBy, Problem::Invalid);
            }
        } else if !self.replied_by.is_empty()
            || !self.replied_sig.is_empty()
            || self.reply_date != 0
            || self.reply_time != 0
        {
            return err(Block::Reply, Problem::ReplyMismatch);
        }
        Ok(())
    }

    /// Plain text for reading (the screen, a printout), every line at most
    /// `opts.width` characters (line end not counted). Checks the form
    /// first. To send a form to another station, use
    /// [`crate::ics213_text::build`], whose layout can be read back.
    pub fn render(&self, opts: RenderOpts, out: &mut [u8]) -> Result<usize, RenderError> {
        self.validate().map_err(RenderError::Form)?;
        if !(40..=120).contains(&opts.width) {
            return Err(RenderError::Width);
        }
        let mut w = Wrap {
            o: Out::new(out),
            width: opts.width as usize,
            nl: if opts.crlf { b"\r\n" } else { b"\n" },
        };
        w.line(b"ICS 213 GENERAL MESSAGE");
        if !self.incident.is_empty() {
            w.labelled(b"1. Incident Name: ", self.incident.as_bytes());
        }
        w.person(b"2. To: ", &self.to);
        w.person(b"3. From: ", &self.from);
        w.labelled(b"4. Subject: ", self.subject.as_bytes());
        let mut d = [0u8; 10];
        w.labelled(b"5. Date: ", date_text(self.date, &mut d));
        let mut t = [0u8; 4];
        w.labelled(b"6. Time: ", hhmm_text(self.time, &mut t));
        w.line(b"7. Message:");
        w.block(self.message.as_bytes());
        if !self.approved_by.is_empty() {
            w.person(b"8. Approved by: ", &self.approved_by);
            if !self.approved_sig.is_empty() {
                w.labelled(b"    Signature: ", self.approved_sig.as_bytes());
            }
        }
        if !self.reply.is_blank() {
            w.line(b"9. Reply:");
            w.block(self.reply.as_bytes());
            w.person(b"10. Replied by: ", &self.replied_by);
            if !self.replied_sig.is_empty() {
                w.labelled(b"    Signature: ", self.replied_sig.as_bytes());
            }
            let mut d = [0u8; 10];
            let mut t = [0u8; 4];
            let mut dt = [0u8; 15];
            let mut o = Out::new(&mut dt);
            o.bytes(date_text(self.reply_date, &mut d));
            o.bytes(b" ");
            o.bytes(hhmm_text(self.reply_time, &mut t));
            let n = o.len();
            w.labelled(b"    Date/Time: ", dt.get(..n).unwrap_or(&[]));
        }
        w.line(b"END ICS 213");
        w.o.done().ok_or(RenderError::NoRoom)
    }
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

/// Word wrapping into an [`Out`].
struct Wrap<'a> {
    o: Out<'a>,
    width: usize,
    nl: &'static [u8],
}

impl Wrap<'_> {
    fn line(&mut self, s: &[u8]) {
        self.o.bytes(s);
        self.o.bytes(self.nl);
    }

    fn person(&mut self, label: &[u8], p: &Person) {
        let mut buf = [0u8; 2 * NAME_MAX + 2];
        let mut o = Out::new(&mut buf);
        o.bytes(p.name.as_bytes());
        if !p.name.is_empty() && !p.position.is_empty() {
            o.bytes(b", ");
        }
        o.bytes(p.position.as_bytes());
        let n = o.len();
        self.labelled(label, buf.get(..n).unwrap_or(&[]));
    }

    /// `label` then the words of `text`; continuation lines indented
    /// four spaces.
    fn labelled(&mut self, label: &[u8], text: &[u8]) {
        self.o.bytes(label);
        self.words(text, label.len(), 4);
    }

    /// Free text, from the start of a line, no indent; each of its lines
    /// wrapped on its own (a blank line stays blank).
    fn block(&mut self, text: &[u8]) {
        for line in text.split(|&b| b == b'\n') {
            self.words(line, 0, 0);
        }
    }

    /// The words of `text` from column `col`, wrapped at the width, then a
    /// line end. Continuation lines start with `indent` spaces; a word
    /// longer than a line is split.
    fn words(&mut self, text: &[u8], mut col: usize, indent: usize) {
        let mut need_space = false;
        for mut word in text.split(|&b| b == b' ').filter(|w| !w.is_empty()) {
            let sep = usize::from(need_space);
            if col + sep + word.len() <= self.width {
                if need_space {
                    self.o.bytes(b" ");
                }
                self.o.bytes(word);
                col += sep + word.len();
                need_space = true;
                continue;
            }
            if col > indent {
                self.o.bytes(self.nl);
                col = self.pad(indent);
            }
            while col + word.len() > self.width {
                let room = self.width.saturating_sub(col).max(1).min(word.len());
                let (head, tail) = word.split_at(room);
                self.o.bytes(head);
                self.o.bytes(self.nl);
                col = self.pad(indent);
                word = tail;
            }
            self.o.bytes(word);
            col += word.len();
            need_space = true;
        }
        self.o.bytes(self.nl);
    }

    fn pad(&mut self, n: usize) -> usize {
        for _ in 0..n {
            self.o.bytes(b" ");
        }
        n
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn set<const N: usize>(t: &mut Text<N>, s: &str) {
        assert!(t.try_set(s.as_bytes()).is_ok(), "{s}");
    }

    fn setb<const N: usize>(t: &mut Body<N>, s: &str) {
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
            "Shelter 2 has 85 residents. Need 40 cots, 200 bottles of water and \
             one generator by 2000 local. Road via Elm Street is flooded; use the \
             north entrance. Contact on the county ARES simplex frequency.",
        );
        f
    }

    #[test]
    fn required_blocks_in_order() {
        assert_eq!(form().validate(), Ok(()));
        let e = |b, p| {
            Err(FormError {
                block: b,
                problem: p,
            })
        };
        let mut f = form();
        f.to = Person::default();
        assert_eq!(f.validate(), e(Block::To, Problem::Missing));
        // Position alone is enough.
        let mut f = form();
        f.to.name = Text::new();
        assert_eq!(f.validate(), Ok(()));
        let mut f = form();
        f.from = Person::default();
        assert_eq!(f.validate(), e(Block::From, Problem::Missing));
        let mut f = form();
        f.subject = Text::new();
        assert_eq!(f.validate(), e(Block::Subject, Problem::Missing));
        let mut f = form();
        f.date = 20261332;
        assert_eq!(f.validate(), e(Block::Date, Problem::Invalid));
        for bad in [2400u16, 1260, 9999] {
            let mut f = form();
            f.time = bad;
            assert_eq!(f.validate(), e(Block::Time, Problem::Invalid));
        }
        let mut f = form();
        setb(&mut f.message, "    ");
        assert_eq!(f.validate(), e(Block::Message, Problem::Missing));
        // Incident name is optional.
        let mut f = form();
        f.incident = Text::new();
        assert_eq!(f.validate(), Ok(()));
    }

    #[test]
    fn reply_needs_its_block_and_the_other_way() {
        let e = |b, p| {
            Err(FormError {
                block: b,
                problem: p,
            })
        };
        let mut f = form();
        setb(&mut f.reply, "Cots on the way, ETA 1900.");
        assert_eq!(f.validate(), e(Block::RepliedBy, Problem::Missing));
        set(&mut f.replied_by.name, "Jane Example");
        assert_eq!(f.validate(), e(Block::RepliedBy, Problem::Invalid));
        f.reply_date = 20261217;
        f.reply_time = 1610;
        assert_eq!(f.validate(), Ok(()));
        let mut g = form();
        set(&mut g.replied_by.name, "Jane Example");
        assert_eq!(g.validate(), e(Block::Reply, Problem::ReplyMismatch));
    }

    fn render(f: &Ics213, width: u8, crlf: bool) -> String {
        let mut buf = [0u8; 4096];
        match f.render(RenderOpts { width, crlf }, &mut buf) {
            Ok(n) => String::from_utf8_lossy(&buf[..n]).into_owned(),
            Err(e) => panic!("{e:?}"),
        }
    }

    #[test]
    fn rendering_has_every_block_and_keeps_lines_short() {
        let mut f = form();
        set(&mut f.approved_by.name, "John Sample");
        set(&mut f.approved_by.position, "Shelter Manager");
        setb(
            &mut f.reply,
            "Cots and water on the way, ETA 1900. Generator tomorrow.",
        );
        set(&mut f.replied_by.name, "Jane Example");
        set(&mut f.replied_by.position, "EOC Logistics Chief");
        f.reply_date = 20261217;
        f.reply_time = 1610;
        for width in [40u8, 41, 50, 64, 80, 120] {
            let s = render(&f, width, true);
            assert!(s.ends_with("END ICS 213\r\n"));
            for line in s.split("\r\n") {
                assert!(line.len() <= width as usize, "{width}: {line:?}");
                assert!(!line.contains('\n'));
            }
            for want in [
                "ICS 213 GENERAL MESSAGE",
                "1. Incident Name:",
                "2. To: Jane Example,",
                "3. From: W1BAW,",
                "4. Subject:",
                "5. Date: 2026-12-17",
                "6. Time: 1553",
                "7. Message:",
                "8. Approved by: John Sample,",
                "9. Reply:",
                "10. Replied by: Jane Example,",
                "Date/Time: 2026-12-17 1610",
            ] {
                assert!(s.contains(want), "{width}: missing {want:?}\n{s}");
            }
            // The message's words come out in order, none lost or split.
            let lines: Vec<&str> = s.split("\r\n").collect();
            let m0 = lines.iter().position(|l| *l == "7. Message:").unwrap_or(0) + 1;
            let m1 = lines.iter().position(|l| l.starts_with("8. ")).unwrap_or(0);
            let got: Vec<&str> = lines[m0..m1]
                .iter()
                .flat_map(|l| l.split_whitespace())
                .collect();
            let want: Vec<&str> = f.message.as_str().split_whitespace().collect();
            assert_eq!(got, want, "width {width}");
            // Blocks come in form order.
            let pos = |p: &str| s.find(p).unwrap_or(usize::MAX);
            let order = [
                "1. ", "2. ", "3. ", "4. ", "5. ", "6. ", "7. ", "8. ", "9. ", "10. ",
            ];
            for w in order.windows(2) {
                assert!(pos(&format!("\n{}", w[0])) < pos(&format!("\n{}", w[1])));
            }
        }
    }

    #[test]
    fn optional_blocks_left_out_and_lf_ends() {
        let mut f = form();
        f.incident = Text::new();
        let s = render(&f, 64, false);
        assert!(!s.contains('\r'));
        assert!(!s.contains("1. Incident"));
        assert!(!s.contains("8. Approved"));
        assert!(!s.contains("9. Reply"));
        assert!(s.contains("2. To: Jane Example, EOC Logistics Chief\n"));
    }

    #[test]
    fn message_lines_and_signatures_render() {
        let mut f = form();
        setb(&mut f.message, "Need:\n- 40 cots\n\n- water");
        set(&mut f.approved_by.name, "John Sample");
        set(&mut f.approved_sig, "/s/ J. Sample");
        let s = render(&f, 40, false);
        assert!(
            s.contains("7. Message:\nNeed:\n- 40 cots\n\n- water\n8. "),
            "{s}"
        );
        assert!(s.contains("    Signature: /s/ J. Sample\n"), "{s}");
        // A signature with nobody named is refused, as is a reply
        // signature with no reply.
        let mut g = form();
        set(&mut g.approved_sig, "/s/ J. Sample");
        assert_eq!(
            g.validate(),
            Err(FormError {
                block: Block::ApprovedBy,
                problem: Problem::Missing
            })
        );
        let mut g = form();
        set(&mut g.replied_sig, "/s/ Jane");
        assert_eq!(
            g.validate(),
            Err(FormError {
                block: Block::Reply,
                problem: Problem::ReplyMismatch
            })
        );
    }

    #[test]
    fn long_words_are_split_not_lost() {
        let mut f = form();
        let long = "X".repeat(150);
        setb(&mut f.message, &format!("start {long} end"));
        let s = render(&f, 40, true);
        for line in s.split("\r\n") {
            assert!(line.len() <= 40, "{line:?}");
        }
        let joined: String = s.split("\r\n").collect::<Vec<_>>().join("");
        assert!(joined.contains(&long));
    }

    #[test]
    fn render_errors() {
        let f = form();
        let mut buf = [0u8; 4096];
        assert_eq!(
            f.render(
                RenderOpts {
                    width: 39,
                    crlf: true
                },
                &mut buf
            ),
            Err(RenderError::Width)
        );
        assert_eq!(
            f.render(
                RenderOpts {
                    width: 121,
                    crlf: true
                },
                &mut buf
            ),
            Err(RenderError::Width)
        );
        let mut bad = form();
        bad.subject = Text::new();
        assert!(matches!(
            bad.render(RenderOpts::default(), &mut buf),
            Err(RenderError::Form(_))
        ));
        let n = match f.render(RenderOpts::default(), &mut buf) {
            Ok(n) => n,
            Err(e) => panic!("{e:?}"),
        };
        for cap in [0, 1, n / 2, n - 1] {
            let mut small = vec![0u8; cap];
            assert_eq!(
                f.render(RenderOpts::default(), &mut small),
                Err(RenderError::NoRoom)
            );
        }
    }
}
