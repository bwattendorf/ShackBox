//! Stations heard over RF, for the map and the list. Fixed size; when it is
//! full the station heard longest ago makes room.

use crate::ax25::{Addr, Frame};
use crate::parse::{parse, Packet, Position};

pub const MAX_STATIONS: usize = 256;
/// Bytes of comment kept for each station.
pub const COMMENT_MAX: usize = 40;

#[derive(Clone, Copy, Debug)]
pub struct Station {
    /// The station, or the object's name for objects.
    pub name: [u8; 9],
    pub name_len: u8,
    pub pos: Position,
    /// Seconds (the receiver's clock) when last heard.
    pub heard: u32,
    pub packets: u32,
    pub is_object: bool,
    /// The comment of the last packet, printable ASCII, cut to `COMMENT_MAX`.
    pub comment: [u8; COMMENT_MAX],
    pub comment_len: u8,
}

impl Station {
    pub fn name(&self) -> &[u8] {
        &self.name[..self.name_len as usize]
    }

    pub fn comment(&self) -> &[u8] {
        &self.comment[..self.comment_len as usize]
    }
}

pub struct Table {
    list: [Option<Station>; MAX_STATIONS],
}

fn addr_name(a: &Addr, out: &mut [u8; 9]) -> u8 {
    let mut w = crate::ax25::SliceWriter::new(out);
    let _ = core::fmt::Write::write_fmt(&mut w, format_args!("{}", a));
    w.len as u8
}

impl Table {
    pub const fn new() -> Self {
        Table {
            list: [None; MAX_STATIONS],
        }
    }

    pub fn clear(&mut self) {
        self.list = [None; MAX_STATIONS];
    }

    pub fn len(&self) -> usize {
        self.list.iter().filter(|s| s.is_some()).count()
    }

    pub fn is_empty(&self) -> bool {
        self.len() == 0
    }

    /// The stations, in table order.
    pub fn iter(&self) -> impl Iterator<Item = &Station> {
        self.list.iter().flatten()
    }

    /// The i-th station present (for a C caller walking the table).
    pub fn nth(&self, i: usize) -> Option<&Station> {
        self.iter().nth(i)
    }

    /// Update from a received frame, if it carries a position.
    pub fn heard(&mut self, f: &Frame, now: u32) {
        if !f.is_ui() {
            return;
        }
        let (name, len, pos, is_object, comment) = match parse(f) {
            Some(Packet::Position { pos, comment, .. }) => {
                let mut n = [0u8; 9];
                let l = addr_name(&f.src, &mut n);
                (n, l, pos, false, comment)
            }
            Some(Packet::Object {
                name,
                live: true,
                pos,
                comment,
                ..
            }) => {
                let mut n = [0u8; 9];
                let l = name.len().min(9);
                n[..l].copy_from_slice(&name[..l]);
                (n, l as u8, pos, true, comment)
            }
            _ => return,
        };
        self.update_with_comment(&name[..len as usize], pos, now, is_object, comment);
    }

    pub fn update(&mut self, name: &[u8], pos: Position, now: u32, is_object: bool) {
        self.update_with_comment(name, pos, now, is_object, b"");
    }

    /// A position the station gave another way than by an APRS packet (D-STAR's
    /// D-PRS). A station already here keeps its comment, course and speed go;
    /// one heard later than `heard` stays as it is. True if it was taken.
    pub fn place(&mut self, name: &[u8], pos: Position, heard: u32) -> bool {
        let name = &name[..name.len().min(9)];
        if name.is_empty() {
            return false;
        }
        let old = self.iter().find(|s| s.name() == name && !s.is_object);
        if matches!(old, Some(s) if s.heard > heard) {
            return false;
        }
        let kept = old.map(|s| (s.comment, s.comment_len as usize));
        match kept {
            Some((c, n)) => self.update_with_comment(name, pos, heard, false, &c[..n]),
            None => self.update(name, pos, heard, false),
        }
        true
    }

    /// Like `update`, with the packet's comment (kept as printable ASCII, up
    /// to `COMMENT_MAX` bytes).
    pub fn update_with_comment(
        &mut self,
        name: &[u8],
        pos: Position,
        now: u32,
        is_object: bool,
        comment: &[u8],
    ) {
        let found = self
            .list
            .iter()
            .position(|s| matches!(s, Some(st) if st.name() == name));
        let i = found
            .or_else(|| self.list.iter().position(|s| s.is_none()))
            .unwrap_or_else(|| {
                let mut oldest = (u32::MAX, 0usize);
                for (i, s) in self.list.iter().enumerate() {
                    if let Some(st) = s {
                        if st.heard < oldest.0 {
                            oldest = (st.heard, i);
                        }
                    }
                }
                oldest.1
            });
        let packets = match (found, &self.list[i]) {
            (Some(_), Some(st)) => st.packets + 1,
            _ => 1,
        };
        let mut n = [0u8; 9];
        let l = name.len().min(9);
        n[..l].copy_from_slice(&name[..l]);
        let mut cmt = [0u8; COMMENT_MAX];
        let mut cl = 0;
        for &b in comment
            .iter()
            .filter(|b| (0x20..0x7F).contains(*b))
            .take(COMMENT_MAX)
        {
            cmt[cl] = b;
            cl += 1;
        }
        self.list[i] = Some(Station {
            name: n,
            name_len: l as u8,
            pos,
            heard: now,
            packets,
            is_object,
            comment: cmt,
            comment_len: cl as u8,
        });
    }
}

impl Default for Table {
    fn default() -> Self {
        Self::new()
    }
}

/// Great-circle distance, km, and initial bearing, degrees true.
pub fn distance_bearing(lat1: f64, lon1: f64, lat2: f64, lon2: f64) -> (f64, f64) {
    let r = 6371.0088;
    let (p1, p2) = (lat1.to_radians(), lat2.to_radians());
    let dp = p2 - p1;
    let dl = (lon2 - lon1).to_radians();
    let a = libm::sin(dp / 2.0) * libm::sin(dp / 2.0)
        + libm::cos(p1) * libm::cos(p2) * libm::sin(dl / 2.0) * libm::sin(dl / 2.0);
    let d = 2.0 * r * libm::atan2(libm::sqrt(a), libm::sqrt(1.0 - a));
    let y = libm::sin(dl) * libm::cos(p2);
    let x = libm::cos(p1) * libm::sin(p2) - libm::sin(p1) * libm::cos(p2) * libm::cos(dl);
    let b = (libm::atan2(y, x).to_degrees() + 360.0) % 360.0;
    (d, b)
}

#[cfg(test)]
mod place_tests {
    use super::*;

    fn at(lat: f64) -> Position {
        Position {
            lat,
            lon: -71.0,
            symbol_table: b'/',
            symbol_code: b'>',
            course: None,
            speed_knots: None,
            altitude_ft: None,
        }
    }

    #[test]
    fn placed_beside_aprs() {
        let mut t = Table::new();
        t.update_with_comment(b"Q1ABC-7", at(42.0), 100, false, b"hello");
        assert!(!t.place(b"Q1ABC-7", at(43.0), 99)); // older news
        assert_eq!(t.nth(0).unwrap().pos.lat, 42.0);
        assert!(t.place(b"Q1ABC-7", at(43.0), 120)); // the same station, once
        assert_eq!(t.len(), 1);
        assert_eq!(t.nth(0).unwrap().pos.lat, 43.0);
        assert_eq!(t.nth(0).unwrap().comment(), b"hello");
        assert!(t.place(b"Q2XYZ", at(44.0), 5));
        assert!(!t.place(b"", at(44.0), 5));
        assert_eq!(t.len(), 2);
    }
}
