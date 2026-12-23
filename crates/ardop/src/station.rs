//! Call signs and grid squares as ARDOP sends them: six bytes each, eight
//! characters in DEC SIXBIT (ASCII 32..=95, lower case folded to upper),
//! four characters to three bytes, first character in the high bits.
//!
//! A call sign is up to seven characters plus one SSID character in the
//! eighth place: '0'..'9' and ':'..'?' for SSIDs 0..=15, 'A'..'Z' for
//! lettered SSIDs. Ported from ardopcf's `Packed6.c`, `StationId.c` and
//! `Locator.c` (MIT).

/// Characters a packed field holds.
pub const PACKED_CHARS: usize = 8;

/// Pack eight characters (ASCII 32..=95 or lower case letters; others
/// become spaces and make it return `false`).
pub fn pack6(text: &[u8; PACKED_CHARS]) -> ([u8; 6], bool) {
    let mut out = [0u8; 6];
    let mut ok = true;
    for half in 0..2 {
        let mut word: u32 = 0;
        for &c in &text[half * 4..half * 4 + 4] {
            let v = match c {
                32..=95 => c - 32,
                b'a'..=b'z' => c - 32 - 32,
                _ => {
                    ok = false;
                    0
                }
            };
            word = (word << 6) | (v as u32 & 0x3F);
        }
        out[half * 3] = (word >> 16) as u8;
        out[half * 3 + 1] = (word >> 8) as u8;
        out[half * 3 + 2] = word as u8;
    }
    (out, ok)
}

/// Unpack six bytes to eight characters (always succeeds).
pub fn unpack6(b: &[u8; 6]) -> [u8; PACKED_CHARS] {
    let mut out = [0u8; PACKED_CHARS];
    for half in 0..2 {
        let word =
            ((b[half * 3] as u32) << 16) | ((b[half * 3 + 1] as u32) << 8) | b[half * 3 + 2] as u32;
        for k in 0..4 {
            out[half * 4 + k] = ((word >> (18 - 6 * k)) & 0x3F) as u8 + 32;
        }
    }
    out
}

/// Why a call sign or grid square was refused.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum StationError {
    /// Call sign shorter than 2 or longer than 7 characters.
    CallLength,
    /// A character that cannot be sent (or a space inside the call).
    Chars,
    /// SSID not 0..=15 or A..=Z.
    Ssid,
    /// Grid square not 2, 4, 6 or 8 characters of the Maidenhead form.
    Grid,
}

/// A call sign with its SSID, in canonical form (upper case).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct StationId {
    call: [u8; 7],
    call_len: u8,
    /// The SSID character as sent: b'0'..=b'?' (0..=15) or b'A'..=b'Z'.
    ssid: u8,
}

impl StationId {
    /// Parse "CALL" or "CALL-SSID" (SSID 0..15 or a letter).
    pub fn parse(text: &[u8]) -> Result<StationId, StationError> {
        let (call, ssid_text) = match text.iter().position(|&c| c == b'-') {
            Some(p) => (&text[..p], Some(&text[p + 1..])),
            None => (text, None),
        };
        if call.len() < 2 || call.len() > 7 {
            return Err(StationError::CallLength);
        }
        let mut c = [0u8; 7];
        for (i, &ch) in call.iter().enumerate() {
            let up = ch.to_ascii_uppercase();
            if !(33..=95).contains(&up) {
                return Err(StationError::Chars);
            }
            c[i] = up;
        }
        let ssid = match ssid_text {
            None => b'0',
            Some(s) => ssid_char(s).ok_or(StationError::Ssid)?,
        };
        Ok(StationId {
            call: c,
            call_len: call.len() as u8,
            ssid,
        })
    }

    /// The six bytes sent for this station.
    pub fn packed(&self) -> [u8; 6] {
        let mut t = [b' '; PACKED_CHARS];
        t[..self.call_len as usize].copy_from_slice(self.call());
        t[7] = self.ssid;
        pack6(&t).0
    }

