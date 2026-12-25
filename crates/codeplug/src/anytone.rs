//! AnyTone CPS CSV exports (AT-D878UV, D578UV, D868UV: Tool > Export >
//! Export All) into a book.
//!
//! Columns are learned only from public descriptions of the exported files
//! (docs/PROVENANCE.md): Channel.CSV ("No.", "Channel Name", "Receive
//! Frequency", "Transmit Frequency", "Channel Type", "Band Width",
//! "CTCSS/DCS Decode", "CTCSS/DCS Encode", "Contact", "Contact Call Type",
//! "Contact TG/DMR ID", "Busy Lock/TX Permit", "Color Code", "Slot",
//! "Receive Group List", "PTT Prohibit", ...), TalkGroups.CSV ("No.", "Radio ID", "Name", "Call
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
use crate::{text_of, trim, Book, ChanCol, ChanRow, File, Options, Sink, TxRule, Why, NAME_LEN};

/// The export's files (any may be empty).
#[derive(Clone, Copy, Default)]
pub struct Files<'f> {
    pub channel: &'f [u8],
    pub talkgroups: &'f [u8],
    pub zone: &'f [u8],
    pub digital_contacts: &'f [u8],
}

const CH_COLS: [&[&str]; 16] = [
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
    &["Busy Lock/TX Permit", "TX Permit", "Busy Lock"],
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

/// The transmit rule nearest a channel's "Busy Lock/TX Permit", and whether
/// it is the same rule. Analog: Off, Repeater, Busy. DMR: Always, Channel
/// Free, Different Color Code, Same Color Code. The words are compared
/// without regard to case or spaces; one not known here is taken as Channel
/// Free, never as Always.
fn permit(v: &[u8], digital: bool) -> (TxRule, bool) {
    let mut b = [0u8; 32];
    let mut n = 0;
    for (d, c) in b
        .iter_mut()
        .zip(v.iter().filter(|c| c.is_ascii_alphanumeric()))
    {
        *d = c.to_ascii_lowercase();
        n += 1;
    }
    let t = b.get(..n).unwrap_or(&[]);
    let has = |w: &[u8]| t.windows(w.len()).any(|x| x == w);
    if v.is_empty() || has(b"always") {
        (TxRule::Always, true)
    } else if has(b"different") || has(b"codefree") {
        if digital {
            (TxRule::CcFree, true)
        } else {
            (TxRule::Free, false)
        }
    } else {
        (TxRule::Free, has(b"free") || has(b"busy"))
    }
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
            let (rule, same) = permit(unset(f[15]), digital);
            row.set(ChanCol::TxRule, rule.text().as_bytes());
            if !same {
                notes.add(Why::Dropped);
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

// ---------------------------------------------------------------- export

use crate::{Channel, Code, Kind, Mode, Out, Target};

/// AnyTone CPS column headers for the three files this module writes. Only
/// the publicly documented columns are written; a channel's receive group
/// list is written as `None` (AnyTone keeps the group membership in a
/// separate file this crate does not read).
pub const AT_CHANNEL_HEADS: [&str; 16] = [
    "No.",
    "Channel Name",
    "Receive Frequency",
    "Transmit Frequency",
    "Channel Type",
    "Band Width",
    "CTCSS/DCS Decode",
    "CTCSS/DCS Encode",
    "Contact",
    "Contact Call Type",
    "Contact TG/DMR ID",
    "Busy Lock/TX Permit",
    "Color Code",
    "Slot",
    "Receive Group List",
    "PTT Prohibit",
];
pub const AT_TALKGROUP_HEADS: [&str; 5] = ["No.", "Radio ID", "Name", "Call Type", "Call Alert"];
pub const AT_ZONE_HEADS: [&str; 3] = [
    "Zone Name",
    "Zone Channel Member",
    "Zone Channel Member RX Frequency",
];

fn heads(o: &mut Out, hs: &[&str]) {
    for (i, h) in hs.iter().enumerate() {
        if i > 0 {
            o.put(b",");
        }
        o.put(h.as_bytes());
    }
    o.put(b"\r\n");
}

/// A squelch as AnyTone writes it: "Off", a CTCSS tone or a DCS code.
fn at_tone(o: &mut Out, s: crate::Sq) {
    if s == crate::Sq::None {
        o.put(b"Off");
    } else {
        o.sq(s);
    }
}

/// The AnyTone call-type word for a destination kind.
fn at_call_type(kind: Kind) -> &'static [u8] {
    match kind {
        Kind::Private => b"Private Call",
        Kind::All => b"All Call",
        _ => b"Group Call",
    }
}

/// Is a channel one AnyTone can hold (analog FM or DMR)?
fn at_channel_mode(c: &Channel) -> bool {
    matches!(c.mode, Mode::Fm | Mode::Dmr)
}

/// Write Channel.CSV (analog FM and DMR channels; the digital-voice modes
/// AnyTone cannot hold, and WFM/AM/SSB/CW/RTTY, are left out). Bytes
/// written, or `None` if `out` is too small.
pub fn write_channels(book: &Book, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    heads(&mut o, &AT_CHANNEL_HEADS);
    let mut n = 0u32;
    for c in book.channels() {
        if !at_channel_mode(c) {
            continue;
        }
        n += 1;
        o.num(n);
        o.put(b",");
        o.field(c.name.as_bytes());
        o.put(b",");
        o.mhz(c.rx_hz);
        o.put(b",");
        // AnyTone always carries a transmit frequency; PTT Prohibit marks
        // receive-only, so a TX-off channel keeps its receive frequency here.
        o.mhz(if c.tx_hz == 0 { c.rx_hz } else { c.tx_hz });
        o.put(b",");
        let digital = c.mode == Mode::Dmr;
        o.put(if digital { b"D-Digital" } else { b"A-Analog" });
        o.put(b",");
        o.put(if c.narrow || digital {
            b"12.5K"
        } else {
            b"25K"
        });
        o.put(b",");
        // CTCSS/DCS Decode (receive), then Encode (transmit)
        at_tone(&mut o, c.rx_sq);
        o.put(b",");
        at_tone(&mut o, c.tx_sq);
        o.put(b",");
        // Contact, Contact Call Type, Contact TG/DMR ID
        if digital {
            match c.dest {
                Target::Dest(i) => {
                    if let Some(d) = book.dests().get(i as usize) {
                        o.field(d.name.as_bytes());
                        o.put(b",");
                        o.put(at_call_type(d.kind));
                        o.put(b",");
                        o.num(d.id);
                    } else {
                        o.put(b",,");
                    }
                }
                Target::Number(v) => {
                    o.num(v);
                    o.put(b",Group Call,");
                    o.num(v);
                }
                _ => o.put(b",,"),
            }
        } else {
            o.put(b",,");
        }
        o.put(b",");
        // Busy Lock/TX Permit
        o.put(match (c.tx_rule, digital) {
            (TxRule::Always, false) => b"Off",
            (TxRule::Always, true) => b"Always",
            (TxRule::CcFree, true) => b"Different Color Code",
            (_, false) => b"Busy",
            (_, true) => b"Channel Free",
        });
        o.put(b",");
        // Color Code, Slot
        if let Code::Dmr { cc, ts } = c.code {
            o.num(cc.into());
            o.put(b",");
            o.num(ts.into());
        } else {
            o.put(b",");
        }
        o.put(b",");
        // Receive Group List (kept in a file we don't read): None
        o.put(b"None,");
        // PTT Prohibit
        o.put(if c.tx_hz == 0 { b"On" } else { b"Off" });
        o.put(b"\r\n");
    }
    o.done()
}

/// Write TalkGroups.CSV (the DMR talk groups and private/all contacts).
pub fn write_talkgroups(book: &Book, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    heads(&mut o, &AT_TALKGROUP_HEADS);
    let mut n = 0u32;
    for d in book.dests() {
        if d.mode != Mode::Dmr || d.kind == Kind::Reflector {
            continue;
        }
        n += 1;
        o.num(n);
        o.put(b",");
        o.num(d.id);
        o.put(b",");
        o.field(d.name.as_bytes());
        o.put(b",");
        o.put(at_call_type(d.kind));
        o.put(b",");
        o.put(b"None");
        o.put(b"\r\n");
    }
    o.done()
}

/// Write Zone.CSV (members and their RX frequencies joined with `|`; only
/// the channels AnyTone holds are listed).
pub fn write_zones(book: &Book, out: &mut [u8]) -> Option<usize> {
    let mut o = Out::new(out);
    heads(&mut o, &AT_ZONE_HEADS);
    for z in book.zones() {
        let members: &[u16] = z.chans();
        let shown = || {
            members
                .iter()
                .filter_map(|&ch| book.channel(ch))
                .filter(|c| at_channel_mode(c))
        };
        if shown().next().is_none() {
            continue;
        }
        o.field(z.name.as_bytes());
        o.put(b",");
        // the members joined with `|`, as one CSV field (quoted if any name
        // holds a comma or quote, the whole field doubling its quotes)
        let q = shown().any(|c| c.name.as_bytes().iter().any(|&b| b == b',' || b == b'"'));
        if q {
            o.put(b"\"");
        }
        let mut first = true;
        for c in shown() {
            if !first {
                o.put(b"|");
            }
            first = false;
            if q {
                for &b in c.name.as_bytes() {
                    if b == b'"' {
                        o.put(b"\"\"");
                    } else {
                        o.put(&[b]);
                    }
                }
            } else {
                o.put(c.name.as_bytes());
            }
        }
        if q {
            o.put(b"\"");
        }
        o.put(b",");
        let mut first = true;
        for c in shown() {
            if !first {
                o.put(b"|");
            }
            first = false;
            o.mhz(c.rx_hz);
        }
        o.put(b"\r\n");
    }
    o.done()
}
