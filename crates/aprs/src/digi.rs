//! A fill-in or wide-area APRS digipeater: decide whether to repeat a
//! heard UI frame, and build the frame to send.
//!
//! The rules are the usual "new-N paradigm":
//!
//! - the first digipeater entry not yet used decides: our own call is
//!   marked used and the frame repeated; an alias `WIDEn-N` (N hops left)
//!   is handled by putting our call (used) in front of it and counting it
//!   down to `WIDEn-(N-1)`, marked used at 0;
//! - a fill-in digipeater only handles `WIDE1-1`; a wide-area one handles
//!   `WIDEn-N` with n up to `max_n` (default 2), and drops anything
//!   asking for more (the flood guard);
//! - a frame already repeated in the last 30 seconds (same source,
//!   destination and text) is dropped, and so are our own frames and
//!   anything that is not a UI frame.
//!
//! Off until `enabled` is set.

use crate::ax25::{encode_frame, Addr, Fields, Frame, MAX_DIGIS};

/// Seconds a repeated frame is remembered.
pub const DUPE_SECONDS: u32 = 30;
/// How many recently repeated frames are remembered for the duplicate guard
/// (L3). A busy APRS channel can carry many distinct frames inside one 30 s
/// window; the ring must hold the busiest expected channel's worth so the
/// earliest is not evicted while still inside its window (which would let it
/// be repeated again and, with another digipeater, loop). 64 entries is
/// 512 bytes of the single static `Digipeater`; raise it if a bench on a
/// very busy channel shows the need. Not measured on a radio.
const DUPES: usize = 64;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Mode {
    /// Only `WIDE1-1` (and our own call).
    FillIn,
    /// `WIDEn-N` up to `max_n`.
    Wide,
}

pub struct Digipeater {
    pub enabled: bool,
    pub me: Addr,
    pub mode: Mode,
    /// Largest `n` in `WIDEn-N` accepted in wide mode (1..=7).
    pub max_n: u8,
    seen: [(u32, u32); DUPES], // (hash, time)
    next_seen: usize,
}

fn hash(f: &Frame) -> u32 {
    // FNV-1a over source, destination and text.
    let mut h = 0x811C_9DC5u32;
    let mut add = |b: u8| {
        h ^= b as u32;
        h = h.wrapping_mul(0x0100_0193);
    };
    for a in [&f.src, &f.dst] {
        a.call.iter().for_each(|&b| add(b));
        add(a.ssid);
    }
    f.info.iter().for_each(|&b| add(b));
    h
}

/// `WIDEn-N`: (n, N).
fn wide_alias(a: &Addr) -> Option<(u8, u8)> {
    let c = a.call_str().as_bytes();
    if c.len() == 5 && c.starts_with(b"WIDE") && (b'1'..=b'7').contains(&c[4]) {
        Some((c[4] - b'0', a.ssid))
    } else {
        None
    }
}

impl Digipeater {
    pub const fn new(me: Addr) -> Self {
        Digipeater {
            enabled: false,
            me,
            mode: Mode::FillIn,
            max_n: 2,
            seen: [(0, 0); DUPES],
            next_seen: 0,
        }
    }

    fn is_dupe(&self, h: u32, now: u32) -> bool {
        self.seen
            .iter()
            .any(|&(sh, st)| sh == h && st != 0 && now.wrapping_sub(st) < DUPE_SECONDS)
    }

    fn remember(&mut self, h: u32, now: u32) {
        self.seen[self.next_seen] = (h, now.max(1));
        self.next_seen = (self.next_seen + 1) % DUPES;
    }

    /// A frame was heard at `now` seconds (a steady clock; 0 is avoided).
    /// If it should be repeated, builds the frame into `out` and returns
    /// its length.
    pub fn process(&mut self, frame: &[u8], now: u32, out: &mut [u8]) -> Option<usize> {
        if !self.enabled {
            return None;
        }
        let f = Frame::decode(frame)?;
        if !f.is_ui() || (f.src.call == self.me.call && f.src.ssid == self.me.ssid) {
            return None;
        }
        // The first digipeater not yet used.
        let i = f.digis[..f.n_digis].iter().position(|d| !d.flag)?;
        let d = f.digis[i];
        let mut digis = [Addr::default(); MAX_DIGIS];
        digis[..f.n_digis].copy_from_slice(&f.digis[..f.n_digis]);
        let mut n = f.n_digis;

        if d.call == self.me.call && d.ssid == self.me.ssid {
            digis[i].flag = true;
        } else if let Some((hops, left)) = wide_alias(&d) {
            let ok = match self.mode {
                Mode::FillIn => hops == 1 && left == 1,
                Mode::Wide => hops <= self.max_n && left >= 1 && left <= hops,
            };
            if !ok || n == MAX_DIGIS {
                return None;
            }
            // Make room: our call (used), then the alias counted down.
            digis.copy_within(i..n, i + 1);
            n += 1;
            digis[i] = self.me;
            digis[i].flag = true;
            digis[i + 1].ssid = left - 1;
            digis[i + 1].flag = left == 1;
        } else {
            return None;
        }

        let h = hash(&f);
        if self.is_dupe(h, now) {
            return None;
        }
        self.remember(h, now);
        let fields = Fields {
            dst: &f.dst,
            src: &f.src,
            digis: &digis[..n],
            cr: f.cmd_resp().unwrap_or(crate::ax25::CmdResp::Command),
            control: f.control,
            pid: f.pid,
            info: f.info,
        };
        encode_frame(&fields, out)
    }
}
