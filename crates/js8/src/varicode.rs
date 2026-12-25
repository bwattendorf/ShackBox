//! JS8's message-layer codebooks and packings, ported from JS8Core's
//! `src/protocol/varicode_tables.hpp`, `varicode_bits.cpp`,
//! `varicode_callsign.cpp`, `varicode_commands.cpp`, `varicode_policy.hpp`
//! (MIT; "This file is part of jsc, extracted from JS8Call. Copyright (C)
//! 2018 Jordan Sherer"; see `LICENSE-js8core`): the Huffman code, the
//! directed commands and their numbers, the group calls, the callsign,
//! grid and compound-callsign packings, the command byte and the message
//! checksums. The tables are wire identities, kept as they are.

use crate::text::Text;

/// The Huffman code for normal-speed text frames (JS8Core `kHuffman`):
/// character, then its code as `0`/`1`.
pub const HUFFMAN: [(u8, &str); 44] = [
    (b' ', "01"),
    (b'E', "100"),
    (b'T', "1101"),
    (b'A', "0011"),
    (b'O', "11111"),
    (b'I', "11100"),
    (b'N', "10111"),
    (b'S', "10100"),
    (b'H', "00011"),
    (b'R', "00000"),
    (b'D', "111011"),
    (b'L', "110011"),
    (b'C', "110001"),
    (b'U', "101101"),
    (b'M', "101011"),
    (b'W', "001011"),
    (b'F', "001001"),
    (b'G', "000101"),
    (b'Y', "000011"),
    (b'P', "1111011"),
    (b'B', "1111001"),
    (b'.', "1110100"),
    (b'V', "1100101"),
    (b'K', "1100100"),
    (b'-', "1100001"),
    (b'+', "1100000"),
    (b'?', "1011001"),
    (b'!', "1011000"),
    (b'"', "1010101"),
    (b'X', "1010100"),
    (b'0', "0010101"),
    (b'J', "0010100"),
    (b'1', "0010001"),
    (b'Q', "0010000"),
    (b'2', "0001001"),
    (b'Z', "0001000"),
    (b'3', "0000101"),
    (b'5', "0000100"),
    (b'4', "11110101"),
    (b'9', "11110100"),
    (b'8', "11110001"),
    (b'6', "11110000"),
    (b'7', "11101011"),
    (b'/', "11101010"),
];

/// The Huffman code of `c`, if it has one.
pub fn huffman_code(c: u8) -> Option<&'static str> {
    HUFFMAN.iter().find(|e| e.0 == c).map(|e| e.1)
}

/// The directed commands and their numbers, in JS8Core's order
/// (`kDirectedCommands`; a number's first entry is the one shown).
pub const COMMANDS: [(&str, i8); 40] = [
    (" HEARTBEAT", -1),
    (" HB", -1),
    (" CQ", -1),
    (" SNR?", 0),
    ("?", 0),
    (" DIT DIT", 1),
    (" HEARING?", 3),
    (" GRID?", 4),
    (">", 5),
    (" STATUS?", 6),
    (" STATUS", 7),
    (" HEARING", 8),
    (" MSG", 9),
    (" MSG TO:", 10),
    (" QUERY", 11),
    (" QUERY MSGS", 12),
    (" QUERY MSGS?", 12),
    (" QUERY CALL", 13),
    (" GRID", 15),
    (" INFO?", 16),
    (" INFO", 17),
    (" FB", 18),
    (" HW CPY?", 19),
    (" SK", 20),
    (" RR", 21),
    (" QSL?", 22),
    (" QSL", 23),
    (" CMD", 24),
    (" SNR", 25),
    (" NO", 26),
    (" YES", 27),
    (" 73", 28),
    (" NACK", 2),
    (" ACK", 14),
    (" HEARTBEAT SNR", 29),
    (" AGN?", 30),
    ("  ", 31),
    (" ", 31),
    // Padding so the table is a fixed array; never matched (no text is
    // empty after parsing a command).
    ("", i8::MIN),
    ("", i8::MIN),
];

