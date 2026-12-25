//! The `.tq8` writer against OpenSSL test data. Builds a signed file, has
//! the system gzip decompress it, and checks the records, the signed
//! string and the signature. Made-up data only (K1ABC / K1XYZ).

use std::io::Write;
use std::process::{Command, Stdio};

use tq8::cert;
use tq8::p12::{self, Scratch};
use tq8::writer::{Contact, FieldReader, Location, TqWriter};
use tq8::{base64, Error, Sink};

const SHA256_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/k1abc_sha256.p12");
const Q0XYZ_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/q0xyz_sha256.p12");
const SIGNDATA2: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/signdata2.txt");
const SIGNDATA2_SIG: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/signdata2.sig");
const PASS: &[u8] = b"rhodeisland73";

struct VecSink(Vec<u8>);
impl Sink for VecSink {
    fn put(&mut self, data: &[u8]) -> Result<(), Error> {
        self.0.extend_from_slice(data);
        Ok(())
    }
}

fn gunzip(data: &[u8]) -> Vec<u8> {
    let mut child = Command::new("gzip")
        .arg("-dc")
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .spawn()
        .expect("gzip");
    child.stdin.take().unwrap().write_all(data).unwrap();
    let out = child.wait_with_output().unwrap();
    assert!(out.status.success(), "gzip -dc failed on the .tq8");
    out.stdout
}

fn example_loc() -> Location<'static> {
    Location {
        cqz: "5",
        gridsquare: "FN42",
        ituz: "8",
        us_county: "Middlesex",
        us_state: "MA",
        ..Default::default()
    }
}
fn example_contact() -> Contact<'static> {
    Contact {
        call: "K1XYZ",
        band: "20M",
        freq: "14.074",
        mode: "FT8",
        qso_date: "2026-12-25",
        qso_time: "18:05:00Z",
        ..Default::default()
    }
}

/// Collect (name, value) of every field, keeping markers as (name, []).
fn fields(text: &[u8]) -> Vec<(Vec<u8>, Vec<u8>)> {
    let mut r = FieldReader::new(text);
    let mut out = Vec::new();
    while let Some(f) = r.next_field() {
        let f = f.unwrap();
        out.push((f.name.to_vec(), f.value.to_vec()));
    }
    out
}

fn find<'a>(fs: &'a [(Vec<u8>, Vec<u8>)], name: &[u8]) -> Option<&'a [u8]> {
    fs.iter()
        .find(|(n, _)| n == name)
        .map(|(_, v)| v.as_slice())
}

#[test]
fn writes_signed_contact_matching_openssl() {
    let mut s = Scratch::new();
    let opened = p12::open(SHA256_P12, PASS, &mut s).unwrap();
    let info = cert::parse(opened.cert_der).unwrap();

    let mut sink = VecSink(Vec::new());
    {
        let mut w = TqWriter::new(&mut sink);
        w.ident("ShackBox tq8 test writer").unwrap();
        w.cert(opened.cert_der).unwrap();
        w.contact(&opened.key, &info, &example_loc(), &example_contact())
            .unwrap();
        w.finish().unwrap();
    }
    let text = gunzip(&sink.0);
    let fs = fields(&text);

    // The signed string equals the golden, and the signature equals
    // `openssl dgst -sha1 -sign` of it.
    let sd = find(&fs, b"SIGNDATA").expect("SIGNDATA present");
    assert_eq!(sd, SIGNDATA2);
    let sigb64 = find(&fs, b"SIGN_LOTW_V2.0").expect("signature present");
    let mut sig = [0u8; 256];
    let n = base64::decode(sigb64, &mut sig).unwrap();
    assert_eq!(&sig[..n], SIGNDATA2_SIG);

    // The CERTIFICATE field decodes to the cert DER.
    let certb64 = find(&fs, b"CERTIFICATE").expect("cert present");
    let mut der = vec![0u8; 4096];
    let m = base64::decode(certb64, &mut der).unwrap();
    assert_eq!(&der[..m], opened.cert_der);

    // Record types present.
    let rec_types: Vec<&[u8]> = fs
        .iter()
        .filter(|(n, _)| n == b"Rec_Type")
        .map(|(_, v)| v.as_slice())
        .collect();
    assert!(rec_types.contains(&&b"tCERT"[..]));
    assert!(rec_types.contains(&&b"tSTATION"[..]));
    assert!(rec_types.contains(&&b"tCONTACT"[..]));
    // The station carries the certificate's call and DXCC.
    assert_eq!(find(&fs, b"CALL"), Some(&b"K1ABC"[..])); // first CALL is the station's
    assert_eq!(find(&fs, b"DXCC"), Some(&b"291"[..]));
}

