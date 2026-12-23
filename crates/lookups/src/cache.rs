//! The card cache: one fixed-size record per looked-up station, with the
//! service it came from and when, so the radio shows a station offline
//! and does not ask again while the answer is fresh.
//!
//! A record is [`RECORD_LEN`] bytes, little-endian, CRC-32 at the end:
//!
//! ```text
//!   0  4  magic "SBXL"          28  12 call      (UTF-8, NUL padded)
//!   4  1  version (1)           40  40 name
//!   5  1  service (0..3)        80  32 qth
//!   6  1  flags (bit 0: pos)   112  16 state
//!   7  1  0                    128  32 country
//!   8  4  fetched (Unix s)     160   8 grid
//!  12  4  lat (1e-6 deg)       168  20 zero
//!  16  4  lon (1e-6 deg)       188   4 CRC-32 of bytes 0..188
//!  20  4  DMR ID
//!  24  2  DXCC   26 1 CQ   27 1 ITU
//! ```
//!
//! The cache file is a run of such records (slots); [`slot_for`] picks
//! where a new answer goes. No secret is ever in a record (the types have
//! no place for one).

use crate::record::{CallRecord, Pos};
use crate::text::Text;
use crate::Service;

pub const RECORD_LEN: usize = 192;
const MAGIC: &[u8; 4] = b"SBXL";
const VERSION: u8 = 1;

/// How long an answer stands before the station may be asked about again.
/// Callbook places change rarely: 30 days. An APRS station moves: aprs.fi
/// asks for data only when needed, so a station heard again after 15
/// minutes may be asked again (the same as the firmware's hs_lookup).
pub fn max_age_s(svc: Service) -> u32 {
    match svc {
        Service::AprsFi => 15 * 60,
        _ => 30 * 86_400,
    }
}

/// One cached answer.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Entry {
    pub source: Service,
    pub fetched_s: u32,
    pub rec: CallRecord,
}

impl Entry {
    /// Young enough to show without asking again. A time before the
    /// fetch (the clock went back) counts as stale.
    pub fn is_fresh(&self, now_s: u32) -> bool {
        now_s >= self.fetched_s && now_s - self.fetched_s < max_age_s(self.source)
    }

    /// Seconds since it was fetched (0 if the clock went back).
    pub fn age_s(&self, now_s: u32) -> u32 {
        now_s.saturating_sub(self.fetched_s)
    }

    pub fn pack(&self) -> [u8; RECORD_LEN] {
        let mut b = [0u8; RECORD_LEN];
        let r = &self.rec;
        put(&mut b, 0, MAGIC);
        b[4] = VERSION;
        b[5] = self.source as u8;
        b[6] = u8::from(r.pos.is_some());
        put(&mut b, 8, &self.fetched_s.to_le_bytes());
        let p = r.pos.unwrap_or_default();
        put(&mut b, 12, &p.lat_e6.to_le_bytes());
        put(&mut b, 16, &p.lon_e6.to_le_bytes());
        put(&mut b, 20, &r.dmr_id.to_le_bytes());
        put(&mut b, 24, &r.dxcc.to_le_bytes());
        b[26] = r.cq;
        b[27] = r.itu;
        put(&mut b, 28, r.call.as_bytes());
        put(&mut b, 40, r.name.as_bytes());
        put(&mut b, 80, r.qth.as_bytes());
        put(&mut b, 112, r.state.as_bytes());
        put(&mut b, 128, r.country.as_bytes());
        put(&mut b, 160, r.grid.as_bytes());
        let crc = crc32(b.get(..188).unwrap_or(&[]));
        put(&mut b, 188, &crc.to_le_bytes());
        b
    }

    /// A record read back; None if it is not one (wrong magic, version or
    /// CRC, bad text, unknown service, or an empty call).
    pub fn unpack(b: &[u8]) -> Option<Entry> {
        let b = b.get(..RECORD_LEN)?;
        if b.get(..4)? != MAGIC || *b.get(4)? != VERSION || crc32(b.get(..188)?) != le32(b, 188)? {
            return None;
        }
        let source = Service::from_u8(*b.get(5)?)?;
        let rec = CallRecord {
            call: text(b, 28, 12)?,
            name: text(b, 40, 40)?,
            qth: text(b, 80, 32)?,
            state: text(b, 112, 16)?,
            country: text(b, 128, 32)?,
            grid: text(b, 160, 8)?,
            pos: (b.get(6)? & 1 != 0)
                .then(|| {
                    Some(Pos {
                        lat_e6: le32(b, 12)? as i32,
                        lon_e6: le32(b, 16)? as i32,
                    })
                })
                .flatten(),
            dmr_id: le32(b, 20)?,
            dxcc: u16::from_le_bytes([*b.get(24)?, *b.get(25)?]),
            cq: *b.get(26)?,
            itu: *b.get(27)?,
        };
        if rec.call.is_empty() {
            return None;
        }
        Some(Entry {
            source,
            fetched_s: le32(b, 8)?,
            rec,
        })
    }
}

fn put(b: &mut [u8], at: usize, v: &[u8]) {
    if let Some(d) = b.get_mut(at..at + v.len()) {
        d.copy_from_slice(v);
    }
}

fn le32(b: &[u8], at: usize) -> Option<u32> {
    Some(u32::from_le_bytes(b.get(at..at + 4)?.try_into().ok()?))
}

fn text<const N: usize>(b: &[u8], at: usize, len: usize) -> Option<Text<N>> {
    let f = b.get(at..at + len)?;
    let end = f.iter().position(|&c| c == 0).unwrap_or(len);
    if f.get(end..)?.iter().any(|&c| c != 0) {
        return None;
    }
    let s = core::str::from_utf8(f.get(..end)?).ok()?;
    let t = Text::from_str_lossy(s);
    (t.len() == s.len()).then_some(t)
}