/// The number of a command spelling, if it is one.
pub fn command_number(key: &[u8]) -> Option<i8> {
    if key.is_empty() {
        return None;
    }
    COMMANDS.iter().find(|e| e.0.as_bytes() == key).map(|e| e.1)
}

/// The spelling shown for a command number (its first entry).
pub fn command_name(num: i8) -> Option<&'static str> {
    COMMANDS
        .iter()
        .find(|e| e.1 == num && !e.0.is_empty())
        .map(|e| e.0)
}

/// Commands that carry a signal report (SNR, HEARTBEAT SNR).
pub fn is_snr_command(num: i8) -> bool {
    num == 25 || num == 29
}

/// JS8Core `policy::accepts_directed_command`.
pub fn command_allowed(num: i8) -> bool {
    (-1..=31).contains(&num)
}

/// JS8Core `policy::requests_response`.
pub fn command_autoreply(num: i8) -> bool {
    matches!(
        num,
        0 | 3 | 4 | 6 | 16 | 30 | 11 | 12 | 13 | 9 | 10 | 2 | 14
    )
}

/// JS8Core `policy::buffers_following_data`.
pub fn command_buffered(num: i8) -> bool {
    matches!(num, 5 | 9 | 10 | 11 | 12 | 13 | 15 | 24)
}

/// JS8Core `policy::trailing_checksum_bits`.
pub fn command_checksum_bits(num: i8) -> u32 {
    match num {
        5 | 9 | 10 | 11 | 12 | 13 | 24 => 16,
        _ => 0,
    }
}

/// The group calls and other base names, in wire order (JS8Core
/// `base_calls`): number `BASE_CALLS + 1 + i`.
pub const GROUPS: [&str; 54] = [
    "<....>",
    "@ALLCALL",
    "@JS8NET",
    "@DX/NA",
    "@DX/SA",
    "@DX/EU",
    "@DX/AS",
    "@DX/AF",
    "@DX/OC",
    "@DX/AN",
    "@REGION/1",
    "@REGION/2",
    "@REGION/3",
    "@GROUP/0",
    "@GROUP/1",
    "@GROUP/2",
    "@GROUP/3",
    "@GROUP/4",
    "@GROUP/5",
    "@GROUP/6",
    "@GROUP/7",
    "@GROUP/8",
    "@GROUP/9",
    "@COMMAND",
    "@CONTROL",
    "@NET",
    "@NTS",
    "@RESERVE/0",
    "@RESERVE/1",
    "@RESERVE/2",
    "@RESERVE/3",
    "@RESERVE/4",
    "@APRSIS",
    "@RAGCHEW",
    "@JS8",
    "@EMCOMM",
    "@ARES",
    "@MARS",
    "@AMRRON",
    "@RACES",
    "@RAYNET",
    "@RADAR",
    "@SKYWARN",
    "@CQ",
    "@HB",
    "@QSO",
    "@QSOPARTY",
    "@CONTEST",
    "@FIELDDAY",
    "@SOTA",
    "@IOTA",
    "@POTA",
    "@QRP",
    "@QRO",
];

/// Packed standard callsigns below this; the base names above it.
pub const BASE_CALLS: u32 = 37 * 36 * 10 * 27 * 27 * 27;

/// The number of a base name (group), if `s` is one.
pub fn group_number(s: &[u8]) -> Option<u32> {
    GROUPS
        .iter()
        .position(|g| g.as_bytes() == s)
        .map(|i| BASE_CALLS + 1 + i as u32)
}

/// CQ kinds by number (JS8Core `kCqTypes`).
pub const CQ_TYPES: [&str; 8] = [
    "CQ CQ CQ",
    "CQ DX",
    "CQ QRP",
    "CQ CONTEST",
    "CQ FIELD",
    "CQ FD",
    "CQ CQ",
    "CQ",
];

