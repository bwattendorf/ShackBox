//! Uploads (Club Log, QRZ, eQSL) against a fake HTTP sender, the masking
//! of every secret, the curl hand-off, TQSL through a fake TQSL, LoTW
//! reports queued as confirmations, and the program's dry run.

mod common;
use common::*;

use shackbox_sync::config::{Config, Secrets};
use shackbox_sync::confirm::{apply_lotw, lotw_request};
use shackbox_sync::http::{
    curl_config, mask, parse_curl_output, show, Http, HttpRequest, HttpResponse, Method,
};
use shackbox_sync::store::Store;
use shackbox_sync::tqsl::{Status, Tqsl};
use shackbox_sync::upload::*;
use shackbox_sync::Error;
use std::path::PathBuf;
use std::time::Duration;

/// Made-up secrets with characters that change when URL-encoded.
const SECRETS: &str = "\
clublog_email = n0call@example.invalid
clublog_password = p@ss w&rd=1+
clublog_api_key = FAKEKEY/0123+abc
qrz_api_key = ABCD-EF01-2345-6789
eqsl_user = N0CALL
eqsl_password = eq%sl pw#9
lotw_login = n0call
lotw_password = lotw&pw=7?
";

fn secrets() -> Secrets {
    Secrets::parse(SECRETS).unwrap()
}

fn cfg() -> Config {
    Config {
        my_call: "N0CALL".into(),
        ..Config::default()
    }
}

/// The secret values as written (and URL-encoded) must not appear.
fn assert_no_secret(text: &str) {
    let s = secrets();
    for name in shackbox_sync::config::SECRET_NAMES {
        let Some(v) = s.get(name) else { continue };
        let v = v.expose();
        // The eQSL user is the call sign, which is not secret by itself.
        if name == "eqsl_user" || name == "lotw_login" {
            continue;
        }
        assert!(!text.contains(v), "{name} shown in:\n{text}");
        let mut enc = vec![0u8; v.len() * 3];
        let n = awards::sync::upload::url_encode(v.as_bytes(), &mut enc).unwrap();
        let enc = String::from_utf8(enc[..n].to_vec()).unwrap();
        assert!(!text.contains(&enc), "{name} (encoded) shown in:\n{text}");
    }
}

/// A store holding contacts 1..=n as if pulled from the radio.
fn store_with(tmp: &Tmp, n: u32) -> Store {
    let mut store = Store::open(tmp.path()).unwrap();
    let mut text = Vec::new();
    for q in contacts(n) {
        let mut b = [0u8; 1024];
        let k = awards::adif::write_record(&q, b"N0CALL", &mut b).unwrap();
        text.extend_from_slice(&b[..k]);
    }
    store.append(&text, n).unwrap();
    store
}

/// Answers from a script; records what it was sent.
struct Fake {
    answers: Vec<Result<HttpResponse, Error>>,
    sent: Vec<HttpRequest>,
}

impl Fake {
    fn new(answers: Vec<(u16, &str)>) -> Fake {
        Fake {
            answers: answers
                .into_iter()
                .map(|(s, b)| {
                    Ok(HttpResponse {
                        status: s,
                        body: b.as_bytes().to_vec(),
                    })
                })
                .collect(),
            sent: Vec::new(),
        }
    }
}

impl Http for Fake {
    fn send(&mut self, req: &HttpRequest) -> Result<HttpResponse, Error> {
        self.sent.push(req.clone());
        if self.answers.is_empty() {
            return Err(Error::Io(std::io::Error::other("no more answers")));
        }
        self.answers.remove(0)
    }
}

fn form_value(body: &[u8], name: &str) -> String {
    let v = awards::sync::upload::reply_value(body, name.as_bytes()).unwrap();
    let mut out = vec![0u8; v.len()];
    let n = awards::sync::upload::url_decode(v, &mut out).unwrap();
    String::from_utf8(out[..n].to_vec()).unwrap()
}

// ------------------------------------------------------------ Club Log

