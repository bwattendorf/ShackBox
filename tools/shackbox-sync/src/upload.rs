//! Uploads of the pulled contacts, each service from its own marker (the
//! highest contact number it has taken), in contact-number order, stopping
//! at the first answer that says "not now" so nothing is skipped.
//!
//! Every upload is built as a plan of HTTP requests first. A dry run (the
//! default) prints the plan with every secret masked and changes nothing;
//! only a real send (`--send`) goes out, and only then do markers move.
//!
//! - Club Log: one contact a request to `realtime.php` (form fields from
//!   `awards::sync::upload::clublog_realtime`). Club Log's help desk says
//!   this interface is for contacts as they are made, and that a program
//!   needs its own API key; see `docs/cloud/logsync-pc.md`.
//! - QRZ Logbook: one contact a request (`ACTION=INSERT`), with the
//!   identifying User-Agent QRZ asks for.
//! - eQSL: one request for all new contacts, as eQSL's `ImportADIF.txt`
//!   describes ("Method 1": a `multipart/form-data` POST with the ADIF in a
//!   file field named `Filename`, `EQSL_USER` and `EQSL_PSWD` in the ADIF
//!   header), so the password is in the body, not the address.
//! - LoTW: the contacts go to a file for the operator's TQSL ([`crate::tqsl`]).

use crate::config::{Config, Secrets};
use crate::http::{Http, HttpRequest, Method};
use crate::store::Store;
use crate::Error;
use awards::sync::upload::{self as up, ClubLogReply, QrzReply};
use awards::AwardQso;
use std::path::PathBuf;
use std::time::Duration;

pub const LOTW: &str = "lotw";
pub const CLUBLOG: &str = "clublog";
pub const QRZ: &str = "qrz";
pub const EQSL: &str = "eqsl";

pub const CLUBLOG_URL: &str = "https://clublog.org/realtime.php";
pub const QRZ_URL: &str = "https://logbook.qrz.com/api";
pub const EQSL_URL: &str = "https://www.eQSL.cc/qslcard/ImportADIF.cfm";

const FORM: &str = "application/x-www-form-urlencoded";
/// Multipart boundary for eQSL; a body that contains it is refused.
const BOUNDARY: &str = "ShackBoxSyncBoundary7d1f";

/// One request and the contacts it carries.
#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Planned {
    pub ids: Vec<u32>,
    pub req: HttpRequest,
}

fn headers(content_type: &str) -> Vec<(String, String)> {
    vec![
        ("Content-Type".into(), content_type.into()),
        ("User-Agent".into(), up::USER_AGENT.into()),
    ]
}

/// Contacts above the service's marker, in order.
pub fn pending(store: &Store, service: &str) -> Result<Vec<AwardQso>, Error> {
    let since = store.state.uploaded(service);
    Ok(store
        .contacts()?
        .into_iter()
        .filter(|q| q.id > since)
        .collect())
}

fn my_call(cfg: &Config) -> Result<&str, Error> {
    if cfg.my_call.is_empty() {
        return Err(Error::Config("set my_call in config.txt".into()));
    }
    Ok(&cfg.my_call)
}

pub fn plan_clublog(
    contacts: &[AwardQso],
    cfg: &Config,
    s: &Secrets,
) -> Result<Vec<Planned>, Error> {
    let call = my_call(cfg)?;
    let (email, pass, key) = (
        s.need("clublog_email")?,
        s.need("clublog_password")?,
        s.need("clublog_api_key")?,
    );
    contacts
        .iter()
        .map(|q| {
            let mut buf = vec![0u8; 8192];
            let n = up::clublog_realtime(
                email.expose().as_bytes(),
                pass.expose().as_bytes(),
                call.as_bytes(),
                key.expose().as_bytes(),
                q,
                &mut buf,
            )
            .ok_or_else(|| Error::Config(format!("contact {}: Club Log body too big", q.id)))?;
            buf.truncate(n);
            Ok(Planned {
                ids: vec![q.id],
                req: HttpRequest {
                    method: Method::Post,
                    url: CLUBLOG_URL.into(),
                    headers: headers(FORM),
                    body: buf,
                },
            })
        })
        .collect()
}

pub fn plan_qrz(contacts: &[AwardQso], cfg: &Config, s: &Secrets) -> Result<Vec<Planned>, Error> {
    let call = my_call(cfg)?;
    let key = s.need("qrz_api_key")?;
    contacts
        .iter()
        .map(|q| {
            let mut buf = vec![0u8; 8192];
            let n = up::qrz_insert(key.expose().as_bytes(), call.as_bytes(), q, false, &mut buf)
                .ok_or_else(|| Error::Config(format!("contact {}: QRZ body too big", q.id)))?;
            buf.truncate(n);
            Ok(Planned {
                ids: vec![q.id],
                req: HttpRequest {
                    method: Method::Post,
                    url: QRZ_URL.into(),
                    headers: headers(FORM),
                    body: buf,
                },
            })
        })
        .collect()
}

/// An ADIF field `<NAME:len>value `.
fn field(out: &mut Vec<u8>, name: &str, v: &[u8]) {
    out.extend_from_slice(format!("<{name}:{}>", v.len()).as_bytes());
    out.extend_from_slice(v);
    out.push(b' ');
}

