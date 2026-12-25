//! Tests for the REFLECT.CSV reflector host list parser.
//!
//! The reflector names, hosts and ports here are made up for the tests
//! (XRF/REF/DCS/XLX/M17 names with example.net and example.com hosts, and
//! documentation IP addresses from RFC 5737's 192.0.2.0/24 block); any
//! match with a real reflector is chance.

use reflectors::{count, find, line, pick, Entry, From, LineResult, Net, HOST_MAX, NAME_MAX};

fn entry(l: &str) -> Entry {
    match line(l.as_bytes()) {
        LineResult::Entry(e) => e,
        other => panic!("expected an entry from {l:?}, got {other:?}"),
    }
}

fn is_skip(l: &str) -> bool {
    matches!(line(l.as_bytes()), LineResult::Skip)
}

fn is_bad(l: &str) -> bool {
    matches!(line(l.as_bytes()), LineResult::Bad)
}

#[test]
fn name_and_host_only() {
    let e = entry("XRF757,xrf757.example.net");
    assert_eq!(e.name(), "XRF757");
    assert_eq!(e.host(), "xrf757.example.net");
    assert_eq!(e.port, 0);
    assert_eq!(e.net, Net::Any);
}

#[test]
fn name_host_port() {
    let e = entry("XRF757,xrf757.example.net,30001");
    assert_eq!(e.host(), "xrf757.example.net");
    assert_eq!(e.port, 30001);
    assert_eq!(e.net, Net::Any);
}

#[test]
fn name_host_port_network() {
    let e = entry("XRF757,xrf757.example.net,30001,DEXTRA");
    assert_eq!(e.port, 30001);
    assert_eq!(e.net, Net::Dextra);
}

#[test]
fn third_field_network_no_port() {
    // A third field that is a network word (and no fourth) is the network.
    let e = entry("REFLECTOR,ysf.example.net,YSF");
    assert_eq!(e.host(), "ysf.example.net");
    assert_eq!(e.port, 0);
    assert_eq!(e.net, Net::Ysf);
}

#[test]
fn network_words_any_case() {
    assert_eq!(entry("A,h.example.net,dmr").net, Net::Dmr);
    assert_eq!(entry("A,h.example.net,Ysf").net, Net::Ysf);
    assert_eq!(entry("A,h.example.net,m17").net, Net::M17);
    assert_eq!(entry("A,h.example.net,DeXtRa").net, Net::Dextra);
}

#[test]
fn ipv4_host() {
    // RFC 5737 documentation address.
    let e = entry("NODE1,192.0.2.10");
    assert_eq!(e.host(), "192.0.2.10");
}

#[test]
fn spaces_trimmed() {
    let e = entry("  XRF757 , xrf757.example.net , 30001 , YSF ");
    assert_eq!(e.name(), "XRF757");
    assert_eq!(e.host(), "xrf757.example.net");
    assert_eq!(e.port, 30001);
    assert_eq!(e.net, Net::Ysf);
}

#[test]
fn trailing_cr_ignored() {
    let e = entry("XRF757,xrf757.example.net\r");
    assert_eq!(e.host(), "xrf757.example.net");
}

#[test]
fn name_case_preserved_as_written() {
    assert_eq!(entry("Xrf757,h.example.net").name(), "Xrf757");
}

#[test]
fn skip_lines() {
    assert!(is_skip(""));
    assert!(is_skip("   "));
    assert!(is_skip("\r"));
    assert!(is_skip("# a comment"));
    assert!(is_skip("   # indented comment"));
    assert!(is_skip("NAME,HOST,PORT,NETWORK")); // header row
    assert!(is_skip("name,host")); // header, any case
}

#[test]
fn bad_lines() {
    assert!(is_bad("XRF757")); // one field
    assert!(is_bad(",host.example.net")); // empty name
    assert!(is_bad("XRF757,")); // empty host
    assert!(is_bad("XRF757,bad host")); // space in host
    assert!(is_bad("XRF757,host..example.net")); // double dot
    assert!(is_bad("XRF757,-host.example.net")); // leading -
    assert!(is_bad("XRF757,host.example.net-")); // trailing -
    assert!(is_bad("XRF757,host.example.net.")); // trailing .
    assert!(is_bad("XRF757,host.example.net,70000")); // port out of range
    assert!(is_bad("XRF757,host.example.net,0")); // port 0 not allowed as a number
    assert!(is_bad("XRF757,host.example.net,30001,WRONGNET")); // bad network
    assert!(is_bad("XRF757,host.example.net,30001,YSF,extra")); // fifth field
    assert!(is_bad("bad name,host.example.net")); // space in name
    assert!(is_bad("XRF757,host.example.net,notaport")); // non-numeric port
}