#[test]
fn club_log_sends_one_contact_a_request_with_every_field() {
    let plan = plan_clublog(&contacts(3), &cfg(), &secrets()).unwrap();
    assert_eq!(plan.len(), 3);
    for (i, p) in plan.iter().enumerate() {
        assert_eq!(p.ids, vec![i as u32 + 1]);
        assert_eq!(p.req.method, Method::Post);
        assert_eq!(p.req.url, CLUBLOG_URL);
        assert_eq!(form_value(&p.req.body, "email"), "n0call@example.invalid");
        assert_eq!(form_value(&p.req.body, "password"), "p@ss w&rd=1+");
        assert_eq!(form_value(&p.req.body, "api"), "FAKEKEY/0123+abc");
        assert_eq!(form_value(&p.req.body, "callsign"), "N0CALL");
        let adif = form_value(&p.req.body, "adif");
        assert!(
            adif.contains("<CALL:5>K1ABC") && adif.ends_with("<EOR>\n"),
            "{adif}"
        );
        assert_eq!(adif.matches("<EOR>").count(), 1);
        assert_no_secret(&show(&p.req, &secrets().all()));
    }
    // A secret missing from the file is named, not guessed.
    let e = plan_clublog(&contacts(1), &cfg(), &Secrets::default()).unwrap_err();
    assert!(e.to_string().contains("clublog_email"), "{e}");
    // No call sign set.
    assert!(plan_clublog(&contacts(1), &Config::default(), &secrets()).is_err());
}

#[test]
fn club_log_answers_move_the_marker_only_as_far_as_they_allow() {
    let tmp = Tmp::new();
    let mut store = store_with(&tmp, 6);
    let plan = plan_clublog(&pending(&store, CLUBLOG).unwrap(), &cfg(), &secrets()).unwrap();
    let mut http = Fake::new(vec![
        (200, "QSO OK"),
        (200, "QSO Duplicate"),
        (200, "QSO Modified"),
        (400, "Rejected: bad band"),
        (403, "Access denied"),
    ]);
    let o = execute(CLUBLOG, &plan, &mut http, &mut store, Duration::ZERO).unwrap();
    assert_eq!((o.taken, o.duplicates), (2, 1));
    assert_eq!(o.rejected, vec![(4, "Rejected: bad band".to_string())]);
    assert!(o.stopped.as_deref().unwrap().contains("403"));
    assert_eq!(o.through, 4, "the 403 contact is not counted as sent");
    assert_eq!(http.sent.len(), 5, "nothing after the 403");
    // Kept on disk; the next run starts at contact 5.
    let store = Store::open(tmp.path()).unwrap();
    assert_eq!(store.state.uploaded(CLUBLOG), 4);
    let ids: Vec<u32> = pending(&store, CLUBLOG)
        .unwrap()
        .iter()
        .map(|q| q.id)
        .collect();
    assert_eq!(ids, vec![5, 6]);
}

#[test]
fn club_log_server_trouble_and_a_failed_send_keep_the_marker() {
    let tmp = Tmp::new();
    let mut store = store_with(&tmp, 3);
    let plan = plan_clublog(&pending(&store, CLUBLOG).unwrap(), &cfg(), &secrets()).unwrap();
    let mut http = Fake::new(vec![(500, "oops")]);
    let o = execute(CLUBLOG, &plan, &mut http, &mut store, Duration::ZERO).unwrap();
    assert_eq!((o.through, o.taken), (0, 0));
    assert!(o.stopped.is_some());
    // No answer at all (curl failed): nothing moves.
    let mut http = Fake::new(vec![]);
    let o = execute(CLUBLOG, &plan, &mut http, &mut store, Duration::ZERO).unwrap();
    assert_eq!(o.through, 0);
    assert!(o.stopped.unwrap().starts_with("not sent"));
    assert_eq!(store.state.uploaded(CLUBLOG), 0);
}

// ----------------------------------------------------------------- QRZ