/// The eQSL upload: one multipart request with every new contact.
pub fn plan_eqsl(contacts: &[AwardQso], cfg: &Config, s: &Secrets) -> Result<Vec<Planned>, Error> {
    if contacts.is_empty() {
        return Ok(Vec::new());
    }
    let call = my_call(cfg)?;
    let (user, pass) = (s.need("eqsl_user")?, s.need("eqsl_password")?);
    let mut adif = b"ShackBox upload\n".to_vec();
    field(&mut adif, "ADIF_VER", b"3.1.4");
    field(&mut adif, "PROGRAMID", b"ShackBox");
    field(&mut adif, "EQSL_USER", user.expose().as_bytes());
    field(&mut adif, "EQSL_PSWD", pass.expose().as_bytes());
    adif.extend_from_slice(b"<EOH>\n");
    for q in contacts {
        let mut rec = vec![0u8; 2048];
        let n = awards::adif::write_record(q, call.as_bytes(), &mut rec)
            .ok_or_else(|| Error::Config(format!("contact {}: record too big", q.id)))?;
        adif.extend_from_slice(rec.get(..n).unwrap_or(&[]));
    }
    if adif
        .windows(BOUNDARY.len())
        .any(|w| w == BOUNDARY.as_bytes())
    {
        return Err(Error::Config(
            "a contact holds the upload's boundary text".into(),
        ));
    }
    let mut body = Vec::new();
    body.extend_from_slice(format!("--{BOUNDARY}\r\n").as_bytes());
    body.extend_from_slice(
        b"Content-Disposition: form-data; name=\"Filename\"; filename=\"shackbox.adi\"\r\n",
    );
    body.extend_from_slice(b"Content-Type: text/plain\r\n\r\n");
    body.extend_from_slice(&adif);
    body.extend_from_slice(format!("\r\n--{BOUNDARY}--\r\n").as_bytes());
    Ok(vec![Planned {
        ids: contacts.iter().map(|q| q.id).collect(),
        req: HttpRequest {
            method: Method::Post,
            url: EQSL_URL.into(),
            headers: headers(&format!("multipart/form-data; boundary={BOUNDARY}")),
            body,
        },
    }])
}

/// What one answer means.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Verdict {
    /// Taken.
    Ok,
    /// The service had it already: taken too.
    Duplicate,
    /// Refused for its content: do not send it again unchanged; carry on.
    Rejected(String),
    /// Stop this service now and try again later (or fix the settings);
    /// the marker stays.
    Stop(String),
}

pub fn judge_clublog(status: u16, body: &[u8]) -> Verdict {
    let text = || String::from_utf8_lossy(body).trim().to_string();
    match up::clublog_reply(status, body) {
        ClubLogReply::Ok | ClubLogReply::Modified => Verdict::Ok,
        ClubLogReply::Duplicate => Verdict::Duplicate,
        ClubLogReply::Rejected => Verdict::Rejected(text()),
        ClubLogReply::Forbidden => Verdict::Stop(format!(
            "Club Log refused the login or key (403): check secrets.txt before trying again ({})",
            text()
        )),
        ClubLogReply::Retry => Verdict::Stop("Club Log server trouble (500): try later".into()),
        ClubLogReply::Unknown => Verdict::Stop(format!("Club Log answered {status}: {}", text())),
    }
}

pub fn judge_qrz(status: u16, body: &[u8]) -> Verdict {
    if status != 200 {
        return Verdict::Stop(format!("QRZ answered HTTP {status}"));
    }
    match up::qrz_reply(body) {
        QrzReply::Inserted { .. } | QrzReply::Replaced { .. } => Verdict::Ok,
        QrzReply::Failed { reason } => {
            let mut buf = vec![0u8; reason.len()];
            let n = up::url_decode(reason, &mut buf).unwrap_or(0);
            let r = String::from_utf8_lossy(buf.get(..n).unwrap_or(&[])).into_owned();
            if r.to_ascii_lowercase().contains("duplicate") {
                Verdict::Duplicate
            } else {
                Verdict::Stop(format!("QRZ: {r}"))
            }
        }
        QrzReply::Unknown => Verdict::Stop("QRZ: an answer without RESULT".into()),
    }
}

/// eQSL's reply, read as `ImportADIF.txt` describes.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct EqslReply {
    /// "Result: x out of y records added".
    pub added: Option<(u32, u32)>,
    /// "Warning:" lines (a record not imported); duplicates included.
    pub warnings: Vec<String>,
    /// The first "Error:" line.
    pub error: Option<String>,
    /// The reply carries eQSL's marker comment.
    pub marked: bool,
}

pub const EQSL_MARK: &str = "<!-- Reply form eQSL.cc ADIF Real-time Interface -->";

