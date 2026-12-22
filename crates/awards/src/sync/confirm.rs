//! Confirmations from any ADIF download: a QRZ Logbook export, a Club Log
//! export, another logger's file, or a LoTW report saved to the card.
//!
//! Each record's confirmation fields (`QSL_RCVD`, `LOTW_QSL_RCVD`,
//! `EQSL_QSL_RCVD`: Y or V) say how it was confirmed; only the kinds the
//! caller trusts from this source (`accept`) are taken. (In a QRZ Logbook
//! export `QSL_RCVD` is a QRZ card confirmation and `LOTW_QSL_RCVD` a LoTW
//! one, so a QRZ "confirmed" download is applied with
//! `QSL_CARD | QSL_LOTW | QSL_EQSL`. A LoTW *report*, where `QSL_RCVD` Y
//! means LoTW itself confirmed the contact, is instead read by
//! [`super::lotw`], which marks it [`QSL_LOTW`].) A record matches a
//! contact of the log as [`super::lotw::matches`] says (call, band, kind
//! of mode, within the LoTW window, and the same satellite for a satellite
//! contact), the nearest one; the confirmation bits are added to it (never
//! removed), and its empty DXCC, zones, state, IOTA, continent and grid are
//! filled from the record. A file with or without a header reads the same.
//! Nothing here touches the network.

use super::lotw::matches;
use crate::adif::Reader;
use crate::{time, AwardQso, QSL_CARD, QSL_EQSL, QSL_LOTW};

/// What an import did.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub struct Imported {
    /// Records read.
    pub records: u32,
    /// Records confirmed in a kind `accept` takes.
    pub confirmations: u32,
    /// Newly marked in the log: by card, LoTW, eQSL.
    pub card: u32,
    pub lotw: u32,
    pub eqsl: u32,
    /// Matched a contact that already had every one of those marks.
    pub already: u32,
    /// Matched no contact of the log.
    pub unmatched: u32,
}

fn apart(a: &AwardQso, b: &AwardQso) -> i64 {
    (time::minutes(a.base.date, a.base.time) - time::minutes(b.base.date, b.base.time)).abs()
}

/// Apply the confirmations of `adif` to `log`, taking only the kinds in
/// `accept` ([`QSL_CARD`], [`QSL_LOTW`], [`QSL_EQSL`]).
pub fn apply(adif: &[u8], log: &mut [AwardQso], accept: u8) -> Imported {
    apply_report(adif, log, accept, |_| {})
}

/// Like [`apply`], and `on_unmatched` is called with each confirmation
/// (in a kind `accept` takes) that matched no contact of the log, so the
/// caller can list what matched nothing. The confirmation is passed as
/// read from the file; it is not kept.
pub fn apply_report(
    adif: &[u8],
    log: &mut [AwardQso],
    accept: u8,
    mut on_unmatched: impl FnMut(&AwardQso),
) -> Imported {
    let accept = accept & (QSL_CARD | QSL_LOTW | QSL_EQSL);
    let mut r = Imported::default();
    let mut rd = Reader::new(adif);
    while let Some(c) = rd.next_record() {
        r.records = r.records.saturating_add(1);
        let bits = c.qsl & accept;
        if bits == 0 {
            continue;
        }
        r.confirmations = r.confirmations.saturating_add(1);
        let best = log
            .iter()
            .enumerate()
            .filter(|(_, l)| matches(&c, l))
            .min_by_key(|(_, l)| apart(&c, l))
            .map(|(i, _)| i);
        let Some(l) = best.and_then(|i| log.get_mut(i)) else {
            r.unmatched = r.unmatched.saturating_add(1);
            on_unmatched(&c);
            continue;
        };
        let new = bits & !l.qsl;
        if new == 0 {
            r.already = r.already.saturating_add(1);
            continue;
        }
        l.qsl |= new;
        for (bit, n) in [
            (QSL_CARD, &mut r.card),
            (QSL_LOTW, &mut r.lotw),
            (QSL_EQSL, &mut r.eqsl),
        ] {
            if new & bit != 0 {
                *n = n.saturating_add(1);
            }
        }
        if l.dxcc == 0 {
            l.dxcc = c.dxcc;
        }
        if l.cqz == 0 {
            l.cqz = c.cqz;
        }
        if l.ituz == 0 {
            l.ituz = c.ituz;
        }
        if l.state.is_empty() {
            l.state = c.state;
        }
        if l.iota.is_empty() {
            l.iota = c.iota;
        }
        if l.cont.is_empty() {
            l.cont = c.cont;
        }
        if l.base.grid.is_empty() {
            l.base.grid = c.base.grid;
        }
    }
    r
}
