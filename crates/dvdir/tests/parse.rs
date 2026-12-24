//! Parser tests on made-up sample lists in the published host-file formats
//! (calls and hosts are invented: `XRF999`, `example.org`, made-up DMR IDs
//! and talk groups; any match with a real reflector is chance).

use dvdir::parse::{grid_to_pos, LineError, Parser};
use dvdir::{Entry, Kind};

fn name(e: &Entry) -> &str {
    core::str::from_utf8(e.name_bytes()).unwrap()
}
fn host(e: &Entry) -> &str {
    core::str::from_utf8(e.host_bytes()).unwrap()
}
fn loc(e: &Entry) -> &str {
    core::str::from_utf8(e.loc_bytes()).unwrap()
}

#[test]
fn dmr_master_keeps_name_host_port_and_drops_password() {
    let mut p = Parser::new();
    // name dmrid host password port
    let e = p
        .dmr_line(b"BM_9999 9999 master.example.org S3CR3TPW 62031")
        .unwrap()
        .unwrap();
    assert_eq!(e.kind, Kind::DmrMaster);
    assert_eq!(name(&e), "BM_9999");
    assert_eq!(e.number, 9999);
    assert_eq!(host(&e), "master.example.org");
    assert_eq!(e.port, 62031);
    // The password must not survive anywhere in the entry's bytes.
    assert!(!e.name.windows(8).any(|w| w == b"S3CR3TPW"));
    assert!(!e.host.windows(8).any(|w| w == b"S3CR3TPW"));
    assert!(!e.loc.windows(8).any(|w| w == b"S3CR3TPW"));
}

#[test]
fn dmr_master_without_port_is_fine() {
    let mut p = Parser::new();
    let e = p
        .dmr_line(b"TGIF_1 0 tgif.example.org passw0rd")
        .unwrap()
        .unwrap();
    assert_eq!(e.port, 0);
    assert_eq!(host(&e), "tgif.example.org");
    // Too few fields.
    assert_eq!(p.dmr_line(b"onlyname 0"), Err(LineError::Short));
}

#[test]
fn ysf_reflector_semicolon_fields() {
    let mut p = Parser::new();
    let e = p
        .ysf_line(b"12345;TEST ROOM;Testland;ysf.example.org;42000;000")
        .unwrap()
        .unwrap();
    assert_eq!(e.kind, Kind::YsfReflector);
    assert_eq!(e.number, 12345);
    assert_eq!(name(&e), "TEST ROOM");
    assert_eq!(loc(&e), "Testland");
    assert_eq!(host(&e), "ysf.example.org");
    assert_eq!(e.port, 42000);
    assert_eq!(p.ysf_line(b"1;2;3;4"), Err(LineError::Short));
}

#[test]
fn p25_and_nxdn_number_host_port() {
    let mut p = Parser::new();
    let e = p.p25_line(b"10100 p25.example.org 41000").unwrap().unwrap();
    assert_eq!(e.kind, Kind::P25Reflector);
    assert_eq!(e.number, 10100);
    assert_eq!(e.port, 41000);
    let n = p
        .nxdn_line(b"20200 nxdn.example.org 41400")
        .unwrap()
        .unwrap();
    assert_eq!(n.kind, Kind::NxdnReflector);
    assert_eq!(n.number, 20200);
    // Non-numeric reflector number is refused.
    assert_eq!(
        p.p25_line(b"ABC host.example 41000"),
        Err(LineError::BadValue)
    );
}

#[test]
fn m17_name_host_port() {
    let mut p = Parser::new();
    let e = p
        .m17_line(b"M17-XYZ ref.example.org 17000")
        .unwrap()
        .unwrap();
    assert_eq!(e.kind, Kind::M17Reflector);
    assert_eq!(name(&e), "M17-XYZ");
    assert_eq!(e.port, 17000);
}

