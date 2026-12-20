//! APRS packet parsing (APRS 1.0.1 spec): positions (plain, timestamped,
//! compressed, Mic-E), objects, messages and status. Everything borrows
//! from the frame; nothing allocates.

use crate::ax25::Frame;

#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Position {
    /// Degrees, north positive.
    pub lat: f64,
    /// Degrees, east positive.
    pub lon: f64,
    pub symbol_table: u8,
    pub symbol_code: u8,
    /// Degrees true, 1..=360 (0 = unknown).
    pub course: Option<u16>,
    pub speed_knots: Option<f32>,
    pub altitude_ft: Option<f32>,
}

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Packet<'a> {
    Position {
        pos: Position,
        comment: &'a [u8],
        messaging: bool,
    },
    Object {
        name: &'a [u8],
        live: bool,
        pos: Position,
        comment: &'a [u8],
    },
    Message {
        addressee: &'a [u8],
        text: &'a [u8],
        id: Option<&'a [u8]>,
    },
    Status {
        text: &'a [u8],
    },
    Other {
        data_type: u8,
    },
}

/// Parse an APRS UI frame.
pub fn parse<'a>(f: &Frame<'a>) -> Option<Packet<'a>> {
    let info = f.info;
    let dt = *info.first()?;
    match dt {
        b'!' | b'=' => {
            let (pos, rest) = position(&info[1..])?;
            Some(Packet::Position {
                pos,
                comment: rest,
                messaging: dt == b'=',
            })
        }
        b'/' | b'@' => {
            let body = info.get(8..)?; // 7-char timestamp
            let (pos, rest) = position(body)?;
            Some(Packet::Position {
                pos,
                comment: rest,
                messaging: dt == b'@',
            })
        }
        b'`' | b'\'' | 0x1C | 0x1D => {
            let (pos, rest) = mic_e(&f.dst.call, info)?;
            Some(Packet::Position {
                pos,
                comment: rest,
                messaging: true,
            })
        }
        b';' => {
            if info.len() < 18 {
                return None;
            }
            let name = trim(&info[1..10]);
            let live = info[10] == b'*';
            let (pos, rest) = position(&info[18..])?;
            Some(Packet::Object {
                name,
                live,
                pos,
                comment: rest,
            })
        }
        b':' => {
            if info.len() < 11 || info[10] != b':' {
                return None;
            }
            let addressee = trim(&info[1..10]);
            let body = &info[11..];
            let (text, id) = match body.iter().rposition(|&c| c == b'{') {
                Some(i) => (&body[..i], Some(&body[i + 1..])),
                None => (body, None),
            };
            Some(Packet::Message {
                addressee,
                text,
                id,
            })
        }
        b'>' => Some(Packet::Status { text: &info[1..] }),
        _ => Some(Packet::Other { data_type: dt }),
    }
}

fn trim(s: &[u8]) -> &[u8] {
    let n = s.iter().rposition(|&c| c != b' ').map_or(0, |i| i + 1);
    &s[..n]
}

/// Digits with spaces allowed (position ambiguity: a space counts as 0).
fn digits(s: &[u8]) -> Option<u32> {
    let mut v = 0u32;
    for &c in s {
        let d = match c {
            b'0'..=b'9' => (c - b'0') as u32,
            b' ' => 0,
            _ => return None,
        };
        v = v * 10 + d;
    }
    Some(v)
}

fn altitude_in(comment: &[u8]) -> Option<f32> {
    let i = comment.windows(3).position(|w| w == b"/A=")?;
    let s = comment.get(i + 3..i + 9)?;
    let (neg, s) = if s[0] == b'-' {
        (true, &s[1..])
    } else {
        (false, s)
    };
    let v = digits(s)? as f32;
    Some(if neg { -v } else { v })
}

/// A position after the data type (and timestamp): plain or compressed.
fn position(b: &[u8]) -> Option<(Position, &[u8])> {
    let c0 = *b.first()?;
    if c0.is_ascii_digit() || c0 == b' ' {
        plain(b)
    } else {
        compressed(b)
    }
}

/// "4903.50N/07201.75W-": latitude, table, longitude, code.
fn plain(b: &[u8]) -> Option<(Position, &[u8])> {
    if b.len() < 19 || b[4] != b'.' || b[14] != b'.' {
        return None;
    }
    let lat_deg = digits(&b[0..2])? as f64;
    let lat_min = digits(&b[2..4])? as f64 + digits(&b[5..7])? as f64 / 100.0;
    let mut lat = lat_deg + lat_min / 60.0;
    match b[7] {
        b'N' | b'n' => {}
        b'S' | b's' => lat = -lat,
        _ => return None,
    }
    let lon_deg = digits(&b[9..12])? as f64;
    let lon_min = digits(&b[12..14])? as f64 + digits(&b[15..17])? as f64 / 100.0;
    let mut lon = lon_deg + lon_min / 60.0;
    match b[17] {
        b'E' | b'e' => {}
        b'W' | b'w' => lon = -lon,
        _ => return None,
    }
    if lat.abs() > 90.0 || lon.abs() > 180.0 {
        return None;
    }
    let mut pos = Position {
        lat,
        lon,
        symbol_table: b[8],
        symbol_code: b[18],
        course: None,
        speed_knots: None,
        altitude_ft: None,
    };
    let mut rest = &b[19..];
    // Course/speed extension "CSE/SPD".
    if rest.len() >= 7 && rest[3] == b'/' {
        if let (Some(c), Some(s)) = (digits(&rest[0..3]), digits(&rest[4..7])) {
            if rest[0..3].iter().all(u8::is_ascii_digit)
                && rest[4..7].iter().all(u8::is_ascii_digit)
            {
                pos.course = Some(c as u16);
                pos.speed_knots = Some(s as f32);
                rest = &rest[7..];
            }
        }
    }
    pos.altitude_ft = altitude_in(rest);
    Some((pos, rest))
}

