//! `shackbox-beside`: the page, fed by a sound and, for now, a made-up radio.

use shackbox_beside::listen::{Heard, Listener};
use shackbox_beside::pcm::{self, Format, Side};
use shackbox_beside::{fake::FakeRadio, feed, page, session::Session};
use std::io::{Read, Write};
use std::net::{TcpListener, TcpStream};
use std::process::{Command, ExitCode, Stdio};
use std::sync::{mpsc, Arc, Mutex, PoisonError};
use std::thread;
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

const HELP: &str = "\
shackbox-beside: WWV, Hell, JT65 and JT9 from a radio's sound, on a page on
this computer. Receive only: it cannot key, tune or change the radio.

  shackbox-beside --device NAME     listen to a sound device
  shackbox-beside --wav FILE        listen to a recording (16-bit WAV)
  shackbox-beside --stdin           listen to raw samples from another program:
                                    16-bit little-endian, 48000 a second, stereo
  shackbox-beside --demo            show a made-up radio's two receivers

  --side left|right|both   side of a stereo sound to use (default left)
  --hell-tone HZ           the tone a Hell signal is tuned to (default 980)
  --sub SECONDS            with --demo: also look at the Sub band this often
  --port N                 the page's port on 127.0.0.1 (default 7110)

Before the USB cable goes in: on the radio, set USB SEND and both USB Keying
settings to OFF (MENU, SET, Connectors). More: docs/ports/BESIDE.md
";

/// The receivers are large, and are made on the stack before they move.
const STACK: usize = 32 << 20;

enum Source {
    Device(String),
    Wav(String),
    Stdin,
}

#[derive(Default)]
struct Options {
    demo: bool,
    source: Option<Source>,
    side: Side,
    hell_hz: Option<u32>,
    sub_s: Option<u64>,
    port: Option<u16>,
}

fn options(args: impl Iterator<Item = String>) -> Result<Options, String> {
    let mut o = Options::default();
    let mut args = args;
    while let Some(a) = args.next() {
        let mut value = || args.next().ok_or_else(|| format!("{a} needs a value"));
        let bad = |v: &str| format!("{a} cannot be {v}");
        let source = match a.as_str() {
            "--demo" => {
                o.demo = true;
                None
            }
            "--device" => Some(Source::Device(value()?)),
            "--wav" => Some(Source::Wav(value()?)),
            "--stdin" => Some(Source::Stdin),
            "--side" => {
                let v = value()?;
                o.side = Side::from_name(&v).ok_or_else(|| bad(&v))?;
                None
            }
            "--hell-tone" => {
                let v = value()?;
                let hz = v.parse().ok().filter(|hz| (300..=3000).contains(hz));
                o.hell_hz = Some(hz.ok_or_else(|| format!("{a} is 300 to 3000, not {v}"))?);
                None
            }
            "--sub" => {
                let v = value()?;
                o.sub_s = Some(v.parse().map_err(|_| bad(&v))?);
                None
            }
            "--port" => {
                let v = value()?;
                o.port = Some(v.parse().map_err(|_| bad(&v))?);
                None
            }
            _ => return Err(format!("{a} is not known; see --help")),
        };
        if source.is_some() && o.source.is_some() {
            return Err("one source of sound at a time".into());
        }
        o.source = source.or(o.source);
    }
    Ok(o)
}

fn unix_now() -> i64 {
    let t = SystemTime::now().duration_since(UNIX_EPOCH);
    t.map_or(0, |t| i64::try_from(t.as_millis()).unwrap_or(i64::MAX))
}

