//! AIS messages (ITU-R M.1371) to fields, and to NMEA 0183 `!AIVDM`.
//!
//! The message bits are read most significant first. Decoded: types 1, 2
//! and 3 (class A position), 5 (class A static and voyage), 18 (class B
//! position) and 24 (class B static, parts A and B). Every other type is
//! reported by its number and MMSI only. Positions are kept as the
//! message carries them, in 1/10000 of a minute (no floats), with the
//! "not available" values (lon 181 degrees, lat 91 degrees) reported as
//! no position.

/// Longest message handled, bytes (type 5 is 53 bytes; the largest AIS
/// message, 5 slots, is 1008 bits).
pub const MSG_MAX: usize = 126;

/// "Longitude not available": 181 degrees in 1/10000 minute.
pub const LON_NA: i32 = 181 * 600_000;
/// "Latitude not available": 91 degrees in 1/10000 minute.
pub const LAT_NA: i32 = 91 * 600_000;

/// Bits most significant first.
pub struct Bits<'a> {
    b: &'a [u8],
}

impl<'a> Bits<'a> {
    pub fn new(b: &'a [u8]) -> Self {
        Bits { b }
    }

    /// Number of bits.
    pub fn len(&self) -> usize {
        self.b.len() * 8
    }

    pub fn is_empty(&self) -> bool {
        self.b.is_empty()
    }

    /// Unsigned field of `n` bits (n <= 32) at bit `at`; `None` past the end.
    pub fn u(&self, at: usize, n: usize) -> Option<u32> {
        if n > 32 || at + n > self.len() {
            return None;
        }
        let mut v: u32 = 0;
        for k in at..at + n {
            let byte = *self.b.get(k / 8)?;
            v = (v << 1) | ((byte >> (7 - k % 8)) & 1) as u32;
        }
        Some(v)
    }

    /// Signed (two's complement) field.
    pub fn i(&self, at: usize, n: usize) -> Option<i32> {
        let v = self.u(at, n)?;
        if n == 0 || n == 32 {
            return Some(v as i32);
        }
        let sign = 1u32 << (n - 1);
        Some(if v & sign != 0 {
            (v as i64 - (1i64 << n)) as i32
        } else {
            v as i32
        })
    }

    /// Six-bit text of `chars` characters; trailing '@' and spaces cut.
    /// Returns the length written into `out`.
    pub fn text(&self, at: usize, chars: usize, out: &mut [u8]) -> Option<usize> {
        let mut n = 0;
        for k in 0..chars {
            let v = self.u(at + 6 * k, 6)? as u8;
            let c = if v < 32 { v + 64 } else { v };
            if let Some(o) = out.get_mut(k) {
                *o = c;
                n = k + 1;
            }
        }
        let s = out.get(..n)?;
        let end = s
            .iter()
            .rposition(|&c| c != b'@' && c != b' ')
            .map_or(0, |p| p + 1);
        // Text after the first '@' is padding.
        let end = s.iter().take(end).position(|&c| c == b'@').unwrap_or(end);
        Some(end)
    }
}

/// A short fixed text field.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Text<const N: usize> {
    pub len: u8,
    pub b: [u8; N],
}

impl<const N: usize> Default for Text<N> {
    fn default() -> Self {
        Text { len: 0, b: [0; N] }
    }
}

impl<const N: usize> Text<N> {
    fn read(bits: &Bits, at: usize, chars: usize) -> Option<Self> {
        let mut t = Text { len: 0, b: [0; N] };
        t.len = bits.text(at, chars.min(N), &mut t.b)? as u8;
        Some(t)
    }

    /// The text (6-bit ASCII is a subset of ASCII).
    pub fn as_str(&self) -> &str {
        let s = self.b.get(..self.len as usize).unwrap_or(&[]);
        core::str::from_utf8(s).unwrap_or("")
    }
}

