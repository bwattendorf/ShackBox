//! A stand-in for TQSL, for the tests only (it signs and uploads nothing).
//! It behaves as TQSL's documented command line says on the outside: it
//! takes the options and the log file last, prints a "Final Status" line
//! on standard error and exits with a status code.
//!
//! What it does is set by `fake-tqsl.txt` beside the log file (first line:
//! the exit code; default 0). It writes the arguments it got, one a line,
//! to `fake-tqsl.args` and a copy of the log to `fake-tqsl.adi` there.

use std::path::Path;

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let Some(file) = args.last() else {
        eprintln!("Final Status: command syntax error (10)");
        std::process::exit(10);
    };
    let dir = Path::new(file).parent().unwrap_or(Path::new("."));
    let code: i32 = std::fs::read_to_string(dir.join("fake-tqsl.txt"))
        .ok()
        .and_then(|t| t.lines().next().and_then(|l| l.trim().parse().ok()))
        .unwrap_or(0);
    let _ = std::fs::write(dir.join("fake-tqsl.args"), args.join("\n"));
    match std::fs::read(file) {
        Ok(b) => {
            let _ = std::fs::write(dir.join("fake-tqsl.adi"), b);
        }
        Err(_) => {
            eprintln!("Final Status: unable to open input file (6)");
            std::process::exit(6);
        }
    }
    eprintln!("Signing using fake TQSL");
    eprintln!("Final Status: fake status ({code})");
    std::process::exit(code);
}
