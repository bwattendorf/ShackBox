//! Summit references: form checks, normalising, the two-part form.
use sotaspot::reference::{RefError, SummitRef};

#[test]
fn good_references_round_trip() {
    for (input, want) in [
        ("W1/HA-001", "W1/HA-001"),
        ("w1/ha-001", "W1/HA-001"),
        ("  G/LD-042 ", "G/LD-042"),
        ("VK3/VE-999", "VK3/VE-999"),
        ("3Y/BV-010", "3Y/BV-010"),
        ("ZZZZ/AB-123", "ZZZZ/AB-123"),
    ] {
        let r = SummitRef::parse(input.as_bytes()).unwrap_or_else(|e| panic!("{input}: {e:?}"));
        assert_eq!(r.full().as_str(), want);
        // Printing and reading again gives the same reference.
        assert_eq!(SummitRef::parse(r.full().as_bytes()), Ok(r));
        // The two parts a spot list gives make the same reference.
        assert_eq!(
            SummitRef::from_parts(r.association().as_bytes(), r.code().as_bytes()),
            Ok(r)
        );
    }
}

#[test]
fn parts() {
    let r = SummitRef::parse(b"W1/HA-007").unwrap();
    assert_eq!(r.association(), "W1");
    assert_eq!(r.region(), "HA");
    assert_eq!(r.number(), 7);
    assert_eq!(r.code().as_str(), "HA-007");
}

#[test]
fn bad_references_say_why() {
    for (input, why) in [
        ("", RefError::Empty),
        ("   ", RefError::Empty),
        ("W1HA-001", RefError::NoSlash),
        ("/HA-001", RefError::BadAssociation),
        ("ABCDE/HA-001", RefError::BadAssociation),
        ("12/HA-001", RefError::BadAssociation),
        ("W1!/HA-001", RefError::BadAssociation),
        ("W1/H-001", RefError::BadRegion),
        ("W1/HAX-001", RefError::BadRegion),
        ("W1/H1-001", RefError::BadRegion),
        ("W1/HA001", RefError::NoDash),
        ("W1/HA-01", RefError::BadNumber),
        ("W1/HA-0001", RefError::BadNumber),
        ("W1/HA-000", RefError::BadNumber),
        ("W1/HA-0A1", RefError::BadNumber),
        ("W1/HA-001/P", RefError::BadNumber),
    ] {
        assert_eq!(SummitRef::parse(input.as_bytes()), Err(why), "{input:?}");
    }
}

#[test]
fn every_short_input_is_handled() {
    // Every string of up to 4 bytes from a small alphabet: never a panic,
    // and anything accepted prints back to itself in capitals.
    let alpha = b"W1/HA-0a ";
    let mut buf = Vec::new();
    for len in 0..=4u32 {
        for n in 0..alpha.len().pow(len) {
            buf.clear();
            let mut k = n;
            for _ in 0..len {
                buf.push(alpha[k % alpha.len()]);
                k /= alpha.len();
            }
            if let Ok(r) = SummitRef::parse(&buf) {
                assert_eq!(
                    r.full().as_str(),
                    String::from_utf8_lossy(&buf).trim().to_uppercase()
                );
            }
        }
    }
}