/// Grid numbers: 180 x 180 four-character squares, then commands from
/// `USER_GRID_START`, and `MAX_GRID` for none.
pub const BASE_GRIDS: u16 = 180 * 180;
pub const USER_GRID_START: u16 = BASE_GRIDS + 10;
pub const MAX_GRID: u16 = (1 << 15) - 1;

/// Characters of callsign packings (JS8Core `kAlphanumeric`).
pub const ALPHANUMERIC: &[u8; 39] = b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ /@";
/// The checksum alphabet (JS8Core `kAlphabet`, base 41).
pub const ALPHABET41: &[u8; 41] = b"0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ+-./?";

fn an_index(c: u8) -> Option<u32> {
    ALPHANUMERIC.iter().position(|&a| a == c).map(|i| i as u32)
}

fn is_upper(c: u8) -> bool {
    c.is_ascii_uppercase()
}

fn is_digit(c: u8) -> bool {
    c.is_ascii_digit()
}

fn valid_block(t: &[u8; 6]) -> bool {
    let up_dig_sp = |c: u8| c == b' ' || c.is_ascii_alphanumeric();
    let up_sp = |c: u8| c == b' ' || is_upper(c);
    up_dig_sp(t[0])
        && up_dig_sp(t[1])
        && is_digit(t[2])
        && up_sp(t[3])
        && up_sp(t[4])
        && up_sp(t[5])
}

/// A standard callsign (or base name) as 28 bits; 0 if it does not fit.
/// `/P` is taken off and reported (JS8Core `pack_callsign`).
pub fn pack_callsign(call: &[u8], portable: &mut bool) -> u32 {
    if let Some(g) = group_number(call) {
        return g;
    }
    let mut c: Text<16> = Text::new();
    let mut s = call;
    if s.len() > 2 && s.ends_with(b"/P") {
        s = &s[..s.len() - 2];
        *portable = true;
    }
    if !c.push_bytes(s) {
        return 0;
    }
    // Legacy allocations with abbreviated prefixes.
    if c.as_bytes().starts_with(b"3DA0") {
        c.drop_front(4);
        if !c.prepend(b"3D0") {
            return 0;
        }
    }
    if c.as_bytes().starts_with(b"3X") && c.len() > 2 && c.as_bytes()[2].is_ascii_alphabetic() {
        c.drop_front(2);
        if !c.prepend(b"Q") {
            return 0;
        }
    }
    let s = c.as_bytes();
    if s.len() < 2 || s.len() > 6 {
        return 0;
    }
    // Candidate 6-character blocks, in JS8Core's order.
    let mut tries: [[u8; 6]; 3] = [[b' '; 6]; 3];
    let mut n = 0;
    if s.len() == 6 {
        tries[0].copy_from_slice(s);
        n = 1;
    } else {
        // The callsign itself (shorter than 6, never valid), then the
        // padded forms.
        let mut a = [b' '; 6];
        a[1..1 + s.len()].copy_from_slice(s);
        let mut b = [b' '; 6];
        b[..s.len()].copy_from_slice(s);
        match s.len() {
            2 => {
                tries[0] = a;
                n = 1;
            }
            3..=5 => {
                tries[0] = a;
                tries[1] = b;
                n = 2;
            }
            _ => {}
        }
    }
    let Some(block) = tries[..n].iter().find(|t| valid_block(t)) else {
        return 0;
    };
    let idx = |c: u8| an_index(c).unwrap_or(0);
    let mut p = idx(block[0]);
    p = 36 * p + idx(block[1]);
    p = 10 * p + idx(block[2]);
    p = 27 * p + idx(block[3]).wrapping_sub(10);
    p = 27 * p + idx(block[4]).wrapping_sub(10);
    p = 27 * p + idx(block[5]).wrapping_sub(10);
    p
}

