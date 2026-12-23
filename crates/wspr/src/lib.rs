//! WSPR (type 1 messages) for ShackBox: from callsign, grid and power to the
//! 162 channel symbols.
//!
//! Written from the published protocol description ("The WSPR Coding
//! Process", K1JT), not from any GPL implementation.
//!
//! - [`pack`] / [`unpack`]: callsign (28 bits), 4-character grid and power
//!   in dBm (22 bits) to the 50-bit message and back.
//! - [`encode`]: 50 bits + 31 zero tail bits, rate 1/2 constraint length 32
//!   convolutional code, bit-reversal interleave, then the sync vector:
//!   162 symbols, each 0..=3.
//!
//! Timing: a symbol lasts 8192/12000 s (0.6827 s); tone `n` is `n` steps of
//! 12000/8192 Hz (1.4648 Hz) above the base; a transmission is 162 symbols,
//! about 110.6 s, starting 1 s into an even UTC minute. See [`TONE_STEP_MHZ`]
//! and [`tone_offset_mhz`]; this crate does no audio or float maths.
//!
//! `no_std`, no allocation, no floats.
#![cfg_attr(not(test), no_std)]

/// Channel symbols in a transmission.
pub mod decode;
pub mod modulator;
pub mod rx;

pub const SYMBOLS: usize = 162;
/// Symbol length in samples at [`SYMBOL_RATE_HZ`]: 8192 at 12 kHz.
pub const SYMBOL_SAMPLES: u32 = 8192;
/// The rate the symbol length is defined at.
pub const SYMBOL_RATE_HZ: u32 = 12_000;
/// Symbol length in microseconds (8192/12000 s = 682.667 ms), rounded.
pub const SYMBOL_US: u32 = 682_667;
/// Tone spacing in millihertz: 12000/8192 Hz = 1.46484 Hz, rounded.
pub const TONE_STEP_MHZ: u32 = 1465;
/// Whole transmission, milliseconds (162 symbols, 110.592 s).
pub const DURATION_MS: u32 = 110_592;

/// Offset of tone `sym` (0..=3) above the base frequency in millihertz,
/// exact to the millihertz: `sym * 12000 / 8192` Hz, rounded.
pub const fn tone_offset_mhz(sym: u8) -> u32 {
    ((sym as u32) * 12_000_000 + 4096) / 8192
}

/// Why a message could not be packed.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Error {
    /// Callsign empty, longer than 6, or not in the form letter/digit +
    /// letter/digit + digit + up to three letters (type 1 messages).
    BadCall,
    /// Grid not 4 characters of the form AA00 with letters A..R.
    BadGrid,
    /// Power not one of 0, 3, 7, 10, ... 60 dBm.
    BadPower,
}

/// A packed message: 28 bits of callsign and 22 bits of grid and power.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Packed {
    pub call: u32,
    pub grid_power: u32,
}

impl Packed {
    /// The 50 message bits as sent (the first in bit 49): 28 of `call`,
    /// then 22 of `grid_power`.
    pub const fn bits(self) -> u64 {
        ((self.call as u64 & 0x0FFF_FFFF) << 22) | (self.grid_power as u64 & 0x3F_FFFF)
    }

    /// The other way: the low 50 bits of `b`, the first sent in bit 49.
    pub const fn from_bits(b: u64) -> Packed {
        Packed {
            call: ((b >> 22) & 0x0FFF_FFFF) as u32,
            grid_power: (b & 0x3F_FFFF) as u32,
        }
    }
}

fn char_code(c: u8) -> Option<u32> {
    match c {
        b'0'..=b'9' => Some((c - b'0') as u32),
        b'A'..=b'Z' => Some((c - b'A') as u32 + 10),
        b' ' => Some(36),
        _ => None,
    }
}

/// Valid powers: the last digit is 0, 3 or 7.
pub const fn power_ok(dbm: i8) -> bool {
    dbm >= 0 && dbm <= 60 && matches!(dbm % 10, 0 | 3 | 7)
}