/// What one message said. Fields a message type does not carry stay at
/// their defaults (and `has_pos` false).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Message {
    pub msg_type: u8,
    pub repeat: u8,
    pub mmsi: u32,
    /// Types 1-3: navigational status (15 = not defined).
    pub status: u8,
    /// Types 1-3: rate of turn, raw (-128 = not available).
    pub rot: i8,
    pub has_pos: bool,
    /// Longitude, 1/10000 minute, east positive.
    pub lon: i32,
    /// Latitude, 1/10000 minute, north positive.
    pub lat: i32,
    /// Speed over ground, 1/10 knot (1023 = not available).
    pub sog: u16,
    /// Course over ground, 1/10 degree (3600 = not available).
    pub cog: u16,
    /// True heading, degrees (511 = not available).
    pub heading: u16,
    /// UTC second of the report (60 = not available).
    pub second: u8,
    pub accuracy: bool,
    /// Type 24: part 0 (A, name) or 1 (B, type and callsign).
    pub part: u8,
    pub imo: u32,
    pub callsign: Text<7>,
    pub name: Text<20>,
    pub destination: Text<20>,
    pub ship_type: u8,
    /// Dimensions from the position reference: bow, stern (m), port,
    /// starboard (m).
    pub to_bow: u16,
    pub to_stern: u16,
    pub to_port: u8,
    pub to_starboard: u8,
    /// Type 5: maximum draught, 1/10 m.
    pub draught: u8,
    /// Type 5: ETA month, day, hour, minute (0/0/24/60 = not available).
    pub eta_month: u8,
    pub eta_day: u8,
    pub eta_hour: u8,
    pub eta_minute: u8,
}

impl Message {
    fn position(&mut self, bits: &Bits, lon_at: usize) -> Option<()> {
        let lon = bits.i(lon_at, 28)?;
        let lat = bits.i(lon_at + 28, 27)?;
        self.lon = lon;
        self.lat = lat;
        self.has_pos = lon != LON_NA
            && lat != LAT_NA
            && lon.abs() <= 180 * 600_000
            && lat.abs() <= 90 * 600_000;
        Some(())
    }

    fn dims(&mut self, bits: &Bits, at: usize) -> Option<()> {
        self.to_bow = bits.u(at, 9)? as u16;
        self.to_stern = bits.u(at + 9, 9)? as u16;
        self.to_port = bits.u(at + 18, 6)? as u8;
        self.to_starboard = bits.u(at + 24, 6)? as u8;
        Some(())
    }

    /// Decode a message (its bytes, most significant bit first). `None` if
    /// it is shorter than its type needs.
    pub fn decode(b: &[u8]) -> Option<Message> {
        let bits = Bits::new(b);
        let mut m = Message {
            msg_type: bits.u(0, 6)? as u8,
            repeat: bits.u(6, 2)? as u8,
            mmsi: bits.u(8, 30)?,
            ..Message::default()
        };
        match m.msg_type {
            1..=3 => {
                m.status = bits.u(38, 4)? as u8;
                m.rot = bits.i(42, 8)? as i8;
                m.sog = bits.u(50, 10)? as u16;
                m.accuracy = bits.u(60, 1)? == 1;
                m.position(&bits, 61)?;
                m.cog = bits.u(116, 12)? as u16;
                m.heading = bits.u(128, 9)? as u16;
                m.second = bits.u(137, 6)? as u8;
            }
            5 => {
                m.imo = bits.u(40, 30)?;
                m.callsign = Text::read(&bits, 70, 7)?;
                m.name = Text::read(&bits, 112, 20)?;
                m.ship_type = bits.u(232, 8)? as u8;
                m.dims(&bits, 240)?;
                m.eta_month = bits.u(274, 4)? as u8;
                m.eta_day = bits.u(278, 5)? as u8;
                m.eta_hour = bits.u(283, 5)? as u8;
                m.eta_minute = bits.u(288, 6)? as u8;
                m.draught = bits.u(294, 8)? as u8;
                m.destination = Text::read(&bits, 302, 20)?;
            }
            18 => {
                m.sog = bits.u(46, 10)? as u16;
                m.accuracy = bits.u(56, 1)? == 1;
                m.position(&bits, 57)?;
                m.cog = bits.u(112, 12)? as u16;
                m.heading = bits.u(124, 9)? as u16;
                m.second = bits.u(133, 6)? as u8;
                // Not a navigational status: report "not defined".
                m.status = 15;
            }
            24 => {
                m.part = bits.u(38, 2)? as u8;
                match m.part {
                    0 => m.name = Text::read(&bits, 40, 20)?,
                    1 => {
                        m.ship_type = bits.u(40, 8)? as u8;
                        m.callsign = Text::read(&bits, 90, 7)?;
                        m.dims(&bits, 132)?;
                    }
                    _ => {}
                }
            }
            _ => {}
        }
        Some(m)
    }
}

