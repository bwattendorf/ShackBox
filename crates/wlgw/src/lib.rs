//! The Winlink gateway (RMS) list for ShackBox: read the list Winlink's
//! web API returns ([`status`], streamed, any size), keep it on the SD card
//! in a small checked file ([`file`]), and find the nearest gateways to
//! the radio with band and mode filters, distance, bearing and the dial
//! frequency to tune ([`query`]). Also the over-the-air way to ask for a
//! list: the catalog request message ([`catalog`]). Formats and sources:
//! docs/WINLINK_GATEWAYS.md.
//!
//! No gateway data ships with ShackBox: the operator's radio fetches the
//! list itself (Winlink's API needs an access key issued to the
//! application; see the document). Nothing here transmits or connects.
//!
//! Integer coordinates (1e-7 degree) and frequencies (Hz); `no_std`, no
//! allocation.
#![cfg_attr(not(test), no_std)]

pub mod catalog;
pub mod file;
pub mod grid;
pub mod json;
pub mod query;
pub mod status;

/// Longest call kept, SSID included (bytes).
pub const CALL_LEN: usize = 12;

/// Longest modem name kept (bytes).
pub const MODEM_LEN: usize = 12;

/// A modem's name as the list gives it: upper-case ASCII, NUL-padded.
pub type Modem = [u8; MODEM_LEN];

/// A name's bytes as a [`Modem`]: upper case, letters, digits, `-`, `+`,
/// `.` and `_` only (the name ends at anything else), cut at
/// [`MODEM_LEN`]; all zero when nothing is left.
pub fn modem(name: &[u8]) -> Modem {
    let mut m = [0; MODEM_LEN];
    for (d, &c) in m.iter_mut().zip(name) {
        if !(c.is_ascii_alphanumeric() || matches!(c, b'-' | b'+' | b'.' | b'_')) {
            break;
        }
        *d = c.to_ascii_uppercase();
    }
    m
}

/// HF sound-card modems that are not a [`Family`] of their own but go by
/// name in the list: on HF the listed frequency is taken as the centre of
/// their signal, as VARA's is (they stand in for VARA on a gateway).
pub const NAMED_HF: [&[u8]; 3] = [b"MERCURY", b"DATA2G", b"XARA"];

/// The kind of modem a channel takes, from the list's `SupportedModes`
/// text (e.g. `Packet 1200`, `ARDOP 2000`, `VARA FM WIDE`, `Pactor 3,4`).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Family {
    Packet = 0,
    Pactor = 1,
    Ardop = 2,
    /// VARA HF (500, 2300 or 2750 Hz).
    VaraHf = 3,
    VaraFm = 4,
    RobustPacket = 5,
    Winmor = 6,
    Other = 7,
}

impl Family {
    pub const fn bit(self) -> u32 {
        1 << (self as u32)
    }

    /// The name of a family's modem, for a channel kept without one
    /// (empty for [`Family::Other`]).
    pub const fn name(self) -> &'static [u8] {
        match self {
            Family::Packet => b"PACKET",
            Family::Pactor => b"PACTOR",
            Family::Ardop => b"ARDOP",
            Family::VaraHf | Family::VaraFm => b"VARA",
            Family::RobustPacket => b"ROBUST",
            Family::Winmor => b"WINMOR",
            Family::Other => b"",
        }
    }

    pub const fn from_u8(v: u8) -> Family {
        match v {
            0 => Family::Packet,
            1 => Family::Pactor,
            2 => Family::Ardop,
            3 => Family::VaraHf,
            4 => Family::VaraFm,
            5 => Family::RobustPacket,
            6 => Family::Winmor,
            _ => Family::Other,
        }
    }
}

/// `flags`: open to everybody: the channel's service codes have PUBLIC,
/// or name only a modem (e.g. `MERCURY`), not a group.
pub const FLAG_PUBLIC: u8 = 1;
/// `flags`: the position is the centre of the channel's grid square (the
/// gateway gave no latitude and longitude).
pub const FLAG_POS_FROM_GRID: u8 = 2;
/// `flags`: no position at all (left out of distance searches).
pub const FLAG_NO_POS: u8 = 4;
/// `flags`: an FM channel of an HF modem (e.g. `ARDOP 2000 FM`): the
/// listed frequency is the dial frequency.
pub const FLAG_FM: u8 = 8;
/// `flags`: a modem with a name but no [`Family`], whose listed frequency
/// is the centre of its signal ([`NAMED_HF`]).
pub const FLAG_CENTRE: u8 = 16;

/// One gateway channel (a gateway with three frequencies is three).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Channel {
    /// Upper-case ASCII, NUL-padded (e.g. `N0GATE-10`).
    pub call: [u8; CALL_LEN],
    pub lat_e7: i32,
    pub lon_e7: i32,
    /// As listed: the centre of the signal for HF sound-card and Pactor
    /// modes, the channel for packet and FM ([`Channel::dial_hz`]).
    pub freq_hz: u32,
    /// Last report from the gateway, Unix seconds UTC (0: not given).
    pub last_seen: u32,
    /// The list's numeric `Mode` (0xFFFF: not given); kept as is, not
    /// interpreted.
    pub mode_code: u16,
    /// Packet: baud. ARDOP, VARA HF, WINMOR: bandwidth in Hz. VARA FM: 1
    /// for WIDE, 0 narrow. Pactor: the highest level offered. 0 unknown.
    pub param: u16,
    pub family: Family,
    pub flags: u8,
    /// Operating hours UTC, first and last hour (0xFF: not given).
    pub hours: [u8; 2],
    /// Maidenhead locator, NUL-padded.
    pub grid: [u8; 6],
    /// The modem's name: the family's, or for [`Family::Other`] the one
    /// the list gives.
    pub modem: Modem,
}

