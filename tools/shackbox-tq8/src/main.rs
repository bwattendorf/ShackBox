//! `shackbox-tq8`: an offline PC tool for the ARRL logbook signer (works
//! with LoTW). It inspects a `.p12`, signs an ADIF log into a `.tq8`,
//! unpacks a `.tq8`, and compares two `.tq8` files field by field. It
//! never takes a password on the command line, never prints or logs one,
//! and never uploads anything (docs/LOGGING_DESIGN.md B4, B5).

use std::io::{Read, Write};
use std::process::{Command, ExitCode, Stdio};

use tq8::cert::{self, CertInfo};
use tq8::p12::{self, PwState, Scratch};
use tq8::writer::{Contact, FieldReader, Location, TqWriter};
use tq8::Sink;

const HELP: &str = "\
shackbox-tq8: the ARRL logbook signer tool (offline PC; works with LoTW)

  shackbox-tq8 inspect FILE
      Say what the file is. For a .p12 the password is asked on the
      terminal (not echoed); then the call, entity, dates, serial and
      issuer are shown. Never uploaded.

  shackbox-tq8 sign --p12 FILE --adif LOG.ADI --out X.tq8
      Sign every QSO in the ADIF log with the .p12's key and write a
      signed .tq8 (gzip). The password is asked on the terminal. A QSO
      the service would refuse is skipped, with the reason. Never
      uploaded.

  shackbox-tq8 unpack X.tq8
      Decompress and print the records.

  shackbox-tq8 compare A.tq8 B.tq8
      Decompress both and print field-by-field differences.

This tool never sends anything over a network.";

fn main() -> ExitCode {
    let args: Vec<String> = std::env::args().skip(1).collect();
    match run(&args) {
        Ok(()) => ExitCode::SUCCESS,
        Err(e) => {
            eprintln!("error: {e}");
            ExitCode::FAILURE
        }
    }
}

fn run(args: &[String]) -> Result<(), String> {
    match args.first().map(String::as_str) {
        Some("inspect") => inspect(args.get(1).ok_or("inspect needs a FILE")?),
        Some("sign") => sign(args),
        Some("unpack") => unpack(args.get(1).ok_or("unpack needs a .tq8")?),
        Some("compare") => compare(
            args.get(1).ok_or("compare needs two files")?,
            args.get(2).ok_or("compare needs two files")?,
        ),
        _ => {
            println!("{HELP}");
            Ok(())
        }
    }
}

fn read_file(path: &str) -> Result<Vec<u8>, String> {
    std::fs::read(path).map_err(|e| format!("cannot read {path}: {e}"))
}

/// Read a password from the terminal without echo (POSIX `stty`). Falls
/// back to a plain read when there is no tty. The password is never
/// printed, logged or passed on the command line.
fn read_password(prompt: &str) -> Result<Vec<u8>, String> {
    eprint!("{prompt}");
    std::io::stderr().flush().ok();
    let echo_off = Command::new("stty")
        .arg("-echo")
        .status()
        .map(|s| s.success())
        .unwrap_or(false);
    let mut line = String::new();
    let r = std::io::stdin().read_line(&mut line);
    if echo_off {
        let _ = Command::new("stty").arg("echo").status();
        eprintln!();
    }
    r.map_err(|e| format!("cannot read the password: {e}"))?;
    while line.ends_with('\n') || line.ends_with('\r') {
        line.pop();
    }
    if !line.is_ascii() {
        return Err("the password has non-ASCII characters the radio cannot type".into());
    }
    Ok(line.into_bytes())
}

fn describe_cert(info: &CertInfo) {
    let s = |b: &[u8]| String::from_utf8_lossy(b).into_owned();
    println!("  Call sign  {}", info.call.map(s).unwrap_or_default());
    println!("  Subject CN {}", s(info.subject_cn));
    if let Some(d) = info.dxcc {
        println!("  DXCC       {d}");
    }
    println!(
        "  Valid      {}-{:02}-{:02} to {}-{:02}-{:02}",
        info.not_before.y,
        info.not_before.m,
        info.not_before.d,
        info.not_after.y,
        info.not_after.m,
        info.not_after.d
    );
    if let Some(nb) = info.qso_not_before {
        let na = info
            .qso_not_after
            .map(|d| format!("{}-{:02}-{:02}", d.y, d.m, d.d))
            .unwrap_or_else(|| "no end date".into());
        println!("  QSOs       {}-{:02}-{:02} to {}", nb.y, nb.m, nb.d, na);
    }
    println!("  Serial     {}", hex(info.serial));
    println!("  Issuer     {}", s(info.issuer_cn));
}

