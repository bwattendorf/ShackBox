//! NAVTEX messages: ITU-R M.540-2 Annex II and the IMO NAVTEX Manual.
//!
//! A transmission (M.540-2 Annex II § 3, figure 1) is: phasing signals,
//! `ZCZC`, one space, `B1B2B3B4`, carriage return + line feed, the
//! message, `NNNN`, carriage return + two line feeds, and later either
//! another message (phasing again) or the end of emission signal.
//!
//! - `ZCZC` ends the phasing period.
//! - B1 is a letter A-Z for the transmitter's coverage area (the station),
//!   B2 a letter A-Z for the kind of message, B3B4 a two-digit serial number
//!   for each B2, from 01; 00 only in special cases, and such a message is
//!   always printed (Annex I § 6.4, Annex II § 2.2 and § 6).
//! - Printing only if B1-B4 came without errors (Annex II § 3): a header
//!   with an error or a character that does not fit starts nothing.
//! - Receivers may reject stations (B1) and kinds (B2) but never B2 = A, B
//!   or D (Annex II § 2.1.2); the IMO NAVTEX Manual adds L (navigational
//!   warnings additional to A) to the kinds that cannot be refused.
//! - A message already received well is not printed again (Annex II § 4,
//!   § 5): told from B1-B4, here with the message's error count.
//!
//! The parser takes the decoded characters (`*` for a character that both
//! copies lost) and gives each message's header at `ZCZC B1B2B3B4` and its
//! text when `NNNN` comes, or cut short by the next `ZCZC`, by the signal
//! being gone for a while (the caller says so), or by a full buffer.

/// The decoder's mark for a character both copies lost.
pub const ERROR_CHAR: u8 = b'*';

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Header {
    /// B1: the station's letter.
    pub station: u8,
    /// B2: the kind of message.
    pub subject: u8,
    /// B3B4: 0..=99.
    pub serial: u8,
}

impl Header {
    /// From the four characters after `ZCZC `: two letters, two digits.
    pub fn parse(b: &[u8; 4]) -> Option<Header> {
        let ok = b[0].is_ascii_uppercase()
            && b[1].is_ascii_uppercase()
            && b[2].is_ascii_digit()
            && b[3].is_ascii_digit();
        ok.then(|| Header {
            station: b[0],
            subject: b[1],
            serial: (b[2] - b'0') * 10 + (b[3] - b'0'),
        })
    }

    /// `B1B2B3B4` as text.
    pub fn id(&self) -> [u8; 4] {
        [
            self.station,
            self.subject,
            b'0' + self.serial / 10,
            b'0' + self.serial % 10,
        ]
    }
}

/// The kinds (B2) a receiver must not refuse: A, B and D by M.540-2 Annex
/// II § 2.1.2, and L by the IMO NAVTEX Manual.
pub fn mandatory(subject: u8) -> bool {
    matches!(subject, b'A' | b'B' | b'D' | b'L')
}

/// What B2 means, per the IMO NAVTEX Manual's subject indicator list (from
/// our reading of it; see docs/PROVENANCE.md).
pub fn subject_name(subject: u8) -> &'static str {
    match subject {
        b'A' => "Navigational warning",
        b'B' => "Meteorological warning",
        b'C' => "Ice report",
        b'D' => "Search and rescue, piracy",
        b'E' => "Meteorological forecast",
        b'F' => "Pilot and VTS service",
        b'G' => "AIS service",
        b'H' => "LORAN",
        b'J' => "GNSS",
        b'K' => "Other navigation aids",
        b'L' => "Navigational warning (more)",
        b'T' => "Test",
        b'V' | b'W' | b'X' | b'Y' => "Special service",
        b'Z' => "No messages on hand",
        b'I' | b'M'..=b'S' | b'U' => "Not in use",
        _ => "",
    }
}

