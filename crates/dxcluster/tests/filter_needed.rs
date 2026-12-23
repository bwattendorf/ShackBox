//! Band/mode/continent filters and needed-vs-worked marks.

use dxcluster::band;
use dxcluster::filter::Filter;
use dxcluster::line::{parse_line, Line, Spot};
use dxcluster::mode::ModeClass;
use dxcluster::prefix::Continent;
use dxcluster::worked::{mark, needed, Needed, WorkedSet};

fn spot(line: &str) -> Spot {
    match parse_line(line.as_bytes()) {
        Line::Spot(s) => s,
        other => panic!("expected spot, got {other:?}"),
    }
}

#[test]
fn empty_filter_keeps_everything() {
    let f = Filter::all();
    assert!(f.passes(&spot("DX de K1ABC: 14074.0 W1XYZ FT8")));
    assert!(f.passes(&spot("DX de K1ABC: 7030.0 DL1XYZ CW")));
}

#[test]
fn band_filter() {
    let mut f = Filter::all();
    f.allow_band(band::index(14_074_000).unwrap()); // 20M
    assert!(f.passes(&spot("DX de K1ABC: 14074.0 W1XYZ FT8")));
    assert!(!f.passes(&spot("DX de K1ABC: 7030.0 W1XYZ CW")));
}

#[test]
fn mode_filter() {
    let mut f = Filter::all();
    f.allow_mode(ModeClass::Cw).allow_mode(ModeClass::Ft8);
    assert!(f.passes(&spot("DX de K1ABC: 14074.0 W1XYZ FT8")));
    assert!(f.passes(&spot("DX de K1ABC: 7030.0 W1XYZ CW")));
    assert!(!f.passes(&spot("DX de K1ABC: 7200.0 W1XYZ SSB")));
    // Unknown mode is excluded when a mode filter is set.
    assert!(!f.passes(&spot("DX de K1ABC: 7025.0 W1XYZ loud")));
}

#[test]
fn continent_filter() {
    let mut f = Filter::all();
    f.allow_continent(Continent::Eu);
    assert!(f.passes(&spot("DX de K1ABC: 14000.0 DL1XYZ CW"))); // Germany, EU
    assert!(!f.passes(&spot("DX de K1ABC: 14000.0 JA1XYZ CW"))); // Japan, AS
                                                                 // Unresolved call is excluded when a continent filter is set.
    assert!(!f.passes(&spot("DX de K1ABC: 14000.0 QZ9ZZZ CW")));
}

#[test]
fn continent_filter_off_keeps_unresolved() {
    let f = Filter::all();
    assert!(f.passes(&spot("DX de K1ABC: 14000.0 QZ9ZZZ CW")));
}

#[test]
fn combined_filter() {
    let mut f = Filter::all();
    f.allow_band(band::index(14_000_000).unwrap())
        .allow_mode(ModeClass::Cw)
        .allow_continent(Continent::Eu);
    assert!(f.passes(&spot("DX de K1ABC: 14010.0 DL1XYZ CW")));
    assert!(!f.passes(&spot("DX de K1ABC: 7010.0 DL1XYZ CW"))); // wrong band
    assert!(!f.passes(&spot("DX de K1ABC: 14010.0 DL1XYZ SSB"))); // wrong mode
    assert!(!f.passes(&spot("DX de K1ABC: 14010.0 JA1XYZ CW"))); // wrong continent
}

#[test]
fn needed_vs_worked() {
    let mut log: WorkedSet<16> = WorkedSet::new();
    // Worked Germany on 20M FT8, and Japan on any band/mode.
    let m20 = band::index(14_074_000).unwrap();
    log.insert(230, m20, ModeClass::Ft8); // Germany, 20M, FT8
    log.insert(339, 0xFF, ModeClass::Unknown); // Japan, any

    // Germany on 20M FT8: already worked.
    assert_eq!(
        mark(&spot("DX de K1ABC: 14074.0 DL1XYZ FT8"), &log),
        Needed::Worked
    );
    // Germany on 40M FT8: entity worked, new slot -> needed.
    assert_eq!(
        mark(&spot("DX de K1ABC: 7074.0 DL1XYZ FT8"), &log),
        Needed::NewSlot
    );
    assert!(needed(&spot("DX de K1ABC: 7074.0 DL1XYZ FT8"), &log));
    // Japan on any band/mode: worked.
    assert_eq!(
        mark(&spot("DX de K1ABC: 7074.0 JA1XYZ FT8"), &log),
        Needed::Worked
    );
    // France: never worked -> new entity, needed.
    assert_eq!(
        mark(&spot("DX de K1ABC: 14010.0 F5XYZ CW"), &log),
        Needed::NewEntity
    );
    assert!(needed(&spot("DX de K1ABC: 14010.0 F5XYZ CW"), &log));
    // Unresolved call: unknown, never needed (no false positive).
    assert_eq!(
        mark(&spot("DX de K1ABC: 14010.0 QZ9ZZZ CW"), &log),
        Needed::Unknown
    );
    assert!(!needed(&spot("DX de K1ABC: 14010.0 QZ9ZZZ CW"), &log));
}

#[test]
fn workedset_insert_rules() {
    let mut log: WorkedSet<4> = WorkedSet::new();
    assert!(log.insert(230, 0xFF, ModeClass::Unknown));
    assert!(!log.insert(230, 0xFF, ModeClass::Unknown)); // duplicate
    assert!(!log.insert(0, 0, ModeClass::Cw)); // entity 0 rejected
    assert!(log.insert(1, 0, ModeClass::Cw));
    assert!(log.insert(6, 0, ModeClass::Cw));
    assert!(log.insert(9, 0, ModeClass::Cw));
    assert!(!log.insert(110, 0, ModeClass::Cw)); // full (M=4)
    assert_eq!(log.len(), 4);
}
