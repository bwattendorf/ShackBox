//! The `.tq8` writer against OpenSSL test data. Builds a signed file, has
//! the system gzip decompress it, and checks the records, the signed
//! string and the signature. Made-up data only (Q1ABC / Q1XYZ).

use std::io::Write;
use std::process::{Command, Stdio};

use tq8::cert;
use tq8::p12::{self, Scratch};
use tq8::secret::Secret;
use tq8::writer::{build_lotw, build_lotw_each, Contact, FieldReader, Item, Location, TqWriter};
use tq8::{base64, seal, sha1, Error, Sink};

const SHA256_P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/q1abc_sha256.p12");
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
        call: "Q1XYZ",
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
    assert_eq!(find(&fs, b"CALL"), Some(&b"Q1ABC"[..])); // first CALL is the station's
    assert_eq!(find(&fs, b"DXCC"), Some(&b"291"[..]));
}

/// The certificate that goes into the file is looked at once more: on the
/// card it is a file of its own (Cn.DER), and the key signs only for its own.
#[test]
fn a_certificate_of_another_key_signs_nothing() {
    const OTHER_DER: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/other.der");
    let mut s = Scratch::new();
    let opened = p12::open(SHA256_P12, PASS, &mut s).unwrap();
    let mut sink = VecSink(Vec::new());
    let items = [Item {
        loc: example_loc(),
        contact: example_contact(),
    }];
    let r = build_lotw(
        opened.key_der,
        OTHER_DER,
        "x",
        &items,
        &mut [0; 1],
        &mut sink,
    );
    assert_eq!(r.map_err(|e| e.code()), Err(-19));
    assert!(sink.0.is_empty());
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
            call: "Q1XYZ",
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

    // A contact older than the certificate, inside its QSO range (from
    // 2009-05-01): signed, as a renewed certificate must. It was refused
    // until 2026-12-26.
    let mut c = example_contact();
    c.qso_date = "2020-01-01";
    assert!(sink_write(SHA256_P12, PASS, &c).is_ok());
    c.qso_date = "2009-05-01";
    assert!(sink_write(SHA256_P12, PASS, &c).is_ok());
    c.qso_date = "2009-04-30";
    assert!(matches!(
        sink_write(SHA256_P12, PASS, &c),
        Err(Error::DateOutOfRange)
    ));
    // The former call's, from its own years.
    c.qso_date = "2005-06-07";
    assert!(sink_write(Q0XYZ_P12, PASS, &c).is_ok());

    // A date after the certificate's own end.
    c.qso_date = "2040-01-01";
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

// --- The sender's path: open the sealed key, build a whole batch ----------

const PHRASE: &[u8] = b"four random words battery staple seventythree";

/// Seal the .p12's key, open the seal back (exactly what the upload app
/// does), and build a .tq8 for a batch with build_lotw. One contact is held
/// by the service's own refusal (a bad call); it must write nothing and be
/// reported, while the good ones are signed and verify against the cert's
/// public key.
#[test]
fn build_lotw_from_sealed_key() {
    let mut s = Scratch::new();
    let opened = p12::open(SHA256_P12, PASS, &mut s).unwrap();
    let cert_der = opened.cert_der.to_vec();
    let pubkey = opened.key.public();

    // Seal the PKCS#8 key under a radio passphrase (B5.4 step 6) ...
    let (phrase, ok) = Secret::<128>::from_bytes(PHRASE);
    assert!(ok);
    let salt = [7u8; 16];
    let iv = [9u8; 16];
    let mut sealed = vec![0u8; seal::sealed_len(opened.key_der.len())];
    let sn = seal::seal(
        opened.key_der,
        &phrase,
        seal::MIN_ROUNDS,
        &salt,
        &iv,
        &mut sealed,
    )
    .unwrap();
    sealed.truncate(sn);
    // ... then open it, as the sender does before signing (seam in b4-log-cert).
    let mut key_der = vec![0u8; 4096];
    let kn = seal::open(&sealed, &phrase, &mut key_der).unwrap();
    key_der.truncate(kn);

    let good = example_contact();
    let mut good2 = example_contact();
    good2.band = "40M";
    good2.freq = "7.074";
    let bad = Contact {
        call: "", // not a call: check_contact refuses it -> held
        ..example_contact()
    };
    let items = [
        Item {
            loc: example_loc(),
            contact: good,
        },
        Item {
            loc: example_loc(),
            contact: bad,
        },
        Item {
            loc: example_loc(),
            contact: good2,
        },
    ];
    let mut outcomes = [1i32; 3];
    let mut sink = VecSink(Vec::new());
    let signed = build_lotw(
        &key_der,
        &cert_der,
        "ShackBox tq8 build_lotw test",
        &items,
        &mut outcomes,
        &mut sink,
    )
    .unwrap();

    assert_eq!(signed, 2, "two signed, one held");
    assert_eq!(outcomes[0], 0);
    assert!(outcomes[1] < 0, "the empty-call contact is held");
    assert_eq!(outcomes[1], Error::BadCall.code());
    assert_eq!(outcomes[2], 0);

    // The file reads back, has exactly two tCONTACT records, and each
    // signature verifies against the certificate's own public key over the
    // SHA-1 of the SIGNDATA it carries.
    let text = gunzip(&sink.0);
    let contacts = text
        .windows(b"tCONTACT".len())
        .filter(|w| *w == b"tCONTACT")
        .count();
    assert_eq!(contacts, 2, "the held contact wrote nothing");

    // Walk the records, pairing each SIGNDATA with its signature.
    // In each tCONTACT the SIGN_LOTW_V2.0 field comes before its SIGNDATA.
    let mut r = FieldReader::new(&text);
    let mut last_sig: Option<Vec<u8>> = None;
    let mut verified = 0;
    while let Some(f) = r.next_field() {
        let f = f.unwrap();
        if f.name == b"SIGN_LOTW_V2.0" {
            let mut sig = [0u8; 256];
            let n = base64::decode(f.value, &mut sig).unwrap();
            last_sig = Some(sig[..n].to_vec());
        } else if f.name == b"SIGNDATA" {
            let sig = last_sig.take().expect("the signature precedes SIGNDATA");
            let hash = sha1::sha1(f.value);
            assert!(
                pubkey.verify_sha1(&hash, &sig),
                "the signature verifies against the certificate's public key"
            );
            verified += 1;
        }
    }
    assert_eq!(verified, 2);
}

/// A key or certificate that will not parse is a fatal error (nothing is
/// written), not a per-contact hold.
#[test]
fn build_lotw_bad_key_is_fatal() {
    let mut s = Scratch::new();
    let opened = p12::open(SHA256_P12, PASS, &mut s).unwrap();
    let items = [Item {
        loc: example_loc(),
        contact: example_contact(),
    }];
    let mut outcomes = [1i32; 1];
    let mut sink = VecSink(Vec::new());
    let r = build_lotw(
        b"not a key",
        opened.cert_der,
        "x",
        &items,
        &mut outcomes,
        &mut sink,
    );
    assert!(r.is_err());
    assert!(sink.0.is_empty());
}

/// The sender's STOP: asked before every contact, and a file stopped is no
/// file. And every mode name the logbook gives for a contact it sends is
/// one the writer signs (digital voice was refused here, 2026-12-26).
#[test]
fn stopped_and_every_mode() {
    let mut s = Scratch::new();
    let opened = p12::open(SHA256_P12, PASS, &mut s).unwrap();
    let modes = [
        "CW",
        "SSB",
        "AM",
        "FM",
        "DIGITALVOICE",
        "FT8",
        "FT4",
        "FST4",
        "Q65",
        "DATA",
        "MSK144",
        "JT65",
        "JT9",
        "PSK31",
        "PSK63",
        "RTTY",
        "HELL",
        "OLIVIA",
        "ARDOP",
        "PACKET",
        "SSTV",
        "FAX",
        "WSPR",
    ];
    let item = |i: usize| {
        Some(Item {
            loc: example_loc(),
            contact: Contact {
                mode: modes[i],
                ..example_contact()
            },
        })
    };
    let mut out = [1i32; 23];
    let mut asked = 0;
    let mut sink = VecSink(Vec::new());
    let n = build_lotw_each(
        opened.key_der,
        opened.cert_der,
        "x",
        modes.len(),
        item,
        &mut out,
        &mut sink,
        |i| {
            assert_eq!(i, asked);
            asked += 1;
            true
        },
    );
    assert_eq!(out, [0i32; 23]);
    assert_eq!(n, Ok(23));
    assert_eq!(asked, 23);
    let mut sink = VecSink(Vec::new());
    let r = build_lotw_each(
        opened.key_der,
        opened.cert_der,
        "x",
        modes.len(),
        item,
        &mut out,
        &mut sink,
        |i| i < 5,
    );
    assert_eq!(r, Err(Error::Stopped));
}
