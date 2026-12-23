//! A step-by-step CW contact helper.
//!
//! A contact is a short script of message templates (call CQ, give the
//! report, sign off; or answer a CQ, report, sign off). The helper keeps
//! the place in the script and fills in the next message from the
//! operator's own settings and the other station's call. It never sends
//! anything and never moves on by itself:
//!
//! - [`QsoHelper::prepare`] shows the next text and a ticket. It changes
//!   nothing, however often it is called.
//! - [`QsoHelper::confirm`] is the operator's SEND press: it hands out the
//!   text for the keyer and moves one step, but only with the ticket of the
//!   text the operator saw. Any change in between (a new call, a new
//!   setting, a step back) makes the ticket stale and the press is
//!   refused, so a press always sends exactly what was on the screen, and
//!   one press sends once.
//! - There is no timer and no call that advances on decoded text:
//!   [`QsoHelper::heard`] only gives hints for the screen.
//!
//! Fields come only from what the operator set: `{MYCALL}`, `{RST}`,
//! `{NAME}`, `{NR}` from [`QsoHelper::set_station`], `{CALL}` from
//! [`QsoHelper::set_call`] (a checked callsign). Decoded text never goes
//! into a message by itself. Templates use `crates/kmem`'s fields; an
//! empty field or a character the keyer cannot send is an error, never a
//! half-filled message.
//!
//! The text then goes to the firmware's `cw_key_send`, which asks
//! `tx_guard` (Transmit OFF by default, the power cap, SWR trip and
//! watchdog) before anything keys.

use crate::Call;
use awards::Field;
use kmem::{Context, Cut};

/// Most steps in a script.
pub const STEPS: usize = 6;

/// The usual scripts.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Kind {
    /// I call CQ and work whoever answers.
    Run,
    /// I answer a station calling CQ.
    Answer,
    /// Contest: CQ, exchange with the serial number, thanks.
    Contest,
}

impl Kind {
    pub fn from_u8(n: u8) -> Option<Kind> {
        match n {
            0 => Some(Kind::Run),
            1 => Some(Kind::Answer),
            2 => Some(Kind::Contest),
            _ => None,
        }
    }
}

/// Why a step could not be prepared or sent.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Error {
    /// No contact started.
    NotStarted,
    /// Every step has been sent.
    Finished,
    /// The ticket is not the current one: the text changed since it was
    /// shown, or this press was already used.
    Stale,
    /// The template could not be filled in.
    Macro(kmem::Error),
    /// Not a callsign.
    BadCall,
    /// A station setting has characters or a length that cannot be used.
    BadSetting,
    /// The script is full or the template too long.
    ScriptFull,
}

/// A script: up to [`STEPS`] templates.
#[derive(Clone, Copy)]
pub struct Script {
    t: [[u8; kmem::MEM_LEN]; STEPS],
    len: [u8; STEPS],
    n: usize,
}

impl Default for Script {
    fn default() -> Self {
        Self::new()
    }
}

impl Script {
    pub const fn new() -> Self {
        Script {
            t: [[0; kmem::MEM_LEN]; STEPS],
            len: [0; STEPS],
            n: 0,
        }
    }

    /// Add a step (checked: braces and field names).
    pub fn push(&mut self, template: &str) -> Result<(), Error> {
        kmem::check(template).map_err(Error::Macro)?;
        let b = template.as_bytes();
        let (Some(dst), Some(l)) = (self.t.get_mut(self.n), self.len.get_mut(self.n)) else {
            return Err(Error::ScriptFull);
        };
        dst.get_mut(..b.len())
            .ok_or(Error::ScriptFull)?
            .copy_from_slice(b);
        *l = u8::try_from(b.len()).map_err(|_| Error::ScriptFull)?;
        self.n += 1;
        Ok(())
    }

    pub fn len(&self) -> usize {
        self.n
    }

    pub fn is_empty(&self) -> bool {
        self.n == 0
    }

    /// Template `i` ("" when there is none).
    pub fn step(&self, i: usize) -> &str {
        let (Some(t), Some(&l)) = (self.t.get(i), self.len.get(i)) else {
            return "";
        };
        if i >= self.n {
            return "";
        }
        t.get(..l as usize)
            .and_then(|b| core::str::from_utf8(b).ok())
            .unwrap_or("")
    }