impl Channel {
    pub const EMPTY: Channel = Channel {
        call: [0; CALL_LEN],
        lat_e7: 0,
        lon_e7: 0,
        freq_hz: 0,
        last_seen: 0,
        mode_code: 0xFFFF,
        param: 0,
        family: Family::Other,
        flags: 0,
        hours: [0xFF; 2],
        grid: [0; 6],
        modem: [0; MODEM_LEN],
    };

    pub fn call(&self) -> &[u8] {
        let n = self.call.iter().position(|&c| c == 0).unwrap_or(CALL_LEN);
        self.call.get(..n).unwrap_or(&[])
    }

    pub fn grid(&self) -> &[u8] {
        let n = self.grid.iter().position(|&c| c == 0).unwrap_or(6);
        self.grid.get(..n).unwrap_or(&[])
    }

    pub fn modem(&self) -> &[u8] {
        let n = self.modem.iter().position(|&c| c == 0).unwrap_or(MODEM_LEN);
        self.modem.get(..n).unwrap_or(&[])
    }

    /// The frequency to set the radio's dial to: 1500 Hz below the listed
    /// centre for the HF sound-card modes and Pactor (USB, the tones
    /// centred at 1500 Hz), the listed frequency for packet, VARA FM and
    /// anything marked FM (the rule Pat uses).
    pub fn dial_hz(&self) -> u32 {
        let shifted = (matches!(
            self.family,
            Family::Pactor | Family::Ardop | Family::VaraHf | Family::Winmor
        ) || self.flags & FLAG_CENTRE != 0)
            && self.flags & FLAG_FM == 0;
        if shifted {
            self.freq_hz.saturating_sub(1500)
        } else {
            self.freq_hz
        }
    }
}

/// The amateur bands the IC-705 transmits on, for filters (bit = index):
/// 160, 80, 60, 40, 30, 20, 17, 15, 12, 10, 6, 2 m and 70 cm. 60 m spans
/// every country's allocation; whether a channel is allowed where the
/// operator is stays the operator's call.
pub const BANDS: [(u32, u32); 13] = [
    (1_800_000, 2_000_000),
    (3_500_000, 4_000_000),
    (5_250_000, 5_450_000),
    (7_000_000, 7_300_000),
    (10_100_000, 10_150_000),
    (14_000_000, 14_350_000),
    (18_068_000, 18_168_000),
    (21_000_000, 21_450_000),
    (24_890_000, 24_990_000),
    (28_000_000, 29_700_000),
    (50_000_000, 54_000_000),
    (144_000_000, 148_000_000),
    (420_000_000, 450_000_000),
];

/// Bit of the band `hz` is in, 0 if none of [`BANDS`].
pub fn band_bit(hz: u32) -> u32 {
    BANDS
        .iter()
        .position(|&(lo, hi)| (lo..=hi).contains(&hz))
        .map_or(0, |i| 1 << i)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn dial_offsets() {
        let mut c = Channel::EMPTY;
        c.freq_hz = 7_101_500;
        for (f, dial) in [
            (Family::Ardop, 7_100_000),
            (Family::VaraHf, 7_100_000),
            (Family::Pactor, 7_100_000),
            (Family::Winmor, 7_100_000),
            (Family::Packet, 7_101_500),
            (Family::RobustPacket, 7_101_500),
            (Family::VaraFm, 7_101_500),
        ] {
            c.family = f;
            assert_eq!(c.dial_hz(), dial, "{f:?}");
        }
        c.family = Family::Ardop;
        c.flags = FLAG_FM;
        assert_eq!(c.dial_hz(), 7_101_500);
    }

    #[test]
    fn modem_names() {
        assert_eq!(&modem(b"Mercury"), b"MERCURY\0\0\0\0\0");
        assert_eq!(&modem(b"Data2G 2400"), b"DATA2G\0\0\0\0\0\0");
        assert_eq!(&modem(b"a-very-long-modem-name"), b"A-VERY-LONG-");
        assert_eq!(modem(b"\x1b[2J"), [0; MODEM_LEN]);
        assert_eq!(modem(b""), [0; MODEM_LEN]);
        for v in 0..8u8 {
            let f = Family::from_u8(v);
            assert_eq!(f.name().is_empty(), f == Family::Other);
            assert!(f.name().len() <= MODEM_LEN);
        }
    }

    #[test]
    fn bands_cover_their_edges_only() {
        assert_eq!(band_bit(14_105_000), 1 << 5);
        assert_eq!(band_bit(145_050_000), 1 << 11);
        assert_eq!(band_bit(1_800_000), 1);
        assert_eq!(band_bit(1_799_999), 0);
        assert_eq!(band_bit(450_000_001), 0);
        for (i, &(lo, hi)) in BANDS.iter().enumerate() {
            assert!(lo < hi);
            assert_eq!(band_bit(lo), 1 << i);
            assert_eq!(band_bit(hi), 1 << i);
        }
        for w in BANDS.windows(2) {
            assert!(w[0].1 < w[1].0, "bands in order, no overlap");
        }
    }

    #[test]
    fn family_codes_round_trip() {
        for v in 0..8u8 {
            assert_eq!(Family::from_u8(v) as u8, v);
        }
        assert_eq!(Family::from_u8(200), Family::Other);
    }
}
