//! One caller's session: lines in, text out.

use crate::store::{Message, Store};
use crate::{base_call, parse_call, Call, Text};

const OUT: usize = 2048;
/// Room needed in the output before the next command is run: the longest
/// reply (a message body plus its header, or a full listing).
const NEED: usize = 1300;
const LINE: usize = 120;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Mode {
    /// Waiting for a command.
    Command,
    /// Collecting a message body for `to`, until /EX.
    Body,
}

pub struct Session {
    bbs_call: Call,
    owner: Call,
    caller: Call,
    active: bool,
    closing: bool,
    mode: Mode,
    line: Text<LINE>,
    line_overflow: bool,
    saw_cr: bool,
    draft: Message,
    truncated: bool,
    out: [u8; OUT],
    out_head: usize,
    out_len: usize,
}

impl Session {
    /// A session for the BBS at `bbs_call` ("W1BAW-1") owned by `owner`
    /// ("W1BAW": the owner reads all mail).
    pub fn new(bbs_call: Call, owner: Call) -> Session {
        Session {
            bbs_call,
            owner,
            caller: Call::new(),
            active: false,
            closing: false,
            mode: Mode::Command,
            line: Text::new(),
            line_overflow: false,
            saw_cr: false,
            draft: Message::new(),
            truncated: false,
            out: [0; OUT],
            out_head: 0,
            out_len: 0,
        }
    }

    /// A caller has connected: greet them.
    pub fn start(&mut self, store: &dyn Store, caller: Call) {
        self.caller = caller;
        self.active = true;
        self.closing = false;
        self.mode = Mode::Command;
        self.line = Text::new();
        self.saw_cr = false;
        self.out_head = 0;
        self.out_len = 0;
        let (bbs, who) = (self.bbs_call, self.caller);
        self.put(b"[Open705-BBS] ");
        self.put(bbs.as_bytes());
        self.put(b" personal mailbox. Hello ");
        self.put(who.as_bytes());
        self.put(b".\r");
        let mut new = 0;
        let mut m = Message::new();
        for i in 0..store.count() {
            if store.load(i, &mut m) && m.is_to(self) && !m.read {
                new += 1;
            }
        }
        self.num(new);
        self.put(b" new message(s). H for help.\r");
    }

    /// The caller has gone.
    pub fn end(&mut self) {
        self.active = false;
        self.closing = false;
    }

    /// The caller said bye: disconnect once the output is sent.
    pub fn wants_close(&self) -> bool {
        self.closing
    }

    pub fn active(&self) -> bool {
        self.active
    }

    /// Bytes waiting to be sent to the caller.
    pub fn output_len(&self) -> usize {
        self.out_len
    }

    /// Move waiting output into `buf`. Returns the count.
    pub fn take_output(&mut self, buf: &mut [u8]) -> usize {
        let n = buf.len().min(self.out_len);
        for b in buf[..n].iter_mut() {
            *b = self.out[self.out_head];
            self.out_head = (self.out_head + 1) % OUT;
        }
        self.out_len -= n;
        n
    }

    /// Feed what the caller typed. Returns how many bytes were used: fewer
    /// than given when the output is too full to answer another command;
    /// offer the rest again after sending some output.
    pub fn feed(&mut self, store: &mut dyn Store, data: &[u8]) -> usize {
        for (i, &b) in data.iter().enumerate() {
            if !self.active || self.closing {
                return data.len(); // nothing more to do for this caller
            }
            if OUT - self.out_len < NEED {
                return i;
            }
            self.byte(store, b);
        }
        data.len()
    }

    fn byte(&mut self, store: &mut dyn Store, b: u8) {
        match b {
            b'\n' if self.saw_cr => self.saw_cr = false, // the LF of a CR LF
            b'\r' | b'\n' | 0x1A => {
                self.saw_cr = b == b'\r';
                if b == 0x1A && self.mode == Mode::Body {
                    self.finish_message(store); // Ctrl-Z ends a message too
                } else if b != 0x1A {
                    self.end_of_line(store);
                }
            }
            _ => {
                self.saw_cr = false;
                if !self.line.push(b) && (0x20..=0x7E).contains(&b) {
                    self.line_overflow = true; // too long: the rest is dropped
                }
            }
        }
    }