#[test]
fn empty_port_field_is_default() {
    let e = entry("XRF757,xrf757.example.net,,M17");
    assert_eq!(e.port, 0);
    assert_eq!(e.net, Net::M17);
}

#[test]
fn name_at_limit_ok_over_limit_bad() {
    let ok_name = "A".repeat(NAME_MAX);
    assert_eq!(entry(&format!("{ok_name},h.example.net")).name(), ok_name);
    let long = "A".repeat(NAME_MAX + 1);
    assert!(is_bad(&format!("{long},h.example.net")));
}

#[test]
fn host_at_limit_ok_over_limit_bad() {
    // Build a valid host of exactly HOST_MAX bytes: "aa...a.net".
    let host = format!("{}.net", "a".repeat(HOST_MAX - 4));
    assert_eq!(host.len(), HOST_MAX);
    assert_eq!(entry(&format!("R,{host}")).host(), host);
    let long = format!("{}.net", "a".repeat(HOST_MAX - 3));
    assert!(long.len() > HOST_MAX);
    assert!(is_bad(&format!("R,{long}")));
}

#[test]
fn name_allows_dash_and_underscore() {
    assert_eq!(entry("M17-M17,h.example.net").name(), "M17-M17");
    assert_eq!(entry("REF_01,h.example.net").name(), "REF_01");
}

const SAMPLE: &str = "\
# My reflectors
NAME,HOST,PORT,NETWORK
XRF757,xrf757.example.net,30001,DEXTRA
REF030,ref030.example.net,20001,DEXTRA
DCS001,dcs001.example.net
M17-M17,m17.example.net,17000,M17
TG91,dmr.example.net,62031,DMR
YSF-US,ysf.example.net,YSF
bad line here
REFANY,any.example.net
";

#[test]
fn count_entries_and_bad() {
    let (entries, bad) = count(SAMPLE.as_bytes());
    assert_eq!(entries, 7);
    assert_eq!(bad, 1);
}

#[test]
fn count_empty_text() {
    assert_eq!(count(b""), (0, 0));
    assert_eq!(count(b"\n\n\n"), (0, 0));
}

#[test]
fn find_by_name_case_insensitive() {
    let e = find(SAMPLE.as_bytes(), "xrf757", Net::Dextra).unwrap();
    assert_eq!(e.host(), "xrf757.example.net");
    assert_eq!(e.port, 30001);
}

#[test]
fn find_respects_network() {
    // M17-M17 is an M17 entry; it should not be found for DMR.
    assert!(find(SAMPLE.as_bytes(), "M17-M17", Net::M17).is_some());
    assert!(find(SAMPLE.as_bytes(), "M17-M17", Net::Dmr).is_none());
}

#[test]
fn find_any_network_matches_any() {
    // REFANY has no network field (Net::Any): it fits every network.
    assert!(find(SAMPLE.as_bytes(), "REFANY", Net::Dmr).is_some());
    assert!(find(SAMPLE.as_bytes(), "REFANY", Net::Ysf).is_some());
    assert!(find(SAMPLE.as_bytes(), "REFANY", Net::Dextra).is_some());
}

#[test]
fn find_empty_name_is_none() {
    assert!(find(SAMPLE.as_bytes(), "", Net::Dextra).is_none());
}

#[test]
fn find_missing_is_none() {
    assert!(find(SAMPLE.as_bytes(), "NOPE", Net::Dextra).is_none());
}

#[test]
fn find_first_fitting_wins() {
    let text = "R,first.example.net\nR,second.example.net\n";
    assert_eq!(
        find(text.as_bytes(), "R", Net::Any).unwrap().host(),
        "first.example.net"
    );
}

// --- pick, the way the firmware chooses the host --------------------------

#[test]
fn pick_dextra_typed_host_wins() {
    let p = pick(
        SAMPLE.as_bytes(),
        Net::Dextra,
        "typed.example.net",
        "XRF757",
    );
    assert_eq!(p.from, From::Typed);
    assert_eq!(p.host(), "typed.example.net");
    assert_eq!(p.port, 0);
}

#[test]
fn pick_dextra_empty_typed_looks_up_name() {
    let p = pick(SAMPLE.as_bytes(), Net::Dextra, "", "XRF757");
    assert_eq!(p.from, From::List);
    assert_eq!(p.host(), "xrf757.example.net");
    assert_eq!(p.port, 30001);
}

