//! JS8 store-and-forward inbox and relay (ShackBox's own; JS8Core leaves
//! this to its host application, as it does [`crate::assemble`]).
//!
//! JS8 has three message-layer commands for carrying a message to a
//! station that is not on the air now (the command set is in
//! [`crate::varicode::COMMANDS`]):
//!
//! - ` MSG` (9): a note left with the receiving station for its operator.
//! - ` MSG TO:` (10): a note left with the receiving station to be passed
//!   on to a third station (the first word of the text is that station).
//! - ` QUERY MSGS` / ` QUERY MSGS?` (12): a station asks whether we hold
//!   any messages for it.
//! - `>` (5): a relay. `TO1>TO2 text` directed at us (TO1) asks us to send
//!   `TO2 text` on, one hop.
//!
//! This module reads a completed message (the text [`crate::message::render`]
//! and [`crate::assemble`] produce, e.g. `Q1AAA: Q2BBB MSG TO: Q3CCC HI`),
//! decides what it means for us, and keeps the notes in a fixed store that
//! serialises to one card file. Nothing here keys a radio: a relay or a
//! delivery is handed back as the text the operator's own send would take,
//! so the firmware passes it through the transmit path that already exists
//! (off by default, started by the operator).
//!
//! `no_std`, no allocation.

use crate::text::{is_space, trim, trim_right, Text};
use crate::varicode as vc;

/// A callsign field.
pub const CALL: usize = 16;
/// A stored note's text (longer is truncated when stored).
pub const BODY: usize = 96;

/// Bit: the note has been delivered (sent on, or read by its station).
pub const FLAG_DELIVERED: u8 = 1;

/// A stored note.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Entry {
    /// The station the note is for (us, for a ` MSG`; the third station
    /// for a ` MSG TO:`).
    pub to: Text<CALL>,
    /// Who left it.
    pub from: Text<CALL>,
    /// The note.
    pub body: Text<BODY>,
    /// When it was stored (UTC seconds, 0 if the clock was not known).
    pub utc_s: u32,
    /// [`FLAG_DELIVERED`] and room for more.
    pub flags: u8,
}

const EMPTY_ENTRY: Entry = Entry {
    to: Text::new(),
    from: Text::new(),
    body: Text::new(),
    utc_s: 0,
    flags: 0,
};

/// What a completed message meant for the mailbox.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Action {
    /// Not a mailbox message, or not directed at us: nothing to do.
    Ignore,
    /// A note was stored (its index), or an identical one was already held.
    Stored(usize),
    /// A station asked for its messages; the app lists what we hold for it
    /// ([`Inbox::for_call`]) and may offer to send them.
    Query(Text<CALL>),
    /// A relay directed at us: send `text` on (to the first station named
    /// in it). The app only acts on this when relaying is turned on, and
    /// the sending still goes through the operator's transmit path.
    Relay(Text<BODY>),
}

/// Up to `N` notes, newest kept when full.
pub struct Inbox<const N: usize> {
    e: [Entry; N],
    n: usize,
}

impl<const N: usize> Default for Inbox<N> {
    fn default() -> Self {
        Self::new()
    }
}

/// The run of callsign characters at `at` (letters, digits, `/ - @ <`),
/// and where it ends. A `>` is never part of a call: it is the relay
/// command, straight after the station it is directed at.
fn call_token(s: &[u8], at: usize) -> (usize, usize) {
    let n = s.len();
    let mut i = at;
    while i < n {
        let c = s[i];
        if !(c.is_ascii_alphanumeric() || matches!(c, b'/' | b'-' | b'@' | b'<' | b'>')) {
            break;
        }
        if c == b'>' {
            break;
        }
        i += 1;
    }
    (at, i)
}

/// Drop a trailing 16-bit message checksum (a 3-character word that is the
/// checksum of the text before it), as JS8Core appends to a buffered
/// command's text. If the last word is not that checksum, the text is left
/// as it is.
fn strip_checksum(body: &[u8]) -> &[u8] {
    let b = trim(body);
    if let Some(sp) = b.iter().rposition(|&c| c == b' ') {
        let tail = &b[sp + 1..];
        let base = trim_right(&b[..sp]);
        if tail.len() == 3 && !base.is_empty() {
            let c = vc::checksum16(base);
            if c[0] == tail[0] && c[1] == tail[1] && c[2] == tail[2] {
                return base;
            }
        }
    }
    b
}

fn skip_spaces(s: &[u8], mut at: usize) -> usize {
    while at < s.len() && is_space(s[at]) {
        at += 1;
    }
    at
}

/// Case-insensitive equality of two byte slices.
fn eq_ci(a: &[u8], b: &[u8]) -> bool {
    a.len() == b.len()
        && a.iter()
            .zip(b)
            .all(|(x, y)| x.eq_ignore_ascii_case(y))
}

/// Copy up to `N` bytes of `src` into a fresh [`Text`] (longer is cut).
fn fit<const M: usize>(src: &[u8]) -> Text<M> {
    let mut t = Text::new();
    for &c in src {
        if !t.push(c) {
            break;
        }
    }
    t
}