/// The page's filter: one bit for each station letter and each kind
/// (bit 0 = A). Serial 00 and the mandatory kinds always pass.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Filter {
    pub stations: u32,
    pub subjects: u32,
}

/// Every letter.
pub const ALL: u32 = (1 << 26) - 1;

impl Default for Filter {
    fn default() -> Self {
        Filter {
            stations: ALL,
            subjects: ALL,
        }
    }
}

impl Filter {
    pub fn shows(&self, h: &Header) -> bool {
        if h.serial == 0 || mandatory(h.subject) {
            return true;
        }
        let bit = |c: u8| {
            if c.is_ascii_uppercase() {
                1u32 << (c - b'A')
            } else {
                0
            }
        };
        self.stations & bit(h.station) != 0 && self.subjects & bit(h.subject) != 0
    }

    /// Kinds the filter turns off that it may (not the mandatory ones), as
    /// a mask: what the page must tell the user is hidden (§ 2.1.3).
    pub fn subjects_off(&self) -> u32 {
        let mut m = !self.subjects & ALL;
        for c in *b"ABDL" {
            m &= !(1 << (c - b'A'));
        }
        m
    }

    pub fn stations_off(&self) -> u32 {
        !self.stations & ALL
    }
}

/// A message is "received well" with at most one error in this many
/// characters: then a later copy with the same B1-B4 is a repeat.
pub const GOOD_PER_ERROR: usize = 50;

/// The B1-B4 of messages received well, the last `N`.
pub struct Seen<const N: usize> {
    ids: [[u8; 4]; N],
    n: usize,
    at: usize,
}

impl<const N: usize> Default for Seen<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> Seen<N> {
    pub const fn new() -> Self {
        Seen {
            ids: [[0; 4]; N],
            n: 0,
            at: 0,
        }
    }

    pub fn has(&self, h: &Header) -> bool {
        h.serial != 0 && self.ids[..self.n].contains(&h.id())
    }

    /// Note a message; returns whether it repeats one received well
    /// before. Serial 00 is never a repeat (it is always printed).
    pub fn note(&mut self, h: &Header, errors: usize, len: usize) -> bool {
        if h.serial == 0 {
            return false;
        }
        if self.has(h) {
            return true;
        }
        if N > 0 && errors * GOOD_PER_ERROR <= len.max(1) {
            self.ids[self.at] = h.id();
            self.at = (self.at + 1) % N;
            self.n = (self.n + 1).min(N);
        }
        false
    }
}

/// What the parser reports.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Event {
    /// `ZCZC B1B2B3B4` read: a message begins.
    Begin(Header),
    /// The message ended: with `NNNN` (`complete`) or cut short. Its text
    /// is [`Parser::text`] until the next character is pushed.
    End { complete: bool },
    /// `ZCZC` then something that is not two letters and two digits.
    BadHeader,
}

#[derive(Clone, Copy, PartialEq, Eq)]
enum PState {
    Search,
    Header,
    Body,
}

/// ZCZC/NNNN framing with a text buffer of `N` bytes.
pub struct Parser<const N: usize> {
    state: PState,
    tail: [u8; 4],
    hdr: [u8; 4],
    hn: usize,
    header: Option<Header>,
    text: [u8; N],
    len: usize,
    errors: usize,
    truncated: bool,
}

impl<const N: usize> Default for Parser<N> {
    fn default() -> Self {
        Self::new()
    }
}

impl<const N: usize> Parser<N> {
    pub const fn new() -> Self {
        Parser {
            state: PState::Search,
            tail: [0; 4],
            hdr: [0; 4],
            hn: 0,
            header: None,
            text: [0; N],
            len: 0,
            errors: 0,
            truncated: false,
        }
    }

    /// The message being read, or the one just ended.
    pub fn header(&self) -> Option<Header> {
        self.header
    }

    /// Its text so far (or all of it, just after `End`): CR dropped, lines
    /// ended by LF, the leading line breaks and the `NNNN` taken off.
    pub fn text(&self) -> &[u8] {
        &self.text[..self.len]
    }

