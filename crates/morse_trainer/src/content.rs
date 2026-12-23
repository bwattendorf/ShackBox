//! Built-in practice material: common words, ham abbreviations and
//! Q-codes, names and made-up place names for the QSO bot, and call signs
//! generated from prefix patterns.
//!
//! The word lists were written for ShackBox (2026-12-19; see
//! docs/PROVENANCE.md). Call signs are random: prefix blocks from the ITU
//! allocation of call sign series, a digit, and a random suffix; they are
//! not taken from any list of stations, so any match with a real station is
//! chance.

use crate::util::{Rng, Text};

/// Common short English words.
pub const WORDS: &[&str] = &[
    "THE", "AND", "FOR", "ARE", "BUT", "NOT", "YOU", "ALL", "ANY", "CAN", "HAD", "HER", "WAS",
    "ONE", "OUR", "OUT", "DAY", "GET", "HAS", "HIM", "HIS", "HOW", "MAN", "NEW", "NOW", "OLD",
    "SEE", "TWO", "WAY", "WHO", "BOY", "DID", "ITS", "LET", "PUT", "SAY", "SHE", "TOO", "USE",
    "THAT", "WITH", "HAVE", "THIS", "WILL", "YOUR", "FROM", "THEY", "KNOW", "WANT", "BEEN", "GOOD",
    "MUCH", "SOME", "TIME", "VERY", "WHEN", "COME", "HERE", "JUST", "LIKE", "LONG", "MAKE", "MANY",
    "MORE", "ONLY", "OVER", "SUCH", "TAKE", "THAN", "THEM", "WELL", "WERE", "WHAT", "WORK", "YEAR",
    "BACK", "CALL", "CAME", "EACH", "EVEN", "FIND", "GIVE", "HAND", "HIGH", "KEEP", "LAST", "LEFT",
    "LIFE", "LIVE", "LOOK", "MOST", "MOVE", "MUST", "NAME", "NEAR", "NEED", "NEXT", "OPEN", "PART",
    "PLAY", "READ", "ROAD", "SAME", "SEND", "SHOW", "SIDE", "SOON", "STOP", "TELL", "TOLD", "TREE",
    "TURN", "USED", "WEEK", "WIND", "WORD", "ABOUT", "AFTER", "AGAIN", "BEING", "COULD", "EVERY",
    "FIRST", "FOUND", "GREAT", "HOUSE", "LARGE", "LEARN", "NEVER", "OTHER", "PLACE", "PLANT",
    "POINT", "RIGHT", "SMALL", "SOUND", "SPELL", "STILL", "STUDY", "THEIR", "THERE", "THESE",
    "THING", "THINK", "THREE", "WATER", "WHERE", "WHICH", "WORLD", "WOULD", "WRITE", "RADIO",
    "NIGHT", "LIGHT", "RIVER", "TRAIN", "SIGNAL", "BEFORE", "LISTEN", "SHOULD", "PEOPLE", "LITTLE",
    "ANSWER", "AROUND", "FATHER", "MOTHER", "FRIEND", "SUMMER", "WINTER", "MORNING", "EVENING",
    "WEATHER", "STATION", "ANTENNA", "BETWEEN", "THROUGH", "ANOTHER", "NOTHING", "TOGETHER",
];

/// Ham radio CW abbreviations and Q-codes in everyday use.
pub const ABBREVS: &[&str] = &[
    "ABT", "ADR", "AGN", "ANT", "BCNU", "BK", "B4", "CFM", "CK", "CL", "CPY", "CQ", "CUD", "CUL",
    "CW", "DE", "DR", "DX", "ES", "FB", "FER", "FM", "GA", "GB", "GD", "GE", "GL", "GM", "GN",
    "GUD", "HI", "HR", "HV", "HW", "INFO", "K", "LID", "MNI", "MSG", "N", "NIL", "NR", "NW", "OB",
    "OM", "OP", "OT", "PSE", "PWR", "R", "RCVD", "RFI", "RIG", "RPT", "RST", "RX", "SAE", "SIG",
    "SKED", "SRI", "SSB", "STN", "T", "TEMP", "TKS", "TNX", "TU", "TX", "U", "UR", "VY", "WID",
    "WKD", "WPM", "WX", "XYL", "YL", "73", "88", "5NN", "QRL", "QRM", "QRN", "QRO", "QRP", "QRQ",
    "QRS", "QRT", "QRU", "QRV", "QRX", "QRZ", "QSB", "QSK", "QSL", "QSO", "QSY", "QTH", "QRG",
    "QTR",
];

