//! `shackbox-sync`: the ShackBox log-sync companion for the shack PC.
//! Run `shackbox-sync help` for the commands.

use shackbox_sync::config::{default_home, Config, Secrets};
use shackbox_sync::http::{show, Curl, Http};
use shackbox_sync::session::{self, Link};
use shackbox_sync::store::Store;
use shackbox_sync::tqsl::Tqsl;
use shackbox_sync::upload::{self, Planned, CLUBLOG, EQSL, LOTW, QRZ};
use shackbox_sync::{confirm, hex, random, Error};
use std::net::{TcpListener, TcpStream};
use std::path::PathBuf;
use std::process::ExitCode;
use std::time::Duration;

const HELP: &str = "\
shackbox-sync: log sync between a ShackBox radio and this PC

  shackbox-sync [--home DIR] [--secrets FILE] COMMAND ...

Commands:
  pair --code NNNNNN     wait for the radio (start pairing on the radio
                         first; type the code it shows) and pair with it
  listen [--once]        wait for the paired radio and pull new contacts
                         (each once; a dropped link resumes next time),
                         then send it the confirmations waiting
  upload [lotw] [clublog] [qrz] [eqsl] [--send]
                         hand new contacts to each service. Without --send
                         nothing leaves this PC: the requests are printed
                         with every secret masked, and the TQSL command
                         line is shown
  lotw-report [--file F | --send]
                         apply a LoTW QSL report (a saved file, or fetched
                         with --send; without either, the request is
                         printed masked) and queue confirmations for the
                         radio
  status                 the markers, the pairing fingerprint, the queue
  help

Files (in DIR; default %APPDATA%\\ShackBox\\sync, or ~/.config/shackbox-sync):
  config.txt   my_call, port, bind, tqsl, tqsl_location, curl, chunk, pace_ms
  secrets.txt  service logins and keys (yours alone: never share it)
  log.adi, state.txt, pairing.txt, lotw/   written by the program
";

struct Opts {
    home: PathBuf,
    secrets: PathBuf,
    rest: Vec<String>,
}

fn opts() -> Result<Opts, Error> {
    let mut home = None;
    let mut secrets = None;
    let mut rest = Vec::new();
    let mut it = std::env::args().skip(1);
    while let Some(a) = it.next() {
        match a.as_str() {
            "--home" => home = it.next().map(PathBuf::from),
            "--secrets" => secrets = it.next().map(PathBuf::from),
            _ => rest.push(a),
        }
    }
    let home = home
        .or_else(default_home)
        .ok_or_else(|| Error::Config("no home folder: use --home".into()))?;
    let secrets = secrets.unwrap_or_else(|| home.join("secrets.txt"));
    Ok(Opts {
        home,
        secrets,
        rest,
    })
}

fn flag(rest: &[String], f: &str) -> bool {
    rest.iter().any(|a| a == f)
}

fn value(rest: &[String], f: &str) -> Option<String> {
    rest.iter()
        .position(|a| a == f)
        .and_then(|i| rest.get(i + 1))
        .cloned()
}

fn accept(cfg: &Config) -> Result<TcpStream, Error> {
    let l = TcpListener::bind((cfg.bind.as_str(), cfg.port))?;
    println!("waiting for the radio on TCP port {}", cfg.port);
    let (s, peer) = l.accept()?;
    println!("radio connected from {peer}");
    s.set_read_timeout(Some(Duration::from_secs(30)))?;
    s.set_write_timeout(Some(Duration::from_secs(30)))?;
    Ok(s)
}

fn cmd_pair(o: &Opts, cfg: &Config) -> Result<(), Error> {
    let code = value(&o.rest, "--code").ok_or_else(|| Error::Config("pair needs --code".into()))?;
    let store = Store::open(&o.home)?;
    let pc_id = match store.pairing()? {
        Some(p) => p.pc_id,
        None => {
            let mut id = [0u8; 8];
            random(&mut id)?;
            id
        }
    };
    let mut link = Link::new(accept(cfg)?);
    let p = session::pair(&mut link, &code, pc_id)?;
    store.save_pairing(&p)?;
    println!(
        "paired with radio {}; key fingerprint {:08x} (the radio shows the same)",
        hex(&p.radio_id),
        p.fingerprint()
    );
    Ok(())
}

fn cmd_listen(o: &Opts, cfg: &Config) -> Result<(), Error> {
    loop {
        let mut store = Store::open(&o.home)?;
        let pairing = store
            .pairing()?
            .ok_or_else(|| Error::Config("not paired: run pair first".into()))?;
        let mut link = Link::new(accept(cfg)?);
        match session::sync(&mut link, &mut store, &pairing, cfg.chunk) {
            Ok(r) => println!(
                "stored {} new contact(s) ({} sent again, skipped); marker {}; {} confirmation(s) delivered",
                r.stored, r.already, r.marker, r.confirms
            ),
            Err(e) => println!("session ended: {e}; marker {}", store.state.marker),
        }
        if flag(&o.rest, "--once") {
            return Ok(());
        }
    }
}

fn print_plan(plan: &[Planned], secrets: &Secrets) {
    for p in plan {
        println!("--- contacts {:?}", p.ids);
        print!("{}", show(&p.req, &secrets.all()));
    }
}