    /// Characters in it both copies lost.
    pub fn errors(&self) -> usize {
        self.errors
    }

    /// More text came than the buffer holds; the rest was dropped.
    pub fn truncated(&self) -> bool {
        self.truncated
    }

    pub fn in_message(&self) -> bool {
        self.state != PState::Search
    }

    fn push_tail(&mut self, c: u8) {
        self.tail.copy_within(1..4, 0);
        self.tail[3] = c;
    }

    /// The message in progress ends now, cut short (the signal has gone).
    pub fn cut(&mut self) -> Option<Event> {
        let was = self.state == PState::Body;
        self.state = PState::Search;
        self.tail = [0; 4];
        if was {
            self.trim();
            Some(Event::End { complete: false })
        } else {
            None
        }
    }

    fn trim(&mut self) {
        while self.len > 0 && matches!(self.text[self.len - 1], b'\n' | b' ') {
            self.len -= 1;
        }
    }

    /// One decoded character.
    pub fn push(&mut self, c: u8) -> Option<Event> {
        if c == b'\r' || c == 0 {
            return None;
        }
        self.push_tail(c);
        match self.state {
            PState::Search => {
                if &self.tail == b"ZCZC" {
                    self.begin_header();
                }
                None
            }
            PState::Header => {
                if c == b' ' && self.hn == 0 {
                    return None;
                }
                self.hdr[self.hn] = c;
                self.hn += 1;
                if self.hn < 4 {
                    return None;
                }
                match Header::parse(&self.hdr) {
                    Some(h) => {
                        self.header = Some(h);
                        self.state = PState::Body;
                        self.len = 0;
                        self.errors = 0;
                        self.truncated = false;
                        Some(Event::Begin(h))
                    }
                    None => {
                        self.state = PState::Search;
                        Some(Event::BadHeader)
                    }
                }
            }
            PState::Body => {
                if c == b'\n' && self.len == 0 {
                    return None;
                }
                if self.len < N {
                    self.text[self.len] = c;
                    self.len += 1;
                    if c == ERROR_CHAR {
                        self.errors += 1;
                    }
                } else {
                    self.truncated = true;
                }
                if &self.tail == b"NNNN" {
                    self.drop_last(4);
                    self.trim();
                    self.state = PState::Search;
                    self.tail = [0; 4];
                    return Some(Event::End { complete: true });
                }
                if &self.tail == b"ZCZC" {
                    // A new message before this one's end: this one is cut.
                    self.drop_last(4);
                    self.trim();
                    self.begin_header();
                    return Some(Event::End { complete: false });
                }
                None
            }
        }
    }

    fn drop_last(&mut self, n: usize) {
        if self.truncated {
            return; // the marker went past the buffer: nothing of it kept
        }
        self.len = self.len.saturating_sub(n);
    }

