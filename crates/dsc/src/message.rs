//! DSC call symbols and the parsed call (ITU-R M.493-8 Annex 1, Tables 3,
//! 4, 5, 9, 10, 11, 12; §§ 8, 9).
//!
//! A call, after the phasing, is a sequence of information characters:
//! the format specifier (sent as two identical characters), then an
//! address or area (for some formats), a category, the sender's
//! self-identification, the message (telecommands and any
//! frequency/channel or distress information), the end-of-sequence
//! character and the error-check character. All symbol numbers below are
//! from the standard's tables.

// --- Phasing (§ 8.1, Table 3) -------------------------------------------

/// The DX phasing character (sent in every DX phasing slot).
pub const PHASE_DX: u8 = 125;
/// The RX phasing characters, in order (RX-7 .. RX-0): a count-down that
/// lets the receiver find the four-character DX/RX offset.
pub const PHASE_RX: [u8; 8] = [111, 110, 109, 108, 107, 106, 105, 104];

// --- Format specifier (Table 3) -----------------------------------------

/// Distress call.
pub const FMT_DISTRESS: u8 = 112;
/// Call to all ships.
pub const FMT_ALL_SHIPS: u8 = 116;
/// Call to a group of stations with a common interest.
pub const FMT_GROUP: u8 = 114;
/// Call to ships in a geographic area.
pub const FMT_AREA: u8 = 102;
/// Call to an individual station.
pub const FMT_INDIVIDUAL: u8 = 120;
/// Individual station, semi-automatic/automatic service.
pub const FMT_INDIVIDUAL_AUTO: u8 = 123;

// --- Category (Table 9) -------------------------------------------------

pub const CAT_ROUTINE: u8 = 100;
pub const CAT_SHIP_BUSINESS: u8 = 106;
pub const CAT_SAFETY: u8 = 108;
pub const CAT_URGENCY: u8 = 110;
pub const CAT_DISTRESS: u8 = 112;

// --- End of sequence (§ 9.3) --------------------------------------------

/// Acknowledgement requested (RQ).
pub const EOS_ACK_RQ: u8 = 117;
/// Acknowledgement (BQ).
pub const EOS_ACK_BQ: u8 = 122;
/// Other calls / no acknowledgement expected.
pub const EOS_OTHER: u8 = 127;

/// "No information" filler (Tables 11 and 12): fills unused message fields.
pub const NO_INFORMATION: u8 = 126;

/// The call's format, named.
pub fn format_name(fs: u8) -> &'static str {
    match fs {
        FMT_DISTRESS => "Distress",
        FMT_ALL_SHIPS => "All ships",
        FMT_GROUP => "Group",
        FMT_AREA => "Geographic area",
        FMT_INDIVIDUAL => "Individual",
        FMT_INDIVIDUAL_AUTO => "Individual (auto)",
        _ => "Unknown format",
    }
}

/// The category, named (Table 9); "" for a value that is not a category.
pub fn category_name(cat: u8) -> &'static str {
    match cat {
        CAT_ROUTINE => "Routine",
        CAT_SHIP_BUSINESS => "Ship's business",
        CAT_SAFETY => "Safety",
        CAT_URGENCY => "Urgency",
        CAT_DISTRESS => "Distress",
        _ => "",
    }
}

/// End-of-sequence, named.
pub fn eos_name(eos: u8) -> &'static str {
    match eos {
        EOS_ACK_RQ => "RQ (acknowledgement requested)",
        EOS_ACK_BQ => "BQ (acknowledgement)",
        EOS_OTHER => "EOS",
        _ => "",
    }
}

/// Whether `sym` is a valid end-of-sequence character (so the body ends).
pub fn is_eos(sym: u8) -> bool {
    matches!(sym, EOS_ACK_RQ | EOS_ACK_BQ | EOS_OTHER)
}

