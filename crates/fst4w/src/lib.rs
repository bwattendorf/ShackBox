//! FST4W-style weak-signal beacon modem for ShackBox: a 50-bit WSPR-type
//! message to 160 channel symbols and back, with a receiver that emits the
//! same spot type WSPR does.
//!
//! FST4W is the WSPR-like beacon variant of the WSJT-X FST4 family, meant
//! for 2200 m, 630 m and HF. From its published description (WSJT-X User
//! Guide and the "FST4 Quick Start" note, <https://wsjt.sourceforge.io/>;
//! see `docs/cloud/fst4w.md`), a transmission is:
//!
//! - the same 50-bit payload as WSPR (callsign, 4-character grid, power in
//!   dBm): packed by [`wspr::pack`] and read back by [`wspr::unpack`];
//! - a 24-bit CRC over the payload ([`crc`]), giving 74 information bits;
//! - a (240, 74) LDPC code ([`ldpc`]) to 240 coded bits;
//! - 160 channel symbols of 4-GFSK: 120 carry the 240 coded bits (two
//!   Gray-coded bits each) and 40 are sync, in five eight-symbol words;
//! - four sub-modes by sequence length: FST4W-120, -300, -900 and -1800,
//!   with the symbol lengths and tone spacings of [`Submode`].
//!
//! What is faithful to the published description and what is ShackBox's own
//! (so that none of WSJT-X's GPL source is used) is set out fully in
//! `docs/cloud/fst4w.md`. In short: the payload, CRC polynomial, sub-mode
//! timing, 4-GFSK waveform and the 160/120/40 framing follow the
//! description; the LDPC matrix and the five sync words are ShackBox's own,
//! because WSJT-X's are fixed data in its GPL source, not rules that can be
//! rebuilt. The encoder and decoder here therefore interoperate with each
//! other, not with WSJT-X FST4W.
//!
//! `no_std`, no allocation, no floats across any C boundary. Nothing here
//! keys a radio.
#![cfg_attr(not(test), no_std)]

pub mod crc;
pub mod ldpc;
pub mod modulator;
pub mod rx;

pub use wspr::{Message, Packed};

/// Channel symbols in a transmission.
pub const SYMBOLS: usize = 160;
/// Symbols that carry data (two bits each).
pub const DATA_SYMBOLS: usize = 120;
/// Sync symbols (five words of eight).
pub const SYNC_SYMBOLS: usize = SYMBOLS - DATA_SYMBOLS;
/// Payload bits (as WSPR).
pub const PAYLOAD_BITS: usize = 50;
/// Information bits (payload + CRC).
pub const INFO_BITS: usize = ldpc::K;
/// Coded bits (two per data symbol).
pub const CODED_BITS: usize = ldpc::N;

/// A sub-mode: its transmit/receive sequence length in seconds, the symbol
/// length in microseconds and the tone spacing in millihertz. The values are
/// the published FST4W figures; the symbol length is the sequence's active
/// part divided by the 160 symbols.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Submode {
    /// 120 s sequence: 1.46 Hz tones, 0.683 s symbols.
    S120,
    /// 300 s sequence: 0.558 Hz tones, 1.792 s symbols.
    S300,
    /// 900 s sequence: 0.180 Hz tones, 5.547 s symbols.
    S900,
    /// 1800 s sequence: 0.089 Hz tones, 11.2 s symbols.
    S1800,
}

impl Submode {
    /// Sequence length, seconds.
    pub const fn period_s(self) -> u32 {
        match self {
            Submode::S120 => 120,
            Submode::S300 => 300,
            Submode::S900 => 900,
            Submode::S1800 => 1800,
        }
    }

    /// Symbol length in microseconds (published figures, rounded).
    pub const fn symbol_us(self) -> u32 {
        match self {
            Submode::S120 => 682_667,
            Submode::S300 => 1_792_000,
            Submode::S900 => 5_547_000,
            Submode::S1800 => 11_200_000,
        }
    }

    /// Tone spacing (and keying rate) in millihertz.
    pub const fn tone_mhz(self) -> u32 {
        match self {
            Submode::S120 => 1465,
            Submode::S300 => 558,
            Submode::S900 => 180,
            Submode::S1800 => 89,
        }
    }