fn cmd_upload(o: &Opts, cfg: &Config) -> Result<(), Error> {
    let send = flag(&o.rest, "--send");
    let secrets = Secrets::load(&o.secrets)?;
    let mut store = Store::open(&o.home)?;
    let mut any = false;
    for svc in [LOTW, CLUBLOG, QRZ, EQSL] {
        if !flag(&o.rest, svc) {
            continue;
        }
        any = true;
        println!("== {svc}");
        if svc == LOTW {
            let Some((file, last)) = upload::lotw_file(&store)? else {
                println!("nothing new for LoTW");
                continue;
            };
            let t = Tqsl {
                path: cfg.tqsl.clone().ok_or_else(|| {
                    Error::Config("set tqsl (the path of tqsl) in config.txt".into())
                })?,
                location: cfg.tqsl_location.clone().unwrap_or_default(),
            };
            if !send {
                println!("dry run: would run\n  {}", t.command_line(&file, true));
                continue;
            }
            let out = t.run(&file, true)?;
            println!("TQSL: {:?}: {}", out.status, out.last_line);
            if out.status.handed_over() {
                store.state.uploaded.insert(LOTW.into(), last);
                store.save()?;
            }
            continue;
        }
        let pend = upload::pending(&store, svc)?;
        let plan = match svc {
            CLUBLOG => upload::plan_clublog(&pend, cfg, &secrets)?,
            QRZ => upload::plan_qrz(&pend, cfg, &secrets)?,
            _ => upload::plan_eqsl(&pend, cfg, &secrets)?,
        };
        if plan.is_empty() {
            println!("nothing new");
            continue;
        }
        if !send {
            println!("dry run: {} request(s) would be sent", plan.len());
            print_plan(&plan, &secrets);
            continue;
        }
        let mut http = Curl {
            path: cfg.curl.clone(),
            timeout_s: 60,
        };
        let r = upload::execute(
            svc,
            &plan,
            &mut http,
            &mut store,
            Duration::from_millis(cfg.pace_ms),
        )?;
        println!(
            "{} taken, {} duplicates, {} refused, through contact {}",
            r.taken,
            r.duplicates,
            r.rejected.len(),
            r.through
        );
        for (id, why) in &r.rejected {
            println!("  refused {id}: {why}");
        }
        if let Some(s) = r.stopped {
            println!("  stopped: {s}");
        }
    }
    if !any {
        return Err(Error::Config(
            "name at least one of lotw clublog qrz eqsl".into(),
        ));
    }
    Ok(())
}

fn cmd_lotw_report(o: &Opts, cfg: &Config) -> Result<(), Error> {
    let mut store = Store::open(&o.home)?;
    let report = if let Some(f) = value(&o.rest, "--file") {
        std::fs::read(f)?
    } else {
        let secrets = Secrets::load(&o.secrets)?;
        let req = confirm::lotw_request(&secrets, &store.state.lotw_last_qsl)?;
        if !flag(&o.rest, "--send") {
            println!("dry run: would ask LoTW:");
            print!("{}", show(&req, &secrets.all()));
            return Ok(());
        }
        let mut http = Curl {
            path: cfg.curl.clone(),
            timeout_s: 120,
        };
        let r = http.send(&req)?;
        if r.status != 200 {
            return Err(Error::Refused(format!("LoTW answered HTTP {}", r.status)));
        }
        r.body
    };
    let a = confirm::apply_lotw(&mut store, &report)?;
    println!(
        "{} confirmation(s): {} new for the radio, {} known, {} not in the pulled log; next from {}",
        a.qsls, a.queued, a.already, a.unmatched, a.last_qsl
    );
    Ok(())
}

fn cmd_status(o: &Opts) -> Result<(), Error> {
    let store = Store::open(&o.home)?;
    println!("folder: {}", o.home.display());
    match store.pairing()? {
        Some(p) => println!(
            "paired with radio {}, fingerprint {:08x}",
            hex(&p.radio_id),
            p.fingerprint()
        ),
        None => println!("not paired"),
    }
    println!("contacts stored through {}", store.state.marker);
    for svc in [LOTW, CLUBLOG, QRZ, EQSL] {
        println!("  {svc}: through {}", store.state.uploaded(svc));
    }
    println!(
        "confirmations: {} waiting for the radio, {} delivered",
        store.state.pending.len(),
        store.state.delivered.len()
    );
    Ok(())
}

fn run() -> Result<(), Error> {
    let o = opts()?;
    let cfg = Config::load(&o.home)?;
    match o.rest.first().map(String::as_str) {
        Some("pair") => cmd_pair(&o, &cfg),
        Some("listen") => cmd_listen(&o, &cfg),
        Some("upload") => cmd_upload(&o, &cfg),
        Some("lotw-report") => cmd_lotw_report(&o, &cfg),
        Some("status") => cmd_status(&o),
        _ => {
            print!("{HELP}");
            Ok(())
        }
    }
}

fn main() -> ExitCode {
    match run() {
        Ok(()) => ExitCode::SUCCESS,
        Err(e) => {
            eprintln!("shackbox-sync: {e}");
            ExitCode::FAILURE
        }
    }
}
