//! Frames from slot after slot put back together as messages, per station.
//!
//! A MarsChat frame says nothing about who sent it (the callsign goes out
//! in CW after the data, which this does not read), and every station sends
//! on the same nominal audio frequency, 1500 Hz. So a "station" here is a
//! signal within [`SAME_DHZ`] of the same frequency sending in the same
//! half of the slots: in a chat the caller sends in even slots (counting
//! two-minute slots from midnight UTC) and the other side in odd ones.
//! Beacons may use any slot: a beacon frame that carries on a beacon
//! station's numbering is taken as that station's whatever the slot.
//!
//! Text frames (beacon and data) are joined in sequence-number order until
//! one says no more fragments follow. A frame repeated with the very same
//! bits is a repeat (a chat repeats a frame until it is acknowledged) and
//! is not shown twice. A gap in the numbering is a lost frame: [`LOST`] is
//! put where its text would have been. A station unheard for
//! [`SESSION_LOST_S`] is no longer active and its unfinished message stays
//! unfinished.
//!
//! Times are UTC seconds of the day of the slot's start (as the radio keeps
//! them); midnight is allowed for.

use crate::frame::{Frame, Kind, Report, OP_OTP_SYNC, OP_PING, OP_SCRIPT_NEXT, OP_TIME_SYNC};
use crate::text::{render, Text};

pub const STATIONS: usize = 8;
pub const MESSAGES: usize = 16;
/// Bytes of text a message keeps (UTF-8); the rest is cut.
pub const TEXT: usize = 96;
/// Silence that ends a chat: the document's five unheard slots of the
/// other side, a four-minute cycle each.
pub const SESSION_LOST_S: u32 = 20 * 60;
/// Frequencies this close (tenths of a hertz) are one station.
pub const SAME_DHZ: i32 = 50;
/// What a lost fragment shows as (five characters, as it would have had).
pub const LOST: &str = "_____";

const DAY: u32 = 86_400;
const SLOT_S: u32 = 120;

/// Seconds from `a` to `b`, both seconds of the day, across midnight.
fn age(a: u32, b: u32) -> u32 {
    (b % DAY + DAY - a % DAY) % DAY
}