    /// The default script for a kind of contact.
    pub fn defaults(kind: Kind) -> Script {
        let steps: &[&str] = match kind {
            Kind::Run => &[
                "CQ CQ DE {MYCALL} {MYCALL} K",
                "{CALL} DE {MYCALL} TNX CALL UR {RST} {RST} BK",
                "{CALL} DE {MYCALL} TU 73 <SK>",
            ],
            Kind::Answer => &[
                "{CALL} DE {MYCALL} {MYCALL} K",
                "{CALL} DE {MYCALL} R TNX UR {RST} {RST} BK",
                "TU 73 {CALL} DE {MYCALL} <SK>",
            ],
            Kind::Contest => &["CQ TEST {MYCALL}", "{CALL} {RST} {NR}", "TU {MYCALL}"],
        };
        let mut s = Script::new();
        for t in steps {
            // The defaults are checked by the tests.
            let _ = s.push(t);
        }
        s
    }
}

/// The next text, ready to show (and to send with [`QsoHelper::confirm`]).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Prepared {
    /// Bytes written to the caller's buffer.
    pub len: usize,
    /// Which step (from 0) and of how many.
    pub step: usize,
    pub of: usize,
    /// Give this back to `confirm` to send exactly this text.
    pub ticket: u32,
    /// The last step of the contact.
    pub last: bool,
}

/// Hints from decoded text, for the screen only.
pub const HEARD_MY_CALL: u8 = 1;
pub const HEARD_THEIR_CALL: u8 = 2;
pub const HEARD_REPORT: u8 = 4;
pub const HEARD_END: u8 = 8;

/// The helper.
pub struct QsoHelper {
    script: Script,
    step: usize,
    active: bool,
    ticket: u32,
    mycall: Field<16>,
    rst: Field<4>,
    name: Field<16>,
    serial: u32,
    cut: Cut,
    call: Call,
}

impl Default for QsoHelper {
    fn default() -> Self {
        Self::new()
    }
}

fn plain(s: &[u8], max: usize, ok: impl Fn(u8) -> bool) -> bool {
    s.len() <= max && s.iter().all(|&c| ok(c))
}

impl QsoHelper {
    pub const fn new() -> Self {
        QsoHelper {
            script: Script::new(),
            step: 0,
            active: false,
            ticket: 1,
            mycall: Field::new(),
            rst: Field::new(),
            name: Field::new(),
            serial: 0,
            cut: Cut::None,
            call: Call {
                b: [0; crate::CALL_MAX],
                n: 0,
            },
        }
    }

    fn bump(&mut self) {
        self.ticket = self.ticket.wrapping_add(1).max(1);
    }

    /// The operator's own settings: call (letters, digits, '/'), report
    /// (up to 3 of digits and N), name (letters and spaces), the contest
    /// serial number and how digits are cut. Refused as a whole if any
    /// is unusable.
    pub fn set_station(
        &mut self,
        mycall: &[u8],
        rst: &[u8],
        name: &[u8],
        serial: u32,
        cut: Cut,
    ) -> Result<(), Error> {
        let ok_call =
            !mycall.is_empty() && plain(mycall, 15, |c| c.is_ascii_alphanumeric() || c == b'/');
        let ok_rst = plain(rst, 3, |c| {
            c.is_ascii_digit() || c.eq_ignore_ascii_case(&b'n')
        });
        let ok_name = plain(name, 15, |c| c.is_ascii_alphabetic() || c == b' ');
        if !(ok_call && ok_rst && ok_name) {
            return Err(Error::BadSetting);
        }
        self.mycall.set_upper(mycall);
        self.rst.set_upper(rst);
        self.name.set_upper(name);
        self.serial = serial;
        self.cut = cut;
        self.bump();
        Ok(())
    }

    /// The other station's call, as the operator chose it (typed, or a
    /// decoded call the operator tapped).
    pub fn set_call(&mut self, word: &[u8]) -> Result<(), Error> {
        self.call = Call::new(word).ok_or(Error::BadCall)?;
        self.bump();
        Ok(())
    }

    pub fn clear_call(&mut self) {
        self.call = Call::default();
        self.bump();
    }

    pub fn call(&self) -> &Call {
        &self.call
    }

    /// Start a contact from the first step of `script` (the call stays).
    pub fn start(&mut self, script: Script) {
        self.script = script;
        self.step = 0;
        self.active = true;
        self.bump();
    }

    /// Start the next contact with the same script: first step, no call.
    pub fn again(&mut self) {
        self.step = 0;
        self.call = Call::default();
        self.bump();
    }

    /// Stop: nothing more to send until started again.
    pub fn cancel(&mut self) {
        self.active = false;
        self.bump();
    }

    /// One step back (to send it again).
    pub fn back(&mut self) {
        self.step = self.step.saturating_sub(1);
        self.bump();
    }

