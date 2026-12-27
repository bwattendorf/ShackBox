//! D-STAR reflector *addressing* and which families a ShackBox hotspot can
//! actually link to: DExtra (`XRF`) on UDP 30001, DPlus (`REF`) on 20001,
//! DCS on 30051, and the multi-protocol `XLX` reflectors. Their names
//! (`REF001C`, `XRF310A`, `DCS002B`, `XLX307C`) and module letters.
//!
//! **What can be linked and what cannot** ([`Family::link_with`]), from
//! published descriptions only:
//! - **XRF (DExtra):** linkable. The byte-level DExtra link already lives in
//!   the firmware (`firmware/src/app/dextra.c`), built from the Vexillum
//!   DExtra reference.
//! - **XLX:** linkable *through DExtra*. An XLX reflector runs the REF, XRF
//!   and DCS protocols as well as its own interlink; a client reaches an XLX
//!   module with the DExtra (`XRF`) protocol (F4FXL, "REF, XRF, DCS, XLX:
//!   what's the difference?", <https://f4fxl.org/ref-xrf-dcs-xlx-whats-the-difference>,
//!   read 2026-12-26: "to reach XLX208 module C, you use XRF208C ... not
//!   XLX208C"). So [`link_with`](Family::link_with) of an XLX name returns
//!   [`Family::Xrf`]: the firmware links it with the DExtra code it already
//!   has, on port 30001. An XLX reflector can also be reached on DMR and on
//!   Fusion (YSF) with transcoding; those go through the hotspot's existing
//!   DMR / YSF networks pointed at the XLX's DMR / YSF module, not through
//!   this module.
//! - **DPlus (REF):** NOT linkable here. Two reasons: no citable, non-GPL,
//!   byte-level description of the DPlus link handshake is available (it
//!   lives only in GPL gateway source, off limits); and DPlus reflectors
//!   accept a link only from a callsign registered in the D-STAR "US Trust"
//!   gateway system (F4FXL, same page: "DPlus requires US-Trust
//!   registration"), a closed registration ShackBox cannot satisfy on its
//!   own. [`link_with`](Family::link_with) returns `None`.
//! - **DCS:** NOT linkable here. No citable, non-GPL, byte-level description
//!   of the DCS link handshake was found (searched again 2026-12-26: the
//!   Vexillum reference has no DCS page; the qsl.net/KB9MWR DCS pages and
//!   DSTARUncovered.pdf describe the over-the-air stream, not the reflector
//!   link; the byte-level form lives only in GPL gateway source).
//!   [`link_with`](Family::link_with) returns `None`.
//!
//! Sources: the reflector-name and module conventions are the ones Icom's
//! D-STAR radios, their manuals and the reflector community use (`REF`/`XRF`/
//! `DCS`/`XLX` + three characters + a module letter `A`-`Z`); the ports are
//! from the N6JET Digital Voice Modes Ports Guide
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
    /// XLX multi-protocol reflector. Reached with the DExtra (`XRF`)
    /// protocol on UDP 30001 (see [`Family::link_with`]).
    Xlx,
}

impl Family {
    /// The UDP port the reflector listens on for this family's *own* native
    /// protocol. For [`Family::Xlx`] this is the DExtra port, because that
    /// is how ShackBox reaches it (see [`Family::link_with`]).
    pub const fn port(self) -> u16 {
        match self {
            Family::Ref => 20001,
            Family::Xrf => 30001,
            Family::Dcs => 30051,
            Family::Xlx => 30001,
        }
    }

    /// The 3-letter name prefix.
    pub const fn prefix(self) -> &'static [u8; 3] {
        match self {
            Family::Ref => b"REF",
            Family::Xrf => b"XRF",
            Family::Dcs => b"DCS",
            Family::Xlx => b"XLX",
        }
    }

    /// The protocol family ShackBox can actually link this reflector with,
    /// or `None` when ShackBox has no way to link it (see
    /// [`Family::blocked_reason`]). `Xrf` links as DExtra; `Xlx` also links
    /// as DExtra (XLX runs the DExtra protocol); `Ref` and `Dcs` return
    /// `None`.
    pub const fn link_with(self) -> Option<Family> {
        match self {
            Family::Xrf => Some(Family::Xrf),
            Family::Xlx => Some(Family::Xrf),
            Family::Ref | Family::Dcs => None,
        }
    }

    /// Why this family cannot be linked, or `None` when it can
    /// ([`Family::link_with`] is `Some`). Kept short for a status line.
    pub const fn blocked_reason(self) -> Option<&'static str> {
        match self {
            Family::Xrf | Family::Xlx => None,
            Family::Ref => Some("DPlus (REF) needs D-STAR registration"),
            Family::Dcs => Some("DCS: no open link protocol"),
        }
    }

    fn from_prefix(p: &[u8]) -> Option<Family> {
        if p.eq_ignore_ascii_case(b"REF") {
            Some(Family::Ref)
        } else if p.eq_ignore_ascii_case(b"XRF") {
            Some(Family::Xrf)
        } else if p.eq_ignore_ascii_case(b"DCS") {
            Some(Family::Dcs)
        } else if p.eq_ignore_ascii_case(b"XLX") {
            Some(Family::Xlx)
        } else {
            None
        }
    }
}

