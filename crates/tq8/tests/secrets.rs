//! Nothing the library writes carries the password, the passphrase or the
//! private key in the clear (docs/LOGGING_DESIGN.md B5.7). This searches
//! every artifact the tests produce for the secret markers.

use tq8::cert;
use tq8::p12::{self, Scratch};
use tq8::seal;
use tq8::secret::Secret;
use tq8::writer::{Contact, Location, TqWriter};
use tq8::{Error, Sink};

const P12: &[u8] = include_bytes!("../../../tools/shackbox-tq8/testdata/q1abc_sha256.p12");
const PASS: &[u8] = b"rhodeisland73";
const PHRASE: &[u8] = b"four random words battery staple seventythree";

struct VecSink(Vec<u8>);
impl Sink for VecSink {
    fn put(&mut self, data: &[u8]) -> Result<(), Error> {
        self.0.extend_from_slice(data);
        Ok(())
    }
}

fn has(hay: &[u8], needle: &[u8]) -> bool {
    !needle.is_empty()
        && hay.len() >= needle.len()
        && hay.windows(needle.len()).any(|w| w == needle)
}

#[test]
fn artifacts_do_not_leak_secrets() {
    // Open with the password.
    let mut s = Scratch::new();
    let opened = p12::open(P12, PASS, &mut s).unwrap();
    let info = cert::parse(opened.cert_der).unwrap();

    // Write a signed .tq8.
    let mut tq8 = VecSink(Vec::new());
    {
        let mut w = TqWriter::new(&mut tq8);
        w.ident("x").unwrap();
        w.cert(opened.cert_der).unwrap();
        let c = Contact {
            call: "Q1XYZ",
            band: "20M",
            freq: "14.074",
            mode: "FT8",
            qso_date: "2026-12-25",
            qso_time: "18:05:00Z",
            ..Default::default()
        };
        w.contact(
            &opened.key,
            &info,
            &Location {
                gridsquare: "FN42",
                ..Default::default()
            },
            &c,
        )
        .unwrap();
        w.finish().unwrap();
    }

    // Seal a stand-in key under a passphrase.
    let (phrase, _) = Secret::<64>::from_bytes(PHRASE);
    let mut sealed = [0u8; 256];
    let n = seal::seal(
        b"stand-in PKCS8 key bytes for the search test",
        &phrase,
        seal::MIN_ROUNDS,
        &[1u8; 16],
        &[2u8; 16],
        &mut sealed,
    )
    .unwrap();

    // None of the artifacts carries the password or the passphrase.
    for (name, bytes) in [("tq8", tq8.0.as_slice()), ("sealed", &sealed[..n])] {
        assert!(!has(bytes, PASS), "{name} leaks the .p12 password");
        assert!(!has(bytes, PHRASE), "{name} leaks the passphrase");
    }

    // A Secret prints as ***.
    assert_eq!(format!("{phrase:?}"), "***");
    assert_eq!(format!("{phrase}"), "***");
}

/// A scratch that held an opened key is zeros when it is given up, whatever
/// the caller forgot: the C interface keeps it on the heap.
#[test]
fn a_dropped_scratch_is_zeros() {
    use core::mem::{size_of, MaybeUninit};
    let mut place = MaybeUninit::<Scratch>::uninit();
    let at = place.as_mut_ptr();
    // SAFETY: a place of our own, written, used and dropped once; its bytes
    // are read after the drop (arrays of u8 and two usize, no padding).
    let left = unsafe {
        at.write(Scratch::new());
        assert!(p12::open(P12, PASS, &mut *at).is_ok());
        let held = core::slice::from_raw_parts(at as *const u8, size_of::<Scratch>());
        assert!(held.iter().filter(|&&b| b != 0).count() > 1000);
        core::ptr::drop_in_place(at);
        let held = core::slice::from_raw_parts(at as *const u8, size_of::<Scratch>());
        held.iter().filter(|&&b| b != 0).count()
    };
    assert_eq!(left, 0);
}
