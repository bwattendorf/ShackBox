//! Cross-check that the Rust `dvdir` crate and the `tools/dvdir_fetch.py`
//! tool agree on the DVDIR.BIN format, byte for byte, on the made-up sample
//! lists. Runs the Python tool and compares its output to one the Rust
//! `Builder` writes from the same files in the same order, and confirms the
//! Rust `Dir` reads the Python file and that the sample DMR password never
//! appears in it. Skips (with a note) only if python3 is not installed.

use std::path::{Path, PathBuf};
use std::process::Command;

use dvdir::parse::Parser;
use dvdir::{Builder, Dir, Entry, Kind};

fn repo_root() -> PathBuf {
    // CARGO_MANIFEST_DIR is .../crates/dvdir
    Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("..")
        .join("..")
        .canonicalize()
        .unwrap()
}

fn have_python() -> bool {
    Command::new("python3")
        .arg("--version")
        .output()
        .map(|o| o.status.success())
        .unwrap_or(false)
}

/// Parse a sample file with the parser matching its kind, in the same order
/// `tools/dvdir_fetch.py` uses, so the two files line up.
fn rust_entries(dir: &Path) -> Vec<Entry> {
    // (filename, how to parse one line)
    type P = fn(&mut Parser, &[u8]) -> Result<Option<Entry>, dvdir::LineError>;
    let steps: &[(&str, P)] = &[
        ("DMR_Hosts.txt", |p, l| p.dmr_line(l)),
        ("XLXHosts.txt", |p, l| p.xlx_line(l)),
        ("YSFHosts.txt", |p, l| p.ysf_line(l)),
        ("FCS_Hosts.txt", |p, l| p.fcs_line(l)),
        ("M17Hosts.txt", |p, l| p.m17_line(l)),
        ("P25Hosts.txt", |p, l| p.p25_line(l)),
        ("NXDNHosts.txt", |p, l| p.nxdn_line(l)),
        ("DExtra_Hosts.txt", |p, l| {
            p.dstar_reflector_line(l, Kind::DstarXrf)
        }),
        ("DPlus_Hosts.txt", |p, l| {
            p.dstar_reflector_line(l, Kind::DstarRef)
        }),
        ("DCS_Hosts.txt", |p, l| {
            p.dstar_reflector_line(l, Kind::DstarDcs)
        }),
        ("DStarRepeaters.csv", |p, l| p.repeater_line(l)),
        ("TalkGroups.csv", |p, l| p.tg_line(l)),
    ];
    let mut out = Vec::new();
    for (fname, parse) in steps {
        let path = dir.join(fname);
        let Ok(text) = std::fs::read(&path) else {
            continue;
        };
        // A fresh parser per file (the CSV header state is per file).
        let mut p = Parser::new();
        for line in text.split(|&b| b == b'\n') {
            let line = line.strip_suffix(b"\r").unwrap_or(line);
            if let Ok(Some(e)) = parse(&mut p, line) {
                out.push(e);
            }
        }
    }
    out
}

#[test]
fn rust_and_python_write_the_same_card_bytes() {
    if !have_python() {
        eprintln!("skipping python_cross: python3 not found");
        return;
    }
    let root = repo_root();
    let samples = root.join("tools").join("dvdir_samples");
    let out = std::env::temp_dir().join("dvdir_cross.bin");
    let built_unix = 1_765_000_000u32;

    let status = Command::new("python3")
        .arg("-I")
        .arg(root.join("tools").join("dvdir_fetch.py"))
        .arg("--dir")
        .arg(&samples)
        .arg("-o")
        .arg(&out)
        .arg("--built-unix")
        .arg(built_unix.to_string())
        .status()
        .expect("run dvdir_fetch.py");
    assert!(status.success(), "python tool failed");
    let py_bytes = std::fs::read(&out).expect("read python output");

    // Build the same from Rust.
    let entries = rust_entries(&samples);
    let mut buf = vec![0u8; 64 * 1024];
    let rust_bytes = {
        let mut b = Builder::new(&mut buf, built_unix).unwrap();
        for e in &entries {
            assert!(b.push(e));
        }
        b.finish().unwrap().to_vec()
    };

    assert_eq!(rust_bytes.len(), py_bytes.len(), "file length differs");
    assert_eq!(rust_bytes, py_bytes, "Rust and Python DVDIR.BIN differ");

    // The Rust reader opens the Python file and sees every entry.
    let dir = Dir::open(&py_bytes).expect("Rust Dir opens the Python file");
    assert_eq!(dir.len(), entries.len());
    assert_eq!(dir.built_unix(), built_unix);
    assert!(dir.of_kind(Kind::DstarXrf).all(|e| e.supported));
    assert!(dir.of_kind(Kind::DstarRef).all(|e| !e.supported));
    // FCS rooms survive the round trip, carry no host, and are greyed out.
    assert!(dir.of_kind(Kind::FcsReflector).count() >= 1);
    assert!(dir
        .of_kind(Kind::FcsReflector)
        .all(|e| !e.supported && e.host_bytes().is_empty()));

    // The sample DMR password never reaches the card file.
    assert!(
        !py_bytes.windows(8).any(|w| w == b"S3CR3TPW"),
        "password leaked"
    );

    let _ = std::fs::remove_file(&out);
}