#[test]
fn fcs_designator_name_no_host() {
    let mut p = Parser::new();
    let e = p
        .fcs_line(b"FCS00199;Test Room Ninety Nine;Testland")
        .unwrap()
        .unwrap();
    assert_eq!(e.kind, Kind::FcsReflector);
    assert!(!e.supported, "FCS carried but not linkable yet");
    assert_eq!(name(&e), "FCS00199");
    // The digits after FCS (server 001 + room 99).
    assert_eq!(e.number, 199);
    assert_eq!(loc(&e), "Test Room Ninety Nine");
    // No host or port in the file: both derived from the room id.
    assert!(e.host_bytes().is_empty());
    assert_eq!(e.port, 0);
    // A bare designator with no name is still usable.
    let b = p.fcs_line(b"FCS00205").unwrap().unwrap();
    assert_eq!(name(&b), "FCS00205");
    assert_eq!(b.number, 205);
    assert!(b.loc_bytes().is_empty());
    // Case-insensitive prefix.
    assert_eq!(
        name(&p.fcs_line(b"fcs00301;x").unwrap().unwrap()),
        "fcs00301"
    );
}

#[test]
fn fcs_bad_designator_refused() {
    let mut p = Parser::new();
    // Missing digits.
    assert_eq!(p.fcs_line(b"FCS;name"), Err(LineError::BadValue));
    // Wrong prefix.
    assert_eq!(p.fcs_line(b"XRF001;name"), Err(LineError::BadValue));
    // Non-digit tail.
    assert_eq!(p.fcs_line(b"FCS00A;name"), Err(LineError::BadValue));
    // Blanks and comments are skipped, not errors.
    assert_eq!(p.fcs_line(b""), Ok(None));
    assert_eq!(p.fcs_line(b"# comment"), Ok(None));
}

#[test]
fn xlx_semicolon() {
    let mut p = Parser::new();
    let e = p.xlx_line(b"950;xlx.example.org;4001").unwrap().unwrap();
    assert_eq!(e.kind, Kind::Xlx);
    assert_eq!(name(&e), "950");
    assert_eq!(e.number, 950);
    assert_eq!(loc(&e), "4001");
}

#[test]
fn dstar_reflector_auto_picks_kind_and_support() {
    let mut p = Parser::new();
    let xrf = p
        .dstar_reflector_auto(b"XRF999 xrf.example.org")
        .unwrap()
        .unwrap();
    assert_eq!(xrf.kind, Kind::DstarXrf);
    assert!(xrf.supported, "DExtra is the built link");
    let reff = p
        .dstar_reflector_auto(b"REF001 ref.example.org")
        .unwrap()
        .unwrap();
    assert_eq!(reff.kind, Kind::DstarRef);
    assert!(!reff.supported, "DPlus is greyed out");
    let dcs = p
        .dstar_reflector_auto(b"DCS002 dcs.example.org")
        .unwrap()
        .unwrap();
    assert_eq!(dcs.kind, Kind::DstarDcs);
    assert!(!dcs.supported, "DCS is greyed out");
    assert_eq!(
        p.dstar_reflector_auto(b"ZZZ999 host.example"),
        Err(LineError::BadValue)
    );
}

#[test]
fn dstar_reflector_explicit_kind() {
    let mut p = Parser::new();
    let e = p
        .dstar_reflector_line(b"XRF123 a.example.org", Kind::DstarXrf)
        .unwrap()
        .unwrap();
    assert_eq!(name(&e), "XRF123");
    assert_eq!(e.port, 0, "port comes from the protocol, not the file");
}

#[test]
fn repeater_csv_frequency_kept_as_khz() {
    let mut p = Parser::new();
    assert_eq!(
        p.repeater_line(b"CALL,GATEWAY,MODULE,FREQUENCY,LAT,LON,LOCATION"),
        Ok(None)
    );
    let e = p
        .repeater_line(b"W1ABC,w1abc.example.org,B,145.670,42.0000000,-71.5000000,Anytown")
        .unwrap()
        .unwrap();
    assert_eq!(e.kind, Kind::DstarRepeater);
    assert_eq!(name(&e), "W1ABC");
    // Frequency in kHz (145670 = 145.670 MHz given as kHz with a fraction).
    assert_eq!(e.number, 145670);
}

