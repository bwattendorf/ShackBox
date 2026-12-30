//! Baofeng DM-32UV CPS CSV exports into a book, and the files Codeplugger
//! (James Dawdy, KQ9I, MIT) makes for that program.
//!
//! The columns and words are facts of the format, from Codeplugger's notes
//! and the headers of a real CPS v1.60 export (docs/PROVENANCE.md):
//! Channels.csv ("Channel Name", "Channel Type", "RX Frequency[MHz]", ...),
//! Talkgroups.csv and Contacts.csv ("Name", "ID", "Type"), RXGroupLists.csv
//! ("RX Group Name", "Contact Members") and Zones.csv ("Zone Name",
//! "Channel Members"), members joined with `|`. The files name each other's
//! rows; a name nothing has is reported. "Fixed Digital" and "Fixed Analog"
//! receive both and transmit the one named: they become a channel of that
//! one, as AnyTone's "D+A TX D" does.

use crate::csv::Record;
use crate::directory::{add_imported, import_dests, name16, rows, unset, Notes};
use crate::{text_of, trim, Book, ChanCol, ChanRow, File, Options, Sink, TxRule, Why, NAME_LEN};

/// The export's files (any may be empty). `contacts` is the address book:
/// private calls.
#[derive(Clone, Copy, Default)]
pub struct Files<'f> {
    pub channels: &'f [u8],
    pub talkgroups: &'f [u8],
    pub contacts: &'f [u8],
    pub rx_groups: &'f [u8],
    pub zones: &'f [u8],
}

const CH_COLS: [&[&str]; 14] = [
    &["Channel Name"],
    &["Channel Type"],
    &["RX Frequency[MHz]"],
    &["TX Frequency[MHz]"],
    &["Band Width"],
    &["TX Admit"],
    &["Forbid TX"],
    &["TX Contact"],
    &["RX Group List"],
    &["Color Code"],
    &["Time Slot"],
    &["Encryption"],
    &["CTC/DCS Decode"],
    &["CTC/DCS Encode"],
];

/// Received in AM by the DM-32UV, whatever the file says: the airband.
fn airband(rx: &[u8]) -> bool {
    chirp::parse_mhz(rx).is_some_and(|hz| (108_000_000..137_000_000).contains(&hz))
}

/// The transmit rule of a "TX Admit" ("Channel Idle", "Allow TX"), and
/// whether it is the same one. A word not known here is taken as Channel
/// Idle, never as Allow TX.
fn admit(v: &[u8]) -> (TxRule, bool) {
    if v.is_empty() || v.eq_ignore_ascii_case(b"Allow TX") {
        (TxRule::Always, true)
    } else {
        (TxRule::Free, v.eq_ignore_ascii_case(b"Channel Idle"))
    }
}