pub fn eqsl_reply(body: &[u8]) -> EqslReply {
    let text = String::from_utf8_lossy(body);
    let mut r = EqslReply {
        marked: text.contains(EQSL_MARK),
        ..EqslReply::default()
    };
    // The reply is HTML: look at the text between tags.
    let plain: String = {
        let mut out = String::new();
        let mut in_tag = false;
        for c in text.chars() {
            match c {
                '<' => {
                    in_tag = true;
                    out.push('\n');
                }
                '>' => in_tag = false,
                c if !in_tag => out.push(c),
                _ => {}
            }
        }
        out
    };
    for line in plain.lines().map(str::trim) {
        if let Some(rest) = line.strip_prefix("Result:") {
            let w: Vec<&str> = rest.split_whitespace().collect();
            if let (Some(x), Some(y)) = (
                w.first().and_then(|v| v.parse().ok()),
                w.get(3).and_then(|v| v.parse().ok()),
            ) {
                r.added = Some((x, y));
            }
        } else if line.starts_with("Warning:") {
            r.warnings.push(line.to_string());
        } else if line.starts_with("Error:") && r.error.is_none() {
            r.error = Some(line.to_string());
        }
    }
    r
}

/// eQSL: one verdict for the whole request, and the warnings to show.
pub fn judge_eqsl(status: u16, body: &[u8]) -> (Verdict, Vec<String>) {
    if status != 200 {
        return (
            Verdict::Stop(format!("eQSL answered HTTP {status}: try later")),
            vec![],
        );
    }
    let r = eqsl_reply(body);
    if let Some(e) = r.error {
        return (Verdict::Stop(format!("eQSL: {e}")), r.warnings);
    }
    if !r.marked || r.added.is_none() {
        return (Verdict::Stop("not eQSL's upload reply".into()), r.warnings);
    }
    let bad: Vec<String> = r
        .warnings
        .iter()
        .filter(|w| !w.to_ascii_lowercase().contains("duplicate"))
        .cloned()
        .collect();
    (Verdict::Ok, bad)
}

/// What an upload run did.
#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub struct Outcome {
    pub requests: u32,
    pub taken: u32,
    pub duplicates: u32,
    /// Contacts (or eQSL warning lines, number 0) refused for content.
    pub rejected: Vec<(u32, String)>,
    pub stopped: Option<String>,
    /// The service's marker at the end.
    pub through: u32,
}

/// Send a plan, moving the service's marker after each answer that takes
/// (or refuses for content) its contacts; stop at the first "not now".
pub fn execute(
    service: &str,
    plan: &[Planned],
    http: &mut dyn Http,
    store: &mut Store,
    pace: Duration,
) -> Result<Outcome, Error> {
    let mut o = Outcome {
        through: store.state.uploaded(service),
        ..Outcome::default()
    };
    for (i, p) in plan.iter().enumerate() {
        if i > 0 && !pace.is_zero() {
            std::thread::sleep(pace);
        }
        let Some(&last) = p.ids.last() else { continue };
        o.requests += 1;
        let resp = match http.send(&p.req) {
            Ok(r) => r,
            Err(e) => {
                o.stopped = Some(format!("not sent: {e}"));
                break;
            }
        };
        let n = p.ids.len() as u32;
        let v = match service {
            CLUBLOG => judge_clublog(resp.status, &resp.body),
            QRZ => judge_qrz(resp.status, &resp.body),
            EQSL => {
                let (v, warn) = judge_eqsl(resp.status, &resp.body);
                if v == Verdict::Ok {
                    o.rejected.extend(warn.into_iter().map(|w| (0, w)));
                }
                v
            }
            _ => return Err(Error::Config(format!("no HTTP upload for {service}"))),
        };
        match v {
            Verdict::Ok => o.taken += n,
            Verdict::Duplicate => o.duplicates += n,
            Verdict::Rejected(why) => o.rejected.extend(p.ids.iter().map(|&id| (id, why.clone()))),
            Verdict::Stop(why) => {
                o.stopped = Some(why);
                break;
            }
        }
        store.state.uploaded.insert(service.to_string(), last);
        store.save()?;
        o.through = last;
    }
    Ok(o)
}

/// Write the contacts above the LoTW marker to an ADIF file for TQSL
/// (records as the radio sent them, under a header). The file and the
/// last contact number in it, or `None` when there is nothing new.
pub fn lotw_file(store: &Store) -> Result<Option<(PathBuf, u32)>, Error> {
    let since = store.state.uploaded(LOTW);
    let recs: Vec<_> = store
        .records()?
        .into_iter()
        .filter(|r| r.id > since)
        .collect();
    let (Some(first), Some(last)) = (recs.first().map(|r| r.id), recs.last().map(|r| r.id)) else {
        return Ok(None);
    };
    let mut text = Vec::new();
    let mut h = [0u8; 128];
    let n = awards::adif::write_header(&mut h).ok_or_else(|| Error::Store("ADIF header".into()))?;
    text.extend_from_slice(h.get(..n).unwrap_or(&[]));
    for r in &recs {
        text.extend_from_slice(&r.text);
        text.push(b'\n');
    }
    let dir = store.dir().join("lotw");
    std::fs::create_dir_all(&dir)?;
    let path = dir.join(format!("shackbox-{first}-{last}.adi"));
    std::fs::write(&path, text)?;
    Ok(Some((path, last)))
}