/// The callsign (or base name) of 28 bits.
pub fn unpack_callsign(mut v: u32, portable: bool) -> Text<16> {
    let mut out: Text<16> = Text::new();
    if v > BASE_CALLS {
        let i = (v - BASE_CALLS - 1) as usize;
        if let Some(g) = GROUPS.get(i) {
            out.push_str(g);
            return out;
        }
    }
    let mut w = [0u8; 6];
    let at = |i: u32| ALPHANUMERIC[(i as usize) % ALPHANUMERIC.len()];
    w[5] = at(v % 27 + 10);
    v /= 27;
    w[4] = at(v % 27 + 10);
    v /= 27;
    w[3] = at(v % 27 + 10);
    v /= 27;
    w[2] = at(v % 10);
    v /= 10;
    w[1] = at(v % 36);
    v /= 36;
    w[0] = at(v);
    let mut call: Text<16> = Text::new();
    call.push_bytes(&w);
    if call.as_bytes().starts_with(b"3D0") {
        call.drop_front(3);
        call.prepend(b"3DA0");
    }
    if call.as_bytes().starts_with(b"Q")
        && call.len() > 1
        && call.as_bytes()[1].is_ascii_alphabetic()
    {
        call.drop_front(1);
        call.prepend(b"3X");
    }
    out.push_bytes(crate::text::trim(call.as_bytes()));
    if portable {
        out.push_bytes(b"/P");
    }
    out
}

const RADIX50: [u64; 11] = [39, 38, 38, 2, 38, 38, 38, 2, 38, 38, 38];

/// A compound callsign (up to 9 characters and slashes) as 50 bits
/// (JS8Core `pack_alphanumeric50`).
pub fn pack_alphanumeric50(value: &[u8]) -> u64 {
    let mut c: Text<32> = Text::new();
    for &ch in value {
        if an_index(ch).is_some() && !c.push(ch) {
            return 0;
        }
    }
    if c.len() > 3 && c.as_bytes()[3] != b'/' {
        c.insert(3, b' ');
    }
    if c.len() > 7 && c.as_bytes()[7] != b'/' {
        c.insert(7, b' ');
    }
    while c.len() < 11 {
        c.push(b' ');
    }
    let s = c.as_bytes();
    let mut p = 0u64;
    for (i, &r) in RADIX50.iter().enumerate() {
        let d = if i == 3 || i == 7 {
            (s[i] == b'/') as u64
        } else {
            an_index(s[i]).unwrap_or(0) as u64
        };
        p = p.wrapping_mul(r).wrapping_add(d);
    }
    p
}

/// The compound callsign of 50 bits, spaces taken out.
pub fn unpack_alphanumeric50(mut p: u64) -> Text<16> {
    let mut w = [0u8; 11];
    for i in (0..11).rev() {
        let d = p % RADIX50[i];
        p /= RADIX50[i];
        w[i] = if i == 3 || i == 7 {
            if d != 0 {
                b'/'
            } else {
                b' '
            }
        } else {
            ALPHANUMERIC[(d as usize) % ALPHANUMERIC.len()]
        };
    }
    let mut out = Text::new();
    for &c in &w {
        if c != b' ' {
            out.push(c);
        }
    }
    out
}

/// A four-character grid square's number (JS8Core `pack_grid`, the same
/// value in integers); `MAX_GRID` if shorter than four or not a square.
pub fn pack_grid(grid: &[u8]) -> u16 {
    let g = crate::text::trim(grid);
    if g.len() < 4 {
        return MAX_GRID;
    }
    let (a, b) = (g[0].to_ascii_uppercase(), g[1].to_ascii_uppercase());
    if !(b'A'..=b'R').contains(&a)
        || !(b'A'..=b'R').contains(&b)
        || !is_digit(g[2])
        || !is_digit(g[3])
    {
        return MAX_GRID;
    }
    // Longitude of the square's west edge plus 180 (even), then latitude.
    let e = 180 - 20 * (a - b'A') as i32 - 2 * (g[2] - b'0') as i32;
    let ilong_half = (e + 178) / 2;
    let ilat = 10 * (b - b'A') as i32 + (g[3] - b'0') as i32;
    (ilong_half * 180 + ilat) as u16
}

