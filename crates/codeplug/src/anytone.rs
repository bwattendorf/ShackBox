//! AnyTone CPS CSV exports (AT-D878UV, D578UV, D868UV: Tool > Export >
//! Export All) into a book.
//!
//! Columns are learned only from public descriptions of the exported files
//! (docs/PROVENANCE.md): Channel.CSV ("No.", "Channel Name", "Receive
//! Frequency", "Transmit Frequency", "Channel Type", "Band Width",
//! "CTCSS/DCS Decode", "CTCSS/DCS Encode", "Contact", "Contact Call Type",
//! "Contact TG/DMR ID", "Color Code", "Slot", "Receive Group List", "PTT
//! Prohibit", ...), TalkGroups.CSV ("No.", "Radio ID", "Name", "Call
//! Type", "Call Alert"), Zone.CSV ("Zone Name", "Zone Channel Member",
//! "Zone Channel Member RX Frequency", members joined with `|`), and
//! DigitalContactList.CSV (Radio ID, Callsign, Name, City, State,
//! Country). ReceiveGroupCallList.CSV is not read: its columns are not
//! publicly documented, so a channel's Receive Group List is noted as
//! dropped. Channels take the lowest free numbers, in file order; a
//! channel the book already has (same name, or same site) is merged.

use crate::csv::Record;
use crate::directory::{
    add_dest_merging, add_imported, dmr_dest, import_dests, import_people, name16, rows, unset,
    IdIs, Notes,
};
use crate::{text_of, trim, Book, ChanCol, ChanRow, File, Options, Sink, Why, NAME_LEN};

/// The export's files (any may be empty).
#[derive(Clone, Copy, Default)]
pub struct Files<'f> {
    pub channel: &'f [u8],
    pub talkgroups: &'f [u8],
    pub zone: &'f [u8],
    pub digital_contacts: &'f [u8],
}

const CH_COLS: [&[&str]; 15] = [
    &["Channel Name"],
    &["Receive Frequency"],
    &["Transmit Frequency"],
    &["Channel Type"],
    &["Band Width"],
    &["CTCSS/DCS Decode"],
    &["CTCSS/DCS Encode"],
    &["Contact", "Contact/TG"],
    &["Contact Call Type", "Contact/TG Call Type"],
    &["Contact TG/DMR ID", "Contact/TG TG/DMR ID"],
    &["Color Code", "RX Color Code"],
    &["Slot"],
    &["Receive Group List"],
    &["PTT Prohibit"],
    &["No."],
];

/// A digital channel's contact: the name of one in the book, or one made
/// from the channel's own Contact, Call Type and ID columns.
fn contact_for(book: &mut Book, name: &[u8], ctype: &[u8], id: &[u8]) -> Option<usize> {
    let (n, _) = name16(name);
    if n.is_empty() {
        return None;
    }
    if let Some(i) = book.dest_index(n.as_bytes()) {
        return Some(i);
    }
    add_dest_merging(book, &dmr_dest(n.as_bytes(), id, ctype))
        .ok()
        .map(|(i, _)| i)
}

/// Add an AnyTone export to `book` (call [`Book::finish`] after the
/// last import).
pub fn import(files: &Files, book: &mut Book, opts: &Options, rec: &mut Record, sink: &mut Sink) {
    import_dests(files.talkgroups, book, rec, sink);
    let mut next = 1u16;
    rows(
        files.channel,
        File::Channels,
        &CH_COLS,
        &[1, 3],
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
            let mut nb = [0u8; 10];
            row.set(ChanCol::Ch, text_of(&mut nb, |o| o.num(ch.into())));
            if row.set_cut(ChanCol::Name, f[0], NAME_LEN) {
                notes.add(Why::NameCut);
            }
            row.set(ChanCol::Rx, trim(f[1]));
            let ty = trim(f[3]);
            let has = |w: &[u8]| ty.windows(w.len()).any(|x| x.eq_ignore_ascii_case(w));
            let digital = if has(b"TX A") {
                false
            } else if has(b"TX D") {
                true
            } else {
                ty.first().is_some_and(|c| c.eq_ignore_ascii_case(&b'D'))
            };
            if unset(f[13]).eq_ignore_ascii_case(b"On") {
                row.set(ChanCol::Tx, b"OFF");
            } else {
                row.set(ChanCol::Tx, trim(f[2]));
            }
            if digital {
                row.set(ChanCol::Mode, b"DMR");
                let cc = unset(f[10]);
                let slot = unset(f[11]);
                let mut cb = [0u8; 24];
                let code = text_of(&mut cb, |o| {
                    o.put(if cc.is_empty() { b"1" } else { cc });
                    o.put(b"/");
                    o.put(if slot.is_empty() { b"1" } else { slot });
                });
                row.set(ChanCol::Code, code);
                let cname = unset(f[7]);
                if !cname.is_empty() {
                    match contact_for(book, cname, f[8], f[9]) {
                        Some(i) => {
                            let n = book.dests().get(i).map(|c| c.name).unwrap_or_default();
                            row.set(ChanCol::Dest, n.as_bytes());
                        }
                        None => notes.add(Why::DestDropped),
                    }
                }
                if !unset(f[12]).is_empty() {
                    notes.add(Why::Dropped);
                }
            } else {
                let narrow = trim(f[4]).starts_with(b"12.5");
                row.set(ChanCol::Mode, if narrow { b"NFM" } else { b"FM" });
                row.set(ChanCol::TxTone, unset(f[6]));
                row.set(ChanCol::RxTone, unset(f[5]));
            }
            add_imported(book, &row, &notes, opts, File::Channels, line, s);
        },
    );
    book.sort_channels();
    let zcols: [&[&str]; 3] = [
        &["Zone Name"],
        &["Zone Channel Member"],
        &["Zone Channel Member RX Frequency"],
    ];
    rows(
        files.zone,
        File::Zones,
        &zcols,
        &[0, 1],
        rec,
        sink,
        |line, f, _, s| {
            let (zname, cut) = name16(f[0]);
            if cut {
                s.put(File::Zones, line, Why::NameCut);
            }
            let mut freqs = f[2].split(|&c| c == b'|');
            for member in f[1].split(|&c| c == b'|') {
                let fq = freqs.next().map(trim).unwrap_or(&[]);
                let m = trim(member);
                if m.is_empty() {
                    continue;
                }
                let (mn, _) = name16(m);
                let rx = chirp::parse_mhz(fq).unwrap_or(0);
                let ch = book
                    .channel_named(mn.as_bytes(), rx)
                    .or_else(|| book.channel_named(mn.as_bytes(), 0))
                    .map(|c| c.ch);
                let r = match ch {
                    Some(ch) => {
                        let mut nb = [0u8; 10];
                        let t = text_of(&mut nb, |o| o.num(ch.into()));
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
    import_people(files.digital_contacts, IdIs::Dmr, book, rec, sink);
}
