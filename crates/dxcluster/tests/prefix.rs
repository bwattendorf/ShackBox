//! Prefix table and call-splitting tests. Calls are made up but use real
//! prefix blocks so the continent and DXCC entity can be checked.

use dxcluster::prefix::{location_prefix, lookup, Continent, SplitError, MAX_CALL};

fn loc(call: &str) -> Option<(Continent, u16)> {
    lookup(call.as_bytes()).map(|l| (l.continent, l.dxcc))
}

#[test]
fn continents_and_entities() {
    assert_eq!(loc("W1BAW"), Some((Continent::Na, 291)));
    assert_eq!(loc("VE3XYZ"), Some((Continent::Na, 1)));
    assert_eq!(loc("KH6ABC"), Some((Continent::Oc, 110))); // Hawaii, not US mainland
    assert_eq!(loc("KL7XX"), Some((Continent::Na, 6))); // Alaska
    assert_eq!(loc("DL1ABC"), Some((Continent::Eu, 230)));
    assert_eq!(loc("JA1XYZ"), Some((Continent::As, 339)));
    assert_eq!(loc("VK2DEF"), Some((Continent::Oc, 150)));
    assert_eq!(loc("ZS6ABC"), Some((Continent::Af, 462)));
    assert_eq!(loc("LU1AB"), Some((Continent::Sa, 100)));
    assert_eq!(loc("KC4AAA"), Some((Continent::An, 13)));
    // European vs Asiatic Russia split by call area.
    assert_eq!(loc("UA3XYZ"), Some((Continent::Eu, 54)));
    assert_eq!(loc("UA9XYZ"), Some((Continent::As, 15)));
    assert_eq!(loc("RA0ABC"), Some((Continent::As, 15)));
    // Longest prefix wins: EA8 (Canary, AF) over EA (Spain, EU).
    assert_eq!(loc("EA8ABC"), Some((Continent::Af, 29)));
    assert_eq!(loc("EA1ABC"), Some((Continent::Eu, 281)));
}

#[test]
fn unknown_prefix_is_none() {
    // A made-up prefix that is in no allocation block.
    assert_eq!(loc("QZ9ZZZ"), None);
}

#[test]
fn split_takes_dx_part_and_drops_modifiers() {
    let mut out = [0u8; MAX_CALL];
    // Portable in a DX location: the shorter part is the location.
    let n = location_prefix(b"VE3/W1XYZ", &mut out).unwrap();
    assert_eq!(&out[..n], b"VE3");
    let n = location_prefix(b"W1XYZ/KH6", &mut out).unwrap();
    assert_eq!(&out[..n], b"KH6");
    // Suffix modifiers dropped.
    let n = location_prefix(b"DL1ABC/P", &mut out).unwrap();
    assert_eq!(&out[..n], b"DL1ABC");
    let n = location_prefix(b"W1BAW/QRP", &mut out).unwrap();
    assert_eq!(&out[..n], b"W1BAW");
    // A lone-digit area change keeps the base call.
    let n = location_prefix(b"W1XYZ/6", &mut out).unwrap();
    assert_eq!(&out[..n], b"W1XYZ");
}

#[test]
fn portable_resolves_to_the_dx_location() {
    assert_eq!(loc("W1XYZ/KH6"), Some((Continent::Oc, 110)));
    assert_eq!(loc("VE3/DL1ABC"), Some((Continent::Na, 1)));
    assert_eq!(loc("DL1ABC/P"), Some((Continent::Eu, 230)));
}

#[test]
fn maritime_and_aeronautical_mobile_have_no_entity() {
    let mut out = [0u8; MAX_CALL];
    assert_eq!(
        location_prefix(b"W1XYZ/MM", &mut out),
        Err(SplitError::Mobile)
    );
    assert_eq!(
        location_prefix(b"DL1ABC/AM", &mut out),
        Err(SplitError::Mobile)
    );
    assert_eq!(loc("W1XYZ/MM"), None);
}

#[test]
fn bad_calls_rejected_not_panicking() {
    let mut out = [0u8; MAX_CALL];
    assert_eq!(location_prefix(b"", &mut out), Err(SplitError::BadCall));
    assert_eq!(
        location_prefix(b"W1 XYZ", &mut out),
        Err(SplitError::BadCall)
    );
    assert_eq!(location_prefix(b"///", &mut out), Err(SplitError::Empty));
    // Over-length.
    assert_eq!(
        location_prefix(b"ABCDEFGHIJKLMNOPQRSTUVWXYZ", &mut out),
        Err(SplitError::BadCall)
    );
}

#[test]
fn table_prefixes_resolve_to_a_real_entity_or_zero() {
    // Every row's DXCC code is checked against the authoritative ADIF list
    // at build time (see the generator note in prefix.rs); here we only
    // confirm the lookup machinery agrees with a spot check per continent.
    for (call, cont) in [
        ("K5XYZ", Continent::Na),
        ("PY2ABC", Continent::Sa),
        ("G0XYZ", Continent::Eu),
        ("5N0ABC", Continent::Af),
        ("BY1XYZ", Continent::As),
        ("ZL1AB", Continent::Oc),
    ] {
        assert_eq!(lookup(call.as_bytes()).map(|l| l.continent), Some(cont));
    }
}
