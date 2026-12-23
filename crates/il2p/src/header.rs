//! The IL2P header: AX.25 address and control translated into 13 bytes
//! (type 1), or only the payload count with the whole frame carried as
//! payload (type 0).
//!
//! Type 1 layout (specification, "Control and Addressing Field Map"):
//! bytes 0-5 bits 0-5 the destination callsign and bytes 6-11 the source,
//! in DEC SIXBIT (ASCII - 0x20); byte 12 the destination SSID (high
//! nibble) and source SSID (low nibble); bit 6 of byte 0 is UI, of bytes
//! 1-4 the PID code, of bytes 5-11 the control subfield; bit 7 of byte 0
//! is reserved, of byte 1 the header type, of bytes 2-11 the 10-bit
//! payload count. Fields across bytes are MSB first.
//!
//! The encoder uses type 1 only when the frame comes back from it exactly
//! the same: two addresses, callsign characters SIXBIT can hold, the
//! reserved SSID bits set, one command/response bit set, a modulo-8
//! control field the tables cover and a PID with its own code. Everything
//! else goes as type 0, which carries the frame untouched.

/// Bytes of the header before its parity.
pub const HEADER_LEN: usize = 13;
/// Most payload bytes (a 10-bit count).
pub const PAYLOAD_MAX: usize = 1023;
/// Longest AX.25 frame a packet gives back (without FCS): a 16-byte type 1
/// header and a full payload.
pub const FRAME_MAX: usize = 16 + PAYLOAD_MAX;

/// AX.25 PID to IL2P PID code (specification table). AX.25 layer 3
/// (code 2) is left out: its code does not say which PID it was.
fn pid_code(pid: u8) -> Option<u8> {
    Some(match pid {
        0x01 => 0x3,
        0x06 => 0x4,
        0x07 => 0x5,
        0x08 => 0x6,
        0xCC => 0xB,
        0xCD => 0xC,
        0xCE => 0xD,
        0xCF => 0xE,
        0xF0 => 0xF,
        _ => return None,
    })
}

fn pid_from_code(code: u8) -> Option<u8> {
    Some(match code {
        0x3 => 0x01,
        0x4 => 0x06,
        0x5 => 0x07,
        0x6 => 0x08,
        0xB => 0xCC,
        0xC => 0xCD,
        0xD => 0xCE,
        0xE => 0xCF,
        0xF => 0xF0,
        _ => return None,
    })
}

/// AX.25 U-frame control bytes (P/F clear) by IL2P opcode 0..7: SABM,
/// DISC, DM, UA, FRMR, UI, XID, TEST.
const U_CTL: [u8; 8] = [0x2F, 0x43, 0x0F, 0x63, 0x87, 0x03, 0xAF, 0xE3];
const OP_UI: u8 = 5;
/// The command bit the opcodes that are always one or the other must
/// have (SABM, DISC commands; DM, UA, FRMR responses).
const U_FIXED_C: [Option<u8>; 8] = [
    Some(1),
    Some(1),
    Some(0),
    Some(0),
    Some(0),
    None,
    None,
    None,
];

/// A built header and where the payload starts in the frame.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Built {
    pub header: [u8; HEADER_LEN],
    /// Offset of the payload in the AX.25 frame (0 for type 0).
    pub payload_at: usize,
    pub type1: bool,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum HeaderError {
    /// The payload would be over 1023 bytes.
    TooLong,
    /// Fields that do not make a valid frame (or a PID code this side
    /// cannot turn back into a PID).
    Invalid,
}

fn put_bits(h: &mut [u8; HEADER_LEN], first: usize, n: usize, bit: u8, value: u16) {
    for i in 0..n {
        let v = ((value >> (n - 1 - i)) & 1) as u8;
        h[first + i] |= v << bit;
    }
}

fn get_bits(h: &[u8; HEADER_LEN], first: usize, n: usize, bit: u8) -> u16 {
    let mut v = 0u16;
    for i in 0..n {
        v = (v << 1) | ((h[first + i] >> bit) & 1) as u16;
    }
    v
}

