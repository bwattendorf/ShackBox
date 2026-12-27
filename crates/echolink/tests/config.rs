//! The ECHOLINK.TXT card settings file.

use echolink::config::Config;

#[test]
fn empty_is_off_and_safe() {
    let c = Config::parse("");
    assert!(!c.enabled);
    assert!(!c.is_ready());
    assert_eq!(c.call(), "");
    assert_eq!(c.password(), "");
    assert_eq!(c.port, 5200);
}

#[test]
fn missing_file_defaults_off() {
    // A damaged / garbage file must not enable anything.
    let c = Config::parse("\u{0}\u{0}garbage line with no equals\n####\n= novalue");
    assert!(!c.enabled);
    assert!(!c.is_ready());
}

#[test]
fn full_file_parses() {
    let text = "\
# EchoLink
ENABLE=1
CALL=Q9ABC
PASS=hunter2secret
NAME=Jo
LOC=RV, New England
SERVER=naeast.echolink.org
PORT=5200
PROXY=proxy.example:8100
";
    let c = Config::parse(text);
    assert!(c.enabled);
    assert!(c.is_ready());
    assert_eq!(c.call(), "Q9ABC");
    assert_eq!(c.password(), "hunter2secret");
    assert_eq!(c.name(), "Jo");
    assert_eq!(c.location(), "RV, New England");
    assert_eq!(c.server(), "naeast.echolink.org");
    assert_eq!(c.proxy(), "proxy.example:8100");
    assert_eq!(c.port, 5200);
}

#[test]
fn enable_zero_and_blank_stay_off() {
    assert!(!Config::parse("ENABLE=0\nCALL=Q9ABC\nPASS=x").enabled);
    assert!(!Config::parse("ENABLE=\nCALL=Q9ABC\nPASS=x").enabled);
    assert!(!Config::parse("ENABLE=2\nCALL=Q9ABC\nPASS=x").enabled);
}

#[test]
fn not_ready_without_call_or_pass() {
    assert!(!Config::parse("ENABLE=1\nPASS=x").is_ready());
    assert!(!Config::parse("ENABLE=1\nCALL=Q9ABC").is_ready());
    assert!(Config::parse("ENABLE=1\nCALL=Q9ABC\nPASS=x").is_ready());
}

#[test]
fn password_never_appears_in_debug() {
    let c = Config::parse("ENABLE=1\nCALL=Q9ABC\nPASS=TOPSECRETpw");
    let shown = format!("{c:?}");
    assert!(!shown.contains("TOPSECRETpw"), "password leaked: {shown}");
    assert!(shown.contains("password_set: true"));
}

#[test]
fn unknown_keys_and_whitespace_ignored() {
    let c = Config::parse("  ENABLE = 1 \n FUTUREKEY = whatever \n CALL=Q9ABC\nPASS=x \n");
    assert!(c.enabled);
    assert_eq!(c.call(), "Q9ABC");
}

#[test]
fn bad_port_keeps_default() {
    assert_eq!(Config::parse("PORT=notanumber").port, 5200);
    assert_eq!(Config::parse("PORT=0").port, 5200);
    assert_eq!(Config::parse("PORT=5198").port, 5198);
}