/// CRC-32 (the zip one), as `mapfile` uses for card files.
pub fn crc32(data: &[u8]) -> u32 {
    let mut c = !0u32;
    for &b in data {
        c ^= u32::from(b);
        for _ in 0..8 {
            c = if c & 1 != 0 {
                0xEDB8_8320 ^ (c >> 1)
            } else {
                c >> 1
            };
        }
    }
    !c
}

/// The freshest good entry for `call` from `svc` in a cache file's bytes.
pub fn find(file: &[u8], svc: Service, call: &str) -> Option<Entry> {
    file.chunks_exact(RECORD_LEN)
        .filter_map(Entry::unpack)
        .filter(|e| e.source == svc && e.rec.call.as_str().eq_ignore_ascii_case(call))
        .max_by_key(|e| e.fetched_s)
}

/// Which slot of a cache file of `slots` records a new answer for `call`
/// from `svc` should go to: the one holding that call already, else an
/// empty or damaged one, else the oldest.
pub fn slot_for(file: &[u8], slots: usize, svc: Service, call: &str) -> usize {
    let mut oldest = (u32::MAX, 0);
    for i in 0..slots {
        let Some(e) = file
            .get(i * RECORD_LEN..(i + 1) * RECORD_LEN)
            .and_then(Entry::unpack)
        else {
            return i;
        };
        if e.source == svc && e.rec.call.as_str().eq_ignore_ascii_case(call) {
            return i;
        }
        if e.fetched_s < oldest.0 {
            oldest = (e.fetched_s, i);
        }
    }
    oldest.1
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sample() -> Entry {
        Entry {
            source: Service::Qrz,
            fetched_s: 1_798_000_000,
            rec: CallRecord {
                call: Text::from_str_lossy("K1ABC"),
                name: Text::from_str_lossy("Pat Example"),
                qth: Text::from_str_lossy("Testville \u{e9}"),
                state: Text::from_str_lossy("CT"),
                country: Text::from_str_lossy("United States"),
                grid: Text::from_str_lossy("FN31ml"),
                pos: Some(Pos {
                    lat_e6: 41_500_000,
                    lon_e6: -72_500_000,
                }),
                dxcc: 291,
                cq: 5,
                itu: 8,
                dmr_id: 0,
            },
        }
    }

    #[test]
    fn round_trip() {
        let e = sample();
        let b = e.pack();
        assert_eq!(Entry::unpack(&b), Some(e));
        let mut nopos = e;
        nopos.rec.pos = None;
        nopos.source = Service::RadioId;
        nopos.rec.dmr_id = 3_100_001;
        assert_eq!(Entry::unpack(&nopos.pack()), Some(nopos));
    }

    #[test]
    fn crc_matches_the_standard_check_value() {
        assert_eq!(crc32(b"123456789"), 0xCBF4_3926);
    }

    #[test]
    fn every_flipped_byte_is_refused() {
        let b = sample().pack();
        for i in 0..RECORD_LEN {
            let mut c = b;
            c[i] ^= 0x40;
            assert_eq!(Entry::unpack(&c), None, "byte {i}");
        }
        assert_eq!(Entry::unpack(&b[..RECORD_LEN - 1]), None);
        assert_eq!(Entry::unpack(&[0u8; RECORD_LEN]), None);
    }

    #[test]
    fn freshness_by_service() {
        let mut e = sample();
        assert!(e.is_fresh(e.fetched_s));
        assert!(e.is_fresh(e.fetched_s + 30 * 86_400 - 1));
        assert!(!e.is_fresh(e.fetched_s + 30 * 86_400));
        assert!(!e.is_fresh(e.fetched_s - 1), "clock went back");
        e.source = Service::AprsFi;
        assert!(e.is_fresh(e.fetched_s + 899));
        assert!(!e.is_fresh(e.fetched_s + 900));
        assert_eq!(e.age_s(e.fetched_s + 5), 5);
        assert_eq!(e.age_s(0), 0);
    }

    #[test]
    fn file_slots_and_find() {
        let slots = 3;
        let mut file = [0u8; RECORD_LEN * 3];
        assert_eq!(
            slot_for(&file, slots, Service::Qrz, "K1ABC"),
            0,
            "empty slot"
        );
        let a = sample();
        file[..RECORD_LEN].copy_from_slice(&a.pack());
        let mut b = sample();
        b.rec.call = Text::from_str_lossy("N0CALL");
        b.fetched_s -= 100;
        file[RECORD_LEN..2 * RECORD_LEN].copy_from_slice(&b.pack());
        assert_eq!(
            slot_for(&file, slots, Service::Qrz, "k1abc"),
            0,
            "same call"
        );
        assert_eq!(
            slot_for(&file, slots, Service::HamQth, "K1ABC"),
            2,
            "free slot"
        );
        let mut c = sample();
        c.rec.call = Text::from_str_lossy("N0CALL-1");
        file[2 * RECORD_LEN..].copy_from_slice(&c.pack());
        assert_eq!(
            slot_for(&file, slots, Service::HamQth, "K1ABC"),
            1,
            "oldest"
        );
        file[2 * RECORD_LEN + 50] ^= 1;
        assert_eq!(
            slot_for(&file, slots, Service::HamQth, "K1ABC"),
            2,
            "damaged slot reused"
        );
        assert_eq!(
            find(&file, Service::Qrz, "n0call").map(|e| e.fetched_s),
            Some(b.fetched_s)
        );
        assert_eq!(find(&file, Service::HamQth, "N0CALL"), None);
        assert_eq!(find(&file, Service::Qrz, "N0CALL-1"), None, "damaged");
    }
}