#[test]
fn repeater_gateway_with_space_refused_but_spaceless_kept() {
    let mut p = Parser::new();
    assert_eq!(
        p.repeater_line(b"CALL,GATEWAY,MODULE,LAT,LON,LOCATION"),
        Ok(None)
    );
    // A spaceless gateway host is kept.
    let e = p
        .repeater_line(b"W1ABC,w1abc.example.org,B,42.0,-71.5,Anytown")
        .unwrap()
        .unwrap();
    assert_eq!(host(&e), "w1abc.example.org");
    assert_eq!(e.module(), Some(b'B'));
    assert_eq!(e.lat_e7, 420_000_000);
    assert_eq!(e.lon_e7, -715_000_000);
    assert_eq!(loc(&e), "Anytown");
    // A gateway with a space in it is a bad host.
    assert_eq!(
        p.repeater_line(b"W2DEF,bad host,A,43.0,-72.0,Elsewhere"),
        Err(LineError::BadHost)
    );
    // Missing position.
    assert_eq!(
        p.repeater_line(b"W3GHI,gw.example.org,A,,,Nowhere"),
        Err(LineError::BadValue)
    );
}

#[test]
fn repeater_header_needs_call_lat_lon() {
    let mut p = Parser::new();
    assert_eq!(
        p.repeater_line(b"CALL,GATEWAY,MODULE"),
        Err(LineError::BadHeader)
    );
}

#[test]
fn talk_group_csv() {
    let mut p = Parser::new();
    assert_eq!(p.tg_line(b"NETWORK,NUMBER,NAME"), Ok(None));
    let e = p.tg_line(b"BrandMeister,91,World Wide").unwrap().unwrap();
    assert_eq!(e.kind, Kind::TalkGroup);
    assert_eq!(e.number, 91);
    assert_eq!(name(&e), "World Wide");
    assert_eq!(loc(&e), "BrandMeister");
    assert_eq!(p.tg_line(b"Net,notanumber,Name"), Err(LineError::BadValue));
}

#[test]
fn comments_and_blanks_are_skipped() {
    let mut p = Parser::new();
    assert_eq!(p.m17_line(b""), Ok(None));
    assert_eq!(p.m17_line(b"   "), Ok(None));
    assert_eq!(p.m17_line(b"# a comment line"), Ok(None));
    // Trailing comment on a data line is stripped.
    let e = p
        .m17_line(b"M17-ABC host.example 17000  # my local reflector")
        .unwrap()
        .unwrap();
    assert_eq!(e.port, 17000);
    assert_eq!(host(&e), "host.example");
}

#[test]
fn empty_or_spacey_host_is_bad() {
    let mut p = Parser::new();
    // Two fields but the second (host) is empty is impossible via split; use
    // a semicolon format where the host field can be blank.
    assert_eq!(p.ysf_line(b"1;Name;Desc;;42000;0"), Err(LineError::BadHost));
}

#[test]
fn too_many_fields_refused_without_panic() {
    let mut p = Parser::new();
    let many = b"a b c d e f g h i j k l m n o p";
    assert_eq!(p.m17_line(many), Err(LineError::TooLong));
    // Counters moved.
    assert!(p.errors >= 1);
}

#[test]
fn counters_track_lines_and_errors() {
    let mut p = Parser::new();
    let _ = p.p25_line(b"1 host.example 41000");
    let _ = p.p25_line(b"# comment");
    let _ = p.p25_line(b"bad");
    assert_eq!(p.lines, 3);
    assert_eq!(p.errors, 1);
}

#[test]
fn long_host_refused() {
    let mut p = Parser::new();
    let mut line = b"M17-ABC ".to_vec();
    line.extend(core::iter::repeat_n(b'a', 100));
    line.extend_from_slice(b" 17000");
    assert_eq!(p.m17_line(&line), Err(LineError::BadHost));
}

#[test]
fn grid_to_position_centres_the_square() {
    // FN42 is a well-known 2x1-degree grid over New England.
    let (lat, lon) = grid_to_pos(b"FN42").unwrap();
    // Centre of FN42: lon -71, lat 42.5.
    assert_eq!(lon, -710_000_000);
    assert_eq!(lat, 425_000_000);
    // A 6-character grid is more precise and still inside the 4-char square.
    let (lat6, lon6) = grid_to_pos(b"FN42aa").unwrap();
    assert!((lon6 - -719_583_333).abs() < 2);
    assert!((lat6 - 420_208_333).abs() < 2);
    assert!(grid_to_pos(b"ZZ99").is_none());
    assert!(grid_to_pos(b"FN4").is_none());
}
