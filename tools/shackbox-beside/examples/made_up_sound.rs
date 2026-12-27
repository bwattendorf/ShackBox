//! Writes `wwv.wav`, `hell.wav` and `jt.wav` with made-up signals, to see the
//! page work without a radio:
//!
//!     cargo run --release -p shackbox-beside --example made_up_sound -- FOLDER

#[path = "../tests/common/mod.rs"]
mod common;
use common::*;

fn main() -> std::io::Result<()> {
    let dir = std::path::PathBuf::from(std::env::args().nth(1).unwrap_or_else(|| ".".into()));
    let mut jt = noise(60.0, RATE, 1000.0, 3);
    add_jt65(&mut jt, "CQ K1ABC FN42", 1270.5, 1.0, 150.0);
    add_jt65(&mut jt, "W9XYZ K1ABC -15", 1700.0, 1.3, 100.0);
    add_jt9(&mut jt, "CQ G4ABC IO91", 3100.0, 1.0, 100.0);
    let hell = hell("CQ CQ DE K1ABC K1ABC PSE K", RATE, 980.0, 6000.0, 600.0);
    for (name, x) in [
        ("wwv.wav", wwv(4, RATE, 4000.0, 300.0)),
        ("hell.wav", hell),
        ("jt.wav", jt),
    ] {
        std::fs::write(dir.join(name), wav(&to_i16(&x), RATE, 1))?;
        println!("{}", dir.join(name).display());
    }
    Ok(())
}