/// Pack a type 1 message. `call` is up to six characters (case ignored),
/// `grid` four characters like "FN43", `dbm` 0..=60 ending in 0, 3 or 7.
pub fn pack(call: &str, grid: &str, dbm: i8) -> Result<Packed, Error> {
    // Callsign, six characters with the digit third: a call with the digit
    // second ("W1BAW") gets a space in front.
    let cb = call.as_bytes();
    if cb.is_empty() || cb.len() > 6 {
        return Err(Error::BadCall);
    }
    let mut c = [b' '; 6];
    let shift = if cb.len() >= 3 && cb[2].is_ascii_digit() {
        0
    } else if cb.len() >= 2 && cb[1].is_ascii_digit() {
        1
    } else {
        return Err(Error::BadCall);
    };
    if cb.len() + shift > 6 {
        return Err(Error::BadCall);
    }
    for (i, &b) in cb.iter().enumerate() {
        c[i + shift] = b.to_ascii_uppercase();
    }
    let c1 = char_code(c[0]).ok_or(Error::BadCall)?; // 0..=36
    let c2 = char_code(c[1]).ok_or(Error::BadCall)?;
    if c2 > 35 || !c[2].is_ascii_digit() {
        return Err(Error::BadCall);
    }
    let c3 = (c[2] - b'0') as u32;
    let mut tail = [0u32; 3];
    for (t, &b) in tail.iter_mut().zip(&c[3..]) {
        *t = match b {
            b'A'..=b'Z' => (b - b'A') as u32,
            b' ' => 26,
            _ => return Err(Error::BadCall),
        };
    }
    let n1 = ((((c1 * 36 + c2) * 10 + c3) * 27 + tail[0]) * 27 + tail[1]) * 27 + tail[2];

    // Grid: AA00..RR99 to a number below 32400.
    let g = grid.as_bytes();
    if g.len() != 4 {
        return Err(Error::BadGrid);
    }
    let (l1, l2) = (g[0].to_ascii_uppercase(), g[1].to_ascii_uppercase());
    if !(b'A'..=b'R').contains(&l1)
        || !(b'A'..=b'R').contains(&l2)
        || !g[2].is_ascii_digit()
        || !g[3].is_ascii_digit()
    {
        return Err(Error::BadGrid);
    }
    let (a, b) = ((l1 - b'A') as u32, (l2 - b'A') as u32);
    let (d1, d2) = ((g[2] - b'0') as u32, (g[3] - b'0') as u32);
    let ng = (179 - 10 * a - d1) * 180 + 10 * b + d2;

    if !power_ok(dbm) {
        return Err(Error::BadPower);
    }
    Ok(Packed {
        call: n1,
        grid_power: ng * 128 + dbm as u32 + 64,
    })
}

/// A message back from its packed form: callsign (trimmed, up to 6
/// characters), grid and power.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Message {
    pub call: [u8; 6],
    pub call_len: usize,
    pub grid: [u8; 4],
    pub dbm: i8,
}

impl Message {
    pub fn call(&self) -> &str {
        core::str::from_utf8(&self.call[..self.call_len]).unwrap_or("")
    }
    pub fn grid(&self) -> &str {
        core::str::from_utf8(&self.grid).unwrap_or("")
    }
}

