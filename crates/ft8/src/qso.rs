//! Who answers whom: the standard FT8 exchange as a state machine.
//!
//! Calling CQ:  `CQ me grid` → (he) `me him grid` → `him me -07` →
//! (he) `me him R-12` → `him me RR73` → (he) `me him 73`.
//! Answering:   `him me grid` → (he) `me him -07` → `him me R-12` →
//! (he) `me him RR73` (or RRR) → `him me 73`.
//!
//! One message goes out per slot. `hear` takes each decoded message of the
//! slot and the signal report we measured; `next_tx` gives what to send in
//! the next slot of ours. A QSO is complete when both reports have been
//! exchanged; it is reported once through `take_done`. A message that does
//! not repeat the other station's call is ignored while a QSO runs, and a
//! station we call is called until it answers or the operator stops (Bruce,
//! 2026-12-27). One that answered our CQ and went silent is given up on after
//! `MAX_TRIES` reports, and CQ goes on; RR73 is sent `MAX_TRIES` times at most
//! (that contact is complete).
//!
//! Choosing whom to answer, and when to transmit (even or odd slot), is the
//! caller's job.

use core::fmt::Write;

/// Sends of one message before giving up.
pub const MAX_TRIES: u8 = 5;

/// A short piece of text, fixed size (a call, a grid, a message).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Text {
    buf: [u8; 40],
    len: usize,
}

impl Text {
    pub const fn new() -> Self {
        Text {
            buf: [0; 40],
            len: 0,
        }
    }
    pub fn as_str(&self) -> &str {
        core::str::from_utf8(&self.buf[..self.len]).unwrap_or("")
    }
    fn set(&mut self, s: &str) {
        self.len = 0;
        let _ = self.write_str(s);
    }
}

impl Default for Text {
    fn default() -> Self {
        Self::new()
    }
}

impl Write for Text {
    fn write_str(&mut self, s: &str) -> core::fmt::Result {
        for &b in s.as_bytes() {
            if self.len >= self.buf.len() {
                return Err(core::fmt::Error);
            }
            self.buf[self.len] = b;
            self.len += 1;
        }
        Ok(())
    }
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum State {
    Idle,
    /// Sending `CQ me grid`, waiting for an answer.
    Cq,
    /// Sent our grid to him, waiting for a report.
    SendGrid,
    /// Sending him his report, waiting for R+report.
    SendReport,
    /// Sending R+report, waiting for RR73.
    SendRReport,
    /// Sending RR73, waiting for his 73.
    SendRR73,
    /// Sending the final 73 (once).
    Send73,
}

/// A finished contact.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Done {
    pub call: Text,
    /// His grid, if he sent one (empty otherwise).
    pub grid: Text,
    /// Report we sent him, dB.
    pub sent_db: i8,
    /// Report he sent us, dB.
    pub rcvd_db: i8,
}

/// What a message to us says after the two calls.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Body<'a> {
    Grid(&'a str),
    Report(i8),
    RReport(i8),
    Rrr,
    Rr73,
    Bye,
}

fn parse_report(s: &str) -> Option<i8> {
    let b = s.as_bytes();
    if b.len() != 3
        || (b[0] != b'+' && b[0] != b'-')
        || !b[1].is_ascii_digit()
        || !b[2].is_ascii_digit()
    {
        return None;
    }
    let n = ((b[1] - b'0') * 10 + (b[2] - b'0')) as i8;
    Some(if b[0] == b'-' { -n } else { n })
}

fn parse_body(s: &str) -> Option<Body<'_>> {
    match s {
        "RRR" => return Some(Body::Rrr),
        "RR73" => return Some(Body::Rr73),
        "73" => return Some(Body::Bye),
        _ => {}
    }
    if let Some(r) = s.strip_prefix('R') {
        return parse_report(r).map(Body::RReport);
    }
    if let Some(n) = parse_report(s) {
        return Some(Body::Report(n));
    }
    let b = s.as_bytes();
    let grid = b.len() == 4
        && (b'A'..=b'R').contains(&b[0])
        && (b'A'..=b'R').contains(&b[1])
        && b[2].is_ascii_digit()
        && b[3].is_ascii_digit();
    grid.then_some(Body::Grid(s))
}

/// A signal report as FT8 sends it: -30..+30 dB.
fn clamp_db(db: i32) -> i8 {
    db.clamp(-30, 30) as i8
}

pub struct Sequencer {
    me: Text,
    my_grid: Text,
    state: State,
    his: Text,
    his_grid: Text,
    /// What we measured of him, to send.
    sent_db: i8,
    /// What he measured of us.
    rcvd_db: i8,
    tries: u8,
    done: Option<Done>,
}