    /// Move on one step without sending.
    pub fn skip(&mut self) {
        if self.active && self.step < self.script.len() {
            self.step += 1;
        }
        self.bump();
    }

    pub fn step(&self) -> usize {
        self.step
    }

    pub fn active(&self) -> bool {
        self.active
    }

    /// Every step sent (or skipped).
    pub fn finished(&self) -> bool {
        self.active && self.step >= self.script.len()
    }

    fn fill(&self, out: &mut [u8]) -> Result<Prepared, Error> {
        if !self.active {
            return Err(Error::NotStarted);
        }
        if self.step >= self.script.len() {
            return Err(Error::Finished);
        }
        let ctx = Context {
            mycall: self.mycall.as_str(),
            call: self.call.as_str(),
            rst: self.rst.as_str(),
            serial: self.serial,
            name: self.name.as_str(),
            ..Context::default()
        };
        let len =
            kmem::expand(self.script.step(self.step), &ctx, self.cut, out).map_err(Error::Macro)?;
        Ok(Prepared {
            len,
            step: self.step,
            of: self.script.len(),
            ticket: self.ticket,
            last: self.step + 1 == self.script.len(),
        })
    }

    /// The next text into `out`, for the screen. Changes nothing.
    pub fn prepare(&self, out: &mut [u8]) -> Result<Prepared, Error> {
        self.fill(out)
    }

    /// The operator pressed SEND on the text shown with `ticket`: the text
    /// for the keyer into `out`, and the helper moves one step. Refused
    /// (nothing written that counts, no step taken) with any other ticket.
    pub fn confirm(&mut self, ticket: u32, out: &mut [u8]) -> Result<Prepared, Error> {
        if ticket != self.ticket {
            return Err(Error::Stale);
        }
        let p = self.fill(out)?;
        self.step += 1;
        self.bump();
        Ok(p)
    }