/// Undo [`pack`]. `None` if the numbers are not a type 1 message.
pub fn unpack(p: Packed) -> Option<Message> {
    let mut n = p.call;
    if n >= 37 * 36 * 10 * 27 * 27 * 27 {
        return None;
    }
    let mut c = [b' '; 6];
    for i in (3..6).rev() {
        let v = (n % 27) as u8;
        n /= 27;
        c[i] = if v == 26 { b' ' } else { b'A' + v };
    }
    c[2] = b'0' + (n % 10) as u8;
    n /= 10;
    let sym = |v: u32| -> u8 {
        if v < 10 {
            b'0' + v as u8
        } else if v < 36 {
            b'A' + (v - 10) as u8
        } else {
            b' '
        }
    };
    c[1] = sym(n % 36);
    n /= 36;
    c[0] = sym(n);
    let start = usize::from(c[0] == b' ');
    let mut call = [b' '; 6];
    let len = 6 - start;
    call[..len].copy_from_slice(&c[start..]);
    let mut call_len = len;
    while call_len > 0 && call[call_len - 1] == b' ' {
        call_len -= 1;
    }

    let dbm = (p.grid_power % 128) as i32 - 64;
    let ng = p.grid_power / 128;
    if ng >= 180 * 180 || !(0..=60).contains(&dbm) {
        return None;
    }
    let (hi, lo) = (ng / 180, ng % 180);
    let (a, d1) = ((179 - hi) / 10, (179 - hi) % 10);
    let (b, d2) = (lo / 10, lo % 10);
    Some(Message {
        call,
        call_len,
        grid: [
            b'A' + a as u8,
            b'A' + b as u8,
            b'0' + d1 as u8,
            b'0' + d2 as u8,
        ],
        dbm: dbm as i8,
    })
}

/// The 162-bit synchronisation vector: the low bit of every symbol.
pub const SYNC: [u8; SYMBOLS] = [
    1, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0,
    0, 0, 1, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 0, 1, 1, 0, 1, 0,
    0, 0, 0, 1, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 0, 1, 0, 0, 1, 0, 1, 1, 0, 0, 0, 1, 1, 0, 1, 0, 1, 0,
    0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 1, 1, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 0, 1, 1, 1,
    0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 1, 0, 1, 1, 0, 0, 0, 1, 1, 0,
    0, 0,
];

/// The two generator polynomials of the K = 32, rate 1/2 code.
const POLY: [u32; 2] = [0xF2D0_5351, 0xE461_3C47];

/// Message bits plus 31 zero bits, convolutionally encoded to 162 bits,
/// then interleaved (bit-reversal order of an 8-bit counter).
pub fn fec_bits(p: Packed) -> [u8; SYMBOLS] {
    // 50 message bits, MSB first: 28 of call then 22 of grid/power; then 31
    // zeros: 81 input bits.
    let mut input = [0u8; 81];
    for (i, b) in input[..28].iter_mut().enumerate() {
        *b = ((p.call >> (27 - i)) & 1) as u8;
    }
    for (i, b) in input[28..50].iter_mut().enumerate() {
        *b = ((p.grid_power >> (21 - i)) & 1) as u8;
    }
    let mut coded = [0u8; SYMBOLS];
    let mut reg = 0u32;
    for (i, &b) in input.iter().enumerate() {
        reg = (reg << 1) | b as u32;
        coded[2 * i] = (reg & POLY[0]).count_ones() as u8 & 1;
        coded[2 * i + 1] = (reg & POLY[1]).count_ones() as u8 & 1;
    }
    let mut out = [0u8; SYMBOLS];
    let mut k = 0;
    for i in 0..256u32 {
        let j = (i as u8).reverse_bits() as usize;
        if j < SYMBOLS {
            out[j] = coded[k];
            k += 1;
        }
    }
    out
}

/// The 162 channel symbols (0..=3) of a packed message.
pub fn encode(p: Packed) -> [u8; SYMBOLS] {
    let bits = fec_bits(p);
    let mut s = [0u8; SYMBOLS];
    for ((o, &sync), &b) in s.iter_mut().zip(&SYNC).zip(&bits) {
        *o = sync + 2 * b;
    }
    s
}

/// Callsign, grid and power straight to the 162 symbols.
pub fn symbols(call: &str, grid: &str, dbm: i8) -> Result<[u8; SYMBOLS], Error> {
    Ok(encode(pack(call, grid, dbm)?))
}
