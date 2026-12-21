use core::cmp::Ordering;
use pota::Ref;

#[test]
fn references_of_the_potaref_form_are_taken_in_capitals() {
    for (s, want) in [
        ("US-1234", "US-1234"),
        (" us-1234 ", "US-1234"),
        ("K-0059", "K-0059"),
        ("K-10000", "K-10000"),
        ("VE-5082@CA-AB", "VE-5082@CA-AB"),
        ("ja-0001", "JA-0001"),
        ("9A-0001", "9A-0001"),
        ("US-0817@US-WY", "US-0817@US-WY"),
    ] {
        assert_eq!(
            Ref::parse(s.as_bytes()).map(|r| r.as_str().to_string()),
            Some(want.into()),
            "{s}"
        );
    }
}

#[test]
fn anything_else_is_refused() {
    for s in [
        "",
        "US",
        "US-",
        "US-123",
        "US-123456",
        "-1234",
        "US1234",
        "12-1234",
        "USAAA-1234",
        "US-12A4",
        "US-1234@",
        "US-1234@U",
        "US-1234@1S",
        "US-1234@US-WYOMING",
        "US 1234",
        "US-1234,US-5678",
        "W1/AM-001",
    ] {
        assert!(Ref::parse(s.as_bytes()).is_none(), "{s:?}");
    }
}

#[test]
fn park_drops_the_location() {
    assert_eq!(Ref::parse(b"VE-5082@CA-AB").unwrap().park(), b"VE-5082");
    assert_eq!(Ref::parse(b"US-1234").unwrap().park(), b"US-1234");
}

#[test]
fn park_order_takes_the_number_as_a_number() {
    let o = |a: &str, b: &str| {
        Ref::parse(a.as_bytes())
            .unwrap()
            .order(&Ref::parse(b.as_bytes()).unwrap())
    };
    assert_eq!(o("US-0999", "US-1001"), Ordering::Less);
    assert_eq!(o("US-1001", "US-10000"), Ordering::Less);
    assert_eq!(o("US-10000", "US-1001"), Ordering::Greater);
    assert_eq!(o("CA-9999", "US-0001"), Ordering::Less);
    assert_eq!(o("US-0817", "US-0817@US-WY"), Ordering::Less);
    assert_eq!(o("US-0817", "US-0817"), Ordering::Equal);
}
