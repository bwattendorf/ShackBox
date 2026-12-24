//! DVRef's reflector host lists into DESTINATIONS, through `crates/dvdir`.
//!
//! DVRef publishes a browsable directory of digital-voice networks (its
//! AUP allows a site to read the lists). `crates/dvdir` already parses the
//! published host-file formats; this importer runs those same parsers over
//! a list and turns each reflector into a [`crate::Dest`] row so a code
//! plug can point channels at it:
//!
//! - **YSF** (`YSFHosts.txt`: `id;name;description;host;port;room`): a YSF
//!   reflector destination (its 5-digit ID, host and port);
//! - **P25** (`P25Hosts.txt`: `number host port`): a P25 reflector;
//! - **NXDN** (`NXDNHosts.txt`: `number host port`): an NXDN reflector.
//!
//! D-STAR (XRF/REF/DCS) and M17 reflectors are **not** imported here: a
//! code-plug reflector destination for those modes needs a module letter
//! (A..Z) that the host files do not carry, so the operator adds those by
//! hand in DESTINATIONS.CSV. DMR masters and XLX servers are networks, not
//! talk targets, so they are not destinations either.
//!
//! Each reflector's name is cut to the destination name length; a line
//! `crates/dvdir` cannot parse, or a destination the code plug refuses
//! (a name already in with a different reflector, a host longer than the
//! card allows, an out-of-range number), is reported with its line.
//! Nothing here fetches anything or keys the radio.

use crate::directory::add_dest_merging;
use crate::{text_of, Book, DestCol, DestRow, File, Sink, Text, Why, NAME_LEN};
use dvdir::{Entry, Kind, Parser};

/// Which DVRef list `text` is.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Source {
    /// `YSFHosts.txt`.
    Ysf,
    /// `P25Hosts.txt`.
    P25,
    /// `NXDNHosts.txt`.
    Nxdn,
}

/// One reflector [`Entry`] as a destination row, or `None` for an entry
/// kind this importer does not turn into a destination.
fn dest_row(e: &Entry) -> Option<DestRow> {
    let mut row = DestRow::default();
    let (t, _) = Text::<NAME_LEN>::cut(e.name_bytes());
    let name = t.as_bytes();
    row.set(DestCol::Name, name);
    row.set(DestCol::Host, e.host_bytes());
    if e.port != 0 {
        row.set(
            DestCol::Port,
            text_of(&mut [0u8; 8], |o| o.num(e.port.into())),
        );
    }
    let mut numbuf = [0u8; 12];
    let num = text_of(&mut numbuf, |o| o.num(e.number));
    match e.kind {
        Kind::YsfReflector => {
            row.set(DestCol::Mode, b"YSF");
            row.set(DestCol::Id, num);
            row.set(DestCol::Network, b"YSF");
        }
        Kind::P25Reflector => {
            row.set(DestCol::Mode, b"P25");
            row.set(DestCol::Type, b"REFLECTOR");
            row.set(DestCol::Id, num);
            row.set(DestCol::Network, b"P25");
        }
        Kind::NxdnReflector => {
            row.set(DestCol::Mode, b"NXDN");
            row.set(DestCol::Type, b"REFLECTOR");
            row.set(DestCol::Id, num);
            row.set(DestCol::Network, b"NXDN");
        }
        _ => return None,
    }
    Some(row)
}

/// Parse one raw line (without its end of line) with the right `dvdir`
/// parser for `source`.
fn parse_line(p: &mut Parser, source: Source, raw: &[u8]) -> Result<Option<Entry>, ()> {
    let r = match source {
        Source::Ysf => p.ysf_line(raw),
        Source::P25 => p.p25_line(raw),
        Source::Nxdn => p.nxdn_line(raw),
    };
    r.map_err(|_| ())
}

/// Add a DVRef list to `book`'s destinations (merging ones already in by
/// the same name, mode, type and id). Call [`Book::finish`] after the last
/// import, as with the other importers.
pub fn import(text: &[u8], source: Source, book: &mut Book, sink: &mut Sink) {
    let mut p = Parser::new();
    let mut line = 0u32;
    for raw in text.split(|&c| c == b'\n') {
        line += 1;
        let raw = raw.strip_suffix(b"\r").unwrap_or(raw);
        let e = match parse_line(&mut p, source, raw) {
            Ok(Some(e)) => e,
            Ok(None) => continue,
            Err(()) => {
                sink.put(File::Destinations, line, Why::Fields);
                continue;
            }
        };
        let Some(row) = dest_row(&e) else { continue };
        match add_dest_merging(book, &row) {
            Ok((i, merged)) => {
                if merged {
                    sink.put_with(File::Destinations, line, Why::Merged, i as u32 + 1);
                } else {
                    sink.sum.dests += 1;
                }
            }
            Err(w) => sink.put(File::Destinations, line, w),
        }
    }
}
