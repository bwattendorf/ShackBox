//! The spot list reader on a hand-made answer (made-up calls and summits;
//! nothing here came from SOTA's servers), plus a fuzz of broken input.
use sotaspot::json::JsonError;
use sotaspot::list::{read, ListedSpot};

const MADE_UP: &[u8] = include_bytes!("data/spots_made_up.json");

#[test]
fn reads_the_made_up_list() {
    let mut out = [ListedSpot::default(); 8];
    let sum = read(MADE_UP, &mut out).unwrap();
    assert_eq!((sum.count, sum.skipped, sum.more), (3, 3, 0));

    let a = &out[0];
    assert_eq!(a.id, 900_001);
    assert_eq!(a.activator.as_str(), "W1BAW/P");
    assert_eq!(a.spotter.as_str(), "W1BAW");
    assert_eq!(a.activator_name.as_str(), "Test Op");
    assert_eq!(a.freq_hz, 14_062_000);
    assert_eq!(a.mode.as_str(), "CW");
    assert_eq!(a.comments.as_str(), "QRV, made-up test spot");
    assert_eq!(a.summit_details.as_str(), "Made-up Hill, 1000m, 4 pts");
    assert_eq!(a.summit().unwrap().full().as_str(), "W1/ZZ-001");
    // 2026-12-21T15:04:05Z
    assert_eq!(a.time_utc(), Some(1_797_865_445));

    let b = &out[1];
    assert_eq!(b.freq_hz, 145_500_000, "a number frequency reads too");
    assert!(b.comments.is_empty(), "null reads as empty");
    assert_eq!(
        b.activator_name.as_str(),
        "J?rg ?",
        "non-ASCII becomes one ? each"
    );
    assert_eq!(b.summit().unwrap().full().as_str(), "W2/ZZ-042");
    assert_eq!(b.time_utc(), Some(1_797_865_445 + 355));

    let c = &out[2];
    assert_eq!(c.id, 900_003, "id given as text");
    assert_eq!(c.freq_hz, 0, "not a frequency");
    assert_eq!(c.summit(), None);
    assert_eq!(c.time_utc(), None);
}

#[test]
fn spots_past_the_room_are_counted() {
    let mut out = [ListedSpot::default(); 2];
    let sum = read(MADE_UP, &mut out).unwrap();
    assert_eq!((sum.count, sum.more), (2, 1));
    let sum = read(MADE_UP, &mut []).unwrap();
    assert_eq!((sum.count, sum.more), (0, 3));
}

#[test]
fn not_a_list_is_an_error() {
    let mut out = [ListedSpot::default(); 2];
    assert!(read(b"", &mut out).is_err());
    assert!(read(b"{\"spots\":[]}", &mut out).is_err());
    assert_eq!(read(b"[]", &mut out).map(|s| s.count), Ok(0));
    assert_eq!(read(b" [ ] ", &mut out).map(|s| s.count), Ok(0));
    assert!(matches!(
        read(b"[] x", &mut out),
        Err(JsonError::Unexpected(_))
    ));
    assert_eq!(
        read(b"[{\"activatorCallsign\":\"W1BAW\"", &mut out),
        Err(JsonError::Eof)
    );
    let deep = "[".repeat(100) + &"]".repeat(100);
    assert_eq!(
        read(format!("[{deep}]").as_bytes(), &mut out),
        Err(JsonError::TooDeep)
    );
    // A control character inside a string is refused.
    assert!(read(
        b"[{\"comments\":\"a\x01b\",\"activatorCallsign\":\"W1BAW\"}]",
        &mut out
    )
    .is_err());
}

struct Rng(u64);
impl Rng {
    fn next(&mut self) -> u64 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 7;
        self.0 ^= self.0 << 17;
        self.0
    }
}

/// Every cut of the good answer, every single byte changed to a few
/// troublesome values, and random mutations and random bytes: the reader
/// always returns (the test finishing is the "no endless loop" check),
/// never panics, and stores at most the room it was given.
#[test]
fn fuzz_never_panics_or_loops() {
    let mut out = [ListedSpot::default(); 4];
    for n in 0..=MADE_UP.len() {
        let _ = read(&MADE_UP[..n], &mut out);
    }
    let mut buf = MADE_UP.to_vec();
    for i in 0..buf.len() {
        let keep = buf[i];
        for v in [
            b'"', b'\\', b'{', b'}', b'[', b']', b',', b':', 0, 0xFF, b'u',
        ] {
            buf[i] = v;
            if let Ok(s) = read(&buf, &mut out) {
                assert!(s.count <= out.len());
            }
        }
        buf[i] = keep;
    }
    let mut rng = Rng(0x5EED_5071);
    let alphabet = b"[]{}\":,\\u0123456789abcdefnulltrue .-eE\x00\xc3\xa9 \n";
    for round in 0..20_000 {
        let mut b = MADE_UP.to_vec();
        for _ in 0..(1 + rng.next() % 8) {
            let at = (rng.next() as usize) % b.len();
            match rng.next() % 3 {
                0 => b[at] = alphabet[(rng.next() as usize) % alphabet.len()],
                1 => {
                    b.remove(at);
                }
                _ => b.insert(at, alphabet[(rng.next() as usize) % alphabet.len()]),
            }
        }
        if round % 4 == 0 {
            let len = (rng.next() % 300) as usize;
            b = (0..len)
                .map(|_| alphabet[(rng.next() as usize) % alphabet.len()])
                .collect();
        }
        if let Ok(s) = read(&b, &mut out) {
            assert!(s.count <= out.len());
            for spot in &out[..s.count] {
                assert!(!spot.activator.is_empty());
                assert!(spot
                    .activator
                    .as_bytes()
                    .iter()
                    .all(|c| (0x20..=0x7E).contains(c)));
            }
        }
    }
}
