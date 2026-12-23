//! The character sets and length limits held against the real encoders
//! and transmit queues (dev-dependencies only: the crate itself links none
//! of them). Nothing here is keyed: modulators are filled and dropped.

use macros::{Mode, ALL};

#[test]
fn rtty_sends_exactly_what_baudot_encodes_less_cr_and_bel() {
    for c in 1u8..128 {
        let enc = rtty::baudot::encode(c).is_some();
        let ours = Mode::Rtty.sendable(c);
        if c == b'\r' || c == 7 {
            assert!(enc && !ours, "{c}");
        } else {
            assert_eq!(ours, enc, "byte {c} ({:?})", c as char);
        }
    }
}

#[test]
fn psk_and_olivia_send_only_varicode_and_seven_bit_text() {
    for c in 0u8..=255 {
        for m in [Mode::Psk, Mode::Olivia] {
            if m.sendable(c) {
                assert!(psk::varicode::encode(c).is_some() && c < 128, "{m:?} {c}");
            }
        }
    }
}

#[test]
fn cw_sends_exactly_the_single_characters_of_the_morse_table() {
    for c in 1u8..128 {
        let morse = c == b' ' || cw::morse::code_of(c as char).is_some();
        assert_eq!(Mode::Cw.sendable(c), morse, "byte {c} ({:?})", c as char);
    }
    for p in macros::PROSIGNS {
        assert!(cw::morse::prosign(p).is_some(), "{p}");
    }
}

#[test]
fn hell_sends_exactly_what_the_font_draws() {
    for c in 1u8..128 {
        assert_eq!(
            Mode::Hell.sendable(c),
            hell::font::glyph(c).is_some(),
            "byte {c} ({:?})",
            c as char
        );
    }
}

/// The text of a full-length macro: worst case for the queue (line feeds
/// where they cost two).
fn full(m: Mode) -> Vec<u8> {
    let unit: &[u8] = if m.sendable(b'\n') { b"E\n" } else { b"E" };
    let mut t = Vec::new();
    while m.cost(&t) + m.cost(unit) <= m.max_len() {
        t.extend_from_slice(unit);
    }
    while m.cost(&t) < m.max_len() {
        t.push(b'E');
    }
    assert_eq!(m.cost(&t), m.max_len());
    t
}

#[test]
fn a_full_length_macro_fits_each_idle_transmitter_whole() {
    for m in ALL {
        let t = full(m);
        let taken = match m {
            Mode::Rtty => rtty::modulator::Modulator::new().send(&t),
            Mode::Psk => psk::modulator::Modulator::new(psk::Mode::Psk31, 12_000, 1500, 8000)
                .unwrap()
                .send(&t),
            Mode::Cw => cw::keyer::Keyer::new(1000).send(std::str::from_utf8(&t).unwrap()),
            Mode::Hell => hell::modulator::Modulator::new().send(&t),
            Mode::Olivia => {
                olivia::modulator::Modulator::new(olivia::Mode::O8_500, 12_000, 1500, 8000)
                    .unwrap()
                    .send(&t)
            }
        };
        assert_eq!(taken, t.len(), "{m:?}");
    }
}
