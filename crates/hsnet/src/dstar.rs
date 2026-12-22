//! D-STAR reflector *addressing*: the reflector families a hotspot links to
//! (DPlus/REF on UDP 20001, DExtra/XRF on UDP 30001, DCS on UDP 30051),
//! their names (`REF001C`, `XRF310A`, `DCS002B`) and module letters.
//!
//! What this module does **not** build: the DPlus and DCS *link handshakes*
//! (the connect, poll/keep-alive and voice-stream packets). No citable,
//! non-GPL, byte-level description of those two was available when this was
//! written, so building them would have meant copying reflector/gateway
//! source (off limits) or guessing bytes (which would not interoperate).
//! They are listed as not done in `docs/cloud/hotspot-nets.md`. DExtra (XRF)
//! linking already lives in the firmware (`dextra.c`), built from the
//! Vexillum DExtra reference.
//!
//! Sources: the reflector-name and module conventions are the ones Icom's
//! D-STAR radios, their manuals and the reflector community use (`REF`/`XRF`/
//! `DCS` + three digits + a module letter `A`-`Z`); the ports are from the
//! N6JET Digital Voice Modes Ports Guide
//! (<https://www.n6jet.com/dv-ports-guide.html>, read 2026-12-22). No
//! gateway source (ircDDBGateway, xlxd, urfd) was read.

/// A D-STAR reflector family.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Family {
    /// DPlus (`REF`), UDP 20001.
    Ref,
    /// DExtra (`XRF`), UDP 30001.
    Xrf,
    /// DCS, UDP 30051.
    Dcs,
}

impl Family {
    /// The UDP port the reflector listens on.
    pub const fn port(self) -> u16 {
        match self {
            Family::Ref => 20001,
            Family::Xrf => 30001,
            Family::Dcs => 30051,
        }
    }

    /// The 3-letter name prefix.
    pub const fn prefix(self) -> &'static [u8; 3] {
        match self {
            Family::Ref => b"REF",
            Family::Xrf => b"XRF",
            Family::Dcs => b"DCS",
        }
    }

    fn from_prefix(p: &[u8]) -> Option<Family> {
        if p.eq_ignore_ascii_case(b"REF") {
            Some(Family::Ref)
        } else if p.eq_ignore_ascii_case(b"XRF") {
            Some(Family::Xrf)
        } else if p.eq_ignore_ascii_case(b"DCS") {
            Some(Family::Dcs)
        } else {
            None
        }
    }
}

/// A parsed reflector name: family, the 3-digit number, and the module
/// letter if one was given.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Reflector {
    /// The family (REF/XRF/DCS).
    pub family: Family,
    /// The reflector number, 0..=999.
    pub number: u16,
    /// The module letter `A`-`Z`, if the name carried one.
    pub module: Option<u8>,
}

/// Parse a reflector name: a `REF`/`XRF`/`DCS` prefix (case-insensitive),
/// exactly three digits, and an optional single module letter `A`-`Z`
/// (case-insensitive). Examples: `REF001C`, `XRF310`, `dcs002b`. Anything
/// else returns `None`.
pub fn parse(name: &str) -> Option<Reflector> {
    let b = name.as_bytes();
    let family = Family::from_prefix(b.get(0..3)?)?;
    let rest = b.get(3..)?;
    if rest.len() != 3 && rest.len() != 4 {
        return None;
    }
    let digits = rest.get(0..3)?;
    let mut number = 0u16;
    for &c in digits {
        if !c.is_ascii_digit() {
            return None;
        }
        number = number.checked_mul(10)?.checked_add(u16::from(c - b'0'))?;
    }
    let module = match rest.get(3) {
        None => None,
        Some(&m) if m.is_ascii_alphabetic() => Some(m.to_ascii_uppercase()),
        Some(_) => return None,
    };
    Some(Reflector {
        family,
        number,
        module,
    })
}

/// True if `name` is a valid reflector name (with or without a module).
pub fn valid(name: &str) -> bool {
    parse(name).is_some()
}

/// True if `c` is a usable module letter (`A`-`Z`).
pub const fn module_ok(c: u8) -> bool {
    c.is_ascii_uppercase()
}

/// True if `host` is a plausible DNS host or dotted IPv4-ish string: only
/// letters, digits, `.` and `-`, 1..=63 long, not starting or ending with
/// `.` or `-`, and no empty label. (The firmware resolves and connects; this
/// is only a sanity check on a typed address.)
pub fn host_ok(host: &str) -> bool {
    let b = host.as_bytes();
    if b.is_empty() || b.len() > 63 {
        return false;
    }
    let mut prev = b'.';
    for &c in b {
        let ok = c.is_ascii_alphanumeric() || c == b'.' || c == b'-';
        if !ok {
            return false;
        }
        if c == b'.' && (prev == b'.' || prev == b'-') {
            return false;
        }
        if c == b'-' && prev == b'.' {
            return false;
        }
        prev = c;
    }
    prev != b'.' && prev != b'-'
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parse_each_family() {
        assert_eq!(
            parse("REF001C"),
            Some(Reflector {
                family: Family::Ref,
                number: 1,
                module: Some(b'C')
            })
        );
        assert_eq!(
            parse("xrf310a"),
            Some(Reflector {
                family: Family::Xrf,
                number: 310,
                module: Some(b'A')
            })
        );
        assert_eq!(
            parse("DCS002"),
            Some(Reflector {
                family: Family::Dcs,
                number: 2,
                module: None
            })
        );
    }

    #[test]
    fn ports() {
        assert_eq!(Family::Ref.port(), 20001);
        assert_eq!(Family::Xrf.port(), 30001);
        assert_eq!(Family::Dcs.port(), 30051);
    }

    #[test]
    fn rejects_bad_names() {
        assert!(!valid(""));
        assert!(!valid("REF"));
        assert!(!valid("REF01C")); // only two digits
        assert!(!valid("REF0012C")); // four digits
        assert!(!valid("ABC001C")); // unknown family
        assert!(!valid("REF00AC")); // non-digit in the number
        assert!(!valid("REF001CD")); // two module letters
        assert!(!valid("REF0019")); // module must be a letter
    }

    #[test]
    fn host_validation() {
        assert!(host_ok("ref001.example.net"));
        assert!(host_ok("192.0.2.1"));
        assert!(!host_ok(""));
        assert!(!host_ok(".leading.dot"));
        assert!(!host_ok("trailing.dash-"));
        assert!(!host_ok("double..dot"));
        assert!(!host_ok("bad_underscore"));
    }
}
