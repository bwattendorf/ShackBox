//! Reading the Sub band and always going back to Main.
//!
//! The Sub band has no commands of its own for frequency, mode or S-meter
//! (Icom's guide): a program selects it (`07 D1`), reads, and selects Main
//! again (`07 D0`). In between, the radio's own knob turns the Sub band. If
//! the program stopped half way the operator would be left there, so:
//!
//! - it does not start while transmitting, or with Dualwatch off;
//! - if the operator had Sub selected already, it reads and leaves it so;
//! - what it read counts only if `07 D2` still says Sub afterwards: the
//!   operator can press the key too, and then it was Main's;
//! - once `07 D1` has been sent, even if no answer came, every way out goes
//!   through `07 D0`, asked again until `07 D2` says Main;
//! - if that fails [`TRIES`] times it says so ([`End::StuckOnSub`]), and the
//!   program must tell the operator.
//!
//! It sends nothing itself: take a frame from [`Visit::next`], send it, and
//! give back what came to [`Visit::on`].

use super::{frame, read, Band, Policy, Reply};
use crate::command::Mode;
use crate::frame::Frame;

/// How often going back to Main is tried.
pub const TRIES: u8 = 5;

/// What was read. Anything the radio did not answer is `None`.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Sub {
    pub hz: Option<u64>,
    pub mode: Option<Mode>,
    pub s_raw: Option<u16>,
    pub squelch_open: Option<bool>,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum End {
    /// Read, and the selection is as it was found.
    Done(Sub),
    /// The policy does not allow selecting the Sub band. Nothing was sent.
    NotAllowed,
    /// Not started: the radio transmits. The selection was not touched.
    Transmitting,
    /// Not started: the Sub band is off.
    DualwatchOff,
    /// Not started: the radio did not answer the first questions.
    NoAnswer,
    /// The radio may still have the Sub band selected. Tell the operator.
    StuckOnSub(Sub),
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Step {
    AskTx,
    AskDual,
    AskWhich,
    ToSub,
    Hz,
    Mode,
    S,
    Squelch,
    StillSub,
    ToMain,
    CheckMain,
    End(End),
}

/// What came of the last frame.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Got<'a> {
    Frame(&'a Frame),
    /// Nothing usable within the program's time limit.
    Timeout,
}

#[derive(Clone, Debug)]
pub struct Visit {
    step: Step,
    policy: Policy,
    /// We moved the selection, so we must move it back.
    moved: bool,
    tries: u8,
    sub: Sub,
}

impl Visit {
    pub fn new(policy: Policy) -> Self {
        Visit {
            step: if policy.sub_visit {
                Step::AskTx
            } else {
                Step::End(End::NotAllowed)
            },
            policy,
            moved: false,
            tries: 0,
            sub: Sub::default(),
        }
    }

    /// The frame to send now; `None` when it is over. Asking twice gives the
    /// same frame.
    pub fn next(&self) -> Option<Frame> {
        let (cmd, payload): (u8, &[u8]) = match self.step {
            Step::AskTx => (0x1C, &[0x00]),
            Step::AskDual => (0x16, &[0x59]),
            Step::AskWhich | Step::StillSub | Step::CheckMain => (0x07, &[0xD2]),
            Step::ToSub => (0x07, &[0xD1]),
            Step::Hz => (0x03, &[]),
            Step::Mode => (0x04, &[]),
            Step::S => (0x15, &[0x02]),
            Step::Squelch => (0x15, &[0x01]),
            Step::ToMain => (0x07, &[0xD0]),
            Step::End(_) => return None,
        };
        frame(cmd, payload, self.policy).ok()
    }

    pub fn end(&self) -> Option<End> {
        match self.step {
            Step::End(e) => Some(e),
            _ => None,
        }
    }

    /// Stop early, for example because the program is closing. Going back to
    /// Main still has to be carried out: keep on until [`Visit::end`].
    pub fn stop(&mut self) {
        match self.step {
            Step::ToMain | Step::CheckMain | Step::End(_) => {}
            _ => self.give_up(),
        }
    }

    /// Leave without having seen that the readings were Sub's.
    fn give_up(&mut self) {
        self.sub = Sub::default();
        self.leave();
    }

    fn leave(&mut self) {
        self.step = if self.moved {
            Step::ToMain
        } else {
            Step::End(End::Done(self.sub))
        };
    }

    fn try_main_again(&mut self) {
        self.tries = self.tries.saturating_add(1);
        self.step = if self.tries >= TRIES {
            Step::End(End::StuckOnSub(self.sub))
        } else {
            Step::ToMain
        };
    }

    /// The answer to the last frame, or a timeout. Frames that are not an
    /// answer to it (the echo, things the radio says by itself) are left
    /// alone and do not end the wait.
    pub fn on(&mut self, got: Got<'_>) {
        let r = match got {
            Got::Timeout => None,
            Got::Frame(f) => match read(f) {
                // it began to transmit: read no further, go back
                Some(Reply::Transmitting(true)) if self.reading() => return self.give_up(),
                Some(r) if self.answers(r) => Some(r),
                _ => return,
            },
        };
        match (self.step, r) {
            (Step::End(_), _) => {}

            (Step::AskTx, Some(Reply::Transmitting(false))) => self.step = Step::AskDual,
            (Step::AskTx, Some(Reply::Transmitting(true))) => {
                self.step = Step::End(End::Transmitting);
            }
            (Step::AskDual, Some(Reply::Dualwatch(true))) => self.step = Step::AskWhich,
            (Step::AskDual, Some(Reply::Dualwatch(false))) => {
                self.step = Step::End(End::DualwatchOff);
            }
            (Step::AskWhich, Some(Reply::Selected(Band::Sub))) => self.step = Step::Hz,
            (Step::AskWhich, Some(Reply::Selected(Band::Main))) => {
                // from here on the selection counts as moved, whatever comes
                self.moved = true;
                self.step = Step::ToSub;
            }
            (Step::AskTx | Step::AskDual | Step::AskWhich, _) => {
                self.step = Step::End(End::NoAnswer);
            }

            // no OK: what is read next could be Main's, so read nothing
            (Step::ToSub, Some(Reply::Ok)) => self.step = Step::Hz,
            (Step::ToSub, _) => self.give_up(),

            (Step::Hz, r) => {
                if let Some(Reply::Hz { hz, .. }) = r {
                    self.sub.hz = Some(hz);
                }
                self.step = Step::Mode;
            }
            (Step::Mode, r) => {
                if let Some(Reply::Mode { mode, .. }) = r {
                    self.sub.mode = Some(mode);
                }
                self.step = Step::S;
            }
            (Step::S, r) => {
                if let Some(Reply::Meter { raw, .. }) = r {
                    self.sub.s_raw = Some(raw);
                }
                self.step = Step::Squelch;
            }
            (Step::Squelch, r) => {
                if let Some(Reply::SquelchOpen(o)) = r {
                    self.sub.squelch_open = Some(o);
                }
                self.step = Step::StillSub;
            }
            (Step::StillSub, Some(Reply::Selected(Band::Sub))) => self.leave(),
            (Step::StillSub, _) => self.give_up(),

            // whatever it answered, look for ourselves
            (Step::ToMain, _) => self.step = Step::CheckMain,
            (Step::CheckMain, Some(Reply::Selected(Band::Main))) => {
                self.step = Step::End(End::Done(self.sub));
            }
            (Step::CheckMain, _) => self.try_main_again(),
        }
    }

    fn reading(&self) -> bool {
        matches!(
            self.step,
            Step::ToSub | Step::Hz | Step::Mode | Step::S | Step::Squelch | Step::StillSub
        )
    }

    /// Is this an answer to the frame that is out?
    fn answers(&self, r: Reply) -> bool {
        match (self.step, r) {
            (Step::End(_), _) => false,
            (_, Reply::Ng) => true,
            (Step::AskTx, Reply::Transmitting(_)) => true,
            (Step::AskDual, Reply::Dualwatch(_)) => true,
            (Step::AskWhich | Step::StillSub | Step::CheckMain, Reply::Selected(_)) => true,
            (Step::ToSub | Step::ToMain, Reply::Ok) => true,
            (Step::Hz, Reply::Hz { pushed, .. }) => !pushed,
            (Step::Mode, Reply::Mode { pushed, .. }) => !pushed,
            (Step::S, Reply::Meter { which, .. }) => which == 0x02,
            (Step::Squelch, Reply::SquelchOpen(_)) => true,
            _ => false,
        }
    }
}