/// Nature of distress (Table 10); "" for an unlisted value.
pub fn nature_name(n: u8) -> &'static str {
    match n {
        100 => "Fire, explosion",
        101 => "Flooding",
        102 => "Collision",
        103 => "Grounding",
        104 => "Listing, capsizing",
        105 => "Sinking",
        106 => "Disabled and adrift",
        107 => "Undesignated distress",
        108 => "Abandoning ship",
        109 => "Piracy, armed robbery",
        110 => "Person overboard",
        112 => "EPIRB emission",
        _ => "",
    }
}

/// First telecommand (Table 11); "" for an unlisted value.
pub fn telecommand1_name(t: u8) -> &'static str {
    match t {
        100 => "F3E/G3E simplex telephony",
        101 => "F3E/G3E duplex telephony",
        103 => "Polling",
        104 => "Unable to comply",
        105 => "End of call",
        106 => "Data",
        109 => "J3E telephony",
        110 => "Distress acknowledgement",
        111 => "H3E telephony",
        112 => "Distress relay",
        113 => "F1B/J2B FEC teleprinter",
        115 => "F1B/J2B ARQ teleprinter",
        116 => "F1B/J2B teleprinter receive only",
        118 => "Test",
        119 => "F1B/J2B teleprinter",
        120 => "A1A Morse telegraphy",
        121 => "Ship position / registration updating",
        123 => "A1A Morse (narrow band)",
        124 => "F1C/F2C/F3C facsimile",
        126 => "No information",
        _ => "",
    }
}

/// Second telecommand (Table 12); "" for an unlisted value.
pub fn telecommand2_name(t: u8) -> &'static str {
    match t {
        100 => "No reason given",
        101 => "Congestion at switching centre",
        102 => "Busy",
        103 => "Queue indication",
        104 => "Station barred",
        105 => "No operator available",
        106 => "Operator temporarily unavailable",
        107 => "Equipment disabled",
        108 => "Unable to use proposed channel",
        109 => "Unable to use proposed mode",
        110 => "Ships and aircraft (Res. 18)",
        111 => "Medical transport",
        112 => "Pay-phone / public call office",
        113 => "Facsimile / data per ITU-T",
        126 => "No information",
        _ => "",
    }
}

// --- Maritime identity (MMSI), § 8.3, Table 2 ---------------------------

/// A 9-digit maritime mobile service identity, decoded from five
/// characters (ten digits X1..X10, each a digit pair 00..=99; X10 is 0 for
/// equipment that does not use ITU-R M.1080).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Mmsi {
    /// The ten digits X1..X10 as sent (0..=9 each).
    pub digits: [u8; 10],
}

impl Mmsi {
    /// From five characters (each 00..=99). `None` if any is out of range.
    pub fn from_symbols(s: &[u8; 5]) -> Option<Mmsi> {
        let mut digits = [0u8; 10];
        for (i, &c) in s.iter().enumerate() {
            if c > 99 {
                return None;
            }
            digits[2 * i] = c / 10;
            digits[2 * i + 1] = c % 10;
        }
        Some(Mmsi { digits })
    }

    /// The nine identity digits X1..X9 (X10 is the tenth-digit filler).
    pub fn nine(&self) -> [u8; 9] {
        let mut out = [0u8; 9];
        out.copy_from_slice(&self.digits[..9]);
        out
    }

    /// A ship station (first digit 1..=7: the MID leads).
    pub fn is_ship(&self) -> bool {
        matches!(self.digits[0], 2..=7)
    }

    /// A coast station (00 leads).
    pub fn is_coast(&self) -> bool {
        self.digits[0] == 0 && self.digits[1] == 0
    }

    /// A group of ships (a single 0 leads, not 00).
    pub fn is_group(&self) -> bool {
        self.digits[0] == 0 && self.digits[1] != 0
    }
}

// --- Distress coordinates and time (§ 8.3.2, § 8.3.3) -------------------