#[test]
fn qrz_inserts_with_the_user_agent_and_stops_on_a_real_failure() {
    let tmp = Tmp::new();
    let mut store = store_with(&tmp, 4);
    let plan = plan_qrz(&pending(&store, QRZ).unwrap(), &cfg(), &secrets()).unwrap();
    for p in &plan {
        assert_eq!(p.req.url, QRZ_URL);
        assert_eq!(form_value(&p.req.body, "ACTION"), "INSERT");
        assert_eq!(form_value(&p.req.body, "KEY"), "ABCD-EF01-2345-6789");
        assert!(
            awards::sync::upload::reply_value(&p.req.body, b"OPTION").is_none(),
            "never REPLACE"
        );
        assert!(p
            .req
            .headers
            .iter()
            .any(|(k, v)| k == "User-Agent" && v.starts_with("ShackBox/")));
        assert_no_secret(&show(&p.req, &secrets().all()));
    }
    let mut http = Fake::new(vec![
        (200, "RESULT=OK&LOGID=130877825&COUNT=1"),
        (
            200,
            "RESULT=FAIL&REASON=Unable+to+add+QSO+to+database%3A+duplicate&COUNT=0",
        ),
        (200, "RESULT=FAIL&REASON=invalid+api+key"),
    ]);
    let o = execute(QRZ, &plan, &mut http, &mut store, Duration::ZERO).unwrap();
    assert_eq!((o.taken, o.duplicates, o.through), (1, 1, 2));
    assert!(o.stopped.unwrap().contains("invalid api key"));
    // Not 200, or no RESULT: stop.
    assert!(matches!(judge_qrz(503, b""), Verdict::Stop(_)));
    assert!(matches!(judge_qrz(200, b"<html>"), Verdict::Stop(_)));
}

// ---------------------------------------------------------------- eQSL

#[test]
fn eqsl_sends_one_multipart_file_with_the_login_in_its_header() {
    let plan = plan_eqsl(&contacts(5), &cfg(), &secrets()).unwrap();
    assert_eq!(plan.len(), 1);
    let p = &plan[0];
    assert_eq!(p.ids, vec![1, 2, 3, 4, 5]);
    assert_eq!(p.req.url, EQSL_URL);
    assert!(!p.req.url.contains('?'), "nothing secret in the address");
    let ct = &p
        .req
        .headers
        .iter()
        .find(|(k, _)| k == "Content-Type")
        .unwrap()
        .1;
    let boundary = ct.strip_prefix("multipart/form-data; boundary=").unwrap();
    let body = String::from_utf8(p.req.body.clone()).unwrap();
    assert!(body.starts_with(&format!("--{boundary}\r\n")));
    assert!(body.ends_with(&format!("\r\n--{boundary}--\r\n")));
    assert!(body.contains("name=\"Filename\"; filename=\"shackbox.adi\""));
    assert!(body.contains("<EQSL_USER:6>N0CALL"));
    assert!(body.contains("<EQSL_PSWD:10>eq%sl pw#9"));
    assert!(body.contains("<PROGRAMID:8>ShackBox"));
    let eoh = body.find("<EOH>").unwrap();
    assert_eq!(body[eoh..].matches("<EOR>").count(), 5);
    let shown = show(&p.req, &secrets().all());
    assert_no_secret(&shown);
    assert!(
        shown.contains("<EQSL_PSWD:*>***"),
        "length hidden too:\n{shown}"
    );
    assert!(plan_eqsl(&[], &cfg(), &secrets()).unwrap().is_empty());
}

fn eqsl_page(lines: &[&str]) -> String {
    format!(
        "<HTML><BODY>{EQSL_MARK}\n{}</BODY></HTML>",
        lines
            .iter()
            .map(|l| format!("{l}<BR>\n"))
            .collect::<String>()
    )
}