fn inspect(path: &str) -> Result<(), String> {
    let bytes = read_file(path)?;
    let kind = tq8::filekind::detect(&bytes);
    use tq8::filekind::FileKind::*;
    match kind {
        Pkcs12 => {
            let state = p12::classify(&bytes).map_err(ioerr)?;
            let password = match state {
                PwState::NoPassword => {
                    println!("A PKCS#12 certificate with NO password.");
                    Vec::new()
                }
                PwState::NeedPassword => read_password("Password of the .p12 file: ")?,
            };
            let mut s = Scratch::new();
            let opened = p12::open(&bytes, &password, &mut s).map_err(ioerr)?;
            let info = cert::parse(opened.cert_der).map_err(ioerr)?;
            println!("A PKCS#12 certificate (works with LoTW):");
            describe_cert(&info);
        }
        other => {
            println!("{}", tq8::filekind::message(other));
        }
    }
    Ok(())
}

fn sign(args: &[String]) -> Result<(), String> {
    let p12_path = opt(args, "--p12").ok_or("sign needs --p12 FILE")?;
    let adif_path = opt(args, "--adif").ok_or("sign needs --adif LOG.ADI")?;
    let out_path = opt(args, "--out").ok_or("sign needs --out X.tq8")?;

    let p12_bytes = read_file(&p12_path)?;
    if tq8::filekind::detect(&p12_bytes) != tq8::filekind::FileKind::Pkcs12 {
        return Err(format!("{p12_path} is not a .p12 file"));
    }
    let state = p12::classify(&p12_bytes).map_err(ioerr)?;
    let password = match state {
        PwState::NoPassword => Vec::new(),
        PwState::NeedPassword => read_password("Password of the .p12 file: ")?,
    };
    let mut scratch = Scratch::new();
    let opened = p12::open(&p12_bytes, &password, &mut scratch).map_err(ioerr)?;
    let info = cert::parse(opened.cert_der).map_err(ioerr)?;

    let adif = read_file(&adif_path)?;
    let qsos = parse_adif(&adif);

    let mut sink = VecSink(Vec::new());
    let mut written = 0usize;
    let mut skipped = 0usize;
    {
        let mut w = TqWriter::new(&mut sink);
        w.ident("ShackBox tq8 1.0").map_err(ioerr)?;
        w.cert(opened.cert_der).map_err(ioerr)?;
        for q in &qsos {
            let (loc, con) = build_qso(q);
            match w.contact(&opened.key, &info, &loc, &con) {
                Ok(()) => written += 1,
                Err(e) => {
                    skipped += 1;
                    eprintln!("skipped {} {}: {:?}", get(q, "CALL"), get(q, "QSO_DATE"), e);
                }
            }
        }
        w.finish().map_err(ioerr)?;
    }
    std::fs::write(&out_path, &sink.0).map_err(|e| format!("cannot write {out_path}: {e}"))?;
    println!("Wrote {out_path}: {written} signed, {skipped} skipped. Not uploaded.");
    Ok(())
}

fn unpack(path: &str) -> Result<(), String> {
    let text = gunzip(&read_file(path)?)?;
    let mut r = FieldReader::new(&text);
    while let Some(f) = r.next_field() {
        let f = f.map_err(ioerr)?;
        let name = String::from_utf8_lossy(f.name);
        if f.is_marker {
            println!("<{name}>");
        } else if f.value.len() > 60 {
            println!("  {name} ({} bytes)", f.value.len());
        } else {
            println!("  {name} = {}", String::from_utf8_lossy(f.value));
        }
    }
    Ok(())
}