/// First names for the QSO bot.
pub const NAMES: &[&str] = &[
    "AL", "ANN", "BEN", "BILL", "BOB", "CAL", "DAN", "DAVE", "DON", "ED", "EVA", "FRED", "GUS",
    "HAL", "IDA", "JIM", "JOE", "JOHN", "KAY", "KEN", "LEE", "LOU", "MAX", "MEG", "NED", "PAT",
    "PAUL", "RAY", "RON", "ROY", "SAM", "SUE", "TED", "TOM", "VAL", "WALT",
];

const TOWN_A: &[&str] = &[
    "OAK", "PINE", "RED", "STONE", "MILL", "ELM", "FAIR", "SPRING", "MAPLE", "CEDAR", "LAKE",
    "BROOK", "HILL", "GLEN", "ASH", "WILLOW",
];
const TOWN_B: &[&str] = &[
    "VILLE", "TON", "FORD", "DALE", "FIELD", "BURG", "WOOD", "PORT", "CREEK", "BRIDGE",
];

/// A made-up town name ("OAKDALE"), up to 13 letters.
pub fn town(rng: &mut Rng) -> Text<16> {
    let mut t = Text::new();
    t.push_str(rng.pick(TOWN_A).copied().unwrap_or("OAK"));
    t.push_str(rng.pick(TOWN_B).copied().unwrap_or("TON"));
    t
}

/// US state and Canadian province abbreviations (for POTA-style exchanges).
pub const STATES: &[&str] = &[
    "AL", "AK", "AZ", "AR", "CA", "CO", "CT", "DE", "FL", "GA", "HI", "ID", "IL", "IN", "IA", "KS",
    "KY", "LA", "ME", "MD", "MA", "MI", "MN", "MS", "MO", "MT", "NE", "NV", "NH", "NJ", "NM", "NY",
    "NC", "ND", "OH", "OK", "OR", "PA", "RI", "SC", "SD", "TN", "TX", "UT", "VT", "VA", "WA", "WV",
    "WI", "WY", "ON", "QC", "BC", "AB",
];

/// Rigs and antennas for ragchew practice (generic descriptions).
pub const RIGS: &[&str] = &["QRP RIG", "HOMEBREW", "PORTABLE", "OLD TUBE RIG", "SDR"];
pub const ANTS: &[&str] = &["DIPOLE", "VERTICAL", "END FED", "YAGI", "LOOP", "WIRE"];
pub const WX: &[&str] = &[
    "SUNNY", "CLOUDY", "RAIN", "SNOW", "WINDY", "FOG", "WARM", "COLD",
];

/// Regions for call signs (the `CALL_REGION` setting, 1..=6).
pub const REGION_EU: u8 = 1;
pub const REGION_NA: u8 = 2;
pub const REGION_SA: u8 = 3;
pub const REGION_AF: u8 = 4;
pub const REGION_AS: u8 = 5;
pub const REGION_OC: u8 = 6;

/// A prefix pattern: fixed letters, then `L` = any letter from the range
/// given, then the call area digit unless the prefix already ends in one.
struct Prefix {
    fixed: &'static str,
    /// Second letter range (inclusive) when the block is "first letter +
    /// any of these"; (0, 0) for none.
    second: (u8, u8),
    region: u8,
    /// Relative weight: how often this block is picked.
    weight: u8,
}

const fn p(fixed: &'static str, region: u8, weight: u8) -> Prefix {
    Prefix {
        fixed,
        second: (0, 0),
        region,
        weight,
    }
}
const fn pl(fixed: &'static str, a: u8, b: u8, region: u8, weight: u8) -> Prefix {
    Prefix {
        fixed,
        second: (a, b),
        region,
        weight,
    }
}