fn base91(s: &[u8]) -> Option<u32> {
    let mut v = 0u32;
    for &c in s {
        if !(33..=124).contains(&c) {
            return None;
        }
        v = v * 91 + (c - 33) as u32;
    }
    Some(v)
}

/// Compressed: table, YYYY, XXXX, code, cs, T (13 bytes).
fn compressed(b: &[u8]) -> Option<(Position, &[u8])> {
    if b.len() < 13 {
        return None;
    }
    let y = base91(&b[1..5])? as f64;
    let x = base91(&b[5..9])? as f64;
    let mut pos = Position {
        lat: 90.0 - y / 380926.0,
        lon: -180.0 + x / 190463.0,
        symbol_table: b[0],
        symbol_code: b[9],
        course: None,
        speed_knots: None,
        altitude_ft: None,
    };
    let (c, s, t) = (b[10], b[11], b[12]);
    // c, s and t are base-91 digits ('!'..='|'); c = ' ' means none. Any
    // other byte is not a valid csT: ignore it (no course, speed or
    // altitude) rather than subtract below '!'.
    let b91 = |x: u8| (33..=124).contains(&x);
    if b91(c) && b91(s) && b91(t) {
        let t = t - 33;
        if (t >> 3) & 3 == 2 {
            let e = ((c - 33) as i32) * 91 + (s - 33) as i32;
            pos.altitude_ft = Some(libm::pow(1.002, e as f64) as f32);
        } else if (b'!'..=b'z').contains(&c) {
            let crs = (c - 33) as u16 * 4;
            pos.course = Some(crs);
            pos.speed_knots = Some((libm::pow(1.08, (s - 33) as f64) - 1.0) as f32);
        }
    }
    let rest = &b[13..];
    if pos.altitude_ft.is_none() {
        pos.altitude_ft = altitude_in(rest);
    }
    Some((pos, rest))
}

/// Mic-E: latitude and flags in the destination callsign, longitude,
/// speed and course in the info field.
fn mic_e<'a>(dst: &[u8; 6], info: &'a [u8]) -> Option<(Position, &'a [u8])> {
    if info.len() < 9 {
        return None;
    }
    let mut d = [0u8; 6];
    for i in 0..6 {
        let c = dst[i];
        d[i] = match c {
            b'0'..=b'9' => c - b'0',
            b'A'..=b'J' => c - b'A',
            b'P'..=b'Y' => c - b'P',
            b'K' | b'L' | b'Z' => 0, // ambiguity
            _ => return None,
        };
    }
    let north = (b'P'..=b'Z').contains(&dst[3]);
    let lon_100 = (b'P'..=b'Z').contains(&dst[4]);
    let west = (b'P'..=b'Z').contains(&dst[5]);

    let lat_deg = (d[0] * 10 + d[1]) as f64;
    let lat_min = (d[2] * 10 + d[3]) as f64 + (d[4] * 10 + d[5]) as f64 / 100.0;
    let mut lat = lat_deg + lat_min / 60.0;
    if !north {
        lat = -lat;
    }

    let mut lon_deg = info[1] as i32 - 28;
    if lon_100 {
        lon_deg += 100;
    }
    if (180..=189).contains(&lon_deg) {
        lon_deg -= 80;
    } else if (190..=199).contains(&lon_deg) {
        lon_deg -= 190;
    }
    let mut lon_min = info[2] as i32 - 28;
    if lon_min >= 60 {
        lon_min -= 60;
    }
    let lon_hun = info[3] as i32 - 28;
    let mut lon = lon_deg as f64 + (lon_min as f64 + lon_hun as f64 / 100.0) / 60.0;
    if west {
        lon = -lon;
    }

    let sp = info[4] as i32 - 28;
    let dc = info[5] as i32 - 28;
    let se = info[6] as i32 - 28;
    let mut speed = sp * 10 + dc / 10;
    let mut course = (dc % 10) * 100 + se;
    if speed >= 800 {
        speed -= 800;
    }
    if course >= 400 {
        course -= 400;
    }
    if !(0.0..=90.0).contains(&lat.abs()) || lon.abs() > 180.0 {
        return None;
    }
    let mut pos = Position {
        lat,
        lon,
        symbol_table: info[8],
        symbol_code: info[7],
        course: if course > 0 {
            Some(course as u16)
        } else {
            None
        },
        speed_knots: Some(speed as f32),
        altitude_ft: None,
    };
    let mut rest = &info[9..];
    // Optional altitude: three base-91 digits then '}', meters above -10 km.
    // It may follow a one-byte radio type indicator.
    for skip in 0..2 {
        if rest.len() >= skip + 4 && rest[skip + 3] == b'}' {
            if let Some(v) = base91(&rest[skip..skip + 3]) {
                pos.altitude_ft = Some((v as f32 - 10000.0) * 3.28084);
                rest = &rest[skip + 4..];
                break;
            }
        }
    }
    if pos.altitude_ft.is_none() {
        pos.altitude_ft = altitude_in(rest);
    }
    Some((pos, rest))
}
