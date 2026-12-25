//! `js8jsc JSC_MAP_CPP_INC OUT.BIN`: write the JSC dictionary card file
//! from JS8Core's `src/protocol/jsc_map.cpp.inc`. Put the file on the SD
//! card as `JS8JSC.BIN` (docs/JS8.md).

use std::process::ExitCode;

fn main() -> ExitCode {
    let args: Vec<String> = std::env::args().collect();
    if args.len() != 3 {
        eprintln!("usage: js8jsc path/to/JS8Core/src/protocol/jsc_map.cpp.inc JS8JSC.BIN");
        return ExitCode::from(2);
    }
    let src = match std::fs::read_to_string(&args[1]) {
        Ok(s) => s,
        Err(e) => {
            eprintln!("{}: {e}", args[1]);
            return ExitCode::FAILURE;
        }
    };
    let table = match js8jsc::parse(&src) {
        Ok(t) => t,
        Err(e) => {
            eprintln!("{}: {e}", args[1]);
            return ExitCode::FAILURE;
        }
    };
    if !table.is_js8core() {
        eprintln!(
            "warning: {} words, digest {:#010x}: not JS8Core's dictionary ({} words, {:#010x}); JS8 stations will not read text from it",
            table.count(),
            table.digest(),
            js8::jsc::JS8CORE_COUNT,
            js8::jsc::JS8CORE_DIGEST
        );
    }
    let file = match table.file() {
        Ok(f) => f,
        Err(e) => {
            eprintln!("{e}");
            return ExitCode::FAILURE;
        }
    };
    if let Err(e) = std::fs::write(&args[2], &file) {
        eprintln!("{}: {e}", args[2]);
        return ExitCode::FAILURE;
    }
    println!(
        "{}: {} words, {} bytes, digest {:#010x}",
        args[2],
        table.count(),
        file.len(),
        table.digest()
    );
    ExitCode::SUCCESS
}
