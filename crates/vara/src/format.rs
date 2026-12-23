//! Everything this crate assumes about VARA HF's on-air format, in one place.
//!
//! None of it was read from VARA itself. It is the "procedure" that
//! vara-by-ear (github.com/whatthebaud/vara-by-ear, MIT, commit 39a44cf)
//! builds in: the generator's arithmetic, the frame layout of each level,
//! the error-correcting code's shape, the checksum and the frame's control
//! byte. The two seeds that VARA draws its tables from are NOT here: they
//! are learned from the received signal ([`crate::seeds`]).
//!
//! When a VARA release changes its format, this is the file to change (see
//! docs/VARA_RX.md, "When VARA changes"). The receiver reads the format
//! only through these items.

/// Which version of this file the learned seeds go with. Saved seeds carry
/// it, and seeds saved under another generation are refused: raise it
/// whenever a change here would draw different tables from the same seeds.
pub const FORMAT_GENERATION: u16 = 1;

/// The generator: a 24-bit linear congruential generator.
pub const LCG_MUL: u32 = 0xFD_43FD;
/// Its increment.
pub const LCG_ADD: u32 = 0xC3_9EC3;
/// Its modulus is 2^24.
pub const LCG_MASK: u32 = 0xFF_FFFF;
/// The generator's reset value. Seeding keeps its low byte and replaces
/// the upper sixteen bits, so there are only 65,536 seeded states.
pub const LCG_RESET: u32 = 0x39_5886;
/// Low byte of every seeded state.
pub const SEEDED_LOW_BYTE: u32 = LCG_RESET & 0xFF;

/// Pilot symbols in every tone-shift frame.
pub const PILOTS: usize = 24;

/// Gray labels: the tone index sent for each bit pattern.
pub const GRAY: [u8; 16] = [0, 1, 3, 2, 7, 6, 4, 5, 15, 14, 12, 13, 8, 9, 11, 10];

/// The kind of modulation of a level, with what the table generator needs.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    /// Tone shift: one tone per symbol, hopping. `sps` is the symbol length
    /// in samples at 3 kHz; tone bin `b` is `b * 3000 / sps` Hz; the frame
    /// uses bins `first..=last` with hops `step` bins apart.
    Fsk {
        sps: u16,
        first: u8,
        last: u8,
        step: u8,
    },
    /// PSK on several carriers (not received by this crate; listed so the
    /// generator stays in step).
    Psk { carriers: u8, markers: u8 },
    /// OFDM (not received by this crate; listed so the generator stays in
    /// step).
    Ofdm {
        carriers: u8,
        markers: u8,
        qam: bool,
        coded: u16,
        first: u8,
    },
}

/// One row of a bandwidth's level table.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Row {
    pub kind: Kind,
    /// Symbols in the frame.
    pub symbols: u16,
    /// Bits a symbol carries.
    pub bps: u8,
    /// Code rate index (see [`rate`] and [`puncture_period`]).
    pub rate: u8,
}

const fn fsk(symbols: u16, sps: u16, first: u8, last: u8, step: u8, bps: u8, rate: u8) -> Row {
    Row {
        kind: Kind::Fsk {
            sps,
            first,
            last,
            step,
        },
        symbols,
        bps,
        rate,
    }
}

const fn psk(symbols: u16, carriers: u8, markers: u8, bps: u8, rate: u8) -> Row {
    Row {
        kind: Kind::Psk { carriers, markers },
        symbols,
        bps,
        rate,
    }
}

const fn ofdm(
    symbols: u16,
    carriers: u8,
    markers: u8,
    bps: u8,
    rate: u8,
    coded: u16,
    first: u8,
) -> Row {
    Row {
        kind: Kind::Ofdm {
            carriers,
            markers,
            qam: false,
            coded,
            first,
        },
        symbols,
        bps,
        rate,
    }
}

/// An OFDM row whose cells are QAM (its markers are drawn differently).
const fn qam(
    symbols: u16,
    carriers: u8,
    markers: u8,
    bps: u8,
    rate: u8,
    coded: u16,
    first: u8,
) -> Row {
    Row {
        kind: Kind::Ofdm {
            carriers,
            markers,
            qam: true,
            coded,
            first,
        },
        symbols,
        bps,
        rate,
    }
}

/// The 500 Hz table, rows 1 to 17. Every row is listed because the tables
/// of a level are drawn after those of all earlier rows.
pub const ROWS_500: [Row; 17] = [
    fsk(125, 128, 54, 74, 2, 3, 2),
    fsk(229, 64, 27, 37, 1, 3, 2),
    fsk(227, 64, 27, 37, 1, 3, 3),
    psk(394, 2, 18, 1, 3),
    psk(395, 2, 18, 2, 3),
    psk(376, 3, 12, 2, 3),
    ofdm(150, 11, 4, 2, 3, 3168, 27),
    ofdm(150, 11, 4, 2, 4, 3168, 27),
    ofdm(150, 11, 4, 2, 6, 3168, 27),
    ofdm(150, 11, 4, 3, 4, 4752, 27),
    ofdm(150, 11, 4, 3, 6, 4752, 27),
    qam(155, 11, 4, 4, 7, 5720, 27),
    qam(155, 11, 4, 5, 6, 7150, 27),
    psk(451, 2, 18, 2, 3),
    // Row 15: the frame after a CQ, carrying the caller's callsign.
    fsk(93, 128, 54, 74, 2, 3, 2),
    qam(51, 11, 4, 5, 6, 2145, 27),
    qam(51, 11, 4, 5, 6, 2145, 27),
];