#[test]
fn two_locations_make_two_stations() {
    let mut s = Scratch::new();
    let opened = p12::open(SHA256_P12, PASS, &mut s).unwrap();
    let info = cert::parse(opened.cert_der).unwrap();
    let mut sink = VecSink(Vec::new());
    {
        let mut w = TqWriter::new(&mut sink);
        w.ident("x").unwrap();
        w.cert(opened.cert_der).unwrap();
        let loc_a = example_loc();
        let mut loc_b = example_loc();
        loc_b.gridsquare = "FN31"; // a different location
        let c = example_contact();
        w.contact(&opened.key, &info, &loc_a, &c).unwrap();
        w.contact(&opened.key, &info, &loc_a, &c).unwrap(); // same loc, no new station
        w.contact(&opened.key, &info, &loc_b, &c).unwrap(); // new station
        w.finish().unwrap();
    }
    let text = gunzip(&sink.0);
    let stations = text
        .windows(b"tSTATION".len())
        .filter(|w| *w == b"tSTATION")
        .count();
    assert_eq!(stations, 2);
    let contacts = text
        .windows(b"tCONTACT".len())
        .filter(|w| *w == b"tCONTACT")
        .count();
    assert_eq!(contacts, 3);
}

#[test]
fn satellite_contact() {
    let mut s = Scratch::new();
    let opened = p12::open(SHA256_P12, PASS, &mut s).unwrap();
    let info = cert::parse(opened.cert_der).unwrap();
    let mut sink = VecSink(Vec::new());
    {
        let mut w = TqWriter::new(&mut sink);
        w.ident("x").unwrap();
        w.cert(opened.cert_der).unwrap();
        let c = Contact {
            call: "K1XYZ",
            band: "70CM",
            freq: "435.300",
            band_rx: "2M",
            freq_rx: "145.900",
            mode: "SSB",
            prop_mode: "SAT",
            sat_name: "AO-7",
            qso_date: "2026-12-25",
            qso_time: "18:05:00Z",
        };
        w.contact(&opened.key, &info, &example_loc(), &c).unwrap();
        w.finish().unwrap();
    }
    let text = gunzip(&sink.0);
    let fs = fields(&text);
    assert_eq!(find(&fs, b"PROP_MODE"), Some(&b"SAT"[..]));
    assert_eq!(find(&fs, b"SAT_NAME"), Some(&b"AO-7"[..]));
}

fn sink_write(cert_p12: &[u8], pass: &[u8], c: &Contact) -> Result<(), Error> {
    let mut s = Scratch::new();
    let opened = p12::open(cert_p12, pass, &mut s)?;
    let info = cert::parse(opened.cert_der)?;
    let mut sink = VecSink(Vec::new());
    let mut w = TqWriter::new(&mut sink);
    w.ident("x")?;
    w.cert(opened.cert_der)?;
    w.contact(&opened.key, &info, &example_loc(), c)
}

#[test]
fn refusals() {
    // Bad call.
    let mut c = example_contact();
    c.call = "HELLO";
    assert!(matches!(
        sink_write(SHA256_P12, PASS, &c),
        Err(Error::BadCall)
    ));

    // Unknown mode.
    let mut c = example_contact();
    c.mode = "MFSK";
    assert!(matches!(
        sink_write(SHA256_P12, PASS, &c),
        Err(Error::UnknownMode)
    ));

    // Bad prop mode.
    let mut c = example_contact();
    c.prop_mode = "ZZ";
    assert!(matches!(
        sink_write(SHA256_P12, PASS, &c),
        Err(Error::BadPropMode)
    ));

    // SAT without a name.
    let mut c = example_contact();
    c.prop_mode = "SAT";
    assert!(matches!(
        sink_write(SHA256_P12, PASS, &c),
        Err(Error::SatMismatch)
    ));

    // Name without SAT.
    let mut c = example_contact();
    c.sat_name = "AO-7";
    assert!(matches!(
        sink_write(SHA256_P12, PASS, &c),
        Err(Error::SatMismatch)
    ));

    // A date before the certificate is valid.
    let mut c = example_contact();
    c.qso_date = "2020-01-01";
    assert!(matches!(
        sink_write(SHA256_P12, PASS, &c),
        Err(Error::CertNotValidNow)
    ));

    // A date after the former call's QSO range (within the cert window).
    let c = example_contact(); // 2026-12-25, after Q0XYZ's QSO not-after 2008-12-31
    assert!(matches!(
        sink_write(Q0XYZ_P12, PASS, &c),
        Err(Error::DateOutOfRange)
    ));
}