fn compare(a: &str, b: &str) -> Result<(), String> {
    let ta = gunzip(&read_file(a)?)?;
    let tb = gunzip(&read_file(b)?)?;
    let fa = all_fields(&ta)?;
    let fb = all_fields(&tb)?;
    let n = fa.len().max(fb.len());
    let mut diffs = 0;
    for i in 0..n {
        match (fa.get(i), fb.get(i)) {
            (Some(x), Some(y)) if x == y => {}
            (x, y) => {
                diffs += 1;
                println!("#{i}:");
                println!(
                    "  A: {}",
                    x.map(fmt_field).unwrap_or_else(|| "(none)".into())
                );
                println!(
                    "  B: {}",
                    y.map(fmt_field).unwrap_or_else(|| "(none)".into())
                );
            }
        }
    }
    println!("{diffs} differing field(s).");
    Ok(())
}

// --- helpers ---------------------------------------------------------------

struct VecSink(Vec<u8>);
impl Sink for VecSink {
    fn put(&mut self, data: &[u8]) -> Result<(), tq8::Error> {
        self.0.extend_from_slice(data);
        Ok(())
    }
}

fn ioerr(e: tq8::Error) -> String {
    format!("{e:?} (code {})", e.code())
}

fn opt(args: &[String], name: &str) -> Option<String> {
    args.iter()
        .position(|a| a == name)
        .and_then(|i| args.get(i + 1))
        .cloned()
}

fn hex(b: &[u8]) -> String {
    let mut s = String::new();
    for x in b {
        s.push_str(&format!("{x:02x}"));
    }
    s
}

fn gunzip(data: &[u8]) -> Result<Vec<u8>, String> {
    let mut child = Command::new("gzip")
        .arg("-dc")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()
        .map_err(|e| format!("cannot run gzip: {e}"))?;
    child
        .stdin
        .take()
        .unwrap()
        .write_all(data)
        .map_err(|e| e.to_string())?;
    let mut out = Vec::new();
    child
        .stdout
        .take()
        .unwrap()
        .read_to_end(&mut out)
        .map_err(|e| e.to_string())?;
    let st = child.wait().map_err(|e| e.to_string())?;
    if !st.success() {
        return Err("gzip could not read the file (not a gzip/.tq8?)".into());
    }
    Ok(out)
}

type Qso = Vec<(String, String)>;

fn parse_adif(bytes: &[u8]) -> Vec<Qso> {
    let mut r = FieldReader::new(bytes);
    let mut qsos = Vec::new();
    let mut cur: Qso = Vec::new();
    let mut in_body = !bytes.windows(5).any(|w| w.eq_ignore_ascii_case(b"<eoh>"));
    while let Some(Ok(f)) = r.next_field() {
        let name = String::from_utf8_lossy(f.name).to_ascii_uppercase();
        if f.is_marker {
            if name == "EOH" {
                in_body = true;
            } else if name == "EOR" && in_body && !cur.is_empty() {
                qsos.push(std::mem::take(&mut cur));
            }
            continue;
        }
        if in_body {
            cur.push((name, String::from_utf8_lossy(f.value).into_owned()));
        }
    }
    if !cur.is_empty() {
        qsos.push(cur);
    }
    qsos
}

fn get<'a>(q: &'a Qso, name: &str) -> &'a str {
    q.iter()
        .find(|(n, _)| n == name)
        .map(|(_, v)| v.as_str())
        .unwrap_or("")
}

fn build_qso(q: &Qso) -> (Location<'static>, Contact<'static>) {
    // Leak the owned strings for the duration of the process (a short-lived
    // CLI). This keeps the no_std writer's borrowed &str simple.
    let s = |v: &str| -> &'static str { Box::leak(v.to_string().into_boxed_str()) };

    let date = fmt_date(get(q, "QSO_DATE"));
    let time = fmt_time(get(q, "TIME_ON"));
    let mode = {
        let sub = get(q, "SUBMODE");
        if sub.is_empty() {
            get(q, "MODE")
        } else {
            sub
        }
    };
    let loc = Location {
        gridsquare: s(get(q, "MY_GRIDSQUARE")),
        us_state: s(get(q, "MY_STATE")),
        us_county: s(get(q, "MY_CNTY")),
        cqz: s(get(q, "MY_CQ_ZONE")),
        ituz: s(get(q, "MY_ITU_ZONE")),
        iota: s(get(q, "MY_IOTA")),
        ..Default::default()
    };
    let con = Contact {
        call: s(get(q, "CALL")),
        band: s(get(q, "BAND")),
        band_rx: s(get(q, "BAND_RX")),
        freq: s(get(q, "FREQ")),
        freq_rx: s(get(q, "FREQ_RX")),
        mode: s(mode),
        prop_mode: s(get(q, "PROP_MODE")),
        qso_date: s(&date),
        qso_time: s(&time),
        sat_name: s(get(q, "SAT_NAME")),
    };
    (loc, con)
}