    fn begin_header(&mut self) {
        self.state = PState::Header;
        self.hn = 0;
        self.tail = [0; 4];
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn run<const N: usize>(p: &mut Parser<N>, s: &[u8]) -> Vec<Event> {
        s.iter().filter_map(|&c| p.push(c)).collect()
    }

    #[test]
    fn a_whole_message() {
        let mut p: Parser<256> = Parser::new();
        let ev = run(&mut p, b"garbage ZCZC OA12\r\nGALE WARNING\r\nNNNN\r\n\n");
        let h = Header {
            station: b'O',
            subject: b'A',
            serial: 12,
        };
        assert_eq!(ev, vec![Event::Begin(h), Event::End { complete: true }]);
        assert_eq!(p.text(), b"GALE WARNING");
        assert_eq!(p.header(), Some(h));
        assert_eq!(&h.id(), b"OA12");
    }

    #[test]
    fn a_bad_header_starts_nothing() {
        let mut p: Parser<64> = Parser::new();
        assert_eq!(
            run(&mut p, b"ZCZC O*12\r\nTEXT\r\nNNNN"),
            vec![Event::BadHeader]
        );
        assert_eq!(
            run(&mut p, b"ZCZC OAX2\r\nTEXT\r\nNNNN"),
            vec![Event::BadHeader]
        );
        assert_eq!(
            run(&mut p, b"ZCZC 1A12\r\nTEXT\r\nNNNN"),
            vec![Event::BadHeader]
        );
        assert!(!p.in_message());
    }

    #[test]
    fn the_next_zczc_cuts_the_message_short() {
        let mut p: Parser<64> = Parser::new();
        let ev = run(&mut p, b"ZCZC SE01\r\nFIRST LINE\r\nZCZC SA02\r\n");
        assert_eq!(ev[1], Event::End { complete: false });
        assert_eq!(p.text(), b"");
        let ev = run(&mut p, b"HI\nNNNN");
        assert_eq!(ev, vec![Event::End { complete: true }]);
        assert_eq!(p.text(), b"HI");
    }

    #[test]
    fn errors_are_counted_and_cut_ends_a_message() {
        let mut p: Parser<64> = Parser::new();
        run(&mut p, b"ZCZC SE01\r\nA*C**\n");
        assert_eq!(p.errors(), 3);
        assert_eq!(p.cut(), Some(Event::End { complete: false }));
        assert_eq!(p.text(), b"A*C**");
        assert_eq!(p.cut(), None);
    }

    #[test]
    fn a_long_message_is_kept_to_the_buffer_and_still_ends() {
        let mut p: Parser<8> = Parser::new();
        let ev = run(&mut p, b"ZCZC SE01\r\n0123456789ABCDEF\r\nNNNN");
        assert_eq!(ev.last(), Some(&Event::End { complete: true }));
        assert_eq!(p.text(), b"01234567");
        assert!(p.truncated());
    }

    #[test]
    fn filter_keeps_mandatory_kinds_and_serial_00() {
        let f = Filter {
            stations: 1 << (b'O' - b'A'),
            subjects: 1 << (b'E' - b'A'),
        };
        let h = |s, k, n| Header {
            station: s,
            subject: k,
            serial: n,
        };
        assert!(f.shows(&h(b'O', b'E', 3)));
        assert!(!f.shows(&h(b'P', b'E', 3)));
        assert!(!f.shows(&h(b'O', b'C', 3)));
        for k in *b"ABDL" {
            assert!(f.shows(&h(b'P', k, 3)), "{}", k as char);
        }
        assert!(f.shows(&h(b'P', b'C', 0)));
        assert_eq!(f.subjects_off() & (1 << 0 | 1 << 1 | 1 << 3 | 1 << 11), 0);
        assert_ne!(f.subjects_off() & (1 << 2), 0);
        assert_eq!(Filter::default().subjects_off(), 0);
        assert_eq!(Filter::default().stations_off(), 0);
    }

    #[test]
    fn seen_flags_repeats_of_good_copies_only() {
        let mut s: Seen<2> = Seen::new();
        let h = |n| Header {
            station: b'O',
            subject: b'E',
            serial: n,
        };
        assert!(!s.note(&h(1), 10, 100)); // poor copy: not remembered
        assert!(!s.note(&h(1), 0, 100)); // good copy
        assert!(s.note(&h(1), 30, 100)); // a repeat, however received
        assert!(!s.note(&h(0), 0, 100));
        assert!(!s.note(&h(0), 0, 100)); // 00 never repeats
        assert!(!s.note(&h(2), 0, 100));
        assert!(!s.note(&h(3), 0, 100)); // pushes 01 out of the two kept
        assert!(!s.note(&h(1), 0, 100));
    }

    #[test]
    fn subject_names_cover_every_letter() {
        for c in b'A'..=b'Z' {
            assert!(!subject_name(c).is_empty());
        }
        assert_eq!(subject_name(b'a'), "");
    }
}
