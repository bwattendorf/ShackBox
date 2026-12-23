//! SOTA summit references: `ASSOCIATION/RR-NNN`, e.g. `W1/HA-001`.
//!
//! The rule checked here: an association prefix of 1 to 4 letters and
//! digits with at least one letter, a `/`, a region of exactly two letters,
//! a `-`, and a summit number of exactly three digits, 001 to 999. Case is
//! ignored on input and printed in capitals; spaces around it are dropped.
//! This only checks the form: whether the summit exists is for SOTA's
//! summit list (a file the operator loads), not this function.

use crate::text::{Out, Text};

/// A summit reference in checked form.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct SummitRef {
    assoc: Text<4>,
    region: [u8; 2],
    number: u16,
}

/// Why a reference was refused.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum RefError {
    /// Nothing given.
    Empty,
    /// No `/` between association and region.
    NoSlash,
    /// The association prefix is not 1-4 letters/digits with a letter.
    BadAssociation,
    /// The region is not two letters.
    BadRegion,
    /// No `-` before the number.
    NoDash,
    /// The number is not three digits from 001 to 999.
    BadNumber,
}

impl RefError {
    /// A negative code for the C interface (-1..-6).
    pub fn code(self) -> i32 {
        match self {
            RefError::Empty => -1,
            RefError::NoSlash => -2,
            RefError::BadAssociation => -3,
            RefError::BadRegion => -4,
            RefError::NoDash => -5,
            RefError::BadNumber => -6,
        }
    }
}

fn trim(s: &[u8]) -> &[u8] {
    let start = s
        .iter()
        .position(|b| !b.is_ascii_whitespace())
        .unwrap_or(s.len());
    let end = s
        .iter()
        .rposition(|b| !b.is_ascii_whitespace())
        .map_or(start, |e| e + 1);
    s.get(start..end).unwrap_or(&[])
}

fn check_assoc(a: &[u8]) -> Result<Text<4>, RefError> {
    if a.is_empty()
        || a.len() > 4
        || !a.iter().all(u8::is_ascii_alphanumeric)
        || !a.iter().any(u8::is_ascii_alphabetic)
    {
        return Err(RefError::BadAssociation);
    }
    let mut t = Text::new();
    for &b in a {
        t.push(b.to_ascii_uppercase());
    }
    Ok(t)
}

/// Read `RR-NNN` (the part after the slash; SOTA's lists call it the
/// summit code).
fn parse_code(code: &[u8]) -> Result<([u8; 2], u16), RefError> {
    let dash = code
        .iter()
        .position(|&b| b == b'-')
        .ok_or(RefError::NoDash)?;
    let (r, rest) = code.split_at(dash);
    let n = rest.get(1..).unwrap_or(&[]);
    let [r0, r1] = r else {
        return Err(RefError::BadRegion);
    };
    if !r0.is_ascii_alphabetic() || !r1.is_ascii_alphabetic() {
        return Err(RefError::BadRegion);
    }
    if n.len() != 3 || !n.iter().all(u8::is_ascii_digit) {
        return Err(RefError::BadNumber);
    }
    let num = n.iter().fold(0u16, |acc, d| acc * 10 + u16::from(d - b'0'));
    if num == 0 {
        return Err(RefError::BadNumber);
    }
    Ok(([r0.to_ascii_uppercase(), r1.to_ascii_uppercase()], num))
}

impl SummitRef {
    /// Parse a full reference (`w1/ha-001` is accepted as `W1/HA-001`).
    pub fn parse(s: &[u8]) -> Result<Self, RefError> {
        let s = trim(s);
        if s.is_empty() {
            return Err(RefError::Empty);
        }
        let slash = s.iter().position(|&b| b == b'/').ok_or(RefError::NoSlash)?;
        let (a, rest) = s.split_at(slash);
        let assoc = check_assoc(a)?;
        let (region, number) = parse_code(rest.get(1..).unwrap_or(&[]))?;
        Ok(Self {
            assoc,
            region,
            number,
        })
    }

    /// From the two parts a spot list gives (`associationCode` "W1",
    /// `summitCode` "HA-001").
    pub fn from_parts(assoc: &[u8], code: &[u8]) -> Result<Self, RefError> {
        let assoc = check_assoc(trim(assoc))?;
        let (region, number) = parse_code(trim(code))?;
        Ok(Self {
            assoc,
            region,
            number,
        })
    }

    /// The association prefix ("W1").
    pub fn association(&self) -> &str {
        self.assoc.as_str()
    }

    /// The region ("HA").
    pub fn region(&self) -> &str {
        core::str::from_utf8(&self.region).unwrap_or("")
    }

    /// The summit number (1..=999).
    pub fn number(&self) -> u16 {
        self.number
    }

    /// The summit code, "HA-001", into `out`.
    pub fn write_code(&self, out: &mut Out<'_>) {
        out.put(&self.region);
        out.byte(b'-');
        out.byte(b'0' + (self.number / 100 % 10) as u8);
        out.byte(b'0' + (self.number / 10 % 10) as u8);
        out.byte(b'0' + (self.number % 10) as u8);
    }

    /// The summit code as text ("HA-001").
    pub fn code(&self) -> Text<6> {
        let mut b = [0u8; 6];
        let mut o = Out::new(&mut b);
        self.write_code(&mut o);
        Text::from_bytes(&b)
    }

    /// The whole reference as text ("W1/HA-001", at most 11 bytes).
    pub fn full(&self) -> Text<11> {
        let mut t = Text::from_bytes(self.assoc.as_bytes());
        t.push(b'/');
        for &b in self.code().as_bytes() {
            t.push(b);
        }
        t
    }
}
