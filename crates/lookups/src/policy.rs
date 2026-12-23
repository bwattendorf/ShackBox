//! The rules every lookup passes before a request is built.
//!
//! - OFF until the operator turns the service on AND (but RadioID, which
//!   needs no account) enters credentials. Both start off.
//! - HTTPS only: with no TLS nothing is sent (a request would carry a
//!   password, session key or API key in the clear).
//! - Only a station actually heard in the last [`HEARD_WINDOW_S`]: the
//!   decoders report what they hear ([`Policy::heard_call`],
//!   [`Policy::heard_id`]); a call typed by hand or taken from a list is
//!   not looked up. One station a request, never a list or a search.
//! - Not again while a cached answer is fresh ([`crate::cache`]).
//! - Per service: one request each [`Limits::gap_s`], at most
//!   [`Limits::per_day`] a UTC day, and after a failure a wait that
//!   doubles from [`BACKOFF_FIRST_S`] to [`BACKOFF_MAX_S`].
//!
//! The numbers are ShackBox's own: none of the four services publishes a
//! request rate for these calls (aprs.fi limits per key without saying
//! how much, HamQTH says its callbook has no limit, QRZ counts lookups a
//! day). They are kept low on purpose: one operator, stations heard by
//! one radio.

use crate::cache::Entry;
use crate::text::{call_sign, Text};
use crate::Service;

/// A station must have been heard this recently to be looked up.
pub const HEARD_WINDOW_S: u32 = 600;
/// Stations remembered as heard.
pub const HEARD_N: usize = 32;
/// The first wait after a failure, and the longest.
pub const BACKOFF_FIRST_S: u32 = 30;
pub const BACKOFF_MAX_S: u32 = 3600;

/// A service's request limits.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Limits {
    pub gap_s: u32,
    pub per_day: u32,
}

pub fn limits(svc: Service) -> Limits {
    match svc {
        Service::Qrz | Service::HamQth | Service::AprsFi => Limits {
            gap_s: 10,
            per_day: 500,
        },
        Service::RadioId => Limits {
            gap_s: 10,
            per_day: 200,
        },
    }
}

/// What is asked about.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Subject<'a> {
    Call(&'a str),
    DmrId(u32),
}

/// May a request go now?
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Decision {
    Go,
    /// The operator has the service off.
    Off,
    /// No login or key entered.
    NoCredentials,
    /// No TLS: nothing is sent.
    NoTls,
    /// The station was not heard (or not lately).
    NotHeard,
    /// A cached answer is still fresh: show it.
    Fresh,
    /// The day's requests are used up.
    DailyCap,
    /// Too soon: this many seconds still to wait.
    Wait(u32),
}

impl Decision {
    /// The C code (`SBX_LOOKUP_GO` = 0, the others positive).
    pub fn code(self) -> i32 {
        match self {
            Decision::Go => 0,
            Decision::Off => 1,
            Decision::NoCredentials => 2,
            Decision::NoTls => 3,
            Decision::NotHeard => 4,
            Decision::Fresh => 5,
            Decision::DailyCap => 6,
            Decision::Wait(_) => 7,
        }
    }

    pub fn text(self) -> &'static str {
        match self {
            Decision::Go => "ready",
            Decision::Off => "off",
            Decision::NoCredentials => "no login entered",
            Decision::NoTls => "needs HTTPS",
            Decision::NotHeard => "only stations heard are looked up",
            Decision::Fresh => "from the card",
            Decision::DailyCap => "today's lookups used up",
            Decision::Wait(_) => "waiting",
        }
    }
}

#[derive(Clone, Copy, Debug, Default)]
struct SvcState {
    on: bool,
    have_credentials: bool,
    next_s: u32,
    backoff_s: u32,
    day: u32,
    day_count: u32,
}

#[derive(Clone, Copy, Debug, Default)]
struct Heard {
    call: Text<12>,
    dmr_id: u32,
    at_s: u32,
    used: bool,
}

/// The lookup rules' state: settings per service, request timing, and the
/// stations heard.
#[derive(Debug)]
pub struct Policy {
    svc: [SvcState; 4],
    heard: [Heard; HEARD_N],
}

impl Default for Policy {
    fn default() -> Self {
        Self::new()
    }
}