/// The commands the mailbox reads, longest spelling first so `MSG TO:`
/// wins over `MSG` and `QUERY MSGS?` over `QUERY MSGS`. The number is the
/// [`crate::varicode::COMMANDS`] code.
const KEYWORDS: [(&[u8], u8); 4] = [
    (b"MSG TO:", 10),
    (b"QUERY MSGS?", 12),
    (b"QUERY MSGS", 12),
    (b"MSG", 9),
];

impl<const N: usize> Inbox<N> {
    pub const fn new() -> Self {
        Inbox {
            e: [EMPTY_ENTRY; N],
            n: 0,
        }
    }

    pub fn len(&self) -> usize {
        self.n
    }

    pub fn is_empty(&self) -> bool {
        self.n == 0
    }

    pub fn clear(&mut self) {
        self.n = 0;
    }

    /// The note at `i`, or `None`.
    pub fn get(&self, i: usize) -> Option<&Entry> {
        (i < self.n).then(|| &self.e[i])
    }

    /// The notes held for `call` (case-insensitive), as their indices.
    pub fn for_call<'a>(&'a self, call: &'a [u8]) -> impl Iterator<Item = usize> + 'a {
        (0..self.n).filter(move |&i| eq_ci(self.e[i].to.as_bytes(), call))
    }

    /// Mark the note at `i` delivered (sent on / read).
    pub fn mark_delivered(&mut self, i: usize) {
        if i < self.n {
            self.e[i].flags |= FLAG_DELIVERED;
        }
    }

    /// Drop the note at `i`.
    pub fn remove(&mut self, i: usize) {
        if i < self.n {
            for k in i..self.n - 1 {
                self.e[k] = self.e[k + 1];
            }
            self.n -= 1;
        }
    }

    /// The text to send to deliver note `i`: `<to> MSG <body>`, so the
    /// station it is for hears it as a note. `None` if `i` is out of range
    /// or it does not fit `M`. Does not key anything itself.
    pub fn deliver_text<const M: usize>(&self, i: usize, out: &mut Text<M>) -> bool {
        let Some(e) = self.get(i) else {
            return false;
        };
        out.clear();
        if !out.push_bytes(e.to.as_bytes()) {
            return false;
        }
        if !out.push_str(" MSG ") {
            return false;
        }
        out.push_bytes(e.body.as_bytes())
    }

    /// Store a note, newest-when-full, skipping an exact duplicate (same
    /// to/from/body). Returns its index.
    fn store(&mut self, to: &[u8], from: &[u8], body: &[u8], now_s: u32) -> usize {
        let to: Text<CALL> = fit(to);
        let from: Text<CALL> = fit(from);
        let body: Text<BODY> = fit(body);
        for i in 0..self.n {
            if self.e[i].to == to && self.e[i].from == from && self.e[i].body == body {
                return i;
            }
        }
        let i = if self.n < N {
            let i = self.n;
            self.n += 1;
            i
        } else {
            // Full: replace the oldest (a delivered one first).
            let mut k = 0;
            for j in 1..N {
                let old = self.e[j].flags & FLAG_DELIVERED;
                let kf = self.e[k].flags & FLAG_DELIVERED;
                if old > kf || (old == kf && self.e[j].utc_s < self.e[k].utc_s) {
                    k = j;
                }
            }
            k
        };
        self.e[i] = Entry {
            to,
            from,
            body,
            utc_s: now_s,
            flags: 0,
        };
        i
    }

    /// Read a completed message `text` as our station `my_call`, heard at
    /// `now_s`. See [`Action`].
    pub fn handle(&mut self, my_call: &[u8], text: &[u8], now_s: u32) -> Action {
        let text = trim(text);
        // from: everything before the first ':'.
        let Some(colon) = text.iter().position(|&c| c == b':') else {
            return Action::Ignore;
        };
        let from = trim(&text[..colon]);
        if from.is_empty() {
            return Action::Ignore;
        }
        let rest = text.get(colon + 1..).unwrap_or(&[]);
        let p = skip_spaces(rest, 0);
        // to: the directed station, the first token.
        let (ts, te) = call_token(rest, p);
        if te == ts {
            return Action::Ignore;
        }
        let to = &rest[ts..te];
        if !eq_ci(to, my_call) {
            return Action::Ignore; // not directed at us
        }
        // A relay: `>` straight after the to token (render writes no space).
        if te < rest.len() && rest[te] == b'>' {
            let payload = strip_checksum(rest.get(te + 1..).unwrap_or(&[]));
            if payload.is_empty() || call_token(payload, 0).1 == 0 {
                return Action::Ignore;
            }
            return Action::Relay(fit(payload));
        }
        // A command keyword after the to token.
        let q = skip_spaces(rest, te);
        let after = &rest[q..];
        let Some((kw, cmd)) = KEYWORDS
            .iter()
            .find(|(kw, _)| after.len() >= kw.len() && eq_ci(&after[..kw.len()], kw))
        else {
            return Action::Ignore;
        };
        let body = strip_checksum(after.get(kw.len()..).unwrap_or(&[]));
        match *cmd {
            12 => Action::Query(fit(from)),
            10 => {
                // MSG TO:<recipient> <text>
                let (rs, re) = call_token(body, skip_spaces(body, 0));
                if re == rs {
                    return Action::Ignore;
                }
                let recip = &body[rs..re];
                let msg = trim(body.get(re..).unwrap_or(&[]));
                if msg.is_empty() {
                    return Action::Ignore;
                }
                Action::Stored(self.store(recip, from, msg, now_s))
            }
            9 => {
                if body.is_empty() {
                    return Action::Ignore;
                }
                Action::Stored(self.store(my_call, from, body, now_s))
            }
            _ => Action::Ignore,
        }
    }