/// A distress position from five characters (ten digits): quadrant, then
/// latitude (degrees, minutes) and longitude (degrees, minutes). All nines
/// mean "no position".
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Position {
    pub have: bool,
    /// 0 NE, 1 NW, 2 SE, 3 SW (§ 8.3.2).
    pub quadrant: u8,
    pub lat_deg: u8,
    pub lat_min: u8,
    pub lon_deg: u16,
    pub lon_min: u8,
}

impl Position {
    pub fn from_symbols(s: &[u8; 5]) -> Option<Position> {
        let mut d = [0u8; 10];
        for (i, &c) in s.iter().enumerate() {
            if c > 99 {
                return None;
            }
            d[2 * i] = c / 10;
            d[2 * i + 1] = c % 10;
        }
        if d.iter().all(|&x| x == 9) {
            return Some(Position {
                have: false,
                quadrant: 0,
                lat_deg: 0,
                lat_min: 0,
                lon_deg: 0,
                lon_min: 0,
            });
        }
        Some(Position {
            have: true,
            quadrant: d[0],
            lat_deg: d[1] * 10 + d[2],
            lat_min: d[3] * 10 + d[4],
            lon_deg: d[5] as u16 * 100 + d[6] as u16 * 10 + d[7] as u16,
            lon_min: d[8] * 10 + d[9],
        })
    }
}

/// UTC time of the distress position from two characters (HHMM). 8888 means
/// "no time".
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct DistressTime {
    pub have: bool,
    pub hour: u8,
    pub minute: u8,
}

impl DistressTime {
    pub fn from_symbols(s: &[u8; 2]) -> Option<DistressTime> {
        if s[0] > 99 || s[1] > 99 {
            return None;
        }
        if s[0] == 88 && s[1] == 88 {
            return Some(DistressTime {
                have: false,
                hour: 0,
                minute: 0,
            });
        }
        Some(DistressTime {
            have: true,
            hour: s[0],
            minute: s[1],
        })
    }
}

/// The largest message (telecommands + any frequency/channel elements, or
/// the distress nature/position/time/subsequent-comm) kept raw.
pub const MESSAGE_MAX: usize = 16;

/// A decoded DSC call.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Call {
    /// Format specifier (both copies agreed).
    pub format: u8,
    /// Category, if the format carries one (not distress).
    pub category: Option<u8>,
    /// The called station or group (individual/group calls).
    pub address: Option<Mmsi>,
    /// The geographic area's five raw characters (area calls).
    pub area: Option<[u8; 5]>,
    /// The sender.
    pub self_id: Option<Mmsi>,
    /// Distress: nature of distress.
    pub nature: Option<u8>,
    /// Distress: position.
    pub position: Option<Position>,
    /// Distress: time.
    pub time: Option<DistressTime>,
    /// First telecommand, if present.
    pub telecommand1: Option<u8>,
    /// Second telecommand, if present.
    pub telecommand2: Option<u8>,
    /// Remaining message characters (frequency/channel or distress
    /// subsequent-communication), kept raw.
    pub message: [u8; MESSAGE_MAX],
    pub message_len: u8,
    /// End-of-sequence character.
    pub eos: u8,
    /// The error-check character agreed with the computed parity.
    pub ecc_ok: bool,
    /// How many of the body characters were repaired from the RX copy (the
    /// DX copy was mutilated). A quality hint.
    pub repaired: u8,
    /// How many body characters were lost (both copies mutilated); such a
    /// character reads as 0.
    pub lost: u8,
}

fn take5(body: &[u8], at: usize) -> Option<[u8; 5]> {
    if at + 5 > body.len() {
        return None;
    }
    let mut out = [0u8; 5];
    out.copy_from_slice(&body[at..at + 5]);
    Some(out)
}

