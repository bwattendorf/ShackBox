//! LoTW QSL reports: the ADIF that LoTW's report query returns, applied to
//! the log.
//!
//! A report starts with a header (ending `<EOH>`) carrying
//! `APP_LoTW_LASTQSL`, the time to ask from next time; LoTW answers a bad
//! login with an HTML page, which has no `<EOH>` and is refused. Each
//! record with `QSL_RCVD` Y is a confirmation; it matches a contact of
//! the log with the same call, band and kind of mode whose time is within
//! 30 minutes (LoTW's own matching window), the nearest such contact not
//! yet LoTW-confirmed. The match is marked LoTW-confirmed, and its empty
//! DXCC, zones, state, IOTA, grid and continent are filled from the
//! confirmation's details when the report carries them.
//!
//! The query itself (`lotwreport.adi` with login, password, `qso_query=1`,
//! `qso_qsl=yes`, `qso_qslsince`, `qso_qsldetail=yes`) is built by
//! [`query`]; it carries the password, so it goes only to the network
//! code, never to a log ([`crate::sync::upload::redact`] masks it).

use crate::adif::{self, Fields, Item, ReadState};
use crate::sync::upload::{form_pair, Form};
use crate::{mode_group, time, AwardQso, Field, QSL_LOTW};

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum LotwError {
    /// No `<EOH>`: not a report (a login error page, say).
    NotAReport,
}

/// What a report did to the log.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Applied {
    /// Confirmations in the report.
    pub qsls: u32,
    /// Of those, newly marked in the log.
    pub confirmed: u32,
    /// Already marked LoTW-confirmed.
    pub already: u32,
    /// Matching no contact of the log.
    pub unmatched: u32,
    /// `APP_LoTW_LASTQSL` of the header ("2026-12-18 07:31:02"), to ask
    /// from next time.
    pub last_qsl: Field<19>,
}

/// How far apart two contacts may be and still be the same one: LoTW's
/// own matching window.
pub const WINDOW_MINUTES: i64 = 30;

/// Do `qsl` and `log` describe the same contact: same call, band, kind of
/// mode, within [`WINDOW_MINUTES`], and, for a satellite contact, the same
/// named satellite ([`sat_ok`]).
pub fn matches(qsl: &AwardQso, log: &AwardQso) -> bool {
    qsl.base.call == log.base.call
        && qsl
            .base
            .band
            .as_bytes()
            .eq_ignore_ascii_case(log.base.band.as_bytes())
        && mode_group(qsl.base.mode.as_bytes()) == mode_group(log.base.mode.as_bytes())
        && sat_ok(qsl, log)
        && minutes_apart(qsl, log) <= WINDOW_MINUTES
}

/// Is a contact a satellite contact? `PROP_MODE` SAT, or a `SAT_NAME`.
fn is_satellite(q: &AwardQso) -> bool {
    q.satellite() || !q.sat.is_empty()
}

/// The satellite rule. A satellite contact matches only a contact through
/// the same named satellite (`SAT_NAME`, case insensitive); a satellite
/// confirmation never confirms a terrestrial contact, nor the other way
/// round, and one satellite is never taken for another. A satellite
/// contact with no `SAT_NAME` on both sides is not matched (which bird is
/// unknown, so a wrong one is not confirmed). Terrestrial contacts (neither
/// side a satellite) always pass.
pub fn sat_ok(qsl: &AwardQso, log: &AwardQso) -> bool {
    match (is_satellite(qsl), is_satellite(log)) {
        (false, false) => true,
        (true, true) => {
            !qsl.sat.is_empty() && qsl.sat.as_bytes().eq_ignore_ascii_case(log.sat.as_bytes())
        }
        _ => false,
    }
}

fn minutes_apart(a: &AwardQso, b: &AwardQso) -> i64 {
    (time::minutes(a.base.date, a.base.time) - time::minutes(b.base.date, b.base.time)).abs()
}

