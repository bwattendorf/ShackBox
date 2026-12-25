//! `shackbox-beside --demo`: the page, fed by a made-up radio.

use shackbox_beside::{fake::FakeRadio, page, session::Session};
use std::io::{Read, Write};
use std::net::{TcpListener, TcpStream};
use std::process::ExitCode;
use std::time::{Duration, Instant};

const HELP: &str = "\
shackbox-beside: both receivers of an IC-7110 on a page on this computer

  shackbox-beside --demo [--sub SECONDS] [--port N]

  --demo         a made-up radio. There is no real one yet: see
                 docs/ports/BESIDE.md
  --sub SECONDS  also read the Sub band this often. On a real radio that
                 selects Sub for a moment, and the operator will see it
  --port N       the page's port on 127.0.0.1 (default 7110)
";

fn arg(args: &[String], name: &str) -> Result<Option<u64>, String> {
    let Some(i) = args.iter().position(|a| a == name) else {
        return Ok(None);
    };
    args.get(i + 1)
        .and_then(|v| v.parse().ok())
        .map(Some)
        .ok_or_else(|| format!("{name} needs a number"))
}

fn serve(mut s: TcpStream, session: &Session) -> std::io::Result<()> {
    s.set_nonblocking(false)?;
    s.set_read_timeout(Some(Duration::from_millis(200)))?;
    s.set_write_timeout(Some(Duration::from_millis(200)))?;
    let mut buf = [0u8; 4096];
    let n = s.read(&mut buf)?;
    let req = String::from_utf8_lossy(buf.get(..n).unwrap_or(&[])).into_owned();
    s.write_all(page::answer(&req, &session.view()).as_bytes())
}

fn run(args: &[String]) -> Result<(), String> {
    let sub = arg(args, "--sub")?.map(|s| s.max(1).saturating_mul(1000));
    let port = u16::try_from(arg(args, "--port")?.unwrap_or(7110)).map_err(|e| e.to_string())?;
    let web = TcpListener::bind(("127.0.0.1", port)).map_err(|e| e.to_string())?;
    web.set_nonblocking(true).map_err(|e| e.to_string())?;
    println!("made-up radio on http://127.0.0.1:{port}/ (Ctrl+C ends it)");
    let (mut radio, mut session, start) = (FakeRadio::default(), Session::new(sub), Instant::now());
    loop {
        let now = u64::try_from(start.elapsed().as_millis()).unwrap_or(u64::MAX);
        // something to look at
        radio.bands[0].s = 60 + u16::try_from(now / 100 % 120).unwrap_or(0);
        if let Some(q) = session.poll(now) {
            let a = radio.hear(&q);
            session.bytes(now, &a);
        }
        if let Ok((s, _)) = web.accept() {
            // a browser that goes away is its own business
            let _ = serve(s, &session);
        }
        std::thread::sleep(Duration::from_millis(5));
    }
}

fn main() -> ExitCode {
    let args: Vec<String> = std::env::args().skip(1).collect();
    if !args.iter().any(|a| a == "--demo") {
        print!("{HELP}");
        return ExitCode::from(2);
    }
    match run(&args) {
        Ok(()) => ExitCode::SUCCESS,
        Err(e) => {
            eprintln!("shackbox-beside: {e}");
            ExitCode::FAILURE
        }
    }
}