    /// Tone spacing in hertz.
    pub fn tone_hz(self) -> f32 {
        self.tone_mhz() as f32 / 1000.0
    }
}

/// The five eight-symbol sync words (tones 0..=3). ShackBox's own, chosen so
/// their autocorrelation has a single sharp peak; documented, not from any
/// FST4W data (see `docs/cloud/fst4w.md`).
pub const SYNC_WORDS: [[u8; 8]; 5] = [
    [0, 1, 3, 2, 1, 0, 2, 3],
    [1, 2, 0, 3, 2, 3, 1, 0],
    [3, 0, 2, 1, 3, 2, 0, 1],
    [2, 3, 1, 0, 0, 1, 3, 2],
    [0, 2, 3, 1, 2, 0, 1, 3],
];

/// True at the 40 sync symbol positions. The frame is five blocks, each an
/// eight-symbol sync word then 24 data symbols.
pub const fn is_sync(pos: usize) -> bool {
    pos % 32 < 8
}

const fn sync_word_at(pos: usize) -> (usize, usize) {
    (pos / 32, pos % 32)
}

/// Gray code of a two-bit value.
pub const fn gray(v: u8) -> u8 {
    v ^ (v >> 1)
}

/// Inverse Gray code of a two-bit value.
pub const fn ungray(t: u8) -> u8 {
    // For two bits: 0->0, 1->1, 2->3, 3->2 and its own inverse pattern.
    match t & 3 {
        0 => 0,
        1 => 1,
        2 => 3,
        _ => 2,
    }
}

/// The 74 information bits of a packed message: 50 payload bits (the first
/// is bit 49 of [`Packed::bits`]) then the 24-bit CRC, most significant
/// first.
pub fn info_bits(p: Packed) -> [u8; INFO_BITS] {
    let mut info = [0u8; INFO_BITS];
    let bits = p.bits();
    for (i, o) in info[..PAYLOAD_BITS].iter_mut().enumerate() {
        *o = ((bits >> (49 - i)) & 1) as u8;
    }
    let c = crc::crc24(&info[..PAYLOAD_BITS]);
    for (i, o) in info[PAYLOAD_BITS..].iter_mut().enumerate() {
        *o = ((c >> (crc::BITS - 1 - i)) & 1) as u8;
    }
    info
}

/// The 50 payload bits of 74 information bits back to a packed message, if
/// the CRC agrees. `None` if it does not.
pub fn message_from_info(info: &[u8; INFO_BITS]) -> Option<Message> {
    let want = crc::crc24(&info[..PAYLOAD_BITS]);
    let mut got = 0u32;
    for &b in &info[PAYLOAD_BITS..] {
        got = (got << 1) | (b as u32 & 1);
    }
    if got != want {
        return None;
    }
    let mut bits = 0u64;
    for &b in &info[..PAYLOAD_BITS] {
        bits = (bits << 1) | (b as u64 & 1);
    }
    wspr::unpack(Packed::from_bits(bits))
}

/// The 240 coded bits of a packed message.
pub fn coded_bits(p: Packed) -> [u8; CODED_BITS] {
    ldpc::Code::new().encode(&info_bits(p))
}

/// The 160 channel tone numbers (0..=3) of a packed message: the five sync
/// words in place and the 120 data symbols carrying the coded bits.
pub fn tones(p: Packed) -> [u8; SYMBOLS] {
    let ch = coded_bits(p);
    let mut t = [0u8; SYMBOLS];
    let mut d = 0usize;
    for (pos, o) in t.iter_mut().enumerate() {
        if is_sync(pos) {
            let (w, off) = sync_word_at(pos);
            *o = SYNC_WORDS[w][off];
        } else {
            let v = (ch[2 * d] << 1) | ch[2 * d + 1];
            *o = gray(v);
            d += 1;
        }
    }
    t
}

/// Callsign, grid and power straight to the 160 tone numbers.
pub fn tones_for(call: &str, grid: &str, dbm: i8) -> Result<[u8; SYMBOLS], wspr::Error> {
    Ok(tones(wspr::pack(call, grid, dbm)?))
}