impl Sequencer {
    /// `call` and `grid` are ours (a four-character grid).
    pub fn new(call: &str, grid: &str) -> Self {
        let mut me = Text::new();
        let mut g = Text::new();
        me.set(call);
        g.set(grid);
        Sequencer {
            me,
            my_grid: g,
            state: State::Idle,
            his: Text::new(),
            his_grid: Text::new(),
            sent_db: 0,
            rcvd_db: 0,
            tries: 0,
            done: None,
        }
    }

    pub fn state(&self) -> State {
        self.state
    }

    /// The station we are working, empty when none.
    pub fn partner(&self) -> &str {
        self.his.as_str()
    }

    /// Stop whatever is going on.
    pub fn abort(&mut self) {
        self.state = State::Idle;
        self.tries = 0;
    }

    /// Start calling CQ.
    pub fn call_cq(&mut self) {
        self.his.set("");
        self.his_grid.set("");
        self.state = State::Cq;
        self.tries = 0;
    }

    /// Answer `call`, whose signal we measured at `snr_db`.
    pub fn answer(&mut self, call: &str, snr_db: i32) {
        self.his.set(call);
        self.his_grid.set("");
        self.sent_db = clamp_db(snr_db);
        self.state = State::SendGrid;
        self.tries = 0;
    }

    /// Hand over one decoded message of the slot just ended. Returns true if
    /// it moved the contact on.
    pub fn hear(&mut self, text: &str, snr_db: i32) -> bool {
        let mut it = text.split_ascii_whitespace();
        let (Some(to), Some(from), Some(body), None) = (it.next(), it.next(), it.next(), it.next())
        else {
            return false;
        };
        if to != self.me.as_str() {
            return false;
        }
        let Some(body) = parse_body(body) else {
            return false;
        };
        // Once a QSO runs, only the partner counts; while calling CQ, anyone.
        if self.state != State::Cq && self.state != State::Idle && from != self.his.as_str() {
            return false;
        }
        match (self.state, body) {
            (State::Cq, Body::Grid(g)) => {
                self.his.set(from);
                self.his_grid.set(g);
                self.sent_db = clamp_db(snr_db);
                self.advance(State::SendReport);
            }
            (State::SendGrid, Body::Report(n)) => {
                self.rcvd_db = n;
                self.sent_db = clamp_db(snr_db);
                self.advance(State::SendRReport);
            }
            (State::SendReport, Body::RReport(n)) => {
                self.rcvd_db = n;
                self.finish();
                self.advance(State::SendRR73);
            }
            (State::SendRReport, Body::Rr73 | Body::Rrr) => {
                self.finish();
                self.advance(State::Send73);
            }
            (State::SendRR73, Body::Bye) => self.abort(),
            _ => return false,
        }
        true
    }

    fn advance(&mut self, s: State) {
        self.state = s;
        self.tries = 0;
    }

    fn finish(&mut self) {
        self.done = Some(Done {
            call: self.his,
            grid: self.his_grid,
            sent_db: self.sent_db,
            rcvd_db: self.rcvd_db,
        });
    }

    /// The finished contact, once.
    pub fn take_done(&mut self) -> Option<Done> {
        self.done.take()
    }

    /// What to send in our next slot, or `None` when there is nothing (idle,
    /// or a complete contact whose 73 never came).
    pub fn next_tx(&mut self) -> Option<Text> {
        if self.state == State::SendReport && self.tries >= MAX_TRIES {
            self.call_cq();
        }
        let mut t = Text::new();
        let (me, his) = (self.me.as_str(), self.his.as_str());
        let ok = match self.state {
            State::Idle => return None,
            State::Cq => write!(t, "CQ {me} {}", self.my_grid.as_str()),
            State::SendGrid => write!(t, "{his} {me} {}", self.my_grid.as_str()),
            State::SendReport => write!(t, "{his} {me} {:+03}", self.sent_db),
            State::SendRReport => write!(t, "{his} {me} R{:+03}", self.sent_db),
            State::SendRR73 => write!(t, "{his} {me} RR73"),
            State::Send73 => write!(t, "{his} {me} 73"),
        };
        if ok.is_err() {
            self.abort();
            return None;
        }
        if self.state == State::Send73 {
            // Once, then we are done.
            self.state = State::Idle;
            return Some(t);
        }
        // CQ and our own calls are repeated until answered; RR73 is not.
        if self.state == State::SendRR73 && self.tries >= MAX_TRIES {
            self.abort();
            return None;
        }
        self.tries = self.tries.saturating_add(1);
        Some(t)
    }
}