/// A parsed reflector name: family, the three-character designator (upper
/// case), its numeric value when the designator is all digits, and the
/// module letter if one was given.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct Reflector {
    /// The family (REF/XRF/DCS/XLX).
    pub family: Family,
    /// The three-character designator, upper case (`b"001"`, `b"USA"`).
    pub code: [u8; 3],
    /// The numeric value of the designator, 0..=999; 0 when it is not all
    /// digits (an XLX designator such as `USA`).
    pub number: u16,
    /// The module letter `A`-`Z`, if the name carried one.
    pub module: Option<u8>,
}

/// Parse a reflector name: a `REF`/`XRF`/`DCS`/`XLX` prefix
/// (case-insensitive), a three-character designator, and an optional single
/// module letter `A`-`Z` (case-insensitive). For REF/XRF/DCS the designator
/// must be three digits (`REF001C`, `XRF310`, `dcs002b`); for XLX it may be
/// any three ASCII letters or digits (`XLX307C`, `xlxusaB`). Anything else
/// returns `None`.
pub fn parse(name: &str) -> Option<Reflector> {
    let b = name.as_bytes();
    let family = Family::from_prefix(b.get(0..3)?)?;
    let rest = b.get(3..)?;
    if rest.len() != 3 && rest.len() != 4 {
        return None;
    }
    let desig = rest.get(0..3)?;
    let mut code = [0u8; 3];
    let mut number = 0u16;
    let mut all_digits = true;
    for (i, &c) in desig.iter().enumerate() {
        let allow = if family == Family::Xlx {
            c.is_ascii_alphanumeric()
        } else {
            c.is_ascii_digit()
        };
        if !allow {
            return None;
        }
        code[i] = c.to_ascii_uppercase();
        if c.is_ascii_digit() {
            number = number.checked_mul(10)?.checked_add(u16::from(c - b'0'))?;
        } else {
            all_digits = false;
        }
    }
    if !all_digits {
        number = 0;
    }
    let module = match rest.get(3) {
        None => None,
        Some(&m) if m.is_ascii_alphabetic() => Some(m.to_ascii_uppercase()),
        Some(_) => return None,
    };
    Some(Reflector {
        family,
        code,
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
                code: *b"001",
                number: 1,
                module: Some(b'C')
            })
        );
        assert_eq!(
            parse("xrf310a"),
            Some(Reflector {
                family: Family::Xrf,
                code: *b"310",
                number: 310,
                module: Some(b'A')
            })
        );
        assert_eq!(
            parse("DCS002"),
            Some(Reflector {
                family: Family::Dcs,
                code: *b"002",
                number: 2,
                module: None
            })
        );
    }

    #[test]
    fn parse_xlx() {
        // XLX with a numeric designator: number is set.
        assert_eq!(
            parse("XLX307C"),
            Some(Reflector {
                family: Family::Xlx,
                code: *b"307",
                number: 307,
                module: Some(b'C')
            })
        );
        // XLX with a letter designator: code kept, number 0.
        assert_eq!(
            parse("xlxusaB"),
            Some(Reflector {
                family: Family::Xlx,
                code: *b"USA",
                number: 0,
                module: Some(b'B')
            })
        );
        // A letter designator is allowed only for XLX, not REF/XRF/DCS.
        assert!(!valid("XRFUSA"));
        assert!(!valid("DCSUSA"));
        assert!(!valid("REFUSA"));
        // XLX still rejects the wrong length and a non-letter module.
        assert!(!valid("XLX30")); // two chars
        assert!(!valid("XLX3077C")); // four chars
        assert!(!valid("XLX3079")); // module must be a letter
    }

    #[test]
    fn ports() {
        assert_eq!(Family::Ref.port(), 20001);
        assert_eq!(Family::Xrf.port(), 30001);
        assert_eq!(Family::Dcs.port(), 30051);
        assert_eq!(Family::Xlx.port(), 30001); // reached via DExtra
    }

    #[test]
    fn link_with_and_reason() {
        // XRF and XLX link as DExtra; REF and DCS cannot be linked.
        assert_eq!(Family::Xrf.link_with(), Some(Family::Xrf));
        assert_eq!(Family::Xlx.link_with(), Some(Family::Xrf));
        assert_eq!(Family::Ref.link_with(), None);
        assert_eq!(Family::Dcs.link_with(), None);

        assert!(Family::Xrf.blocked_reason().is_none());
        assert!(Family::Xlx.blocked_reason().is_none());
        assert!(Family::Ref.blocked_reason().is_some());
        assert!(Family::Dcs.blocked_reason().is_some());

        // A family is linkable exactly when it has no blocked reason.
        for f in [Family::Ref, Family::Xrf, Family::Dcs, Family::Xlx] {
            assert_eq!(f.link_with().is_some(), f.blocked_reason().is_none());
            // Whatever we link with is itself a linkable family.
            if let Some(via) = f.link_with() {
                assert!(via.link_with().is_some());
            }
        }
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
