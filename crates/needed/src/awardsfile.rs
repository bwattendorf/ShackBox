//! Reading the operator's AWARDS.TXT: which awards and variants are on.
//!
//! One line per award: a family keyword, then `ON` or `OFF`, then the
//! variants (none after `ON` means every variant of that family). `#` and
//! blank lines are comments. Unknown words and damaged lines are skipped,
//! so a bad file never fails; it just turns on what it could read.
//!
//! ```text
//! # my awards
//! DXCC ON MIXED CW PHONE
//! WAS  ON
//! VUCC ON
//! WAC  OFF
//! POTA ON HUNTER
//! ```

use crate::evaluate::On;
use crate::rule::Award;

/// A family keyword and the (variant keyword, award) pairs under it.
fn family(kw: &[u8]) -> Option<&'static [(&'static str, Award)]> {
    use Award::*;
    Some(match () {
        _ if eq(kw, "DXCC") => &[
            ("MIXED", DxccMixed),
            ("CW", DxccCw),
            ("PHONE", DxccPhone),
            ("DIGITAL", DxccDigital),
            ("SAT", DxccSat),
            ("CHALLENGE", DxccChallenge),
            ("5BAND", Dxcc5Band),
        ],
        _ if eq(kw, "WAS") => &[
            ("MIXED", WasMixed),
            ("CW", WasCw),
            ("PHONE", WasPhone),
            ("DIGITAL", WasDigital),
            ("RTTY", WasRtty),
            ("SAT", WasSat),
            ("TRIPLEPLAY", WasTriplePlay),
            ("AMERICA250", WasAmerica250),
            ("5BAND", Was5Band),
        ],
        _ if eq(kw, "VUCC") => &[("VUCC", Vucc)],
        _ if eq(kw, "FFMA") => &[("FFMA", Ffma)],
        _ if eq(kw, "WAC") => &[
            ("PHONE", WacPhone),
            ("CW", WacCw),
            ("DIGITAL", WacDigital),
            ("IMAGE", WacImage),
            ("SAT", WacSat),
        ],
        _ if eq(kw, "WAZ") => &[("WAZ", Waz)],
        _ if eq(kw, "WPX") => &[("WPX", Wpx)],
        _ if eq(kw, "IOTA") => &[("IOTA", Iota)],
        _ if eq(kw, "USACA") => &[("USACA", UsaCa)],
        _ if eq(kw, "POTA") => &[("HUNTER", PotaHunter), ("ACTIVATOR", PotaActivator)],
        _ if eq(kw, "SOTA") => &[("CHASER", SotaChaser), ("ACTIVATOR", SotaActivator)],
        _ if eq(kw, "WWFF") => &[("WWFF", Wwff)],
        _ => return None,
    })
}

fn eq(a: &[u8], b: &str) -> bool {
    a.eq_ignore_ascii_case(b.as_bytes())
}

/// Read an AWARDS.TXT file into an [`On`] set. A missing or damaged file
/// just turns on whatever lines read cleanly (empty input turns nothing
/// on).
pub fn read(text: &[u8]) -> On {
    let mut on = On::none();
    for line in text.split(|&b| b == b'\n') {
        let line = trim(line);
        if line.is_empty() || line.first() == Some(&b'#') {
            continue;
        }
        let mut tok = line
            .split(|b| b.is_ascii_whitespace())
            .filter(|t| !t.is_empty());
        let Some(fam_kw) = tok.next() else {
            continue;
        };
        let Some(vars) = family(fam_kw) else {
            continue;
        };
        let state = tok.next();
        if !state.is_some_and(|s| eq(s, "ON")) {
            // OFF, or a missing/unknown state word: leave the family off.
            continue;
        }
        let mut any_variant = false;
        for t in tok {
            if let Some((_, a)) = vars.iter().find(|(name, _)| eq(t, name)) {
                on.set(*a, true);
                any_variant = true;
            }
        }
        if !any_variant {
            // ON with no variants: the whole family.
            for (_, a) in vars {
                on.set(*a, true);
            }
        }
    }
    on
}

fn trim(mut s: &[u8]) -> &[u8] {
    while let [first, rest @ ..] = s {
        if first.is_ascii_whitespace() || *first == b'\r' {
            s = rest;
        } else {
            break;
        }
    }
    while let [rest @ .., last] = s {
        if last.is_ascii_whitespace() || *last == b'\r' {
            s = rest;
        } else {
            break;
        }
    }
    s
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::rule::Award::*;

    #[test]
    fn reads_lines() {
        let f = b"# mine\nDXCC ON MIXED CW\nWAS ON\nVUCC ON\nWAC OFF\nPOTA ON HUNTER\n";
        let on = read(f);
        assert!(on.is_on(DxccMixed));
        assert!(on.is_on(DxccCw));
        assert!(!on.is_on(DxccPhone));
        assert!(on.is_on(WasMixed) && on.is_on(WasRtty)); // whole family
        assert!(on.is_on(Vucc));
        assert!(!on.is_on(WacPhone));
        assert!(on.is_on(PotaHunter) && !on.is_on(PotaActivator));
    }

    #[test]
    fn damaged_never_fails() {
        let f = b"garbage line\nDXCC\nDXCC MAYBE MIXED\n\n\rDXCC ON ZZZ\nWAS on phone\n";
        let on = read(f);
        // "DXCC ON ZZZ": ON with no known variant -> whole DXCC family.
        assert!(on.is_on(DxccMixed));
        // case-insensitive "WAS on phone"
        assert!(on.is_on(WasPhone));
        assert!(!on.is_on(WasMixed));
    }

    #[test]
    fn empty_turns_nothing_on() {
        let on = read(b"");
        assert!(crate::rule::RULES.iter().all(|r| !on.is_on(r.award)));
    }
}