/// Open the source, and start the two threads that read it and listen.
fn listen(
    source: Source,
    side: Side,
    hell_hz: u32,
    shared: &Arc<Mutex<Heard>>,
) -> Result<(), String> {
    let live = !matches!(source, Source::Wav(_));
    let (mut format, mut limit) = (Format::LIVE, u64::MAX);
    let mut recorder = None;
    let sound: Box<dyn Read + Send> = match source {
        Source::Stdin => Box::new(std::io::stdin()),
        Source::Wav(name) => {
            let f = std::fs::File::open(&name).map_err(|e| format!("{name}: {e}"))?;
            let mut f = std::io::BufReader::new(f);
            (format, limit) = pcm::wav_head(&mut f).map_err(|e| format!("{name}: {e}"))?;
            Box::new(f)
        }
        Source::Device(name) => {
            let (program, args) = pcm::recorder(std::env::consts::OS, &name);
            let mut child = Command::new(program)
                .args(args)
                .stdin(Stdio::null())
                .stdout(Stdio::piped())
                .spawn()
                .map_err(|e| format!("cannot start {program}, which does the recording: {e}"))?;
            let out = child.stdout.take().ok_or("the recorder has no output")?;
            recorder = Some((program, child));
            Box::new(out)
        }
    };
    let (to, from) = mpsc::sync_channel(feed::AHEAD);
    thread::spawn(move || {
        feed::read(sound, limit, format, side, unix_now, &to);
        if let Some((program, mut child)) = recorder {
            let _ = child.kill();
            let _ = child.wait();
            let _ = to.send(Err(format!(
                "{program} has stopped. Its message is in the window this program runs in"
            )));
        }
    });
    let shared = Arc::clone(shared);
    thread::Builder::new()
        .stack_size(STACK)
        .spawn(move || {
            if let Some(l) = Listener::new(format.rate, !live, hell_hz) {
                feed::hear(&from, l, format.rate, live, &shared);
            }
        })
        .map_err(|e| e.to_string())?;
    Ok(())
}

fn serve(mut s: TcpStream, session: Option<&Session>, heard: &Heard) -> std::io::Result<()> {
    s.set_nonblocking(false)?;
    s.set_read_timeout(Some(Duration::from_millis(200)))?;
    s.set_write_timeout(Some(Duration::from_millis(200)))?;
    let mut buf = [0u8; 4096];
    let n = s.read(&mut buf)?;
    let req = String::from_utf8_lossy(buf.get(..n).unwrap_or(&[])).into_owned();
    let view = session.map(Session::view);
    s.write_all(page::respond(&req, view.as_ref(), heard).as_bytes())
}

fn run(o: Options) -> Result<(), String> {
    let port = o.port.unwrap_or(7110);
    let web = TcpListener::bind(("127.0.0.1", port))
        .map_err(|e| format!("the page's port {port}: {e}"))?;
    web.set_nonblocking(true).map_err(|e| e.to_string())?;
    let shared = Arc::new(Mutex::new(Heard::default()));
    if let Some(s) = o.source {
        listen(s, o.side, o.hell_hz.unwrap_or(980), &shared)?;
    }
    println!("http://127.0.0.1:{port}/ (Ctrl+C ends it)");
    let sub = o.sub_s.map(|s| s.max(1).saturating_mul(1000));
    let mut demo = o.demo.then(|| (FakeRadio::default(), Session::new(sub)));
    let start = Instant::now();
    loop {
        if let Some((radio, session)) = &mut demo {
            let now = u64::try_from(start.elapsed().as_millis()).unwrap_or(u64::MAX);
            // something to look at
            radio.bands[0].s = 60 + u16::try_from(now / 100 % 120).unwrap_or(0);
            if let Some(q) = session.poll(now) {
                let a = radio.hear(&q);
                session.bytes(now, &a);
            }
        }
        if let Ok((s, _)) = web.accept() {
            let heard = shared
                .lock()
                .unwrap_or_else(PoisonError::into_inner)
                .clone();
            // a browser that goes away is its own business
            let _ = serve(s, demo.as_ref().map(|d| &d.1), &heard);
        } else {
            thread::sleep(Duration::from_millis(5));
        }
    }
}

fn main() -> ExitCode {
    let args: Vec<String> = std::env::args().skip(1).collect();
    if args.is_empty() || args.iter().any(|a| a == "--help" || a == "-h") {
        print!("{HELP}");
        return if args.is_empty() {
            ExitCode::from(2)
        } else {
            ExitCode::SUCCESS
        };
    }
    match options(args.into_iter()).and_then(|o| {
        if o.demo || o.source.is_some() {
            run(o)
        } else {
            Err("say where the sound comes from: --device, --wav or --stdin".into())
        }
    }) {
        Ok(()) => ExitCode::SUCCESS,
        Err(e) => {
            eprintln!("shackbox-beside: {e}");
            ExitCode::FAILURE
        }
    }
}