impl Policy {
    /// Everything off, nothing heard.
    pub const fn new() -> Policy {
        const S: SvcState = SvcState {
            on: false,
            have_credentials: false,
            next_s: 0,
            backoff_s: 0,
            day: 0,
            day_count: 0,
        };
        const H: Heard = Heard {
            call: Text::<12>::EMPTY,
            dmr_id: 0,
            at_s: 0,
            used: false,
        };
        Policy {
            svc: [S; 4],
            heard: [H; HEARD_N],
        }
    }

    fn st(&mut self, svc: Service) -> &mut SvcState {
        // Service indices are 0..4, the array's length.
        &mut self.svc[svc.index()]
    }

    /// The operator's setting and whether credentials are entered. Turning
    /// a service off or clearing its credentials also clears its backoff.
    pub fn configure(&mut self, svc: Service, on: bool, have_credentials: bool) {
        let s = self.st(svc);
        if !on || !have_credentials {
            s.backoff_s = 0;
            s.next_s = 0;
        }
        s.on = on;
        s.have_credentials = have_credentials;
    }

    /// A decoder heard `call` (any SSID) at `now_s`. Bad calls are ignored.
    pub fn heard_call(&mut self, call: &str, now_s: u32) {
        let Some(c) = call_sign(call) else { return };
        self.note(c, 0, now_s);
    }

    /// A DMR decoder heard `dmr_id` at `now_s`.
    pub fn heard_id(&mut self, dmr_id: u32, now_s: u32) {
        if dmr_id != 0 {
            self.note(Text::new(), dmr_id, now_s);
        }
    }

    fn note(&mut self, call: Text<12>, dmr_id: u32, now_s: u32) {
        let same = |h: &Heard| h.used && h.dmr_id == dmr_id && h.call == call;
        let i = match self.heard.iter().position(same) {
            Some(i) => i,
            None => match self.heard.iter().position(|h| !h.used) {
                Some(i) => i,
                None => self
                    .heard
                    .iter()
                    .enumerate()
                    .min_by_key(|(_, h)| h.at_s)
                    .map_or(0, |(i, _)| i),
            },
        };
        if let Some(h) = self.heard.get_mut(i) {
            *h = Heard {
                call,
                dmr_id,
                at_s: now_s,
                used: true,
            };
        }
    }

    /// Whether `subject` was heard within [`HEARD_WINDOW_S`] of `now_s`.
    pub fn was_heard(&self, subject: Subject<'_>, now_s: u32) -> bool {
        let recent = |h: &Heard| h.used && now_s >= h.at_s && now_s - h.at_s <= HEARD_WINDOW_S;
        match subject {
            Subject::Call(c) => match call_sign(c) {
                Some(c) => self
                    .heard
                    .iter()
                    .any(|h| recent(h) && h.dmr_id == 0 && h.call == c),
                None => false,
            },
            Subject::DmrId(id) => id != 0 && self.heard.iter().any(|h| recent(h) && h.dmr_id == id),
        }
    }

    /// May `svc` be asked about `subject` now? `cached` is the card
    /// cache's entry for it from this service, if any.
    pub fn check(
        &self,
        svc: Service,
        subject: Subject<'_>,
        now_s: u32,
        have_tls: bool,
        cached: Option<&Entry>,
    ) -> Decision {
        let Some(s) = self.svc.get(svc.index()) else {
            return Decision::Off;
        };
        if !s.on {
            return Decision::Off;
        }
        if svc.needs_credentials() && !s.have_credentials {
            return Decision::NoCredentials;
        }
        if !have_tls {
            return Decision::NoTls;
        }
        if matches!(subject, Subject::DmrId(_)) && svc != Service::RadioId {
            return Decision::NotHeard;
        }
        if !self.was_heard(subject, now_s) {
            return Decision::NotHeard;
        }
        if cached.is_some_and(|e| e.source == svc && e.is_fresh(now_s)) {
            return Decision::Fresh;
        }
        if s.day == now_s / 86_400 && s.day_count >= limits(svc).per_day {
            return Decision::DailyCap;
        }
        if now_s < s.next_s {
            return Decision::Wait(s.next_s - now_s);
        }
        Decision::Go
    }

    /// A request to `svc` went out at `now_s` (call after [`Decision::Go`]).
    pub fn sent(&mut self, svc: Service, now_s: u32) {
        let gap = limits(svc).gap_s;
        let s = self.st(svc);
        let day = now_s / 86_400;
        if s.day != day {
            s.day = day;
            s.day_count = 0;
        }
        s.day_count = s.day_count.saturating_add(1);
        s.next_s = now_s.saturating_add(gap.max(s.backoff_s));
    }

