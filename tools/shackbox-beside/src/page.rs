//! One page for a browser on this computer, and the numbers behind it.
//! It answers GET only and takes no orders.

use crate::listen::{Heard, Sound};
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

/// Text for JSON, quotes and all.
fn text(s: &str) -> String {
    let mut out = String::from("\"");
    for c in s.chars() {
        match c {
            '"' | '\\' => out.extend(['\\', c]),
            c if c < ' ' => out.push(' '),
            c => out.push(c),
        }
    }
    out.push('"');
    out
}

/// What the sound is like, in words.
pub fn sound_words(s: Sound) -> &'static str {
    match s {
        Sound::Off => "No sound source. Start the program with --device or --wav",
        Sound::Waiting => "No sound is coming. Check the cable and the device name",
        Sound::Silent => "The sound is silent. Check the radio's USB output level and squelch",
        Sound::Good => "Sound is good",
        Sound::TooLoud => "The sound is too loud. Turn down the radio's USB output level",
        Sound::Ended => "The sound has ended",
    }
}

/// Everything heard but the Hell picture.
pub fn heard_json(h: &Heard) -> String {
    let time = h.wwv.as_ref().map(|t| {
        format!(
            "{{\"utc\":{},\"confidence\":{},\"agree\":{},\"dst\":{},\"leap\":{},\"ut1\":{},\"ahead_ms\":{},\"ago_s\":{}}}",
            text(&t.utc),
            t.confidence,
            t.agree,
            t.dst,
            t.leap_warning,
            t.ut1_dsec,
            num(t.clock_ahead_ms),
            h.wwv_ago_s,
        )
    });
    let lines: Vec<String> = (h.jt.iter())
        .map(|l| {
            format!(
                "{{\"time\":{},\"mode\":{},\"snr\":{},\"dt\":{:.1},\"hz\":{},\"text\":{}}}",
                text(&l.time),
                text(l.mode),
                l.snr_db,
                l.dt_s,
                l.hz,
                text(&l.text)
            )
        })
        .collect();
    format!(
        "{{\"sound\":{},\"ok\":{},\"ended\":{},\"trouble\":{},\"peak\":{},\"wwv\":{{\"signal\":{},\"synced\":{},\"time\":{}}},\"hell\":{{\"hz\":{},\"signal\":{}}},\"jt\":{{\"second\":{},\"minutes\":{},\"lines\":[{}]}}}}",
        text(sound_words(h.sound)),
        h.sound == Sound::Good,
        h.sound == Sound::Ended,
        num(h.trouble.as_deref().map(text)),
        h.peak,
        h.wwv_signal,
        h.wwv_synced,
        num(time),
        h.hell_hz,
        h.hell_signal,
        num(h.jt_second),
        h.jt_minutes,
        lines.join(","),
    )
}

/// The Hell columns from number `from` on: 14 hex digits each, top first, 0
/// for blank to f for ink.
pub fn hell_json(h: &Heard, from: u64) -> String {
    let oldest = h.hell_count - (h.hell.len() as u64).min(h.hell_count);
    // a number from before the program was started again
    let from = if from > h.hell_count { 0 } else { from };
    let skip = usize::try_from(from.max(oldest) - oldest).unwrap_or(usize::MAX);
    let cols: String = (h.hell.iter().skip(skip).flatten())
        .map(|v| char::from_digit(u32::from(v >> 4), 16).unwrap_or('0'))
        .collect();
    format!("{{\"next\":{},\"cols\":\"{cols}\"}}", h.hell_count)
}

const NO_RADIO: &str = "{\"running\":false,\"state\":\"Sound only. This version cannot open the radio's control port\",\"main\":null,\"sub\":null,\"transmitting\":null,\"selected\":null,\"stuck\":false}";

/// Answer one request, with no sound to tell of.
pub fn answer(request: &str, view: &View) -> String {
    respond(request, Some(view), &Heard::default())
}

/// Answer one request. `host` names other than this computer are refused, so
/// a web site cannot read the page through the operator's browser.
pub fn respond(request: &str, view: Option<&View>, heard: &Heard) -> String {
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
        let (path, query) = path.split_once('?').unwrap_or((path, ""));
        match path {
            "/" => ("200 OK", "text/html; charset=utf-8", PAGE.to_string()),
            "/state.json" => (
                "200 OK",
                "application/json",
                view.map_or_else(|| NO_RADIO.into(), json),
            ),
            "/heard.json" => ("200 OK", "application/json", heard_json(heard)),
            "/hell.json" => {
                let from = query.strip_prefix("from=").and_then(|n| n.parse().ok());
                (
                    "200 OK",
                    "application/json",
                    hell_json(heard, from.unwrap_or(0)),
                )
            }
            _ => ("404 Not Found", "text/plain", "no such page".into()),
        }
    };
    format!(
        "HTTP/1.1 {status}\r\nContent-Type: {kind}\r\nContent-Length: {}\r\n\
         Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n{body}",
        body.len()
    )
}