#[test]
fn eqsl_replies_are_read_as_its_interface_describes() {
    let ok = eqsl_page(&[
        "Information: Received 1234 bytes",
        "Result: 2 out of 4 records added",
        "Warning: Y=2026 M=12 D=01 K1ABC Bad record: Duplicate",
        "Warning: Y=2026 M=12 D=01 K1ABC Bad Mode",
    ]);
    let r = eqsl_reply(ok.as_bytes());
    assert_eq!(r.added, Some((2, 4)));
    assert_eq!(r.warnings.len(), 2);
    assert!(r.marked && r.error.is_none());
    let (v, bad) = judge_eqsl(200, ok.as_bytes());
    assert_eq!(v, Verdict::Ok);
    assert_eq!(bad.len(), 1, "duplicates are fine: {bad:?}");
    assert!(bad[0].contains("Bad Mode"));

    let err = eqsl_page(&["Error: No match on eQSL_User/eQSL_Pswd"]);
    assert!(
        matches!(judge_eqsl(200, err.as_bytes()).0, Verdict::Stop(s) if s.contains("No match"))
    );
    let down = eqsl_page(&["Error: The system is down for maintenance"]);
    assert!(matches!(
        judge_eqsl(200, down.as_bytes()).0,
        Verdict::Stop(_)
    ));
    assert!(matches!(judge_eqsl(503, b"").0, Verdict::Stop(_)));
    assert!(matches!(
        judge_eqsl(200, b"<html>some other page</html>").0,
        Verdict::Stop(_)
    ));

    // Through execute: the marker moves past all five; the bad one listed.
    let tmp = Tmp::new();
    let mut store = store_with(&tmp, 5);
    let plan = plan_eqsl(&pending(&store, EQSL).unwrap(), &cfg(), &secrets()).unwrap();
    let mut http = Fake::new(vec![(200, ok.as_str())]);
    let o = execute(EQSL, &plan, &mut http, &mut store, Duration::ZERO).unwrap();
    assert_eq!((o.taken, o.through, o.rejected.len()), (5, 5, 1));
    let mut store2 = store_with(&Tmp::new(), 5);
    let mut http = Fake::new(vec![(200, err.as_str())]);
    let o = execute(EQSL, &plan, &mut http, &mut store2, Duration::ZERO).unwrap();
    assert_eq!(o.through, 0);
}

// ---------------------------------------------------------------- HTTP

#[test]
fn masking_covers_raw_and_encoded_secrets_everywhere() {
    let s = secrets();
    let req = lotw_request(&s, "2026-12-01").unwrap();
    assert!(
        req.url.contains("lotw%26pw%3D7%3F"),
        "the real request carries it"
    );
    let shown = show(&req, &s.all());
    assert_no_secret(&shown);
    assert!(shown.contains("qso_qslsince=2026-12-01"));
    assert_eq!(mask(b"a p@ss w&rd=1+ b", &s.all()), b"a *** b".to_vec());
    // Debug of the secrets never shows a value.
    let dbg = format!("{s:?}");
    assert_no_secret(&dbg);
}