/// Call sign series by country (ITU allocations; a few common blocks per
/// country, weighted by roughly how often they are heard).
const PREFIXES: &[Prefix] = &[
    // North America: USA (K, N, W, AA-AL, KA-KZ...), Canada, Mexico.
    p("K", REGION_NA, 12),
    p("N", REGION_NA, 10),
    p("W", REGION_NA, 12),
    pl("A", b'A', b'L', REGION_NA, 6),
    pl("K", b'A', b'Z', REGION_NA, 5),
    pl("N", b'A', b'Z', REGION_NA, 3),
    pl("W", b'A', b'Z', REGION_NA, 3),
    p("VE", REGION_NA, 5),
    p("VA", REGION_NA, 3),
    p("XE", REGION_NA, 2),
    // Europe.
    p("G", REGION_EU, 5),
    p("M", REGION_EU, 4),
    p("DL", REGION_EU, 6),
    p("DK", REGION_EU, 3),
    p("DJ", REGION_EU, 2),
    p("F", REGION_EU, 4),
    p("I", REGION_EU, 4),
    p("EA", REGION_EU, 4),
    p("PA", REGION_EU, 3),
    p("ON", REGION_EU, 2),
    p("OE", REGION_EU, 2),
    p("HB9", REGION_EU, 2),
    p("SM", REGION_EU, 2),
    p("OH", REGION_EU, 2),
    p("LA", REGION_EU, 2),
    p("OZ", REGION_EU, 2),
    p("SP", REGION_EU, 3),
    p("OK", REGION_EU, 3),
    p("HA", REGION_EU, 2),
    p("YO", REGION_EU, 2),
    p("LZ", REGION_EU, 1),
    p("S5", REGION_EU, 1),
    p("9A", REGION_EU, 1),
    p("UA", REGION_EU, 3),
    p("UR", REGION_EU, 2),
    p("EI", REGION_EU, 1),
    p("CT", REGION_EU, 1),
    // South America.
    p("PY", REGION_SA, 4),
    p("PU", REGION_SA, 2),
    p("LU", REGION_SA, 3),
    p("CE", REGION_SA, 2),
    p("CX", REGION_SA, 1),
    p("HK", REGION_SA, 1),
    p("OA", REGION_SA, 1),
    p("YV", REGION_SA, 1),
    // Africa.
    p("ZS", REGION_AF, 3),
    p("5Z", REGION_AF, 1),
    p("CN", REGION_AF, 1),
    p("SU", REGION_AF, 1),
    p("EA8", REGION_AF, 2),
    p("ZS6", REGION_AF, 1),
    p("V5", REGION_AF, 1),
    p("9J", REGION_AF, 1),
    // Asia.
    p("JA", REGION_AS, 5),
    p("JH", REGION_AS, 3),
    p("JR", REGION_AS, 2),
    p("BY", REGION_AS, 2),
    p("BG", REGION_AS, 1),
    p("HL", REGION_AS, 2),
    p("DS", REGION_AS, 1),
    p("VU", REGION_AS, 2),
    p("9V", REGION_AS, 1),
    p("YB", REGION_AS, 2),
    p("HS", REGION_AS, 1),
    p("4X", REGION_AS, 1),
    p("UA9", REGION_AS, 2),
    // Oceania.
    p("VK", REGION_OC, 5),
    p("ZL", REGION_OC, 3),
    p("KH6", REGION_OC, 2),
    p("DU", REGION_OC, 2),
    p("FK", REGION_OC, 1),
    p("YJ", REGION_OC, 1),
];

/// A random prefix block for `region` (0 = any).
fn pick_prefix(rng: &mut Rng, region: u8) -> Option<&'static Prefix> {
    let fits = |q: &&Prefix| region == 0 || q.region == region;
    let total: u32 = PREFIXES.iter().filter(fits).map(|q| q.weight as u32).sum();
    let mut r = rng.below(total);
    for q in PREFIXES.iter().filter(fits) {
        if r < q.weight as u32 {
            return Some(q);
        }
        r -= q.weight as u32;
    }
    None
}

fn push_prefix(rng: &mut Rng, q: &Prefix, t: &mut Text<12>) {
    t.push_str(q.fixed);
    if q.second != (0, 0) {
        t.push(rng.range(q.second.0 as u32, q.second.1 as u32) as u8);
    }
    if !q.fixed.as_bytes().last().is_some_and(u8::is_ascii_digit) {
        t.push(b'0' + rng.below(10) as u8);
    }
}

/// A call sign prefix with its area digit ("DL1", "W7", "EA8").
pub fn prefix(rng: &mut Rng, region: u8) -> Text<12> {
    let mut t = Text::new();
    if let Some(q) = pick_prefix(rng, region) {
        push_prefix(rng, q, &mut t);
    }
    t
}