fn type0(len: usize) -> Result<Built, HeaderError> {
    if len > PAYLOAD_MAX {
        return Err(HeaderError::TooLong);
    }
    let mut h = [0u8; HEADER_LEN];
    put_bits(&mut h, 2, 10, 7, len as u16);
    Ok(Built {
        header: h,
        payload_at: 0,
        type1: false,
    })
}

/// SIXBIT of one AX.25 address character byte, if it has one.
fn sixbit(b: u8) -> Option<u8> {
    let c = b >> 1;
    (b & 1 == 0 && (0x20..=0x5F).contains(&c)).then_some(c - 0x20)
}

/// The type 1 fields, or None when the frame must go as type 0.
fn try_type1(f: &[u8]) -> Option<Built> {
    if f.len() < 15 || f[6] & 1 != 0 || f[13] & 1 != 1 {
        return None;
    }
    let (dssid, sssid) = (f[6], f[13]);
    if dssid & 0x60 != 0x60 || sssid & 0x60 != 0x60 {
        return None;
    }
    let c = dssid >> 7;
    if c == sssid >> 7 {
        return None; // both or neither: AX.25 v1, not translatable
    }
    let mut h = [0u8; HEADER_LEN];
    for i in 0..6 {
        h[i] = sixbit(f[i])?;
        h[6 + i] = sixbit(f[7 + i])?;
    }
    h[12] = (((dssid >> 1) & 0xF) << 4) | ((sssid >> 1) & 0xF);
    let ctl = f[14];
    let p = (ctl >> 4) & 1;
    let (ui, pid, sub, payload_at);
    if ctl & 1 == 0 {
        // I frame: always a command.
        if c != 1 || f.len() < 16 {
            return None;
        }
        ui = 0;
        pid = pid_code(f[15])?;
        sub = (p << 6) | (((ctl >> 5) & 7) << 3) | ((ctl >> 1) & 7);
        payload_at = 16;
    } else if ctl & 3 == 1 {
        // S frame: no PID, no information.
        if f.len() != 15 {
            return None;
        }
        ui = 0;
        pid = 0;
        sub = (p << 6) | (((ctl >> 5) & 7) << 3) | (c << 2) | ((ctl >> 2) & 3);
        payload_at = 15;
    } else {
        let op = U_CTL.iter().position(|&u| u == ctl & 0xEF)? as u8;
        if let Some(fc) = U_FIXED_C[op as usize] {
            if fc != c {
                return None;
            }
        }
        sub = (p << 6) | (op << 3) | (c << 2);
        if op == OP_UI {
            if f.len() < 16 {
                return None;
            }
            ui = 1;
            pid = pid_code(f[15])?;
            payload_at = 16;
        } else {
            ui = 0;
            pid = 1;
            payload_at = 15;
        }
    }
    let count = f.len() - payload_at;
    if count > PAYLOAD_MAX {
        return None;
    }
    h[0] |= ui << 6;
    put_bits(&mut h, 1, 4, 6, pid as u16);
    put_bits(&mut h, 5, 7, 6, sub as u16);
    h[1] |= 1 << 7; // header type 1
    put_bits(&mut h, 2, 10, 7, count as u16);
    Some(Built {
        header: h,
        payload_at,
        type1: true,
    })
}

/// The header for an AX.25 frame (no FCS): type 1 when the frame
/// translates exactly, else type 0.
pub fn build(frame: &[u8]) -> Result<Built, HeaderError> {
    match try_type1(frame) {
        Some(b) => Ok(b),
        None => type0(frame.len()),
    }
}

/// A received header's meaning.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Parsed {
    pub type1: bool,
    pub payload: usize,
    /// Type 1: the AX.25 header bytes written (15 or 16); type 0: 0.
    pub ax25_len: usize,
}