#[test]
fn pick_dextra_typed_bare_name_looked_up() {
    // #93: a bare name typed in HOST (no '.') is a reflector name, looked
    // up as the firmware's refl_pick does; one not in the list stays typed
    let p = pick(SAMPLE.as_bytes(), Net::Dextra, "xrf757", "XRF001");
    assert_eq!(p.from, From::List);
    assert_eq!(p.host(), "xrf757.example.net");
    assert_eq!(p.port, 30001);
    let p = pick(SAMPLE.as_bytes(), Net::Dextra, "lanhost", "XRF757");
    assert_eq!(p.from, From::Typed);
    assert_eq!(p.host(), "lanhost");
}

#[test]
fn pick_dextra_name_not_in_list_is_none() {
    let p = pick(SAMPLE.as_bytes(), Net::Dextra, "", "XRF999");
    assert_eq!(p.from, From::None);
    assert_eq!(p.host(), "");
}

#[test]
fn pick_dmr_host_with_dot_wins() {
    let p = pick(SAMPLE.as_bytes(), Net::Dmr, "other.example.net", "");
    assert_eq!(p.from, From::Typed);
    assert_eq!(p.host(), "other.example.net");
}

#[test]
fn pick_dmr_bare_name_looked_up() {
    let p = pick(SAMPLE.as_bytes(), Net::Dmr, "TG91", "");
    assert_eq!(p.from, From::List);
    assert_eq!(p.host(), "dmr.example.net");
    assert_eq!(p.port, 62031);
}

#[test]
fn pick_m17_bare_name_looked_up() {
    let p = pick(SAMPLE.as_bytes(), Net::M17, "M17-M17", "");
    assert_eq!(p.from, From::List);
    assert_eq!(p.host(), "m17.example.net");
    assert_eq!(p.port, 17000);
}

#[test]
fn pick_dmr_bare_name_not_in_list_kept_as_typed() {
    let p = pick(SAMPLE.as_bytes(), Net::Dmr, "NOTLISTED", "");
    assert_eq!(p.from, From::Typed);
    assert_eq!(p.host(), "NOTLISTED");
}

#[test]
fn pick_dmr_empty_typed_is_none() {
    let p = pick(SAMPLE.as_bytes(), Net::Dmr, "", "");
    assert_eq!(p.from, From::None);
    assert_eq!(p.host(), "");
}

#[test]
fn pick_bare_name_wrong_network_kept_as_typed() {
    // M17-M17 is an M17 entry; asked for DMR it is not found, so a bare
    // typed name is kept as typed rather than pulling the M17 host.
    let p = pick(SAMPLE.as_bytes(), Net::Dmr, "M17-M17", "");
    assert_eq!(p.from, From::Typed);
    assert_eq!(p.host(), "M17-M17");
}

#[test]
fn net_word_round_trips() {
    assert_eq!(Net::Dextra.word(), "DEXTRA");
    assert_eq!(Net::Dmr.word(), "DMR");
    assert_eq!(Net::Ysf.word(), "YSF");
    assert_eq!(Net::M17.word(), "M17");
    assert_eq!(Net::Any.word(), "");
}

#[test]
fn no_panic_on_junk_bytes() {
    // Every byte value as a one-byte line, and some longer random-ish
    // junk, must read as Skip, Bad or a valid Entry, never panic.
    for b in 0u8..=255 {
        let _ = line(&[b]);
    }
    let junk: &[&[u8]] = &[
        b",,,,",
        b"\xff\xfe\x00",
        b"R,\xff\xff\xff",
        b"\t\t\t,\t",
        &[b','; 300],
        &[b'A'; 300],
    ];
    for j in junk {
        let _ = line(j);
    }
    // A text full of newlines and junk.
    let mut text = alloc_junk();
    text.push(b'\n');
    let (_e, _b) = count(&text);
}

fn alloc_junk() -> Vec<u8> {
    let mut v = Vec::new();
    for i in 0u16..1000 {
        v.push((i & 0xff) as u8);
        if i % 7 == 0 {
            v.push(b'\n');
        }
        if i % 5 == 0 {
            v.push(b',');
        }
    }
    v
}

#[test]
fn entry_host_never_exceeds_buffer() {
    // A line whose host is exactly at the limit stores all of it; the
    // accessor must return the same length.
    let host = format!("{}.net", "x".repeat(HOST_MAX - 4));
    let e = entry(&format!("R,{host}"));
    assert_eq!(e.host().len(), HOST_MAX);
}