/// A random call sign for `region` (0 = any), at most `max_len` characters
/// (0 = no limit; a limit below 3 counts as 3). Suffixes are 1 to 3
/// letters, 3 most often; a few get "/P".
pub fn callsign(rng: &mut Rng, region: u8, max_len: u8) -> Text<12> {
    let max = if max_len == 0 {
        12
    } else {
        max_len.max(3) as usize
    };
    for _ in 0..32 {
        let mut t = Text::new();
        let Some(q) = pick_prefix(rng, region) else {
            break;
        };
        push_prefix(rng, q, &mut t);
        let n = match rng.below(10) {
            0 => 1,
            1..=3 => 2,
            _ => 3,
        };
        for _ in 0..n {
            t.push(b'A' + rng.below(26) as u8);
        }
        if rng.below(20) == 0 {
            t.push_str("/P");
        }
        if t.len() <= max {
            return t;
        }
    }
    // Nothing short enough came up: the shortest form there is.
    let mut t = Text::new();
    t.push(b"KNW".get(rng.below(3) as usize).copied().unwrap_or(b'K'));
    t.push(b'0' + rng.below(10) as u8);
    t.push(b'A' + rng.below(26) as u8);
    t
}

/// Does `s` look like a call sign (a digit with letters around it, 3 to 10
/// characters, '/' allowed)? Used to pick the operator's call out of what
/// they sent.
pub fn looks_like_call(s: &str) -> bool {
    let b = s.as_bytes();
    if !(3..=10).contains(&b.len()) || s.starts_with('/') || s.ends_with('/') {
        return false;
    }
    let main = s.split('/').max_by_key(|p| p.len()).unwrap_or("");
    let m = main.as_bytes();
    m.iter().all(|c| c.is_ascii_uppercase() || c.is_ascii_digit())
        && m.iter().any(u8::is_ascii_digit)
        && m.first().is_some_and(|c| c.is_ascii_alphanumeric())
        && m.last().is_some_and(u8::is_ascii_uppercase)
        && m.iter().filter(|c| c.is_ascii_uppercase()).count() >= 2
        // An area digit after the first character, followed by a letter.
        && m.windows(2)
            .skip(1)
            .any(|w| w.first().is_some_and(u8::is_ascii_digit) && w.get(1).is_some_and(u8::is_ascii_uppercase))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::chars::sendable;

    #[test]
    fn lists_are_sendable_and_unique() {
        for list in [
            WORDS, ABBREVS, NAMES, STATES, TOWN_A, TOWN_B, RIGS, ANTS, WX,
        ] {
            let mut seen = std::collections::HashSet::new();
            for w in list {
                assert!(w.bytes().all(|b| b == b' ' || sendable(b)), "{w}");
                assert!(seen.insert(*w), "{w} twice");
            }
        }
        assert!(WORDS.len() >= 150);
    }

    #[test]
    fn calls_are_well_formed_regional_and_bounded() {
        let mut r = Rng::new(7);
        for region in 0..=6u8 {
            for _ in 0..300 {
                let c = callsign(&mut r, region, 0);
                assert!(looks_like_call(c.as_str()), "{c:?}");
                assert!(c.as_str().bytes().all(sendable));
            }
        }
        for max in 3..=6u8 {
            for _ in 0..300 {
                let c = callsign(&mut r, REGION_EU, max);
                assert!(c.len() <= max as usize, "{c:?} > {max}");
            }
        }
        // Region filter: Oceania calls start with an Oceania block.
        for _ in 0..200 {
            let c = callsign(&mut r, REGION_OC, 0);
            assert!(
                ["VK", "ZL", "KH6", "DU", "FK", "YJ"]
                    .iter()
                    .any(|p| c.as_str().starts_with(p)),
                "{c:?}"
            );
        }
        // Prefixes end in the area digit.
        for _ in 0..200 {
            let p = prefix(&mut r, 0);
            assert!(p.as_bytes().last().unwrap().is_ascii_digit(), "{p:?}");
        }
        // Same seed, same calls.
        let a: Vec<_> = (0..5)
            .map({
                let mut r = Rng::new(1);
                move |_| callsign(&mut r, 0, 0)
            })
            .collect();
        let b: Vec<_> = (0..5)
            .map({
                let mut r = Rng::new(1);
                move |_| callsign(&mut r, 0, 0)
            })
            .collect();
        assert_eq!(a, b);
    }

    #[test]
    fn call_shape() {
        for c in ["K1ABC", "N0CALL", "DL1XYZ", "K1ABC/P", "VK2AB", "9A1AA"] {
            assert!(looks_like_call(c), "{c}");
        }
        for c in ["CQ", "73", "5NN", "TNX", "RST", "K1", "/K1AB", "599"] {
            assert!(!looks_like_call(c), "{c}");
        }
    }
}