    /// Read a station from six received bytes.
    pub fn from_packed(b: &[u8; 6]) -> Result<StationId, StationError> {
        let t = unpack6(b);
        let len = t[..7].iter().position(|&c| c == b' ').unwrap_or(7);
        if len < 2 {
            return Err(StationError::CallLength);
        }
        if t[len..7].iter().any(|&c| c != b' ') {
            return Err(StationError::Chars);
        }
        let ssid = t[7];
        if !(matches!(ssid, b'0'..=b'?') || ssid.is_ascii_uppercase()) {
            return Err(StationError::Ssid);
        }
        let mut call = [0u8; 7];
        call[..len].copy_from_slice(&t[..len]);
        Ok(StationId {
            call,
            call_len: len as u8,
            ssid,
        })
    }

    /// The call sign without the SSID.
    pub fn call(&self) -> &[u8] {
        &self.call[..self.call_len as usize]
    }

    /// Canonical text, "CALL" or "CALL-SSID", into `out`; returns its
    /// length (at most 10).
    pub fn write(&self, out: &mut [u8; 10]) -> usize {
        let n = self.call_len as usize;
        out[..n].copy_from_slice(self.call());
        if self.ssid == b'0' {
            return n;
        }
        out[n] = b'-';
        if self.ssid.is_ascii_uppercase() {
            out[n + 1] = self.ssid;
            return n + 2;
        }
        let v = self.ssid - b'0';
        if v >= 10 {
            out[n + 1] = b'1';
            out[n + 2] = b'0' + v - 10;
            n + 3
        } else {
            out[n + 1] = b'0' + v;
            n + 2
        }
    }
}

/// SSID text (base 36 as ardopcf reads it: "0".."9", "A".."Z", "10".."15")
/// to its packed character.
fn ssid_char(s: &[u8]) -> Option<u8> {
    let mut v: u32 = 0;
    if s.is_empty() || s.len() > 2 {
        return None;
    }
    for &c in s {
        let d = match c {
            b'0'..=b'9' => (c - b'0') as u32,
            b'a'..=b'z' => (c - b'a') as u32 + 10,
            b'A'..=b'Z' => (c - b'A') as u32 + 10,
            _ => return None,
        };
        v = v * 36 + d;
    }
    match v {
        0..=9 => Some(b'0' + v as u8),
        10..=35 => Some(b'A' + (v - 10) as u8),
        36..=41 => Some(b':' + (v - 36) as u8),
        _ => None,
    }
}

/// What ardopcf sends for "no grid square" (and an older variant it also
/// reads as none).
pub const NO_GRID: [u8; 6] = [0xBA, 0xF0, 0x27, 0xCC, 0x00, 0x00];
const NO_GRID_OLD: [u8; 6] = [0xBC, 0xF0, 0x27, 0xCC, 0x00, 0x00];

/// A Maidenhead grid square of 0 (none), 2, 4, 6 or 8 characters.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Grid {
    text: [u8; 8],
    len: u8,
}

impl Grid {
    pub const NONE: Grid = Grid {
        text: [0; 8],
        len: 0,
    };

    pub fn parse(s: &[u8]) -> Result<Grid, StationError> {
        if s.len() > 8 || !s.len().is_multiple_of(2) {
            return Err(StationError::Grid);
        }
        let mut text = [0u8; 8];
        for (i, &c) in s.iter().enumerate() {
            let ok = match i / 2 {
                0 => c.to_ascii_uppercase().is_ascii_uppercase() && c.to_ascii_uppercase() <= b'R',
                1 | 3 => c.is_ascii_digit(),
                _ => c.to_ascii_uppercase().is_ascii_uppercase() && c.to_ascii_uppercase() <= b'X',
            };
            if !ok {
                return Err(StationError::Grid);
            }
            text[i] = if i / 2 == 2 {
                c.to_ascii_lowercase()
            } else {
                c.to_ascii_uppercase()
            };
        }
        Ok(Grid {
            text,
            len: s.len() as u8,
        })
    }