/// Read a (descrambled, corrected) header; a type 1 header's AX.25
/// address, control and PID go into `out` (at least 16 bytes).
pub fn parse(h: &[u8; HEADER_LEN], out: &mut [u8]) -> Result<Parsed, HeaderError> {
    let payload = get_bits(h, 2, 10, 7) as usize;
    if (h[1] >> 7) & 1 == 0 {
        return Ok(Parsed {
            type1: false,
            payload,
            ax25_len: 0,
        });
    }
    if out.len() < 16 {
        return Err(HeaderError::Invalid);
    }
    let ui = (h[0] >> 6) & 1;
    let pid = get_bits(h, 1, 4, 6) as u8;
    let sub = get_bits(h, 5, 7, 6) as u8;
    let p = (sub >> 6) & 1;
    let (c, ctl, pid_byte) = match (pid, ui) {
        (0, 0) => {
            if payload != 0 {
                return Err(HeaderError::Invalid);
            }
            let c = (sub >> 2) & 1;
            (
                c,
                (((sub >> 3) & 7) << 5) | (p << 4) | ((sub & 3) << 2) | 1,
                None,
            )
        }
        (1, 0) => {
            let op = (sub >> 3) & 7;
            if op == OP_UI {
                return Err(HeaderError::Invalid);
            }
            ((sub >> 2) & 1, U_CTL[op as usize] | (p << 4), None)
        }
        (code, 1) => {
            if (sub >> 3) & 7 != OP_UI || sub & 3 != 0 {
                return Err(HeaderError::Invalid);
            }
            let pid = pid_from_code(code).ok_or(HeaderError::Invalid)?;
            ((sub >> 2) & 1, U_CTL[OP_UI as usize] | (p << 4), Some(pid))
        }
        (code, _) => {
            let pid = pid_from_code(code).ok_or(HeaderError::Invalid)?;
            (
                1,
                (((sub >> 3) & 7) << 5) | (p << 4) | ((sub & 7) << 1),
                Some(pid),
            )
        }
    };
    for i in 0..6 {
        out[i] = ((h[i] & 0x3F) + 0x20) << 1;
        out[7 + i] = ((h[6 + i] & 0x3F) + 0x20) << 1;
    }
    out[6] = 0x60 | ((h[12] >> 4) << 1) | (c << 7);
    out[13] = 0x60 | ((h[12] & 0xF) << 1) | ((c ^ 1) << 7) | 1;
    out[14] = ctl;
    let mut n = 15;
    if let Some(pb) = pid_byte {
        out[15] = pb;
        n = 16;
    }
    Ok(Parsed {
        type1: true,
        payload,
        ax25_len: n,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn addr(out: &mut [u8], call: &[u8], ssid: u8, c: u8, last: bool) {
        for (i, o) in out.iter_mut().take(6).enumerate() {
            *o = call.get(i).copied().unwrap_or(b' ') << 1;
        }
        out[6] = 0x60 | (ssid << 1) | (c << 7) | last as u8;
    }

    fn frame(ctl: u8, pid: Option<u8>, info: &[u8], cmd: bool) -> ([u8; 64], usize) {
        let mut f = [0u8; 64];
        addr(&mut f[0..7], b"APZ705", 3, cmd as u8, false);
        addr(&mut f[7..14], b"W1BAW", 9, (!cmd) as u8, true);
        f[14] = ctl;
        let mut n = 15;
        if let Some(p) = pid {
            f[15] = p;
            n = 16;
        }
        f[n..n + info.len()].copy_from_slice(info);
        (f, n + info.len())
    }

    fn round_trip(f: &[u8]) -> bool {
        let b = build(f).unwrap();
        let mut out = [0u8; 16];
        let p = parse(&b.header, &mut out).unwrap();
        assert_eq!(p.type1, b.type1);
        assert_eq!(p.payload, f.len() - b.payload_at);
        if b.type1 {
            assert_eq!(out[..p.ax25_len], f[..b.payload_at]);
        }
        b.type1
    }

    #[test]
    fn every_translatable_kind_round_trips_as_type1() {
        // I frames: every N(R), N(S), P.
        for nr in 0..8u8 {
            for ns in 0..8u8 {
                for p in 0..2u8 {
                    let ctl = (nr << 5) | (p << 4) | (ns << 1);
                    let (f, n) = frame(ctl, Some(0xF0), b"hello", true);
                    assert!(round_trip(&f[..n]));
                }
            }
        }
        // S frames, both senses.
        for ss in 0..4u8 {
            for nr in 0..8u8 {
                for p in 0..2u8 {
                    for cmd in [true, false] {
                        let (f, n) = frame((nr << 5) | (p << 4) | (ss << 2) | 1, None, b"", cmd);
                        assert!(round_trip(&f[..n]));
                    }
                }
            }
        }
        // U frames with their allowed senses.
        for (op, &u) in U_CTL.iter().enumerate() {
            for p in 0..2u8 {
                for cmd in [true, false] {
                    let fixed = U_FIXED_C[op];
                    let (f, n) = if op as u8 == OP_UI {
                        frame(u | (p << 4), Some(0xF0), b"=APRS", cmd)
                    } else {
                        frame(u | (p << 4), None, b"", cmd)
                    };
                    let want = fixed.is_none_or(|c| c == cmd as u8);
                    assert_eq!(round_trip(&f[..n]), want, "op {op} cmd {cmd}");
                }
            }
        }
        // Every PID with a code.
        for pid in [0x01, 0x06, 0x07, 0x08, 0xCC, 0xCD, 0xCE, 0xCF, 0xF0] {
            let (f, n) = frame(0x03, Some(pid), b"x", true);
            assert!(round_trip(&f[..n]));
        }
    }

    #[test]
    fn untranslatable_frames_go_as_type0() {
        // Unknown PID, layer-3 PID, SABME, I frame as response, lower-case
        // callsign, a digipeater, both C bits set, reserved bits clear.
        let cases: [(u8, Option<u8>, bool); 4] = [
            (0x03, Some(0x99), true),
            (0x03, Some(0x10), true),
            (0x6F, None, true),
            (0x00, Some(0xF0), false),
        ];
        for (ctl, pid, cmd) in cases {
            let (f, n) = frame(ctl, pid, b"data", cmd);
            assert!(!round_trip(&f[..n]), "ctl {ctl:#x}");
        }
        let (mut f, n) = frame(0x03, Some(0xF0), b"x", true);
        f[2] = b'a' << 1;
        assert!(!round_trip(&f[..n]));
        let (mut f, n) = frame(0x03, Some(0xF0), b"x", true);
        f[13] |= 0x80;
        assert!(!round_trip(&f[..n]));
        let (mut f, n) = frame(0x03, Some(0xF0), b"x", true);
        f[6] &= !0x20;
        assert!(!round_trip(&f[..n]));
        let (mut f, n) = frame(0x03, Some(0xF0), b"x", true);
        f[13] &= !1; // a digipeater follows
        assert!(!round_trip(&f[..n]));
    }

    #[test]
    fn length_limits() {
        assert_eq!(type0(1024), Err(HeaderError::TooLong));
        let mut f = [0u8; 1040];
        let (g, n) = frame(0x03, Some(0xF0), b"", true);
        f[..n].copy_from_slice(&g[..n]);
        assert!(build(&f[..16 + 1023]).unwrap().type1);
        // One more byte: too long for either type.
        assert_eq!(build(&f[..16 + 1024]), Err(HeaderError::TooLong));
    }

    #[test]
    fn nonsense_headers_refused() {
        let mut out = [0u8; 16];
        // S frame (PID 0) with a payload count.
        let mut h = [0u8; HEADER_LEN];
        h[1] = 0x80;
        put_bits(&mut h, 2, 10, 7, 5);
        assert_eq!(parse(&h, &mut out), Err(HeaderError::Invalid));
        // PID code 7 (future).
        let mut h = [0u8; HEADER_LEN];
        h[1] = 0x80;
        put_bits(&mut h, 1, 4, 6, 7);
        assert_eq!(parse(&h, &mut out), Err(HeaderError::Invalid));
        // UI bit with another opcode.
        let mut h = [0u8; HEADER_LEN];
        h[1] = 0x80;
        h[0] = 0x40;
        put_bits(&mut h, 1, 4, 6, 0xF);
        put_bits(&mut h, 5, 7, 6, 2 << 3);
        assert_eq!(parse(&h, &mut out), Err(HeaderError::Invalid));
    }
}
