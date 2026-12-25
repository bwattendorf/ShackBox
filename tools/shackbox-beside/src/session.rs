//! What to ask the radio next, and what is known about it.

use civ::ic7110::visit::{End, Got, Sub, Visit};
use civ::ic7110::{frame, read, Band, Policy, Reply, ADDR};
use civ::{Event, Frame, Mode, Parser, CONTROLLER_ADDR};

/// How long the radio has for an answer.
pub const ANSWER_MS: u64 = 250;
/// Pause between two rounds of questions.
pub const ROUND_MS: u64 = 200;
/// Unanswered questions in a row before the radio counts as gone.
pub const MISSES: u8 = 3;
/// Pause before asking a missing radio again.
pub const RETRY_MS: u64 = 2_000;

/// The settings that let a USB control line key the radio. Icom ships them
/// OFF (0).
pub const KEYING: [(u16, &str); 3] = [
    (130, "USB SEND"),
    (131, "USB Keying (CW)"),
    (132, "USB Keying (RTTY)"),
];

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum State {
    /// Asking whether an IC-7110 is there.
    Looking,
    /// Asking the three [`KEYING`] settings.
    Checking,
    Running,
    /// The radio stopped answering.
    Gone,
    /// Stopped for good; the program must close the port.
    Halted(Halt),
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Halt {
    /// This setting is not OFF: a control line of the port could transmit.
    Keyable(&'static str),
    /// The radio would not say how this setting stands.
    Unknown(&'static str),
    /// Another radio answered, with this address.
    WrongRadio(u8),
}

/// One receiver. `None` is "not known now", never an old value.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Rx {
    pub hz: Option<u64>,
    pub mode: Option<Mode>,
    pub data: Option<bool>,
    pub s_raw: Option<u16>,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct View {
    pub state: State,
    pub main: Rx,
    pub sub: Rx,
    pub transmitting: Option<bool>,
    /// Which band the radio's own knob turns.
    pub selected: Option<Band>,
    /// We may have left Sub selected: tell the operator to press Main.
    pub stuck_on_sub: bool,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Ask {
    Id,
    Setting(usize),
    Tx,
    Hz,
    Mode,
    Which,
    S,
    WhichAgain,
}

const ROUND: [Ask; 6] = [
    Ask::Tx,
    Ask::Hz,
    Ask::Mode,
    Ask::Which,
    Ask::S,
    Ask::WhichAgain,
];

pub struct Session {
    view: View,
    policy: Policy,
    /// Read the Sub band every so many ms; `None`: never.
    sub_every: Option<u64>,
    sub_due: u64,
    parser: Parser,
    ask: Ask,
    visit: Option<Visit>,
    /// When the question that is out stops waiting.
    waiting: Option<u64>,
    /// Nothing is asked before this.
    not_before: u64,
    misses: u8,
    /// An S-meter reading and the band it was read on, not yet confirmed.
    s: Option<(Band, u16)>,
}

impl Session {
    /// `sub_every`: how often to look at the Sub band. The radio has no way
    /// to read it without selecting it, which the operator sees and feels, so
    /// it is the operator's choice; `None` follows Main only.
    pub fn new(sub_every: Option<u64>) -> Self {
        Session {
            view: View {
                state: State::Looking,
                main: Rx::default(),
                sub: Rx::default(),
                transmitting: None,
                selected: None,
                stuck_on_sub: false,
            },
            policy: Policy {
                sub_visit: sub_every.is_some(),
                ..Policy::default()
            },
            sub_every,
            sub_due: 0,
            parser: Parser::new(),
            ask: Ask::Id,
            visit: None,
            waiting: None,
            not_before: 0,
            misses: 0,
            s: None,
        }
    }

    pub fn view(&self) -> View {
        self.view
    }

    /// A frame to send now, if any. Call it often; `now` is in ms and never
    /// runs backwards.
    pub fn poll(&mut self, now: u64) -> Option<Vec<u8>> {
        if matches!(self.view.state, State::Halted(_)) {
            return None;
        }
        if let Some(until) = self.waiting {
            if now < until {
                return None;
            }
            self.waiting = None;
            self.missed(now);
        }
        if now < self.not_before {
            return None;
        }
        if self.visit.is_none() && self.ask == ROUND[0] {
            if let Some(every) = self.sub_every.filter(|_| now >= self.sub_due) {
                self.sub_due = now.saturating_add(every);
                self.visit = Some(Visit::new(self.policy));
            }
        }
        let f = self.question()?;
        let mut out = [0u8; civ::frame::MAX_FRAME];
        let n = f.encode(&mut out)?;
        self.waiting = Some(now.saturating_add(ANSWER_MS));
        out.get(..n).map(<[u8]>::to_vec)
    }

    fn question(&self) -> Option<Frame> {
        if let Some(v) = &self.visit {
            return v.next();
        }
        let ask = |c, p: &[u8]| frame(c, p, self.policy).ok();
        match self.ask {
            Ask::Id => ask(0x19, &[0x00]),
            Ask::Setting(i) => {
                let [hi, lo] = civ::bcd::u16_to_bcd2(KEYING.get(i)?.0)?;
                ask(0x1A, &[0x05, hi, lo])
            }
            Ask::Tx => ask(0x1C, &[0x00]),
            Ask::Hz => ask(0x25, &[0x00]),
            Ask::Mode => ask(0x26, &[0x00]),
            Ask::Which | Ask::WhichAgain => ask(0x07, &[0xD2]),
            Ask::S => ask(0x15, &[0x02]),
        }
    }

    /// Bytes from the radio, in any pieces.
    pub fn bytes(&mut self, now: u64, b: &[u8]) {
        for &b in b {
            if let Some(Event::Frame(f)) = self.parser.push(b) {
                self.frame(now, &f);
            }
        }
    }

    fn frame(&mut self, now: u64, f: &Frame) {
        if self.waiting.is_none() || matches!(self.view.state, State::Halted(_)) {
            return;
        }
        if let Some(v) = &mut self.visit {
            let before = (v.next(), v.end());
            v.on(Got::Frame(f));
            if (v.next(), v.end()) != before {
                self.waiting = None;
                self.misses = 0;
                self.after_visit();
            }
            return;
        }
        if self.ask == Ask::Id {
            // the one question another radio may answer
            if let (true, 0x19, [0x00, id]) = (f.to == CONTROLLER_ADDR, f.cmd, f.payload()) {
                self.waiting = None;
                self.misses = 0;
                if *id == ADDR && f.from == ADDR {
                    self.view.state = State::Checking;
                    self.ask = Ask::Setting(0);
                } else {
                    self.halt(Halt::WrongRadio(*id));
                }
            }
            return;
        }
        let Some(r) = read(f) else { return };
        if self.take(f, r) {
            self.waiting = None;
            self.misses = 0;
            self.advance(now);
        }
    }

    /// Was this the answer to the question that is out? Then keep it.
    fn take(&mut self, f: &Frame, r: Reply) -> bool {
        let ng = r == Reply::Ng;
        let v = &mut self.view;
        match self.ask {
            Ask::Id => return false,
            Ask::Setting(i) => {
                let Some(&(n, name)) = KEYING.get(i) else {
                    return false;
                };
                if ng {
                    self.halt(Halt::Unknown(name));
                    return true;
                }
                match (f.cmd, f.payload(), civ::bcd::u16_to_bcd2(n)) {
                    (0x1A, [0x05, hi, lo, val], Some(want)) if [*hi, *lo] == want => {
                        if *val != 0 {
                            self.halt(Halt::Keyable(name));
                        }
                    }
                    _ => return false,
                }
            }
            Ask::Tx => match r {
                Reply::Transmitting(t) => v.transmitting = Some(t),
                _ if ng => v.transmitting = None,
                _ => return false,
            },
            Ask::Hz => match r {
                Reply::VfoHz {
                    unselected: false,
                    hz,
                } => v.main.hz = Some(hz),
                _ if ng => v.main.hz = None,
                _ => return false,
            },
            Ask::Mode => match (f.cmd, f.payload()) {
                (0x26, [0x00, m, d, _]) => {
                    v.main.mode = Mode::from_code(*m);
                    // 00 is off, 01 to 03 the data modes
                    v.main.data = (*d <= 3).then_some(*d != 0);
                }
                _ if ng => (v.main.mode, v.main.data) = (None, None),
                _ => return false,
            },
            Ask::Which => match r {
                Reply::Selected(b) => v.selected = Some(b),
                _ if ng => v.selected = None,
                _ => return false,
            },
            Ask::S => match r {
                Reply::Meter { which: 0x02, raw } => self.s = v.selected.map(|b| (b, raw)),
                _ if ng => self.s = None,
                _ => return false,
            },
            Ask::WhichAgain => match r {
                Reply::Selected(b) => {
                    // The S-meter belongs to the selected band. It counts only
                    // if that was the same band before and after.
                    match self.s.take().filter(|s| s.0 == b) {
                        Some((Band::Main, raw)) => v.main.s_raw = Some(raw),
                        Some((Band::Sub, raw)) => {
                            v.sub.s_raw = Some(raw);
                            v.main.s_raw = None;
                        }
                        None => v.main.s_raw = None,
                    }
                    v.selected = Some(b);
                    if b == Band::Main {
                        v.stuck_on_sub = false;
                        if self.sub_every.is_none() {
                            // no visits: nothing will renew it
                            v.sub = Rx::default();
                        }
                    }
                }
                _ if ng => v.main.s_raw = None,
                _ => return false,
            },
        }
        // while it transmits, 15 02 is not a received signal
        if self.view.transmitting == Some(true) {
            self.view.main.s_raw = None;
            self.view.sub.s_raw = None;
        }
        true
    }

    /// On to the next question.
    fn advance(&mut self, now: u64) {
        self.ask = match self.ask {
            Ask::Id => Ask::Setting(0),
            Ask::Setting(i) if i + 1 < KEYING.len() => Ask::Setting(i + 1),
            Ask::Setting(_) => {
                if self.view.state == State::Checking {
                    self.view.state = State::Running;
                }
                ROUND[0]
            }
            a => {
                let i = ROUND.iter().position(|r| *r == a).unwrap_or(0) + 1;
                ROUND.get(i).copied().unwrap_or_else(|| {
                    self.not_before = now.saturating_add(ROUND_MS);
                    ROUND[0]
                })
            }
        };
    }

    fn after_visit(&mut self) {
        let Some(end) = self.visit.as_ref().and_then(Visit::end) else {
            return;
        };
        self.visit = None;
        let sub = |s: Sub| Rx {
            hz: s.hz,
            mode: s.mode,
            data: None,
            s_raw: s.s_raw,
        };
        match end {
            End::Done(s) => self.view.sub = sub(s),
            End::StuckOnSub(s) => {
                self.view.sub = sub(s);
                self.view.stuck_on_sub = true;
            }
            End::DualwatchOff | End::NoAnswer | End::NotAllowed | End::Transmitting => {
                self.view.sub = Rx::default();
            }
        }
    }

    fn missed(&mut self, now: u64) {
        if let Some(v) = &mut self.visit {
            // a visit counts its own tries: it must not be cut short, or the
            // radio is left on the Sub band
            v.on(Got::Timeout);
            self.after_visit();
            return;
        }
        self.misses = self.misses.saturating_add(1);
        let first = matches!(self.ask, Ask::Id | Ask::Setting(_));
        if self.misses >= MISSES {
            self.gone(now);
        } else if !first {
            // the value asked for is not known any more
            match self.ask {
                Ask::Tx => self.view.transmitting = None,
                Ask::Hz => self.view.main.hz = None,
                Ask::Mode => (self.view.main.mode, self.view.main.data) = (None, None),
                Ask::Which => self.view.selected = None,
                Ask::S | Ask::WhichAgain => {
                    self.s = None;
                    self.view.main.s_raw = None;
                }
                Ask::Id | Ask::Setting(_) => {}
            }
            self.advance(now);
        }
    }

    /// Nothing is known now. Start again from the first question, the keying
    /// settings too: it may have been changed, or be another radio.
    fn gone(&mut self, now: u64) {
        self.view = View {
            state: State::Gone,
            main: Rx::default(),
            sub: Rx::default(),
            transmitting: None,
            selected: None,
            stuck_on_sub: self.view.stuck_on_sub,
        };
        self.ask = Ask::Id;
        self.s = None;
        self.misses = 0;
        self.parser.reset();
        self.not_before = now.saturating_add(RETRY_MS);
    }

    fn halt(&mut self, why: Halt) {
        self.view.state = State::Halted(why);
    }

    /// Ready to stop: no visit is under way. A program that wants to end
    /// calls [`Session::stop`] and goes on until this is true.
    pub fn idle(&self) -> bool {
        self.visit.is_none()
    }

    /// Begin no more visits, and bring a running one back to Main.
    pub fn stop(&mut self) {
        self.sub_every = None;
        if let Some(v) = &mut self.visit {
            v.stop();
            // the question that is out belonged to the reading
            self.waiting = None;
        }
        self.after_visit();
    }
}