impl Call {
    /// Parse `body` (the characters between the format-specifier pair and
    /// the end-of-sequence character) for format `fs`, with `eos` the
    /// end-of-sequence character, `ecc_ok` the error-check result and
    /// `repaired` the count of body characters taken from the RX copy.
    /// `None` if the body is too short for the format's fixed fields.
    pub fn parse(
        fs: u8,
        body: &[u8],
        eos: u8,
        ecc_ok: bool,
        repaired: u8,
        lost: u8,
    ) -> Option<Call> {
        let mut call = Call {
            format: fs,
            category: None,
            address: None,
            area: None,
            self_id: None,
            nature: None,
            position: None,
            time: None,
            telecommand1: None,
            telecommand2: None,
            message: [0u8; MESSAGE_MAX],
            message_len: 0,
            eos,
            ecc_ok,
            repaired,
            lost,
        };

        if fs == FMT_DISTRESS {
            // self-id(5), nature(1), position(5), time(2),
            // subsequent-communication telecommand(1).
            let self_id = take5(body, 0)?;
            call.self_id = Mmsi::from_symbols(&self_id);
            call.nature = body.get(5).copied();
            let pos = take5(body, 6)?;
            call.position = Position::from_symbols(&pos);
            if let (Some(&a), Some(&b)) = (body.get(11), body.get(12)) {
                call.time = DistressTime::from_symbols(&[a, b]);
            }
            if let Some(&t) = body.get(13) {
                call.telecommand1 = Some(t);
            }
            call.store_message(body, 13);
            return Some(call);
        }

        // Non-distress: [address(5)] [area(5)] category(1) self-id(5)
        // [telecommand1(1) telecommand2(1)] [message...].
        let mut at = 0;
        match fs {
            FMT_INDIVIDUAL | FMT_INDIVIDUAL_AUTO | FMT_GROUP => {
                let a = take5(body, at)?;
                call.address = Mmsi::from_symbols(&a);
                at += 5;
            }
            FMT_AREA => {
                call.area = Some(take5(body, at)?);
                at += 5;
            }
            FMT_ALL_SHIPS => {}
            _ => {
                // Unknown format: keep everything raw.
                call.store_message(body, 0);
                return Some(call);
            }
        }
        call.category = body.get(at).copied();
        at += 1;
        let sid = take5(body, at)?;
        call.self_id = Mmsi::from_symbols(&sid);
        at += 5;
        if let Some(&t) = body.get(at) {
            call.telecommand1 = Some(t);
        }
        if let Some(&t) = body.get(at + 1) {
            call.telecommand2 = Some(t);
        }
        at += 2;
        call.store_message(body, at);
        Some(call)
    }

    fn store_message(&mut self, body: &[u8], at: usize) {
        let n = body.len().saturating_sub(at).min(MESSAGE_MAX);
        if at < body.len() {
            self.message[..n].copy_from_slice(&body[at..at + n]);
        }
        self.message_len = n as u8;
    }

    /// The message characters that are set.
    pub fn message(&self) -> &[u8] {
        &self.message[..self.message_len as usize]
    }

    /// Whether this is a distress call or a distress-related category.
    pub fn is_distress(&self) -> bool {
        self.format == FMT_DISTRESS || self.category == Some(CAT_DISTRESS)
    }
}