/// Soft log-likelihood ratios (positive means the bit is 0, the sign the
/// LDPC decoder wants) for the 240 coded bits, from the four tone amplitudes
/// of each of the 120 data symbols (any non-negative scale; `scale` sets the
/// output magnitude). Max-log over the Gray-mapped tones.
pub fn llr_from_amps(amps: &[[f32; 4]; DATA_SYMBOLS], scale: f32) -> [f32; CODED_BITS] {
    let mut llr = [0.0f32; CODED_BITS];
    for (d, a) in amps.iter().enumerate() {
        // Amplitude by two-bit value (undo the Gray map).
        let av = [
            a[gray(0) as usize],
            a[gray(1) as usize],
            a[gray(2) as usize],
            a[gray(3) as usize],
        ];
        // High bit: 0 for values {0,1}, 1 for {2,3}.
        let hi = av[0].max(av[1]) - av[2].max(av[3]);
        // Low bit: 0 for values {0,2}, 1 for {1,3}.
        let lo = av[0].max(av[2]) - av[1].max(av[3]);
        llr[2 * d] = hi * scale;
        llr[2 * d + 1] = lo * scale;
    }
    llr
}

/// Decode a message from the 120 data symbols' tone amplitudes. `None` if the
/// CRC fails after decoding.
pub fn decode_amps(
    code: &ldpc::Code,
    amps: &[[f32; 4]; DATA_SYMBOLS],
    scale: f32,
) -> Option<Message> {
    let llr = llr_from_amps(amps, scale);
    let (info, _ok) = code.decode(&llr);
    message_from_info(&info)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_frame_has_forty_sync_and_a_hundred_and_twenty_data() {
        let n_sync = (0..SYMBOLS).filter(|&p| is_sync(p)).count();
        assert_eq!(n_sync, SYNC_SYMBOLS);
        assert_eq!(SYMBOLS - n_sync, DATA_SYMBOLS);
        let t = tones_for("W1BAW", "FN42", 37).unwrap();
        let mut d = 0;
        for (pos, &tone) in t.iter().enumerate() {
            assert!(tone <= 3);
            if is_sync(pos) {
                let (w, off) = (pos / 32, pos % 32);
                assert_eq!(tone, SYNC_WORDS[w][off]);
            } else {
                d += 1;
            }
        }
        assert_eq!(d, DATA_SYMBOLS);
    }

    #[test]
    fn gray_round_trips() {
        for v in 0u8..4 {
            assert_eq!(ungray(gray(v)), v);
        }
    }

    #[test]
    fn info_bits_round_trip_through_crc() {
        for (call, grid, dbm) in [
            ("W1BAW", "FN42", 37),
            ("K1ABC", "FN20", 30),
            ("AA1AA", "RR73", 60),
        ] {
            let p = wspr::pack(call, grid, dbm).unwrap();
            let info = info_bits(p);
            let m = message_from_info(&info).unwrap();
            assert_eq!(m.call(), call);
            assert_eq!(m.grid(), grid);
            assert_eq!(m.dbm, dbm);
        }
    }

    #[test]
    fn a_wrong_crc_is_rejected() {
        let p = wspr::pack("W1BAW", "FN42", 37).unwrap();
        let mut info = info_bits(p);
        info[60] ^= 1; // flip a CRC bit
        assert!(message_from_info(&info).is_none());
    }

    #[test]
    fn clean_tone_amplitudes_decode() {
        // Build tones, turn each into a clean amplitude vector, decode.
        let code = ldpc::Code::new();
        for (call, grid, dbm) in [("W1BAW", "FN42", 37), ("K1ABC", "FN20", 30)] {
            let p = wspr::pack(call, grid, dbm).unwrap();
            let t = tones(p);
            let mut amps = [[0.0f32; 4]; DATA_SYMBOLS];
            let mut d = 0;
            for (pos, &tone) in t.iter().enumerate() {
                if !is_sync(pos) {
                    amps[d][tone as usize] = 1.0;
                    d += 1;
                }
            }
            let m = decode_amps(&code, &amps, 8.0).unwrap();
            assert_eq!(m.call(), call);
            assert_eq!(m.grid(), grid);
            assert_eq!(m.dbm, dbm);
        }
    }
}