/// Add a DM-32UV export to `book` (call [`Book::finish`] after the last
/// import).
pub fn import(files: &Files, book: &mut Book, opts: &Options, rec: &mut Record, sink: &mut Sink) {
    import_dests(files.talkgroups, book, rec, sink);
    import_dests(files.contacts, book, rec, sink);
    rows(
        files.rx_groups,
        File::RxGroups,
        &[&["RX Group Name"], &["Contact Members"]],
        &[0, 1],
        rec,
        sink,
        |line, f, _, s| {
            let (gname, cut) = name16(f[0]);
            if cut {
                s.put(File::RxGroups, line, Why::NameCut);
            }
            for member in f[1].split(|&c| c == b'|') {
                let m = trim(member);
                if m.is_empty() {
                    continue;
                }
                let (mn, _) = name16(m);
                match book.add_group_member(gname.as_bytes(), mn.as_bytes()) {
                    Ok(_) => s.sum.group_members += 1,
                    Err(w) => s.put(File::RxGroups, line, w),
                }
            }
        },
    );
    let mut next = 1u16;
    rows(
        files.channels,
        File::Channels,
        &CH_COLS,
        &[1, 2],
        rec,
        sink,
        |line, f, _, s| {
            let mut row = ChanRow::default();
            let mut notes = Notes::default();
            let Some(ch) = book.free_ch(next) else {
                s.put(File::Channels, line, Why::Full);
                return;
            };
            next = ch + 1;
            row.set(ChanCol::Ch, text_of(&mut [0u8; 10], |o| o.num(ch.into())));
            if row.set_cut(ChanCol::Name, f[0], NAME_LEN) {
                notes.add(Why::NameCut);
            }
            let rx = trim(f[2]);
            row.set(ChanCol::Rx, rx);
            let ty = trim(f[1]);
            let digital = ty.windows(7).any(|w| w.eq_ignore_ascii_case(b"Digital"));
            let am = !digital && airband(rx);
            if am || trim(f[6]) == b"1" {
                row.set(ChanCol::Tx, b"OFF");
            } else {
                row.set(ChanCol::Tx, trim(f[3]));
            }
            if digital {
                row.set(ChanCol::Mode, b"DMR");
                let cc = unset(f[9]);
                // "Slot 2"
                let slot = unset(f[10]);
                let slot = slot.rsplit(|&c| c == b' ').next().unwrap_or(&[]);
                let mut cb = [0u8; 24];
                let code = text_of(&mut cb, |o| {
                    o.put(if cc.is_empty() { b"1" } else { cc });
                    o.put(b"/");
                    o.put(if slot.is_empty() { b"1" } else { slot });
                });
                row.set(ChanCol::Code, code);
                let c = unset(f[7]);
                if !c.is_empty() {
                    let (cn, _) = name16(c);
                    if book.dest_index(cn.as_bytes()).is_some() {
                        row.set(ChanCol::Dest, cn.as_bytes());
                    } else {
                        notes.add(Why::DestDropped);
                    }
                }
                let g = unset(f[8]);
                if !g.is_empty() {
                    let (gn, _) = name16(g);
                    if book.group_index(gn.as_bytes()).is_some() {
                        row.set(ChanCol::RxGroup, gn.as_bytes());
                    } else {
                        notes.add(Why::Dropped);
                    }
                }
                if trim(f[11]) == b"1" {
                    notes.add(Why::Dropped); // no scrambled DMR here
                }
            } else if am {
                row.set(ChanCol::Mode, b"AM");
            } else {
                let narrow = trim(f[4]).starts_with(b"12.5");
                row.set(ChanCol::Mode, if narrow { b"NFM" } else { b"FM" });
                row.set(ChanCol::RxTone, unset(f[12]));
                row.set(ChanCol::TxTone, unset(f[13]));
            }
            let (rule, same) = admit(unset(f[5]));
            row.set(ChanCol::TxRule, rule.text().as_bytes());
            if !same {
                notes.add(Why::Dropped);
            }
            add_imported(book, &row, &notes, opts, File::Channels, line, s);
        },
    );
    book.sort_channels();
    rows(
        files.zones,
        File::Zones,
        &[&["Zone Name"], &["Channel Members"]],
        &[0, 1],
        rec,
        sink,
        |line, f, _, s| {
            let (zname, cut) = name16(f[0]);
            if cut {
                s.put(File::Zones, line, Why::NameCut);
            }
            for member in f[1].split(|&c| c == b'|') {
                let m = trim(member);
                if m.is_empty() {
                    continue;
                }
                let (mn, _) = name16(m);
                let r = match book.channel_named(mn.as_bytes(), 0).map(|c| c.ch) {
                    Some(ch) => {
                        let mut b = [0u8; 10];
                        let t = text_of(&mut b, |o| o.num(ch.into()));
                        book.add_zone_member(zname.as_bytes(), t)
                    }
                    None => Err(Why::ZoneChannel),
                };
                match r {
                    Ok(_) => s.sum.zone_members += 1,
                    Err(w) => s.put(File::Zones, line, w),
                }
            }
        },
    );
}