    pub fn as_bytes(&self) -> &[u8] {
        &self.text[..self.len as usize]
    }

    pub fn packed(&self) -> [u8; 6] {
        if self.len == 0 {
            return NO_GRID;
        }
        let mut t = [b' '; PACKED_CHARS];
        t[..self.len as usize].copy_from_slice(self.as_bytes());
        pack6(&t).0
    }

    pub fn from_packed(b: &[u8; 6]) -> Result<Grid, StationError> {
        if *b == NO_GRID || *b == NO_GRID_OLD {
            return Ok(Grid::NONE);
        }
        let t = unpack6(b);
        let len = t.iter().position(|&c| c == b' ').unwrap_or(8);
        if t[len..].iter().any(|&c| c != b' ') {
            return Err(StationError::Grid);
        }
        Grid::parse(&t[..len])
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn text(s: &StationId) -> String {
        let mut b = [0u8; 10];
        let n = s.write(&mut b);
        String::from_utf8(b[..n].to_vec()).unwrap()
    }

    #[test]
    fn sixbit_packs_four_characters_into_three_bytes() {
        // "AB  " -> A=33, B=34, space=0: 100001 100010 000000 000000
        let (p, ok) = pack6(b"AB      ");
        assert!(ok);
        assert_eq!(p[..3], [0b1000_0110, 0b0010_0000, 0]);
        assert_eq!(unpack6(&p), *b"AB      ");
        let (p, ok) = pack6(b"ab~     ");
        assert!(!ok, "~ is outside the alphabet");
        assert_eq!(&unpack6(&p)[..3], b"AB ");
    }

    #[test]
    fn station_ids_round_trip_with_every_ssid_form() {
        for (inp, canon) in [
            ("w1baw", "W1BAW"),
            ("W1BAW-0", "W1BAW"),
            ("W1BAW-1", "W1BAW-1"),
            ("W1BAW-15", "W1BAW-15"),
            ("W1BAW-10", "W1BAW-10"),
            ("W1BAW-z", "W1BAW-Z"),
            ("VE3ABCD-A", "VE3ABCD-A"),
            ("K1", "K1"),
        ] {
            let s = StationId::parse(inp.as_bytes()).unwrap();
            assert_eq!(text(&s), canon, "{inp}");
            let back = StationId::from_packed(&s.packed()).unwrap();
            assert_eq!(back, s, "{inp}");
        }
        assert_eq!(StationId::parse(b"W"), Err(StationError::CallLength));
        assert_eq!(StationId::parse(b"W1BAWXYZ"), Err(StationError::CallLength));
        assert_eq!(StationId::parse(b"W1BAW-16"), Err(StationError::Ssid));
        assert_eq!(StationId::parse(b"W1 AW"), Err(StationError::Chars));
    }

    #[test]
    fn ssid_goes_in_the_eighth_character() {
        let s = StationId::parse(b"N0CALL-12").unwrap();
        assert_eq!(unpack6(&s.packed()), *b"N0CALL <");
        let s = StationId::parse(b"N0CALL").unwrap();
        assert_eq!(unpack6(&s.packed()), *b"N0CALL 0");
    }

    #[test]
    fn grids_round_trip_and_none_is_ardopcfs_marker() {
        for g in ["FN42", "fn42ab", "FN42AB12", "FN"] {
            let p = Grid::parse(g.as_bytes()).unwrap();
            assert_eq!(Grid::from_packed(&p.packed()).unwrap(), p, "{g}");
        }
        assert_eq!(Grid::parse(b"FN42ab").unwrap().as_bytes(), b"FN42ab");
        assert_eq!(Grid::NONE.packed(), NO_GRID);
        assert_eq!(Grid::from_packed(&NO_GRID).unwrap(), Grid::NONE);
        assert!(Grid::parse(b"ZZ00").is_err());
        assert!(Grid::parse(b"FN4").is_err());
        assert!(Grid::parse(b"FN42AZ").is_err());
    }
}
