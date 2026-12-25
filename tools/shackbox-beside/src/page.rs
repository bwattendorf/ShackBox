//! One page for a browser on this computer, and the numbers behind it.
//! It answers GET only and takes no orders.

use crate::session::{Halt, Rx, State, View};
use civ::ic7110::{meter, Band};

const PAGE: &str = include_str!("page.html");

fn num<T: ToString>(v: Option<T>) -> String {
    v.map_or_else(|| "null".into(), |v| v.to_string())
}

fn rx(r: &Rx) -> String {
    let s = r.s_raw.map(|raw| {
        let s = meter::s(raw);
        match s.over_db {
            0 => format!("\"S{}\"", s.units),
            db => format!("\"S9+{db}\""),
        }
    });
    let mode = r.mode.map(|m| {
        let d = if r.data == Some(true) { "-D" } else { "" };
        format!("\"{}{d}\"", format!("{m:?}").to_uppercase())
    });
    format!(
        "{{\"hz\":{},\"mode\":{},\"s\":{}}}",
        num(r.hz),
        num(mode),
        num(s)
    )
}

/// The state in words. The words are ours and hold no quotes.
pub fn words(s: State) -> String {
    match s {
        State::Looking => "Looking for the radio".into(),
        State::Checking => "Checking that USB cannot key the radio".into(),
        State::Running => "Connected, reading only".into(),
        State::Gone => "The radio does not answer".into(),
        State::Halted(Halt::Keyable(n)) => format!(
            "Stopped: {n} is not OFF, so this connection could transmit. \
             Set it to OFF on the radio (MENU, SET, Connectors, USB SEND/Keying) and start again"
        ),
        State::Halted(Halt::Unknown(n)) => {
            format!("Stopped: the radio did not say whether {n} is OFF")
        }
        State::Halted(Halt::WrongRadio(a)) => {
            format!("Stopped: this is not an IC-7110 (address {a:02X})")
        }
    }
}

pub fn json(v: &View) -> String {
    let selected = v.selected.map(|b| match b {
        Band::Main => "\"main\"",
        Band::Sub => "\"sub\"",
    });
    format!(
        "{{\"running\":{},\"state\":\"{}\",\"main\":{},\"sub\":{},\"transmitting\":{},\"selected\":{},\"stuck\":{}}}",
        v.state == State::Running,
        words(v.state),
        rx(&v.main),
        rx(&v.sub),
        num(v.transmitting),
        num(selected),
        v.stuck_on_sub,
    )
}

/// Answer one request. `host` names other than this computer are refused, so
/// a web site cannot read the page through the operator's browser.
pub fn answer(request: &str, view: &View) -> String {
    let mut lines = request.split("\r\n");
    let mut first = lines.next().unwrap_or("").split(' ');
    let (method, path) = (first.next().unwrap_or(""), first.next().unwrap_or(""));
    let host = lines
        .take_while(|l| !l.is_empty())
        .filter_map(|l| l.split_once(':'))
        .find(|(k, _)| k.eq_ignore_ascii_case("host"))
        .map_or("", |(_, v)| v.trim());
    let name = host.rsplit_once(':').map_or(host, |(n, _)| n);
    let (status, kind, body) = if !["127.0.0.1", "localhost"].contains(&name) {
        ("403 Forbidden", "text/plain", "this computer only".into())
    } else if method != "GET" {
        ("405 Method Not Allowed", "text/plain", "GET only".into())
    } else {
        match path {
            "/" => ("200 OK", "text/html; charset=utf-8", PAGE.to_string()),
            "/state.json" => ("200 OK", "application/json", json(view)),
            _ => ("404 Not Found", "text/plain", "no such page".into()),
        }
    };
    format!(
        "HTTP/1.1 {status}\r\nContent-Type: {kind}\r\nContent-Length: {}\r\n\
         Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n{body}",
        body.len()
    )
}