/// The 2300 Hz table (only its row sizes are used here).
pub const ROWS_2300: [Row; 17] = [
    fsk(125, 128, 33, 96, 2, 3, 2),
    fsk(229, 64, 17, 48, 2, 3, 2),
    fsk(229, 64, 17, 48, 2, 4, 3),
    fsk(396, 32, 9, 24, 1, 4, 3),
    psk(376, 3, 12, 2, 3),
    psk(365, 4, 9, 2, 3),
    psk(355, 6, 6, 2, 3),
    psk(352, 8, 5, 2, 3),
    psk(349, 10, 4, 2, 3),
    ofdm(150, 49, 1, 2, 3, 14406, 8),
    ofdm(150, 49, 1, 2, 4, 14406, 8),
    ofdm(150, 49, 1, 2, 6, 14406, 8),
    ofdm(150, 49, 1, 3, 4, 21609, 8),
    ofdm(150, 49, 1, 3, 6, 21609, 8),
    qam(155, 49, 1, 4, 7, 26068, 8),
    qam(155, 49, 1, 5, 6, 32585, 8),
    qam(51, 11, 4, 5, 6, 2145, 27),
];

/// The 2750 Hz table (only its row sizes are used here).
pub const ROWS_2750: [Row; 17] = [
    fsk(125, 128, 24, 103, 2, 3, 2),
    fsk(229, 64, 12, 51, 2, 3, 2),
    fsk(229, 64, 12, 51, 2, 4, 3),
    fsk(396, 32, 6, 25, 1, 4, 3),
    psk(376, 3, 12, 2, 3),
    psk(365, 4, 9, 2, 3),
    psk(355, 6, 6, 2, 3),
    psk(352, 8, 5, 2, 3),
    psk(349, 10, 4, 2, 3),
    psk(349, 13, 3, 2, 3),
    ofdm(150, 59, 1, 2, 3, 17346, 3),
    ofdm(150, 59, 1, 2, 4, 17346, 3),
    ofdm(150, 59, 1, 2, 6, 17346, 3),
    ofdm(150, 59, 1, 3, 4, 26019, 3),
    ofdm(150, 59, 1, 3, 6, 26019, 3),
    qam(155, 59, 1, 4, 7, 31388, 3),
    qam(155, 59, 1, 5, 6, 39235, 3),
];

/// Row number (1-based) of the callsign frame that follows a CQ.
pub const CALLSIGN_ROW: usize = 15;

/// Code rate (numerator, denominator) of a rate index.
pub const fn rate(index: u8) -> Option<(u16, u16)> {
    match index {
        2 => Some((1, 3)),
        3 => Some((1, 2)),
        4 => Some((2, 3)),
        6 => Some((4, 5)),
        7 => Some((5, 6)),
        _ => None,
    }
}

/// Puncturing period of a rate index: every `p`th step keeps a parity bit
/// of each constituent code (1: all kept).
pub const fn puncture_period(index: u8) -> Option<u16> {
    match index {
        2 => Some(1),
        3 => Some(2),
        4 => Some(4),
        6 => Some(8),
        7 => Some(10),
        _ => None,
    }
}

/// Coded bits a frame of this row carries.
pub const fn coded_bits(row: &Row) -> u32 {
    match row.kind {
        Kind::Fsk { .. } => (row.symbols as u32 - 1 - PILOTS as u32) * row.bps as u32,
        Kind::Psk { carriers, markers } => {
            carriers as u32 * (row.symbols as u32 - 2 - markers as u32) * row.bps as u32
        }
        Kind::Ofdm { coded, .. } => coded as u32,
    }
}

/// Information bits (the turbo code's input) of this row; 0 for an unknown
/// rate index.
pub const fn info_bits(row: &Row) -> u32 {
    match rate(row.rate) {
        Some((num, den)) => (coded_bits(row) - 12) / den as u32 * num as u32,
        None => 0,
    }
}

/// Turbo code tail: three steps per constituent code, each sending its
/// input and parity bit.
pub const TAIL_STEPS: usize = 3;

/// CRC over the frame: CRC-16/GENIBUS (polynomial 0x1021, from 0xFFFF,
/// result inverted), sent big-endian in the last two bytes.
pub const CRC_POLY: u16 = 0x1021;
/// CRC start value.
pub const CRC_INIT: u16 = 0xFFFF;
/// CRC final XOR.
pub const CRC_XOROUT: u16 = 0xFFFF;

/// Byte that ends the payload of a frame that is not full.
pub const END_MARK: u8 = 0x14;
/// Control byte (third from last): the payload fills the frame.
pub const CTRL_FULL: u8 = 0x01;
/// Control byte: the last byte of the field offers the next level.
pub const CTRL_NEXT: u8 = 0x02;
/// Control byte: the payload is text-compressed.
pub const CTRL_COMPRESSED: u8 = 0x20;

/// Bandwidth of a callsign frame's bandwidth code.
pub const fn callsign_bandwidth(code: u8) -> Option<u16> {
    match code {
        1 => Some(500),
        2 => Some(2300),
        3 => Some(2750),
        _ => None,
    }
}

/// One 6-bit callsign character: 1..=26 letters, 27..=36 digits.
pub const fn callsign_char(code: u8) -> Option<u8> {
    match code {
        1..=26 => Some(b'A' + code - 1),
        27..=36 => Some(b'0' + code - 27),
        _ => None,
    }
}