/// Even vertical parity (the error-check character's 7 information bits):
/// the bit-by-bit modulo-2 sum of the information bits of every
/// information character given (§ 8.5). The format specifier (both copies)
/// and the end-of-sequence character are included; phasing and RX
/// characters are not.
pub fn ecc(info_chars: &[u8]) -> u8 {
    let mut acc = 0u8;
    for &c in info_chars {
        acc ^= c & 0x7F;
    }
    acc
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn mmsi_splits_digit_pairs() {
        // 366 920 480 -> X1..X10 = 3 6 6 9 2 0 4 8 0 0 -> pairs 36,69,20,48,00.
        let m = Mmsi::from_symbols(&[36, 69, 20, 48, 0]).unwrap();
        assert_eq!(m.nine(), [3, 6, 6, 9, 2, 0, 4, 8, 0]);
        assert!(m.is_ship());
        assert!(!m.is_coast());
        let coast = Mmsi::from_symbols(&[0, 31, 0, 0, 0]).unwrap(); // 003100000
        assert!(coast.is_coast());
        let group = Mmsi::from_symbols(&[3, 66, 0, 0, 0]).unwrap(); // 036600000
        assert!(group.is_group());
        assert!(Mmsi::from_symbols(&[100, 0, 0, 0, 0]).is_none());
    }

    #[test]
    fn position_decodes_quadrant_and_no_position() {
        // NW (1), 41 deg 12 min N, 070 deg 31 min W.
        let p = Position::from_symbols(&[14, 11, 20, 70, 31]).unwrap();
        assert!(p.have);
        assert_eq!(p.quadrant, 1);
        assert_eq!((p.lat_deg, p.lat_min), (41, 12));
        assert_eq!((p.lon_deg, p.lon_min), (70, 31));
        let none = Position::from_symbols(&[99, 99, 99, 99, 99]).unwrap();
        assert!(!none.have);
    }

    #[test]
    fn time_decodes_and_no_time() {
        let t = DistressTime::from_symbols(&[13, 45]).unwrap();
        assert_eq!((t.have, t.hour, t.minute), (true, 13, 45));
        let n = DistressTime::from_symbols(&[88, 88]).unwrap();
        assert!(!n.have);
    }

    #[test]
    fn parses_an_individual_routine_call() {
        // address 316 123 456, category routine, self 338 654 321,
        // tc1 J3E telephony, tc2 no reason, no frequency (two 126 fills).
        let body = [
            31,
            61,
            23,
            45,
            60, // address 3161234560
            CAT_ROUTINE,
            33,
            86,
            54,
            32,
            10, // self 3386543210
            109,
            100, // telecommands
            NO_INFORMATION,
            NO_INFORMATION,
        ];
        let c = Call::parse(FMT_INDIVIDUAL, &body, EOS_OTHER, true, 0, 0).unwrap();
        assert_eq!(c.category, Some(CAT_ROUTINE));
        assert_eq!(c.address.unwrap().nine(), [3, 1, 6, 1, 2, 3, 4, 5, 6]);
        assert_eq!(c.self_id.unwrap().nine(), [3, 3, 8, 6, 5, 4, 3, 2, 1]);
        assert_eq!(c.telecommand1, Some(109));
        assert_eq!(c.telecommand2, Some(100));
        assert_eq!(c.message(), &[NO_INFORMATION, NO_INFORMATION]);
        assert!(!c.is_distress());
    }

    #[test]
    fn parses_a_distress_call() {
        let body = [
            33, 86, 54, 32, 10,  // self 3386543210
            105, // nature: sinking
            14, 11, 20, 70, 31, // NW 41 12 / 070 31
            13, 45,  // 1345 UTC
            100, // subsequent: F3E/G3E telephony
        ];
        let c = Call::parse(FMT_DISTRESS, &body, EOS_OTHER, true, 0, 0).unwrap();
        assert!(c.is_distress());
        assert_eq!(c.self_id.unwrap().nine(), [3, 3, 8, 6, 5, 4, 3, 2, 1]);
        assert_eq!(c.nature, Some(105));
        assert_eq!(nature_name(105), "Sinking");
        assert!(c.position.unwrap().have);
        assert_eq!(c.time.unwrap().hour, 13);
        assert_eq!(c.telecommand1, Some(100));
    }

    #[test]
    fn too_short_a_body_is_rejected() {
        assert!(Call::parse(FMT_DISTRESS, &[1, 2, 3], EOS_OTHER, true, 0, 0).is_none());
        assert!(Call::parse(FMT_INDIVIDUAL, &[1, 2], EOS_OTHER, true, 0, 0).is_none());
    }

    #[test]
    fn ecc_is_even_vertical_parity() {
        assert_eq!(ecc(&[0b1010101, 0b0101010]), 0b1111111);
        assert_eq!(ecc(&[42, 42]), 0);
        assert_eq!(ecc(&[]), 0);
    }
}