/// Which half of the slots `slot_s` is in: 1 even, 2 odd.
fn half(slot_s: u32) -> u8 {
    1 << ((slot_s % DAY / SLOT_S) & 1)
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum What {
    Text,
    /// A text frame with the encrypted flag: not readable (and not allowed
    /// on amateur bands).
    Encrypted,
    /// A control frame, described.
    Control,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Message {
    /// Counts up from 1.
    pub id: u32,
    /// The station's label ([`Station::label`]).
    pub station: u8,
    pub what: What,
    pub first_s: u32,
    pub last_s: u32,
    pub freq_dhz: i32,
    /// Of the newest frame.
    pub snr_db: i16,
    /// Frames heard (repeats not counted).
    pub frames: u8,
    /// Frames lost inside it.
    pub lost: u8,
    /// The last fragment has been heard.
    pub done: bool,
    /// Some fragment asked for Cyrillic.
    pub cyrillic: bool,
    pub text: Text<TEXT>,
}

impl Message {
    /// Whole: ended, nothing lost.
    pub fn complete(&self) -> bool {
        self.done && self.lost == 0
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Station {
    /// 1..=255, in the order stations were first heard.
    pub label: u8,
    pub freq_dhz: i32,
    /// The slots it was heard in: 1 even, 2 odd, 3 both.
    pub halves: u8,
    pub first_s: u32,
    pub last_s: u32,
    pub snr_db: i16,
    pub dt_ds: i16,
    /// Frames heard, repeats included.
    pub frames: u32,
    /// Sends data, ACK or control frames: in a chat (not only beacons).
    pub chat: bool,
    /// Heard within [`SESSION_LOST_S`].
    pub active: bool,
    /// The last signal report it sent (how it hears the other side).
    pub report: Option<Report>,
    /// The other side's frame it last acknowledged.
    pub acked: Option<u8>,
    last_bits: u64,
    last_seq: u8,
    last_kind: Kind,
    /// The message being put together.
    open: Option<u32>,
    /// The message the last new frame went into.
    last_msg: Option<u32>,
}

pub struct Monitor {
    stations: [Option<Station>; STATIONS],
    msgs: [Option<Message>; MESSAGES],
    ids: u32,
    labels: u8,
    changes: u32,
    /// Show Cyrillic letters where a frame asks for them; off, the Latin
    /// letters sent are shown (and [`Message::cyrillic`] says so).
    pub show_cyrillic: bool,
}

impl Default for Monitor {
    fn default() -> Self {
        Self::new()
    }
}

impl Monitor {
    pub const fn new() -> Self {
        Monitor {
            stations: [None; STATIONS],
            msgs: [None; MESSAGES],
            ids: 0,
            labels: 0,
            changes: 0,
            show_cyrillic: true,
        }
    }

    /// Forget everything (the setting stays).
    pub fn clear(&mut self) {
        let show = self.show_cyrillic;
        let changes = self.changes;
        *self = Self::new();
        self.show_cyrillic = show;
        self.changes = changes.wrapping_add(1);
    }

    /// Goes up whenever anything shown changes.
    pub fn changes(&self) -> u32 {
        self.changes
    }

    /// Messages kept.
    pub fn len(&self) -> usize {
        (self.ids as usize).min(MESSAGES)
    }

    pub fn is_empty(&self) -> bool {
        self.ids == 0
    }

    /// Message `i`, the newest first.
    pub fn message(&self, i: usize) -> Option<&Message> {
        if i >= self.len() {
            return None;
        }
        self.find(self.ids - i as u32)
    }

    /// The stations, in no particular order.
    pub fn stations(&self) -> impl Iterator<Item = &Station> {
        self.stations.iter().flatten()
    }

    /// Station with label `label`.
    pub fn station(&self, label: u8) -> Option<&Station> {
        self.stations().find(|s| s.label == label)
    }

    fn find(&self, id: u32) -> Option<&Message> {
        let k = id.checked_sub(1)? as usize % MESSAGES;
        self.msgs[k].as_ref().filter(|m| m.id == id)
    }

    fn find_mut(&mut self, id: u32) -> Option<&mut Message> {
        let k = id.checked_sub(1)? as usize % MESSAGES;
        self.msgs[k].as_mut().filter(|m| m.id == id)
    }

    fn new_message(
        &mut self,
        station: u8,
        what: What,
        slot_s: u32,
        freq_dhz: i32,
        snr_db: i16,
    ) -> u32 {
        self.ids += 1;
        let id = self.ids;
        self.msgs[(id - 1) as usize % MESSAGES] = Some(Message {
            id,
            station,
            what,
            first_s: slot_s,
            last_s: slot_s,
            freq_dhz,
            snr_db,
            frames: 0,
            lost: 0,
            done: false,
            cyrillic: false,
            text: Text::new(),
        });
        id
    }

    /// The station a frame is from (made if new): see the module notes.
    fn station_for(&mut self, f: &Frame, bits: u64, freq_dhz: i32, slot_s: u32) -> usize {
        let h = half(slot_s);
        let near = |s: &Station| (s.freq_dhz - freq_dhz).abs() <= SAME_DHZ;
        let mut best: Option<(usize, i32)> = None;
        for (i, s) in self.stations.iter().enumerate() {
            if let Some(s) = s {
                let df = (s.freq_dhz - freq_dhz).abs();
                if near(s) && s.halves & h != 0 && best.is_none_or(|(_, d)| df < d) {
                    best = Some((i, df));
                }
            }
        }
        if best.is_none() && f.kind == Kind::Beacon {
            for (i, s) in self.stations.iter().enumerate() {
                if let Some(s) = s {
                    let follows = bits == s.last_bits || f.seq == (s.last_seq + 1) & 7;
                    if near(s)
                        && s.last_kind == Kind::Beacon
                        && follows
                        && age(s.last_s, slot_s) <= SESSION_LOST_S
                    {
                        best = Some((i, 0));
                        break;
                    }
                }
            }
        }
        if let Some((i, _)) = best {
            return i;
        }
        // A new one: a free place, or the longest unheard.
        let mut k = 0;
        let mut oldest = 0;
        for (i, s) in self.stations.iter().enumerate() {
            match s {
                None => {
                    k = i;
                    break;
                }
                Some(s) => {
                    let a = age(s.last_s, slot_s);
                    if a >= oldest {
                        oldest = a;
                        k = i;
                    }
                }
            }
        }
        self.labels = if self.labels == u8::MAX {
            1
        } else {
            self.labels + 1
        };
        self.stations[k] = Some(Station {
            label: self.labels,
            freq_dhz,
            halves: 0,
            first_s: slot_s,
            last_s: slot_s,
            snr_db: 0,
            dt_ds: 0,
            frames: 0,
            chat: false,
            active: true,
            report: None,
            acked: None,
            last_bits: 0,
            last_seq: 0,
            last_kind: Kind::Beacon,
            open: None,
            last_msg: None,
        });
        k
    }

    /// A frame heard in the slot starting at `slot_s` (UTC seconds of the
    /// day), at audio `freq_dhz` (tenths of a hertz), `snr_db`, `dt_ds`
    /// (tenths of a second); `bits` its 50 bits. Returns the station's
    /// label.
    pub fn heard(
        &mut self,
        f: &Frame,
        bits: u64,
        freq_dhz: i32,
        snr_db: i16,
        dt_ds: i16,
        slot_s: u32,
    ) -> u8 {
        let k = self.station_for(f, bits, freq_dhz, slot_s);
        self.changes = self.changes.wrapping_add(1);
        let Some(st) = self.stations[k].as_mut() else {
            return 0;
        };
        let heard_before = st.frames > 0;
        let since = age(st.last_s, slot_s);
        let in_session = heard_before && since <= SESSION_LOST_S;
        st.last_s = slot_s;
        st.snr_db = snr_db;
        st.dt_ds = dt_ds;
        st.freq_dhz = freq_dhz;
        st.halves |= half(slot_s);
        st.frames += 1;
        st.active = true;
        let label = st.label;
        let open = st.open;
        let last_msg = st.last_msg;
        if in_session && bits == st.last_bits {
            // A repeat: nothing new to show but when it was last heard.
            if let Some(m) = last_msg.and_then(|id| self.find_mut(id)) {
                m.last_s = slot_s;
                m.snr_db = snr_db;
            }
            return label;
        }
        // Frames missing between the last one heard and this one.
        let same_seq = in_session && f.seq == st.last_seq;
        let missing = if in_session && !same_seq {
            f.seq.wrapping_sub(st.last_seq + 1) & 7
        } else {
            0
        };
        st.last_bits = bits;
        st.last_seq = f.seq;
        st.last_kind = f.kind;
        if f.kind != Kind::Beacon {
            st.chat = true;
        }
        if matches!(f.kind, Kind::Data | Kind::Ack) {
            st.acked = Some(f.ack);
        }
        st.last_msg = None;
        match f.kind {
            Kind::Ack => {
                st.report = Some(f.report());
            }
            Kind::Ctrl => {
                let c = f.control();
                let mut t: Text<TEXT> = Text::new();
                match c.opcode {
                    OP_PING => {
                        t.push_str("PING ");
                        t.push_num(c.arg);
                    }
                    OP_TIME_SYNC => {
                        t.push_str("TIME SYNC, slot ");
                        t.push_num(c.arg);
                    }
                    OP_OTP_SYNC => t.push_str("OTP SYNC"),
                    OP_SCRIPT_NEXT => t.push_str("SCRIPT NEXT"),
                    _ => return label, // to be ignored
                }
                let id = self.new_message(label, What::Control, slot_s, freq_dhz, snr_db);
                if let Some(m) = self.find_mut(id) {
                    m.text = t;
                    m.frames = 1;
                    m.done = true;
                }
                if let Some(st) = self.stations[k].as_mut() {
                    st.last_msg = Some(id);
                }
            }
            Kind::Beacon | Kind::Data => {
                // Carry on the open message, unless this cannot belong to it.
                let mut id = open
                    .filter(|_| in_session && !same_seq)
                    .filter(|&id| self.find(id).is_some());
                if id.is_none() {
                    id = Some(self.new_message(label, What::Text, slot_s, freq_dhz, snr_db));
                }
                let show = self.show_cyrillic;
                let Some(m) = id.and_then(|id| self.find_mut(id)) else {
                    return label;
                };
                for _ in 0..missing {
                    m.text.push_str(LOST);
                }
                m.lost = m.lost.saturating_add(missing);
                m.frames = m.frames.saturating_add(1);
                m.last_s = slot_s;
                m.snr_db = snr_db;
                m.freq_dhz = freq_dhz;
                if f.encrypted() {
                    m.what = What::Encrypted;
                } else {
                    render(&f.codes(), f.cyrillic(), show, &mut m.text);
                    m.cyrillic |= f.cyrillic();
                }
                m.done = !f.more();
                let next = if m.done { None } else { Some(m.id) };
                let this = m.id;
                if let Some(st) = self.stations[k].as_mut() {
                    st.open = next;
                    st.last_msg = Some(this);
                }
            }
        }
        label
    }

    /// At the end of every slot (`slot_s` its start): stations unheard too
    /// long are no longer active, and their unfinished messages stay so.
    pub fn slot_end(&mut self, slot_s: u32) {
        for s in self.stations.iter_mut().flatten() {
            if s.active && age(s.last_s, slot_s) > SESSION_LOST_S {
                s.active = false;
                s.open = None;
                self.changes = self.changes.wrapping_add(1);
            }
        }
    }
}