    // --- the card file -----------------------------------------------------

    /// Bytes one note takes in the file.
    const REC: usize = CALL + CALL + 4 + 1 + 1 + BODY;
    /// The fixed header (magic, version, count).
    const HDR: usize = 8 + 2 + 2;
    const MAGIC: [u8; 8] = *b"SBXJS8IB";
    const VERSION: u16 = 1;

    /// Bytes [`save`](Self::save) needs for the notes held now.
    pub fn save_len(&self) -> usize {
        Self::HDR + Self::REC * self.n + 4
    }

    /// Write the notes into `buf`; returns the length, or 0 if `buf` is too
    /// small.
    pub fn save(&self, buf: &mut [u8]) -> usize {
        let len = self.save_len();
        if buf.len() < len {
            return 0;
        }
        buf[..8].copy_from_slice(&Self::MAGIC);
        buf[8..10].copy_from_slice(&Self::VERSION.to_le_bytes());
        buf[10..12].copy_from_slice(&(self.n as u16).to_le_bytes());
        let mut o = Self::HDR;
        for i in 0..self.n {
            let e = &self.e[i];
            put_field(&mut buf[o..o + CALL], e.to.as_bytes());
            put_field(&mut buf[o + CALL..o + 2 * CALL], e.from.as_bytes());
            buf[o + 2 * CALL..o + 2 * CALL + 4].copy_from_slice(&e.utc_s.to_le_bytes());
            buf[o + 2 * CALL + 4] = e.flags;
            let bl = e.body.len().min(BODY) as u8;
            buf[o + 2 * CALL + 5] = bl;
            let bs = o + 2 * CALL + 6;
            put_field(&mut buf[bs..bs + BODY], e.body.as_bytes());
            o += Self::REC;
        }
        let crc = vc::crc32_bzip2(&buf[..o]);
        buf[o..o + 4].copy_from_slice(&crc.to_le_bytes());
        len
    }

    /// Read notes from `buf`. Returns `true` if it was a sound file (magic,
    /// version, length and CRC all right and the count fits); on anything
    /// else the inbox is left empty (a damaged file is harmless).
    pub fn load(&mut self, buf: &[u8]) -> bool {
        self.clear();
        if buf.len() < Self::HDR + 4 || buf[..8] != Self::MAGIC {
            return false;
        }
        let ver = u16::from_le_bytes([buf[8], buf[9]]);
        let count = u16::from_le_bytes([buf[10], buf[11]]) as usize;
        if ver != Self::VERSION || count > N {
            return false;
        }
        let end = Self::HDR + Self::REC * count;
        if buf.len() < end + 4 {
            return false;
        }
        let want = u32::from_le_bytes([buf[end], buf[end + 1], buf[end + 2], buf[end + 3]]);
        if vc::crc32_bzip2(&buf[..end]) != want {
            return false;
        }
        let mut o = Self::HDR;
        for _ in 0..count {
            let to = get_field(&buf[o..o + CALL]);
            let from = get_field(&buf[o + CALL..o + 2 * CALL]);
            let utc_s = u32::from_le_bytes([
                buf[o + 2 * CALL],
                buf[o + 2 * CALL + 1],
                buf[o + 2 * CALL + 2],
                buf[o + 2 * CALL + 3],
            ]);
            let flags = buf[o + 2 * CALL + 4];
            let bl = (buf[o + 2 * CALL + 5] as usize).min(BODY);
            let bs = o + 2 * CALL + 6;
            let body = fit(&buf[bs..bs + bl]);
            self.e[self.n] = Entry {
                to: fit(to),
                from: fit(from),
                body,
                utc_s,
                flags,
            };
            self.n += 1;
            o += Self::REC;
        }
        true
    }
}

/// Write a NUL-padded field.
fn put_field(dst: &mut [u8], src: &[u8]) {
    let k = src.len().min(dst.len());
    dst[..k].copy_from_slice(&src[..k]);
    for b in &mut dst[k..] {
        *b = 0;
    }
}

/// Read a field up to its first NUL.
fn get_field(src: &[u8]) -> &[u8] {
    let end = src.iter().position(|&c| c == 0).unwrap_or(src.len());
    &src[..end]
}