    /// The request's outcome: `answered` true for any answer from the
    /// service (a record, "not found", a refused login), false for no
    /// answer or a server error. Failures make the next wait longer.
    pub fn done(&mut self, svc: Service, answered: bool, now_s: u32) {
        let gap = limits(svc).gap_s;
        let s = self.st(svc);
        s.backoff_s = if answered {
            0
        } else if s.backoff_s == 0 {
            BACKOFF_FIRST_S
        } else {
            s.backoff_s.saturating_mul(2).min(BACKOFF_MAX_S)
        };
        s.next_s = now_s.saturating_add(gap.max(s.backoff_s));
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::record::CallRecord;

    const T0: u32 = 1_798_000_000;

    fn ready(svc: Service) -> Policy {
        let mut p = Policy::new();
        p.configure(svc, true, true);
        p.heard_call("K1ABC", T0);
        p
    }

    #[test]
    fn off_until_on_and_credentials() {
        let mut p = Policy::new();
        p.heard_call("K1ABC", T0);
        for svc in Service::ALL {
            assert_eq!(
                p.check(svc, Subject::Call("K1ABC"), T0, true, None),
                Decision::Off
            );
        }
        p.configure(Service::Qrz, true, false);
        assert_eq!(
            p.check(Service::Qrz, Subject::Call("K1ABC"), T0, true, None),
            Decision::NoCredentials
        );
        p.configure(Service::Qrz, true, true);
        assert_eq!(
            p.check(Service::Qrz, Subject::Call("K1ABC"), T0, true, None),
            Decision::Go
        );
        p.configure(Service::RadioId, true, false);
        assert_eq!(
            p.check(Service::RadioId, Subject::Call("K1ABC"), T0, true, None),
            Decision::Go,
            "no account needed"
        );
    }

    #[test]
    fn https_only() {
        let p = ready(Service::AprsFi);
        assert_eq!(
            p.check(Service::AprsFi, Subject::Call("K1ABC"), T0, false, None),
            Decision::NoTls
        );
    }

    #[test]
    fn only_stations_heard_lately() {
        let mut p = ready(Service::HamQth);
        assert_eq!(
            p.check(Service::HamQth, Subject::Call("N0CALL"), T0, true, None),
            Decision::NotHeard
        );
        assert_eq!(
            p.check(
                Service::HamQth,
                Subject::Call("k1abc"),
                T0 + HEARD_WINDOW_S,
                true,
                None
            ),
            Decision::Go
        );
        assert_eq!(
            p.check(
                Service::HamQth,
                Subject::Call("K1ABC"),
                T0 + HEARD_WINDOW_S + 1,
                true,
                None
            ),
            Decision::NotHeard
        );
        assert_eq!(
            p.check(Service::HamQth, Subject::Call("K1ABC"), T0 - 1, true, None),
            Decision::NotHeard,
            "clock back"
        );
        assert_eq!(
            p.check(Service::HamQth, Subject::Call("not a call"), T0, true, None),
            Decision::NotHeard
        );
        p.heard_call("K1ABC", T0 + 1000);
        assert_eq!(
            p.check(
                Service::HamQth,
                Subject::Call("K1ABC"),
                T0 + 1500,
                true,
                None
            ),
            Decision::Go,
            "heard again"
        );
        assert_eq!(
            p.check(Service::HamQth, Subject::DmrId(3_100_001), T0, true, None),
            Decision::NotHeard,
            "IDs: RadioID only"
        );
    }

    #[test]
    fn dmr_ids_heard() {
        let mut p = Policy::new();
        p.configure(Service::RadioId, true, false);
        assert_eq!(
            p.check(Service::RadioId, Subject::DmrId(3_100_001), T0, true, None),
            Decision::NotHeard
        );
        p.heard_id(3_100_001, T0);
        p.heard_id(0, T0);
        assert_eq!(
            p.check(Service::RadioId, Subject::DmrId(3_100_001), T0, true, None),
            Decision::Go
        );
        assert_eq!(
            p.check(Service::RadioId, Subject::DmrId(0), T0, true, None),
            Decision::NotHeard
        );
    }

    #[test]
    fn the_heard_table_keeps_the_newest() {
        let mut p = Policy::new();
        for i in 0..(HEARD_N as u32 + 5) {
            let mut c = Text::<12>::from_str_lossy("K1A");
            c.push(char::from(b'A' + (i % 26) as u8));
            c.push(char::from(b'A' + (i / 26) as u8));
            p.heard_call(c.as_str(), T0 + i);
        }
        assert!(
            !p.was_heard(Subject::Call("K1AAA"), T0 + 40),
            "oldest dropped"
        );
        assert!(p.was_heard(Subject::Call("K1AIB"), T0 + 40), "newest kept");
    }

    #[test]
    fn a_fresh_cache_entry_answers_instead() {
        let p = ready(Service::Qrz);
        let e = Entry {
            source: Service::Qrz,
            fetched_s: T0 - 100,
            rec: CallRecord::default(),
        };
        assert_eq!(
            p.check(Service::Qrz, Subject::Call("K1ABC"), T0, true, Some(&e)),
            Decision::Fresh
        );
        let old = Entry {
            fetched_s: T0 - 31 * 86_400,
            ..e
        };
        assert_eq!(
            p.check(Service::Qrz, Subject::Call("K1ABC"), T0, true, Some(&old)),
            Decision::Go
        );
        let other = Entry {
            source: Service::HamQth,
            ..e
        };
        assert_eq!(
            p.check(Service::Qrz, Subject::Call("K1ABC"), T0, true, Some(&other)),
            Decision::Go
        );
    }

    #[test]
    fn gap_backoff_and_daily_cap() {
        let mut p = ready(Service::Qrz);
        let q = Subject::Call("K1ABC");
        p.sent(Service::Qrz, T0);
        p.done(Service::Qrz, true, T0);
        assert_eq!(
            p.check(Service::Qrz, q, T0 + 3, true, None),
            Decision::Wait(7)
        );
        assert_eq!(p.check(Service::Qrz, q, T0 + 10, true, None), Decision::Go);
        // failures double the wait up to the limit, an answer resets it
        let mut waits = std::vec::Vec::new();
        let mut t = T0 + 10;
        for _ in 0..10 {
            p.sent(Service::Qrz, t);
            p.done(Service::Qrz, false, t);
            match p.check(Service::Qrz, q, t, true, None) {
                Decision::Wait(w) => waits.push(w),
                d => panic!("{d:?}"),
            }
            t += 4000;
            p.heard_call("K1ABC", t);
        }
        assert_eq!(
            &waits[..],
            &[30, 60, 120, 240, 480, 960, 1920, 3600, 3600, 3600]
        );
        p.done(Service::Qrz, true, t);
        assert_eq!(p.check(Service::Qrz, q, t + 10, true, None), Decision::Go);
        // the daily cap, reset on the next UTC day
        let day0 = (t / 86_400 + 1) * 86_400;
        let mut p = ready(Service::RadioId);
        p.heard_call("K1ABC", day0);
        for i in 0..limits(Service::RadioId).per_day {
            p.sent(Service::RadioId, day0 + i * 10);
            p.done(Service::RadioId, true, day0 + i * 10);
        }
        let now = day0 + 2010;
        p.heard_call("K1ABC", now);
        assert_eq!(
            p.check(Service::RadioId, q, now, true, None),
            Decision::DailyCap
        );
        let tomorrow = day0 + 86_400;
        p.heard_call("K1ABC", tomorrow);
        assert_eq!(
            p.check(Service::RadioId, q, tomorrow, true, None),
            Decision::Go
        );
    }

    #[test]
    fn turning_off_clears_the_backoff() {
        let mut p = ready(Service::AprsFi);
        p.sent(Service::AprsFi, T0);
        p.done(Service::AprsFi, false, T0);
        p.configure(Service::AprsFi, false, true);
        p.configure(Service::AprsFi, true, true);
        assert_eq!(
            p.check(Service::AprsFi, Subject::Call("K1ABC"), T0 + 1, true, None),
            Decision::Go
        );
    }

    #[test]
    fn decision_codes_are_distinct() {
        let all = [
            Decision::Go,
            Decision::Off,
            Decision::NoCredentials,
            Decision::NoTls,
            Decision::NotHeard,
            Decision::Fresh,
            Decision::DailyCap,
            Decision::Wait(1),
        ];
        for (i, a) in all.iter().enumerate() {
            assert!(!a.text().is_empty());
            for b in &all[i + 1..] {
                assert_ne!(a.code(), b.code());
            }
        }
    }
}