/// The four-character grid of a number up to `BASE_GRIDS`.
pub fn unpack_grid(v: u16) -> Option<[u8; 4]> {
    if v > BASE_GRIDS {
        return None;
    }
    let dlat = (v % 180) as i32 - 90;
    let dlong = (v / 180) as i32 * 2 - 180 + 2;
    let nlong = 12 * (180 - dlong);
    let n1 = nlong / 240;
    let n2 = (nlong - 240 * n1) / 24;
    let nlat = 24 * (dlat + 90);
    let m1 = nlat / 240;
    let m2 = (nlat - 240 * m1) / 24;
    Some([
        b'A' + n1 as u8,
        b'A' + m1 as u8,
        b'0' + n2 as u8,
        b'0' + m2 as u8,
    ])
}

/// The command byte of a compound-directed frame: commands as they are,
/// SNR's report from 0x80 and HEARTBEAT SNR's from 0xC0 (JS8Core
/// `pack_cmd`).
pub fn pack_cmd(cmd: u8, num: u8) -> u8 {
    match cmd {
        25 => 0x80 + num % 64,
        29 => 0xC0 + num % 64,
        _ => cmd % 128,
    }
}

/// The command and number of a command byte.
pub fn unpack_cmd(v: u8) -> (u8, u8) {
    if v >= 0xC0 {
        (29, v - 0xC0)
    } else if v >= 0x80 {
        (25, v - 0x80)
    } else {
        (v, 0)
    }
}

/// JS8Core `pack_num_qtstyle`: a number clamped to -30..=31, plus 31.
pub fn pack_num(n: i32) -> u8 {
    (n.clamp(-30, 31) + 31) as u8
}

/// A report as JS8 shows it: sign and two digits ("+05", "-08").
pub fn format_snr(snr: i32, out: &mut Text<8>) {
    if !(-60..=60).contains(&snr) {
        return;
    }
    if snr >= 0 {
        out.push(b'+');
    } else {
        out.push(b'-');
    }
    let a = snr.unsigned_abs();
    out.push(b'0' + (a / 10) as u8);
    out.push(b'0' + (a % 10) as u8);
}

/// CRC-16/KERMIT (reflected 0x1021, init 0), our own bitwise form.
pub fn crc16_kermit(data: &[u8]) -> u16 {
    let mut crc: u16 = 0;
    for &b in data {
        crc ^= b as u16;
        for _ in 0..8 {
            crc = if crc & 1 != 0 {
                (crc >> 1) ^ 0x8408
            } else {
                crc >> 1
            };
        }
    }
    crc
}

/// CRC-32/BZIP2 (0x04C11DB7, not reflected, init and final XOR all ones).
pub fn crc32_bzip2(data: &[u8]) -> u32 {
    let mut crc: u32 = 0xFFFF_FFFF;
    for &b in data {
        crc ^= (b as u32) << 24;
        for _ in 0..8 {
            crc = if crc & 0x8000_0000 != 0 {
                (crc << 1) ^ 0x04C1_1DB7
            } else {
                crc << 1
            };
        }
    }
    !crc
}

/// Three base-41 characters of 16 bits (JS8Core `pack16bits`).
pub fn pack16(v: u16) -> [u8; 3] {
    let v = v as usize;
    [
        ALPHABET41[v / (41 * 41)],
        ALPHABET41[(v / 41) % 41],
        ALPHABET41[v % 41],
    ]
}

/// The 16-bit message checksum's three characters (JS8Core `checksum16`).
pub fn checksum16(text: &[u8]) -> [u8; 3] {
    pack16(crc16_kermit(text))
}