    fn end_of_line(&mut self, store: &mut dyn Store) {
        let line = self.line;
        self.line = Text::new();
        let overflow = core::mem::take(&mut self.line_overflow);
        match self.mode {
            Mode::Body => {
                if overflow {
                    self.truncated = true; // a very long line is cut
                }
                if line.as_bytes().eq_ignore_ascii_case(b"/EX") {
                    self.finish_message(store);
                } else {
                    self.add_body_line(line.as_bytes());
                }
            }
            Mode::Command => {
                if overflow {
                    self.put(b"Line too long.\r");
                } else {
                    self.command(store, line.as_bytes());
                }
            }
        }
    }

    // ---- commands --------------------------------------------------------

    fn command(&mut self, store: &mut dyn Store, line: &[u8]) {
        let line = trim(line);
        let Some(&first) = line.first() else { return };
        // "LIST", "READ 3": only the first letter counts, then a space or
        // the end, or the digits of a number ("R3").
        match first.to_ascii_uppercase() {
            b'L' => self.list(store),
            b'R' => match number(rest_after_word(line)) {
                Some(n) => self.read(store, n),
                None => self.put(b"Usage: R number\r"),
            },
            b'K' => match number(rest_after_word(line)) {
                Some(n) => self.kill(store, n),
                None => self.put(b"Usage: K number\r"),
            },
            b'S' => self.send_start(rest_after_word(line)),
            b'B' => {
                let bbs = self.bbs_call;
                self.put(b"73 de ");
                self.put(bbs.as_bytes());
                self.put(b"\r");
                self.closing = true;
            }
            b'H' | b'?' => self.put(
                b"L list  R n read  S call [subject] send (end /EX)\r\
                  K n kill  B bye\r",
            ),
            _ => self.put(b"? Type H for help.\r"),
        }
    }

    fn privileged(&self) -> bool {
        base_call(&self.caller).eq_ignore_ascii_case(base_call(&self.owner))
    }

    /// Mail to or from the caller; the owner sees all.
    fn can_see(&self, m: &Message) -> bool {
        self.privileged() || m.is_to(self) || m.is_from(self)
    }

    fn find(&self, store: &dyn Store, number: u16) -> Option<(usize, Message)> {
        (0..store.count()).find_map(|i| {
            let mut m = Message::new();
            (store.load(i, &mut m) && m.number == number && self.can_see(&m)).then_some((i, m))
        })
    }

    fn list(&mut self, store: &dyn Store) {
        const MAX: usize = 14;
        let mut shown = 0;
        let mut more = false;
        let mut m = Message::new();
        for i in 0..store.count() {
            if !store.load(i, &mut m) || !self.can_see(&m) {
                continue;
            }
            if shown == MAX {
                more = true;
                break;
            }
            shown += 1;
            let mark = if m.is_to(self) && !m.read { b'N' } else { b' ' };
            self.num(m.number as u32);
            self.put(b" ");
            self.put(&[mark]);
            self.put(b" ");
            self.put(m.from.as_bytes());
            self.put(b">");
            self.put(m.to.as_bytes());
            self.put(b" ");
            self.put(m.subject.as_bytes());
            self.put(b"\r");
        }
        if shown == 0 {
            self.put(b"No messages.\r");
        } else if more {
            self.put(b"(more: K or R the first ones, then L again)\r");
        }
    }

    fn read(&mut self, store: &mut dyn Store, number: u16) {
        match self.find(store, number) {
            None => self.put(b"No such message.\r"),
            Some((i, m)) => {
                self.put(b"From: ");
                self.put(m.from.as_bytes());
                self.put(b"  To: ");
                self.put(m.to.as_bytes());
                self.put(b"\rSubject: ");
                self.put(m.subject.as_bytes());
                self.put(b"\r");
                self.put(m.body.as_bytes());
                self.put(b"\r--\r");
                if m.is_to(self) && !m.read {
                    store.set_read(i);
                }
            }
        }
    }