/// Read a report and call `f` with each confirmation (`QSL_RCVD` Y) in
/// order. Returns the header's `APP_LoTW_LASTQSL`.
pub fn read(report: &[u8], mut f: impl FnMut(&AwardQso)) -> Result<Field<19>, LotwError> {
    let mut fields = Fields::new(report);
    let mut last = Field::new();
    let mut header = true;
    let mut q = AwardQso::new();
    let mut st = ReadState::default();
    let mut confirmed = false;
    for item in &mut fields {
        match item {
            Item::Eoh => {
                header = false;
                q = AwardQso::new();
                st = ReadState::default();
            }
            Item::Field(n, v) if header => {
                if n.eq_ignore_ascii_case(b"APP_LOTW_LASTQSL") {
                    last.set(v);
                }
            }
            Item::Field(n, v) => {
                if n.eq_ignore_ascii_case(b"QSL_RCVD") {
                    confirmed = v.eq_ignore_ascii_case(b"Y");
                } else {
                    adif::apply(&mut q, n, v, &mut st);
                }
            }
            Item::Eor if header => {}
            Item::Eor => {
                adif::finish(&mut q, &st);
                if confirmed {
                    f(&q);
                }
                q = AwardQso::new();
                st = ReadState::default();
                confirmed = false;
            }
        }
    }
    if header {
        return Err(LotwError::NotAReport);
    }
    Ok(last)
}

/// Apply a report to the log.
pub fn apply(report: &[u8], log: &mut [AwardQso]) -> Result<Applied, LotwError> {
    apply_report(report, log, |_| {})
}

/// Like [`apply`], and `on_unmatched` is called with each confirmation
/// that matched no contact of the log, so the caller can list them (for
/// example "3 confirmations matched nothing"). The confirmation is passed
/// as read from the report; it is not kept.
pub fn apply_report(
    report: &[u8],
    log: &mut [AwardQso],
    mut on_unmatched: impl FnMut(&AwardQso),
) -> Result<Applied, LotwError> {
    let mut a = Applied::default();
    let last = read(report, |qsl| {
        a.qsls += 1;
        let best = log
            .iter()
            .enumerate()
            .filter(|(_, l)| matches(qsl, l))
            .min_by_key(|(_, l)| minutes_apart(qsl, l))
            .map(|(i, _)| i);
        let Some(l) = best.and_then(|i| log.get_mut(i)) else {
            a.unmatched += 1;
            on_unmatched(qsl);
            return;
        };
        if l.qsl & QSL_LOTW != 0 {
            a.already += 1;
            return;
        }
        l.qsl |= QSL_LOTW;
        a.confirmed += 1;
        if l.dxcc == 0 {
            l.dxcc = qsl.dxcc;
        }
        if l.cqz == 0 {
            l.cqz = qsl.cqz;
        }
        if l.ituz == 0 {
            l.ituz = qsl.ituz;
        }
        if l.state.is_empty() {
            l.state = qsl.state;
        }
        if l.iota.is_empty() {
            l.iota = qsl.iota;
        }
        if l.cont.is_empty() {
            l.cont = qsl.cont;
        }
        if l.base.grid.is_empty() {
            l.base.grid = qsl.base.grid;
        }
    })?;
    a.last_qsl = last;
    Ok(a)
}

/// The query string of a LoTW QSL report request (after
/// `https://lotw.arrl.org/lotwuser/lotwreport.adi?`): confirmations since
/// `since` ("YYYY-MM-DD" or "YYYY-MM-DD HH:MM:SS"; empty for all), with
/// the QSL details. Holds the password: keep it out of logs. Bytes
/// written, or `None` if `out` is too small.
pub fn query(login: &[u8], password: &[u8], since: &[u8], out: &mut [u8]) -> Option<usize> {
    let mut f = Form::new(out);
    form_pair(&mut f, b"login", login);
    form_pair(&mut f, b"password", password);
    form_pair(&mut f, b"qso_query", b"1");
    form_pair(&mut f, b"qso_qsl", b"yes");
    form_pair(&mut f, b"qso_qsldetail", b"yes");
    if !since.is_empty() {
        form_pair(&mut f, b"qso_qslsince", since);
    }
    f.done()
}
