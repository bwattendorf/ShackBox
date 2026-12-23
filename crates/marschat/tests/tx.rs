//! MarsChat beacon transmit: frames read back by the crate's own receive
//! side (classify, monitor), the document's worked example, WSPR's channel
//! coding both ways, and what is refused. Both ends are ours: this shows
//! they agree with each other and the document's example, not that mcHF
//! would read them.
use marschat::frame::{
    classify, to_bytes, Class, Frame, Kind, FLAG_CYRILLIC, FLAG_ENCRYPTED, FLAG_MORE,
};
use marschat::monitor::Monitor;
use marschat::tx::{code_of, encode, symbols, Beacon, TxError, MAX_FRAMES, MAX_TEXT};

fn frame(bits: u64) -> Frame {
    match classify(bits) {
        Class::MarsChat(f) => f,
        c => panic!("{bits:#x}: {c:?}"),
    }
}

#[test]
fn every_field_comes_back_through_the_receivers_reading() {
    let mut x = 0x1234_5678u32;
    for _ in 0..2000 {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        let f = Frame {
            kind: Kind::from_bits(x as u8),
            seq: (x >> 2) as u8 & 7,
            ack: (x >> 5) as u8 & 7,
            flags: (x >> 8) as u8 & (FLAG_MORE | FLAG_CYRILLIC),
            payload: x.rotate_left(7) & 0x3FFF_FFFF,
        };
        let bits = encode(&f).unwrap();
        assert!(bits < 1 << 50);
        match classify(bits) {
            Class::MarsChat(g) => assert_eq!(g, f),
            // A text frame in clear whose first code is 63 is a later
            // version's: the receiver drops it, as the document says.
            Class::Later => assert!(f.kind.is_text() && f.payload >> 24 == 63),
            Class::NotMarsChat => panic!("{f:?}"),
        }
    }
}

#[test]
fn hello_is_the_documents_worked_example() {
    // Section 15: "HELLO" as a beacon, sequence 0, nothing else set.
    let mut b = Beacon::new(b"HELLO", 0).unwrap();
    assert_eq!(b.frames(), 1);
    let bits = b.next_bits().unwrap();
    assert_eq!(&to_bytes(bits)[..5], &[0x80, 0x02, 0x05, 0x30, 0xC3]);
    assert!(b.next_bits().is_none());
    let f = frame(bits);
    assert_eq!((f.kind, f.seq, f.ack, f.flags), (Kind::Beacon, 0, 0, 0));
}

#[test]
fn a_long_beacon_comes_together_in_the_monitor() {
    let text = "CQ CQ DE N0CALL MARSCHAT BEACON TEST 73";
    assert!(text.len() <= MAX_TEXT);
    for first in [0u8, 5] {
        let mut b = Beacon::new(text.as_bytes(), first).unwrap();
        assert_eq!(b.frames(), text.len().div_ceil(5));
        let mut m = Monitor::new();
        let mut slot = 300u32;
        while let Some(bits) = b.next_bits() {
            let f = frame(bits);
            assert_eq!(f.kind, Kind::Beacon);
            assert_eq!(f.more(), b.sent() < b.frames());
            m.heard(&f, bits, 15_000, -18, 0, slot * 120);
            slot += 2;
        }
        assert_eq!(b.sent(), b.frames());
        assert_eq!(m.len(), 1);
        let msg = m.message(0).unwrap();
        assert!(msg.complete(), "{msg:?}");
        assert_eq!(msg.text.as_str(), text);
        assert_eq!(b.next_seq(), (first + b.frames() as u8) & 7);
    }
}

#[test]
fn lower_case_is_sent_as_upper_and_a_whole_last_frame_has_no_end_code() {
    let mut b = Beacon::new(b"hello world", 3).unwrap();
    let mut m = Monitor::new();
    let mut slot = 10;
    while let Some(bits) = b.next_bits() {
        m.heard(&frame(bits), bits, 14_990, -10, 0, slot * 120);
        slot += 2;
    }
    assert_eq!(m.message(0).unwrap().text.as_str(), "HELLO WORLD");
    // Ten characters: two full frames, the second's last code a letter.
    let b = Beacon::new(b"ABCDEFGHIJ", 0).unwrap();
    assert_eq!(b.frames(), 2);
    assert_eq!(b.frame(1).unwrap().codes(), [6, 7, 8, 9, 10]);
    assert!(b.frame(2).is_none());
}

#[test]
fn the_wspr_symbols_decode_back_to_the_same_50_bits() {
    let mut b = Beacon::new(b"N0CALL TEST", 1).unwrap();
    while let Some(bits) = b.next_bits() {
        let s = symbols(bits);
        assert!(s.iter().all(|&t| t < 4));
        // The sync is WSPR's: the low bit of every symbol.
        assert!(s.iter().zip(wspr::SYNC.iter()).all(|(t, y)| t & 1 == *y));
        // A clean signal's tone energies, decoded as raw WSPR bits.
        let mut e = [[0.0f32; 4]; wspr::SYMBOLS];
        for (row, &t) in e.iter_mut().zip(&s) {
            row[t as usize] = 1.0;
        }
        let soft = wspr::decode::soft_from_energies(&e);
        let got = wspr::decode::decode_raw(&soft, 100_000).unwrap();
        assert_eq!(got.packed.bits(), bits);
    }
}

#[test]
fn what_cannot_be_sent_is_refused() {
    let f = Frame {
        kind: Kind::Beacon,
        seq: 0,
        ack: 0,
        flags: FLAG_ENCRYPTED,
        payload: 0,
    };
    assert_eq!(encode(&f), Err(TxError::Encrypted));
    assert_eq!(
        encode(&Frame {
            seq: 8,
            flags: 0,
            ..f
        }),
        Err(TxError::Field)
    );
    assert_eq!(
        encode(&Frame {
            payload: 1 << 30,
            flags: 0,
            ..f
        }),
        Err(TxError::Field)
    );
    assert_eq!(Beacon::new(b"", 0).err(), Some(TxError::Length));
    assert_eq!(
        Beacon::new(&[b'A'; MAX_TEXT + 1], 0).err(),
        Some(TxError::Length)
    );
    assert_eq!(Beacon::new(b"HI!", 0).err(), Some(TxError::Character(b'!')));
    assert_eq!(Beacon::new(b"HI", 8).err(), Some(TxError::Field));
    assert_eq!(MAX_FRAMES, 8);
    // Every code a character can have reads back as that character.
    for c in (b'A'..=b'Z').chain(b'0'..=b'9').chain(*b" ") {
        let k = code_of(c).unwrap();
        assert_eq!(marschat::text::sym(k), marschat::text::Sym::Char(c));
    }
    assert!(code_of(b'.').is_none() && code_of(0).is_none());
}
