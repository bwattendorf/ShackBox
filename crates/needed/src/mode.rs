//! The mode class a contact belongs to, for the awards' mode variants.
//!
//! Four classes, one bit each, so an award variant lists the classes it
//! counts as a mask. Digital voice (D-STAR, DMR, C4FM, M17, FreeDV, YSF,
//! P25, NXDN) is **Phone**, never Digital, as the ARRL and LoTW mode groups
//! treat it. Image modes (SSTV, FAX, ATV) are their own class, so DXCC
//! Digital (which this crate does not claim to have fully checked for
//! images) and WAC Image can be told apart.

use logbook::{mode_group, ModeGroup};

/// CW.
pub const CW: u8 = 1;
/// Phone: SSB/AM/FM and every digital voice system.
pub const PHONE: u8 = 1 << 1;
/// Data: FT8, RTTY, PSK, JS8, the JT/FT weak-signal modes, and the rest.
pub const DATA: u8 = 1 << 2;
/// Image: SSTV, FAX, ATV.
pub const IMAGE: u8 = 1 << 3;
/// Any mode.
pub const ANY: u8 = CW | PHONE | DATA | IMAGE;

/// The image modes, by their ADIF mode (or ShackBox) name.
fn is_image(name: &[u8]) -> bool {
    ["SSTV", "FAX", "ATV", "MFSK_SSTV"]
        .iter()
        .any(|m| name.eq_ignore_ascii_case(m.as_bytes()))
}

/// The class of a log mode name ("CW", "USB", "FT8", "DMR", "SSTV" ...):
/// exactly one of [`CW`], [`PHONE`], [`DATA`], [`IMAGE`].
pub fn class(name: &[u8]) -> u8 {
    if is_image(name) {
        return IMAGE;
    }
    match mode_group(name) {
        ModeGroup::Cw => CW,
        ModeGroup::Phone => PHONE,
        ModeGroup::Data => DATA,
    }
}

/// The WAS mode stickers the ARRL offers, by their ADIF submode name.
const STICKERS: [&str; 6] = ["FT8", "FT4", "JT65", "FSK441", "PSK31", "RTTY"];

/// The WAS sticker for a mode name, if it is one of the sticker modes.
pub fn was_sticker(name: &[u8]) -> Option<&'static str> {
    STICKERS
        .iter()
        .copied()
        .find(|s| name.eq_ignore_ascii_case(s.as_bytes()))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn classes() {
        assert_eq!(class(b"CW"), CW);
        assert_eq!(class(b"USB"), PHONE);
        assert_eq!(class(b"SSB"), PHONE);
        assert_eq!(class(b"FM"), PHONE);
        assert_eq!(class(b"DMR"), PHONE);
        assert_eq!(class(b"DSTAR"), PHONE);
        assert_eq!(class(b"FREEDV"), PHONE);
        assert_eq!(class(b"M17"), PHONE);
        assert_eq!(class(b"FT8"), DATA);
        assert_eq!(class(b"RTTY"), DATA);
        assert_eq!(class(b"JS8"), DATA);
        assert_eq!(class(b"PSK31"), DATA);
        assert_eq!(class(b"SSTV"), IMAGE);
    }

    #[test]
    fn stickers() {
        assert_eq!(was_sticker(b"FT8"), Some("FT8"));
        assert_eq!(was_sticker(b"rtty"), Some("RTTY"));
        assert_eq!(was_sticker(b"JS8"), None);
        assert_eq!(was_sticker(b"USB"), None);
    }
}