/// The 32-bit checksum's six characters (JS8Core `checksum32`).
pub fn checksum32(text: &[u8]) -> [u8; 6] {
    let c = crc32_bzip2(text);
    let (h, l) = (pack16((c >> 16) as u16), pack16(c as u16));
    [h[0], h[1], h[2], l[0], l[1], l[2]]
}

/// Has `s` an upper-case letter next to a digit (either order)?
pub fn has_letter_digit_pair(s: &[u8]) -> bool {
    s.windows(2)
        .any(|w| (is_digit(w[0]) && is_upper(w[1])) || (is_upper(w[0]) && is_digit(w[1])))
}

fn up_or_digit(c: u8) -> bool {
    is_upper(c) || is_digit(c)
}

/// One or two prefix characters, a digit, up to three letters, optional /P.
pub fn has_base_callsign_shape(s: &[u8]) -> bool {
    let core = if s.len() >= 2 && s.ends_with(b"/P") {
        &s[..s.len() - 2]
    } else {
        s
    };
    let letters = |from: usize| core[from..].iter().all(|&c| is_upper(c));
    if (2..=5).contains(&core.len()) && up_or_digit(core[0]) && is_digit(core[1]) && letters(2) {
        return true;
    }
    (3..=6).contains(&core.len())
        && up_or_digit(core[0])
        && up_or_digit(core[1])
        && is_digit(core[2])
        && letters(3)
}

/// JS8Core's three-field compound callsign grammar (optional leading @).
pub fn has_compound_callsign_shape(s: &[u8]) -> bool {
    let Some(&last) = s.last() else {
        return false;
    };
    if !up_or_digit(last) {
        return false;
    }
    let field =
        |a: usize, b: usize| b <= s.len() && s[a..b].iter().all(|&c| up_or_digit(c) || c == b'/');
    for opt_at in 0..=1usize {
        if opt_at == 1 && s[0] != b'@' {
            continue;
        }
        let start = opt_at;
        if start >= s.len() {
            continue;
        }
        let fc = s[start];
        if !up_or_digit(fc) && fc != b'/' && fc != b'@' {
            continue;
        }
        let after = start + 1;
        for first in 0..=2 {
            if !field(after, after + first) {
                continue;
            }
            let ss = after + first;
            for sl1 in 0..=1 {
                if sl1 == 1 && (ss >= s.len() || s[ss] != b'/') {
                    continue;
                }
                let second = ss + sl1;
                for middle in 0..=3 {
                    if !field(second, second + middle) {
                        continue;
                    }
                    let ts = second + middle;
                    for sl2 in 0..=1 {
                        if sl2 == 1 && (ts >= s.len() || s[ts] != b'/') {
                            continue;
                        }
                        let third = ts + sl2;
                        for tail in 0..=3 {
                            if third + tail == s.len() && field(third, third + tail) {
                                return true;
                            }
                        }
                    }
                }
            }
        }
    }
    false
}

fn valid_compound(s: &[u8]) -> bool {
    let slashes = s.iter().filter(|&&c| c == b'/').count();
    if s.len() - slashes > 9 {
        return false;
    }
    if let Some(p) = s.iter().position(|&c| c == b'/') {
        return group_number(&s[..p]).is_none();
    }
    if s.first() == Some(&b'@') {
        return true;
    }
    s.len() > 2 && has_letter_digit_pair(s)
}

/// Is `s` a callsign or group, and is it compound (JS8Core
/// `is_valid_callsign`)? `None` if not valid.
pub fn callsign_kind(s: &[u8]) -> Option<bool> {
    if group_number(s).is_some() {
        return Some(false);
    }
    if has_base_callsign_shape(s) {
        return if s.len() > 2 && has_letter_digit_pair(s) {
            Some(false)
        } else {
            None
        };
    }
    if has_compound_callsign_shape(s) && valid_compound(s) {
        return Some(true);
    }
    None
}

pub fn is_compound_callsign(s: &[u8]) -> bool {
    callsign_kind(s) == Some(true)
}
