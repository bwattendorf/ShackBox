//! HTTP requests: the shape the uploads build, a printer for dry runs
//! (every secret masked), and the real send through the system's `curl`.
//!
//! `curl` gets everything (address, headers, body) on its standard input
//! as a config file (`curl --config -`), never on its command line, so no
//! secret shows in the process list. curl is on Windows 10 and later,
//! macOS and most Linux systems; its path is the `curl` setting.

use crate::{Error, Secret};
use std::io::Write;
use std::path::PathBuf;
use std::process::{Command, Stdio};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Method {
    Get,
    Post,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct HttpRequest {
    pub method: Method,
    pub url: String,
    pub headers: Vec<(String, String)>,
    pub body: Vec<u8>,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct HttpResponse {
    pub status: u16,
    pub body: Vec<u8>,
}

/// Something that sends a request (curl, or a test's fake).
pub trait Http {
    fn send(&mut self, req: &HttpRequest) -> Result<HttpResponse, Error>;
}

/// `s` with every secret (as written, URL-encoded, and as an ADIF length
/// tag's value) replaced by `***`.
pub fn mask(s: &[u8], secrets: &[&Secret]) -> Vec<u8> {
    let mut out = s.to_vec();
    for sec in secrets {
        let raw = sec.expose().as_bytes();
        if raw.is_empty() {
            continue;
        }
        let mut enc = vec![0u8; raw.len() * 3];
        let n = awards::sync::upload::url_encode(raw, &mut enc).unwrap_or(0);
        enc.truncate(n);
        for pat in [raw, &enc[..]] {
            if !pat.is_empty() {
                out = replace(&out, pat, b"***");
            }
        }
    }
    hide_lengths(&out)
}

/// `<EQSL_PSWD:8>` would tell the password's length: show `<EQSL_PSWD:*>`.
fn hide_lengths(s: &[u8]) -> Vec<u8> {
    const TAG: &[u8] = b"<EQSL_PSWD:";
    let mut out = Vec::with_capacity(s.len());
    let mut i = 0;
    while i < s.len() {
        let here = s
            .get(i..i + TAG.len())
            .is_some_and(|w| w.eq_ignore_ascii_case(TAG));
        if here {
            out.extend_from_slice(s.get(i..i + TAG.len()).unwrap_or(TAG));
            i += TAG.len();
            while s.get(i).is_some_and(u8::is_ascii_digit) {
                i += 1;
            }
            out.push(b'*');
        } else {
            out.extend_from_slice(s.get(i..i + 1).unwrap_or(&[]));
            i += 1;
        }
    }
    out
}

fn replace(hay: &[u8], pat: &[u8], with: &[u8]) -> Vec<u8> {
    let mut out = Vec::with_capacity(hay.len());
    let mut i = 0;
    while i < hay.len() {
        if hay.get(i..i + pat.len()) == Some(pat) {
            out.extend_from_slice(with);
            i += pat.len();
        } else {
            out.extend_from_slice(hay.get(i..i + 1).unwrap_or(&[]));
            i += 1;
        }
    }
    out
}

/// A request as text, safe to print: every secret masked.
pub fn show(req: &HttpRequest, secrets: &[&Secret]) -> String {
    let m = |s: &[u8]| String::from_utf8_lossy(&mask(s, secrets)).into_owned();
    let mut t = format!(
        "{} {}\n",
        if req.method == Method::Get {
            "GET"
        } else {
            "POST"
        },
        m(req.url.as_bytes())
    );
    for (k, v) in &req.headers {
        t += &format!("{k}: {}\n", m(v.as_bytes()));
    }
    if !req.body.is_empty() {
        t += "\n";
        t += &m(&req.body);
        if !t.ends_with('\n') {
            t.push('\n');
        }
    }
    t
}

/// The real sender.
pub struct Curl {
    pub path: PathBuf,
    pub timeout_s: u32,
}

/// A value as a quoted curl config string. Only printable ASCII, tab, CR
/// and LF are allowed (the bodies are ADIF and form text).
fn quoted(s: &[u8]) -> Result<String, Error> {
    let mut t = String::from("\"");
    for &b in s {
        match b {
            b'"' => t += "\\\"",
            b'\\' => t += "\\\\",
            b'\n' => t += "\\n",
            b'\r' => t += "\\r",
            b'\t' => t += "\\t",
            0x20..=0x7e => t.push(b as char),
            _ => {
                return Err(Error::Config(
                    "request holds a byte curl's config cannot carry".into(),
                ))
            }
        }
    }
    t.push('"');
    Ok(t)
}

/// The config text curl reads on its standard input for `req`.
pub fn curl_config(req: &HttpRequest, timeout_s: u32) -> Result<String, Error> {
    let mut c = String::new();
    c += &format!("url = {}\n", quoted(req.url.as_bytes())?);
    c += "silent\nshow-error\n";
    c += &format!("max-time = {timeout_s}\n");
    c += "proto = \"=https\"\n";
    for (k, v) in &req.headers {
        c += &format!("header = {}\n", quoted(format!("{k}: {v}").as_bytes())?);
    }
    if req.method == Method::Post {
        // data-raw: a leading '@' is not a file name.
        c += &format!("data-raw = {}\n", quoted(&req.body)?);
    }
    c += "write-out = \"\\n%{http_code}\"\n";
    Ok(c)
}

impl Http for Curl {
    fn send(&mut self, req: &HttpRequest) -> Result<HttpResponse, Error> {
        let cfg = curl_config(req, self.timeout_s)?;
        let mut child = Command::new(&self.path)
            .arg("--config")
            .arg("-")
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::piped())
            .spawn()
            .map_err(|e| {
                Error::Config(format!("cannot run curl ({}): {e}", self.path.display()))
            })?;
        if let Some(mut si) = child.stdin.take() {
            si.write_all(cfg.as_bytes())?;
        }
        let out = child.wait_with_output()?;
        if !out.status.success() {
            // curl's own message names the host, never the body.
            let err = String::from_utf8_lossy(&out.stderr).trim().to_string();
            return Err(Error::Io(std::io::Error::other(format!("curl: {err}"))));
        }
        parse_curl_output(&out.stdout)
    }
}

/// Split curl's output: the body, a newline, the status code.
pub fn parse_curl_output(out: &[u8]) -> Result<HttpResponse, Error> {
    let i = out
        .iter()
        .rposition(|&b| b == b'\n')
        .ok_or_else(|| Error::Protocol("curl gave no status".into()))?;
    let code = std::str::from_utf8(out.get(i + 1..).unwrap_or(&[]))
        .ok()
        .and_then(|s| s.trim().parse().ok())
        .ok_or_else(|| Error::Protocol("curl gave no status".into()))?;
    Ok(HttpResponse {
        status: code,
        body: out.get(..i).unwrap_or(&[]).to_vec(),
    })
}