    fn kill(&mut self, store: &mut dyn Store, number: u16) {
        // Only the one it is addressed to (or the owner) can delete it.
        match self.find(store, number) {
            Some((i, m)) if self.privileged() || m.is_to(self) => {
                store.remove(i);
                self.put(b"Killed.\r");
            }
            _ => self.put(b"No such message.\r"),
        }
    }

    fn send_start(&mut self, args: &[u8]) {
        let args = trim(args);
        let (to, subject) = match args.iter().position(|&b| b == b' ') {
            Some(i) => (&args[..i], trim(&args[i..])),
            None => (args, &b""[..]),
        };
        let Some(to) = parse_call(to) else {
            self.put(b"Usage: S call [subject]\r");
            return;
        };
        let mut m = Message::new();
        m.from = self.caller;
        m.to.set(base_call(&to));
        m.subject.set(subject);
        if m.subject.is_empty() {
            m.subject.set(b"(none)");
        }
        self.draft = m;
        self.truncated = false;
        self.mode = Mode::Body;
        self.put(b"Enter message, end with /EX on its own line.\r");
    }

    fn add_body_line(&mut self, line: &[u8]) {
        // Printable ASCII only (the text type drops the rest); CR ends a line.
        let mut clean = Text::<LINE>::new();
        clean.set(line);
        for &b in clean.as_bytes() {
            if !self.draft.body.push(b) {
                self.truncated = true;
                return;
            }
        }
        if !self.draft.body.push_cr() {
            self.truncated = true;
        }
    }

    fn finish_message(&mut self, store: &mut dyn Store) {
        self.mode = Mode::Command;
        let mut m = self.draft;
        if store.add(&mut m) {
            self.put(b"Message ");
            self.num(m.number as u32);
            self.put(if self.truncated {
                b" saved (too long: cut short).\r"
            } else {
                b" saved.\r"
            });
        } else {
            self.put(b"Mailbox full, message not saved.\r");
        }
    }

    // ---- output ----------------------------------------------------------

    fn put(&mut self, s: &[u8]) {
        for &b in s {
            if self.out_len == OUT {
                return; // cannot happen while `feed` keeps NEED free
            }
            self.out[(self.out_head + self.out_len) % OUT] = b;
            self.out_len += 1;
        }
    }

    fn num(&mut self, mut n: u32) {
        let mut d = [0u8; 10];
        let mut i = d.len();
        loop {
            i -= 1;
            d[i] = b'0' + (n % 10) as u8;
            n /= 10;
            if n == 0 {
                break;
            }
        }
        let digits = d;
        self.put(&digits[i..]);
    }
}

// ---- small helpers -------------------------------------------------------

fn trim(s: &[u8]) -> &[u8] {
    let a = s.iter().position(|&b| b != b' ').unwrap_or(s.len());
    let z = s.iter().rposition(|&b| b != b' ').map_or(a, |p| p + 1);
    &s[a..z]
}

/// What follows the first word of `line` ("R 3" and "R3" both give "3").
fn rest_after_word(line: &[u8]) -> &[u8] {
    let after_first = &line[1..];
    // "READ 3": skip the rest of the word when it is letters.
    let skip = after_first
        .iter()
        .position(|b| !b.is_ascii_alphabetic())
        .unwrap_or(after_first.len());
    trim(&after_first[skip..])
}

fn number(s: &[u8]) -> Option<u16> {
    if s.is_empty() || s.len() > 5 || !s.iter().all(|b| b.is_ascii_digit()) {
        return None;
    }
    let v = s.iter().fold(0u32, |a, &b| a * 10 + (b - b'0') as u32);
    u16::try_from(v).ok().filter(|&n| n > 0)
}

trait MsgExt {
    fn is_to(&self, s: &Session) -> bool;
    fn is_from(&self, s: &Session) -> bool;
}
impl MsgExt for Message {
    fn is_to(&self, s: &Session) -> bool {
        self.to
            .as_bytes()
            .eq_ignore_ascii_case(base_call(&s.caller))
    }
    fn is_from(&self, s: &Session) -> bool {
        base_call(&self.from).eq_ignore_ascii_case(base_call(&s.caller))
    }
}