fn fmt_date(yyyymmdd: &str) -> String {
    if yyyymmdd.len() == 8 && yyyymmdd.bytes().all(|b| b.is_ascii_digit()) {
        format!(
            "{}-{}-{}",
            &yyyymmdd[0..4],
            &yyyymmdd[4..6],
            &yyyymmdd[6..8]
        )
    } else {
        yyyymmdd.to_string()
    }
}

fn fmt_time(t: &str) -> String {
    let d: String = t.chars().filter(|c| c.is_ascii_digit()).collect();
    match d.len() {
        6 => format!("{}:{}:{}Z", &d[0..2], &d[2..4], &d[4..6]),
        4 => format!("{}:{}:00Z", &d[0..2], &d[2..4]),
        _ => t.to_string(),
    }
}

fn all_fields(text: &[u8]) -> Result<Vec<(String, Vec<u8>)>, String> {
    let mut r = FieldReader::new(text);
    let mut out = Vec::new();
    while let Some(f) = r.next_field() {
        let f = f.map_err(ioerr)?;
        out.push((
            String::from_utf8_lossy(f.name).into_owned(),
            f.value.to_vec(),
        ));
    }
    Ok(out)
}

fn fmt_field(f: &(String, Vec<u8>)) -> String {
    if f.1.len() > 48 {
        format!("{} ({} bytes)", f.0, f.1.len())
    } else {
        format!("{} = {}", f.0, String::from_utf8_lossy(&f.1))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn date_and_time_formats() {
        assert_eq!(fmt_date("20261225"), "2026-12-25");
        assert_eq!(fmt_date("bad"), "bad");
        assert_eq!(fmt_time("180500"), "18:05:00Z");
        assert_eq!(fmt_time("1805"), "18:05:00Z");
    }

    #[test]
    fn parse_adif_header_and_records() {
        let adif = b"a log\n<ADIF_VER:5>3.1.4<EOH>\
                     <CALL:5>K1XYZ<BAND:3>20M<MODE:3>FT8<QSO_DATE:8>20261225<TIME_ON:6>180500<EOR>\
                     <CALL:5>K9ABC<BAND:3>40M<MODE:2>CW<QSO_DATE:8>20261224<TIME_ON:4>1200<EOR>";
        let qsos = parse_adif(adif);
        assert_eq!(qsos.len(), 2);
        assert_eq!(get(&qsos[0], "CALL"), "K1XYZ");
        assert_eq!(get(&qsos[0], "MODE"), "FT8");
        assert_eq!(get(&qsos[1], "BAND"), "40M");
    }

    #[test]
    fn build_qso_maps_fields() {
        let q: Qso = vec![
            ("CALL".into(), "K1XYZ".into()),
            ("BAND".into(), "20M".into()),
            ("MODE".into(), "MFSK".into()),
            ("SUBMODE".into(), "FT4".into()),
            ("QSO_DATE".into(), "20261225".into()),
            ("TIME_ON".into(), "180500".into()),
            ("MY_GRIDSQUARE".into(), "FN42".into()),
        ];
        let (loc, con) = build_qso(&q);
        assert_eq!(con.call, "K1XYZ");
        assert_eq!(con.mode, "FT4"); // SUBMODE wins over MODE
        assert_eq!(con.qso_date, "2026-12-25");
        assert_eq!(con.qso_time, "18:05:00Z");
        assert_eq!(loc.gridsquare, "FN42");
    }
}
