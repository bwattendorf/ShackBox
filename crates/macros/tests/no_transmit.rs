//! Expanding a macro must never key anything. The crate keeps that by
//! construction: no dependency on any modulator, keyer or radio code, and
//! no source that names a transmit call. These tests hold it there.

const SOURCES: [(&str, &str); 3] = [
    ("lib.rs", include_str!("../src/lib.rs")),
    ("expand.rs", include_str!("../src/expand.rs")),
    ("store.rs", include_str!("../src/store.rs")),
];

#[test]
fn the_crate_has_no_dependencies() {
    let toml = include_str!("../Cargo.toml");
    let mut section = "";
    for line in toml.lines().map(str::trim) {
        if line.starts_with('[') {
            section = line;
            continue;
        }
        if line.is_empty() || line.starts_with('#') {
            continue;
        }
        assert!(
            !section.ends_with("dependencies]") || section == "[dev-dependencies]",
            "{section} has {line}: the macros crate must depend on nothing"
        );
    }
}

#[test]
fn no_source_names_a_transmit_call_or_foreign_code() {
    // Words that would mean a way to the transmitter: the firmware's
    // request, the C keyer and mode transmit calls, PTT, extern code.
    let banned = [
        "radio_tx",
        "tx_ask",
        "sbx_",
        "ptt",
        "extern",
        "unsafe",
        "asm!",
        "keyer",
        "modulator",
        "use rtty",
        "use psk",
        "use cw",
        "use hell",
        "use olivia",
    ];
    for (name, src) in SOURCES {
        let code: String = src
            .lines()
            .filter(|l| !l.trim_start().starts_with("//"))
            .collect::<Vec<_>>()
            .join("\n");
        let low = code.to_ascii_lowercase();
        for b in banned {
            assert!(!low.contains(b), "{name} contains {b:?}");
        }
    }
}

#[test]
fn every_source_file_is_checked() {
    let dir = std::path::Path::new(env!("CARGO_MANIFEST_DIR")).join("src");
    let mut on_disk: Vec<String> = std::fs::read_dir(dir)
        .unwrap()
        .map(|e| e.unwrap().file_name().to_string_lossy().into_owned())
        .collect();
    on_disk.sort();
    let mut listed: Vec<String> = SOURCES.iter().map(|(n, _)| n.to_string()).collect();
    listed.sort();
    assert_eq!(on_disk, listed, "add new source files to SOURCES");
}