    /// Hints from decoded text (`HEARD_*` bits): my call, their call, a
    /// report, an ending (73, TU, SK). For the screen only: nothing moves.
    pub fn heard(&self, text: &[u8]) -> u8 {
        let mut h = 0;
        for w in text.split(|c| !(c.is_ascii_alphanumeric() || *c == b'/')) {
            if w.is_empty() {
                continue;
            }
            let c = Call::new(w);
            let mine = Call::new(self.mycall.as_bytes());
            if c.is_some() && c == mine {
                h |= HEARD_MY_CALL;
            }
            if !self.call.is_empty() && c.as_ref() == Some(&self.call) {
                h |= HEARD_THEIR_CALL;
            }
            if crate::pileup::is_report(w) {
                h |= HEARD_REPORT;
            }
            if [&b"73"[..], b"TU", b"SK"]
                .iter()
                .any(|e| w.eq_ignore_ascii_case(e))
            {
                h |= HEARD_END;
            }
        }
        h
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn helper(kind: Kind) -> QsoHelper {
        let mut q = QsoHelper::new();
        q.set_station(b"W1BAW", b"599", b"", 7, Cut::None).unwrap();
        q.start(Script::defaults(kind));
        q
    }

    fn text(out: &[u8], p: &Prepared) -> String {
        String::from_utf8(out[..p.len].to_vec()).unwrap()
    }

    #[test]
    fn the_default_scripts_are_all_sendable() {
        for kind in [Kind::Run, Kind::Answer, Kind::Contest] {
            let s = Script::defaults(kind);
            assert_eq!(s.len(), 3, "{:?}", kind);
            let mut q = helper(kind);
            q.set_call(b"K1ABC").unwrap();
            let mut out = [0u8; 96];
            for _ in 0..s.len() {
                let p = q.prepare(&mut out).unwrap();
                q.confirm(p.ticket, &mut out).unwrap();
            }
            assert!(q.finished());
        }
    }

    #[test]
    fn a_run_contact_one_press_at_a_time() {
        let mut q = helper(Kind::Run);
        let mut out = [0u8; 96];
        let p = q.prepare(&mut out).unwrap();
        assert_eq!(text(&out, &p), "CQ CQ DE W1BAW W1BAW K");
        assert_eq!((p.step, p.of, p.last), (0, 3, false));
        let s = q.confirm(p.ticket, &mut out).unwrap();
        assert_eq!(text(&out, &s), "CQ CQ DE W1BAW W1BAW K");
        // Step 2 needs their call: an error, not a half message.
        assert_eq!(
            q.prepare(&mut out),
            Err(Error::Macro(kmem::Error::Empty(0)))
        );
        q.set_call(b"k1abc").unwrap();
        let p = q.prepare(&mut out).unwrap();
        assert_eq!(text(&out, &p), "K1ABC DE W1BAW TNX CALL UR 599 599 BK");
        q.confirm(p.ticket, &mut out).unwrap();
        let p = q.prepare(&mut out).unwrap();
        assert!(p.last);
        assert_eq!(text(&out, &p), "K1ABC DE W1BAW TU 73 <SK>");
        q.confirm(p.ticket, &mut out).unwrap();
        assert!(q.finished());
        assert_eq!(q.prepare(&mut out), Err(Error::Finished));
    }

    #[test]
    fn nothing_moves_or_is_handed_out_without_the_confirm() {
        let mut q = helper(Kind::Answer);
        q.set_call(b"K1ABC").unwrap();
        let mut out = [0u8; 96];
        let first = q.prepare(&mut out).unwrap();
        // Prepare and the hints, again and again: same step, same ticket.
        for _ in 0..100 {
            assert_eq!(q.prepare(&mut out).unwrap(), first);
            q.heard(b"W1BAW DE K1ABC 5NN 5NN TU 73 SK");
        }
        assert_eq!(q.step(), 0);
        // A press with any other ticket is refused and moves nothing.
        for bad in [
            0,
            first.ticket.wrapping_sub(1),
            first.ticket.wrapping_add(1),
        ] {
            assert_eq!(q.confirm(bad, &mut out), Err(Error::Stale));
            assert_eq!(q.step(), 0);
        }
        // The right ticket sends once; the same press again is stale.
        assert!(q.confirm(first.ticket, &mut out).is_ok());
        assert_eq!(q.step(), 1);
        assert_eq!(q.confirm(first.ticket, &mut out), Err(Error::Stale));
        assert_eq!(q.step(), 1);
    }

    #[test]
    fn a_change_after_the_text_was_shown_makes_the_press_stale() {
        let mut q = helper(Kind::Answer);
        q.set_call(b"K1ABC").unwrap();
        let mut out = [0u8; 96];
        let shown = q.prepare(&mut out).unwrap();
        q.set_call(b"N0CALL").unwrap();
        assert_eq!(q.confirm(shown.ticket, &mut out), Err(Error::Stale));
        let shown = q.prepare(&mut out).unwrap();
        q.set_station(b"W1BAW/P", b"579", b"", 7, Cut::None)
            .unwrap();
        assert_eq!(q.confirm(shown.ticket, &mut out), Err(Error::Stale));
        let shown = q.prepare(&mut out).unwrap();
        assert_eq!(text(&out, &shown), "N0CALL DE W1BAW/P W1BAW/P K");
        let sent = q.confirm(shown.ticket, &mut out).unwrap();
        assert_eq!(text(&out, &sent), "N0CALL DE W1BAW/P W1BAW/P K");
        assert_eq!(sent.ticket, shown.ticket);
    }

    #[test]
    fn not_started_or_cancelled_sends_nothing() {
        let mut q = QsoHelper::new();
        q.set_station(b"W1BAW", b"599", b"", 1, Cut::None).unwrap();
        let mut out = [0u8; 96];
        assert_eq!(q.prepare(&mut out), Err(Error::NotStarted));
        for t in 0..10 {
            assert!(q.confirm(t, &mut out).is_err(), "ticket {}", t);
        }
        q.start(Script::defaults(Kind::Run));
        let p = q.prepare(&mut out).unwrap();
        q.cancel();
        assert_eq!(q.confirm(p.ticket, &mut out), Err(Error::Stale));
        assert_eq!(q.prepare(&mut out), Err(Error::NotStarted));
        assert_eq!(q.step(), 0);
    }

    #[test]
    fn fields_come_only_from_the_settings() {
        let mut q = QsoHelper::new();
        // Junk refused as a whole, earlier settings kept.
        q.set_station(b"W1BAW", b"599", b"PAT", 1, Cut::None)
            .unwrap();
        assert_eq!(
            q.set_station(b"W1BAW {CALL}", b"599", b"", 1, Cut::None),
            Err(Error::BadSetting)
        );
        assert_eq!(
            q.set_station(b"", b"599", b"", 1, Cut::None),
            Err(Error::BadSetting)
        );
        assert_eq!(
            q.set_station(b"W1BAW", b"5999", b"", 1, Cut::None),
            Err(Error::BadSetting)
        );
        assert_eq!(
            q.set_station(b"W1BAW", b"599", b"{MYCALL}", 1, Cut::None),
            Err(Error::BadSetting)
        );
        // A decoded word that is not a call never becomes {CALL}.
        assert_eq!(q.set_call(b"{MYCALL}"), Err(Error::BadCall));
        assert_eq!(q.set_call(b"5NN"), Err(Error::BadCall));
        let mut s = Script::new();
        s.push("{CALL} {NAME} {RST} {MYCALL}").unwrap();
        s.push("{GRID}").unwrap();
        q.start(s);
        q.set_call(b"K1ABC").unwrap();
        let mut out = [0u8; 96];
        let p = q.prepare(&mut out).unwrap();
        assert_eq!(text(&out, &p), "K1ABC PAT 599 W1BAW");
        q.confirm(p.ticket, &mut out).unwrap();
        // A field the helper is never given is empty: an error.
        assert!(matches!(
            q.prepare(&mut out),
            Err(Error::Macro(kmem::Error::Empty(_)))
        ));
        // An empty name is an error too, never "K1ABC  599".
        q.set_station(b"W1BAW", b"599", b"", 1, Cut::None).unwrap();
        q.back();
        assert!(matches!(
            q.prepare(&mut out),
            Err(Error::Macro(kmem::Error::Empty(_)))
        ));
        // Unknown fields are refused when the script is built.
        assert!(matches!(
            Script::new().push("{PASSWORD}"),
            Err(Error::Macro(kmem::Error::UnknownField(0)))
        ));
    }

    #[test]
    fn contest_serial_and_cut_numbers() {
        let mut q = QsoHelper::new();
        q.set_station(b"W1BAW", b"599", b"", 9, Cut::ZeroNine)
            .unwrap();
        q.start(Script::defaults(Kind::Contest));
        let mut out = [0u8; 96];
        let p = q.prepare(&mut out).unwrap();
        assert_eq!(text(&out, &p), "CQ TEST W1BAW");
        q.confirm(p.ticket, &mut out).unwrap();
        q.set_call(b"K1ABC").unwrap();
        let p = q.prepare(&mut out).unwrap();
        assert_eq!(text(&out, &p), "K1ABC 5NN TTN");
        q.confirm(p.ticket, &mut out).unwrap();
        let p = q.prepare(&mut out).unwrap();
        q.confirm(p.ticket, &mut out).unwrap();
        assert!(q.finished());
        // The next contact: the caller logged it and bumps the serial.
        q.again();
        assert!(q.call().is_empty());
        q.set_station(b"W1BAW", b"599", b"", 10, Cut::ZeroNine)
            .unwrap();
        let p = q.prepare(&mut out).unwrap();
        q.confirm(p.ticket, &mut out).unwrap();
        q.set_call(b"N0CALL").unwrap();
        let p = q.prepare(&mut out).unwrap();
        assert_eq!(text(&out, &p), "N0CALL 5NN T1T");
    }

    #[test]
    fn back_and_skip() {
        let mut q = helper(Kind::Run);
        q.set_call(b"K1ABC").unwrap();
        let mut out = [0u8; 96];
        q.skip();
        assert_eq!(q.step(), 1);
        let p = q.prepare(&mut out).unwrap();
        q.confirm(p.ticket, &mut out).unwrap();
        q.back();
        let again = q.prepare(&mut out).unwrap();
        assert_eq!(text(&out, &again), "K1ABC DE W1BAW TNX CALL UR 599 599 BK");
        q.skip();
        q.skip();
        q.skip();
        assert!(q.finished());
        assert_eq!(q.step(), 3);
    }

    #[test]
    fn hints_from_decoded_text() {
        let mut q = helper(Kind::Answer);
        assert_eq!(q.heard(b"CQ CQ DE K1ABC K"), 0);
        q.set_call(b"K1ABC").unwrap();
        assert_eq!(q.heard(b"CQ CQ DE K1ABC K"), HEARD_THEIR_CALL);
        assert_eq!(
            q.heard(b"W1BAW DE K1ABC UR 5NN"),
            HEARD_MY_CALL | HEARD_THEIR_CALL | HEARD_REPORT
        );
        assert_eq!(q.heard(b"TU 73"), HEARD_END);
        assert_eq!(q.heard(b"W1BAW/P"), HEARD_MY_CALL);
    }

    #[test]
    fn a_full_script_and_a_long_template_are_refused() {
        let mut s = Script::new();
        for _ in 0..STEPS {
            s.push("TU").unwrap();
        }
        assert_eq!(s.push("TU"), Err(Error::ScriptFull));
        let long = "E".repeat(kmem::MEM_LEN + 1);
        assert_eq!(Script::new().push(&long), Err(Error::ScriptFull));
        assert_eq!(s.step(STEPS), "");
    }
}