#[test]
fn curl_gets_everything_on_its_input_and_only_https() {
    let plan = plan_clublog(&contacts(1), &cfg(), &secrets()).unwrap();
    let c = curl_config(&plan[0].req, 60).unwrap();
    assert!(c.starts_with("url = \"https://clublog.org/realtime.php\"\n"));
    assert!(c.contains("proto = \"=https\"\n"));
    assert!(c.contains("data-raw = \""));
    assert!(c.contains("header = \"User-Agent: ShackBox/"));
    // Quotes and backslashes are escaped; a line break cannot start a new
    // option.
    let req = HttpRequest {
        method: Method::Post,
        url: "https://example.invalid/".into(),
        headers: vec![],
        body: b"a\"b\\c\r\nurl = \"https://evil.invalid\"".to_vec(),
    };
    let c = curl_config(&req, 5).unwrap();
    assert_eq!(c.matches("\nurl = ").count(), 0, "{c}");
    assert!(
        c.contains(r#"data-raw = "a\"b\\c\r\nurl = \"https://evil.invalid\"""#),
        "{c}"
    );
    // A byte the config cannot carry is refused, not sent mangled.
    let bad = HttpRequest {
        body: vec![0x01],
        ..req
    };
    assert!(curl_config(&bad, 5).is_err());
    let r = parse_curl_output(b"QSO OK\n200").unwrap();
    assert_eq!((r.status, r.body), (200, b"QSO OK".to_vec()));
    let r = parse_curl_output(b"line1\nline2\n\n403").unwrap();
    assert_eq!((r.status, r.body), (403, b"line1\nline2\n".to_vec()));
    assert!(parse_curl_output(b"no status").is_err());
}

// ---------------------------------------------------------------- TQSL

fn fake_tqsl() -> PathBuf {
    PathBuf::from(env!("CARGO_BIN_EXE_fake-tqsl"))
}

#[test]
fn tqsl_gets_its_documented_options_and_the_new_contacts() {
    let tmp = Tmp::new();
    let mut store = store_with(&tmp, 7);
    store.state.uploaded.insert(LOTW.into(), 3);
    let (file, last) = lotw_file(&store).unwrap().unwrap();
    assert_eq!(last, 7);
    assert!(file.ends_with("shackbox-4-7.adi"));
    let t = Tqsl {
        path: fake_tqsl(),
        location: "Home QTH".into(),
    };
    let out = t.run(&file, true).unwrap();
    assert_eq!(out.status, Status::Success);
    assert!(out.last_line.starts_with("Final Status"));
    let dir = file.parent().unwrap();
    let args = std::fs::read_to_string(dir.join("fake-tqsl.args")).unwrap();
    let want = [
        "-x",
        "-d",
        "-a",
        "compliant",
        "-l",
        "Home QTH",
        "-u",
        &file.to_string_lossy(),
    ]
    .join("\n");
    assert_eq!(args, want);
    let sent = std::fs::read_to_string(dir.join("fake-tqsl.adi")).unwrap();
    assert!(sent.contains("<EOH>"));
    let ids: Vec<u32> = {
        let mut r = awards::adif::Reader::new(sent.as_bytes());
        std::iter::from_fn(|| r.next_record())
            .map(|q| q.id)
            .collect()
    };
    assert_eq!(ids, vec![4, 5, 6, 7]);
    // Without -u when not uploading; no password ever on the line.
    assert!(!t.args(&file, false).iter().any(|a| a == "-u"));
    assert!(!t.args(&file, true).iter().any(|a| a == "-p"));
    // Nothing new: no file.
    store.state.uploaded.insert(LOTW.into(), 7);
    assert!(lotw_file(&store).unwrap().is_none());
    // No location set: refused before running.
    let t = Tqsl {
        path: fake_tqsl(),
        location: " ".into(),
    };
    assert!(matches!(t.run(&file, true), Err(Error::Config(_))));
    // A TQSL that is not there.
    let t = Tqsl {
        path: tmp.path().join("no-such-tqsl"),
        location: "Home".into(),
    };
    assert!(matches!(t.run(&file, true), Err(Error::Config(_))));
}

#[test]
fn tqsl_status_codes_decide_whether_lotw_has_them() {
    let tmp = Tmp::new();
    let store = store_with(&tmp, 2);
    let (file, _) = lotw_file(&store).unwrap().unwrap();
    let t = Tqsl {
        path: fake_tqsl(),
        location: "Home".into(),
    };
    for (code, handed, retry) in [
        (0, true, false),
        (1, false, false),
        (2, false, false),
        (3, false, true),
        (4, false, false),
        (8, true, false),
        (9, true, false),
        (11, false, true),
        (42, false, false),
    ] {
        std::fs::write(
            file.parent().unwrap().join("fake-tqsl.txt"),
            code.to_string(),
        )
        .unwrap();
        let out = t.run(&file, true).unwrap();
        assert_eq!(out.status, Status::from_code(Some(code)));
        assert_eq!(out.status.handed_over(), handed, "code {code}");
        assert_eq!(out.status.retry_later(), retry, "code {code}");
    }
}

// --------------------------------------------------------- confirmations

const REPORT: &str = "\
ARRL Logbook of the World Status Report (made up for the tests)
<PROGRAMID:4>LoTW
<APP_LoTW_LASTQSL:19>2026-12-18 07:31:02
<eoh>
<CALL:5>K1ABC <BAND:3>20M <MODE:3>FT8 <QSO_DATE:8>20261201 <TIME_ON:6>100200 <QSL_RCVD:1>Y <STATE:2>MA <eor>
<CALL:5>K1ABC <BAND:3>20M <MODE:3>FT8 <QSO_DATE:8>20261201 <TIME_ON:6>100400 <QSL_RCVD:1>Y <eor>
<CALL:5>K1ABC <BAND:3>15M <MODE:3>FT8 <QSO_DATE:8>20261201 <TIME_ON:6>100400 <QSL_RCVD:1>Y <eor>
<CALL:5>K1ABC <BAND:3>40M <MODE:3>FT8 <QSO_DATE:8>20261201 <TIME_ON:6>100100 <QSL_RCVD:1>N <eor>
";

#[test]
fn a_lotw_report_queues_each_new_confirmation_once() {
    let tmp = Tmp::new();
    let mut store = store_with(&tmp, 6);
    let a = apply_lotw(&mut store, REPORT.as_bytes()).unwrap();
    assert_eq!((a.qsls, a.queued, a.unmatched), (3, 2, 1));
    assert_eq!(a.last_qsl, "2026-12-18 07:31:02");
    let pending: Vec<_> = store.state.pending.iter().map(|(&k, &v)| (k, v)).collect();
    assert_eq!(pending, vec![(2, awards::QSL_LOTW), (4, awards::QSL_LOTW)]);
    // Kept to ask from next time, and on disk.
    let again = Store::open(tmp.path()).unwrap();
    assert_eq!(again.state.lotw_last_qsl, "2026-12-18 07:31:02");
    // The same report again queues nothing new.
    let a = apply_lotw(&mut store, REPORT.as_bytes()).unwrap();
    assert_eq!(a.queued, 0);
    assert_eq!(store.state.pending.len(), 2);
    // Delivered: still nothing new.
    store
        .delivered(&[(2, awards::QSL_LOTW), (4, awards::QSL_LOTW)])
        .unwrap();
    apply_lotw(&mut store, REPORT.as_bytes()).unwrap();
    assert!(store.state.pending.is_empty());
    // A login error page is not a report.
    let e = apply_lotw(&mut store, b"<html>Username/password incorrect</html>").unwrap_err();
    assert!(matches!(e, Error::Refused(_)));
}

// -------------------------------------------------------------- settings

#[test]
fn settings_and_secrets_files_are_checked_without_echoing_values() {
    let c = Config::parse(
        "my_call = n0call\nport = 6000\nchunk = 1024\ntqsl = C:\\TQSL\\tqsl.exe\n# note\n",
    )
    .unwrap();
    assert_eq!(
        (c.my_call.as_str(), c.port, c.chunk),
        ("N0CALL", 6000, 1024)
    );
    assert!(Config::parse("chunk = 10\n").is_err());
    assert!(Config::parse("chunk = 9000\n").is_err());
    assert!(Config::parse("colour = red\n").is_err());
    let e = Secrets::parse("qrz_api_key ABCD-SECRET\n")
        .unwrap_err()
        .to_string();
    assert!(!e.contains("ABCD-SECRET"), "{e}");
    let e = Secrets::parse("qrz_key = ABCD-SECRET\n")
        .unwrap_err()
        .to_string();
    assert!(!e.contains("ABCD-SECRET"), "{e}");
    assert!(Secrets::parse("").unwrap().get("qrz_api_key").is_none());
}

// ------------------------------------------------------- the program itself

fn program(home: &std::path::Path, args: &[&str]) -> (bool, String, String) {
    let out = std::process::Command::new(env!("CARGO_BIN_EXE_shackbox-sync"))
        .arg("--home")
        .arg(home)
        .args(args)
        .output()
        .unwrap();
    (
        out.status.success(),
        String::from_utf8_lossy(&out.stdout).into_owned(),
        String::from_utf8_lossy(&out.stderr).into_owned(),
    )
}

#[test]
fn the_program_dry_runs_by_default_and_sends_nothing() {
    let tmp = Tmp::new();
    drop(store_with(&tmp, 3));
    std::fs::write(tmp.path().join("secrets.txt"), SECRETS).unwrap();
    // curl and TQSL point nowhere: a real send would fail loudly.
    std::fs::write(
        tmp.path().join("config.txt"),
        format!(
            "my_call = N0CALL\ncurl = {}\ntqsl = {}\ntqsl_location = Home\n",
            tmp.path().join("no-curl").display(),
            fake_tqsl().display()
        ),
    )
    .unwrap();
    let before = std::fs::read_to_string(tmp.path().join("state.txt")).unwrap();
    let (ok, out, err) = program(tmp.path(), &["upload", "lotw", "clublog", "qrz", "eqsl"]);
    assert!(ok, "{out}{err}");
    assert_no_secret(&out);
    assert_no_secret(&err);
    assert!(out.contains("dry run: would run"));
    assert!(out.contains("-x -d -a compliant -l Home -u"));
    assert!(out.contains("POST https://clublog.org/realtime.php"));
    assert!(out.contains("POST https://logbook.qrz.com/api"));
    assert!(out.contains("POST https://www.eQSL.cc/qslcard/ImportADIF.cfm"));
    assert!(out.contains("password=***"));
    assert_eq!(
        std::fs::read_to_string(tmp.path().join("state.txt")).unwrap(),
        before
    );
    assert!(
        !tmp.path().join("lotw").join("fake-tqsl.args").exists(),
        "TQSL not run"
    );

    // The LoTW report: printed masked, not fetched.
    let (ok, out, _) = program(tmp.path(), &["lotw-report"]);
    assert!(ok);
    assert!(out.contains("GET https://lotw.arrl.org/lotwuser/lotwreport.adi?"));
    assert_no_secret(&out);

    // A real send through curl that is not there: an error, no marker moved.
    let (ok, out, err) = program(tmp.path(), &["upload", "clublog", "--send"]);
    assert!(ok, "the run reports and stops: {out}{err}");
    assert!(out.contains("stopped: not sent"), "{out}");
    assert_no_secret(&out);
    assert_no_secret(&err);
    assert_eq!(
        std::fs::read_to_string(tmp.path().join("state.txt")).unwrap(),
        before
    );

    // LoTW for real through the fake TQSL: the marker moves.
    let (ok, out, err) = program(tmp.path(), &["upload", "lotw", "--send"]);
    assert!(ok, "{out}{err}");
    assert!(out.contains("Success"), "{out}");
    let (_, out, _) = program(tmp.path(), &["status"]);
    assert!(out.contains("lotw: through 3"), "{out}");
    assert!(out.contains("clublog: through 0"), "{out}");
}

#[test]
fn the_program_applies_a_saved_lotw_report() {
    let tmp = Tmp::new();
    drop(store_with(&tmp, 6));
    let f = tmp.path().join("report.adi");
    std::fs::write(&f, REPORT).unwrap();
    let (ok, out, err) = program(tmp.path(), &["lotw-report", "--file", f.to_str().unwrap()]);
    assert!(ok, "{out}{err}");
    assert!(out.contains("2 new for the radio"), "{out}");
    let (_, out, _) = program(tmp.path(), &["status"]);
    assert!(out.contains("2 waiting for the radio"), "{out}");
}

/// The system's real curl reads our config (escapes and all) and keeps to
/// HTTPS. Nothing leaves this machine: the addresses are this machine's
/// closed port 1. Skipped (and says so) where there is no curl.
#[test]
fn the_real_curl_reads_the_config_and_refuses_plain_http() {
    use shackbox_sync::http::Curl;
    if std::process::Command::new("curl")
        .arg("--version")
        .output()
        .is_err()
    {
        eprintln!("SKIPPED: no curl on this machine");
        return;
    }
    let mut c = Curl {
        path: "curl".into(),
        timeout_s: 5,
    };
    let mut plan = plan_clublog(&contacts(1), &cfg(), &secrets()).unwrap();
    plan[0].req.url = "https://127.0.0.1:1/realtime.php".into();
    let e = c.send(&plan[0].req).unwrap_err().to_string();
    assert!(
        e.to_lowercase().contains("connect"),
        "a connection error, not a config error: {e}"
    );
    assert_no_secret(&e);
    plan[0].req.url = "http://127.0.0.1:1/realtime.php".into();
    let e = c.send(&plan[0].req).unwrap_err().to_string();
    assert!(
        e.to_lowercase().contains("protocol"),
        "plain http refused: {e}"
    );
    assert_no_secret(&e);
}