fn armour(v: u8) -> u8 {
    if v < 40 {
        v + 48
    } else {
        v + 56
    }
}

/// NMEA 0183 checksum: XOR of the bytes between '!' and '*'.
pub fn nmea_checksum(body: &[u8]) -> u8 {
    body.iter().fold(0, |a, &b| a ^ b)
}

/// Write a message as `!AIVDM` sentences (each ending "\r\n") into `out`:
/// one sentence when it fits (up to 60 payload characters), else several
/// with `seq` (0..9) as the sequence id. `channel` is b'A' or b'B'.
/// Returns the bytes written, or `None` if `out` is too small.
pub fn to_nmea(msg: &[u8], channel: u8, seq: u8, out: &mut [u8]) -> Option<usize> {
    const PER: usize = 60;
    let nbits = msg.len() * 8;
    let nchars = nbits.div_ceil(6);
    let fill = nchars * 6 - nbits;
    let parts = nchars.div_ceil(PER).max(1);
    if parts > 9 {
        return None;
    }
    let bits = Bits::new(msg);
    let mut w = 0;
    for p in 0..parts {
        let start = w;
        let put = |c: u8, w: &mut usize, out: &mut [u8]| -> Option<()> {
            *out.get_mut(*w)? = c;
            *w += 1;
            Some(())
        };
        put(b'!', &mut w, out)?;
        for &c in b"AIVDM," {
            put(c, &mut w, out)?;
        }
        put(b'0' + parts as u8, &mut w, out)?;
        put(b',', &mut w, out)?;
        put(b'1' + p as u8, &mut w, out)?;
        put(b',', &mut w, out)?;
        if parts > 1 {
            put(b'0' + seq % 10, &mut w, out)?;
        }
        put(b',', &mut w, out)?;
        put(channel, &mut w, out)?;
        put(b',', &mut w, out)?;
        let first = p * PER;
        let last = (first + PER).min(nchars);
        for k in first..last {
            let at = 6 * k;
            let v = if at + 6 <= nbits {
                bits.u(at, 6)?
            } else {
                // The last character, padded with zero bits.
                let have = nbits - at;
                bits.u(at, have)? << (6 - have)
            };
            put(armour(v as u8), &mut w, out)?;
        }
        put(b',', &mut w, out)?;
        put(
            b'0' + if p + 1 == parts { fill as u8 } else { 0 },
            &mut w,
            out,
        )?;
        let sum = nmea_checksum(out.get(start + 1..w)?);
        put(b'*', &mut w, out)?;
        const HEX: &[u8; 16] = b"0123456789ABCDEF";
        put(*HEX.get((sum >> 4) as usize)?, &mut w, out)?;
        put(*HEX.get((sum & 15) as usize)?, &mut w, out)?;
        put(b'\r', &mut w, out)?;
        put(b'\n', &mut w, out)?;
    }
    Some(w)
}

/// Read the 6-bit payload of `!AIVDM` sentences back into message bytes
/// (for tests and for checking against published sentences). `payload`
/// is the armoured text, `fill` the fill bits of the last sentence.
/// Returns the byte count (whole bytes only).
pub fn from_armoured(payload: &[u8], fill: usize, out: &mut [u8]) -> Option<usize> {
    let mut acc: u32 = 0;
    let mut nacc = 0;
    let mut n = 0;
    let total = (payload.len() * 6).checked_sub(fill)?;
    let mut used = 0;
    for &c in payload {
        let v = c.checked_sub(48)?;
        let v = if v > 40 { v.checked_sub(8)? } else { v };
        if v > 63 {
            return None;
        }
        for k in (0..6).rev() {
            if used == total {
                break;
            }
            acc = (acc << 1) | ((v >> k) & 1) as u32;
            nacc += 1;
            used += 1;
            if nacc == 8 {
                *out.get_mut(n)? = acc as u8;
                n += 1;
                acc = 0;
                nacc = 0;
            }
        }
    }
    Some(n)
}
