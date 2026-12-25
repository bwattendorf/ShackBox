//! Known answers built by hand from PSKReporter's developer page
//! (https://pskreporter.info/pskdev.html, "Cookie Cutter Information").
//! The page's worked example uses real call signs; here they are replaced
//! by made-up ones of the same length (N0CL for the 4-letter one, N0CALL
//! for the 6-letter one), so every length, offset and padding byte is the
//! page's and only the call letters differ. Everything else (FN42hn,
//! "Homebrew v5.6", the frequencies, times, mode PSK, source 1, sequence
//! 1 then 4, identifier 0) is the page's.

use pskreport::encode::{self, Layout, Receiver, Sender, Writer};

fn hex(s: &str) -> Vec<u8> {
    s.split_whitespace()
        .map(|h| u8::from_str_radix(h, 16).unwrap())
        .collect()
}

const RX: Receiver<'static> = Receiver {
    call: "N0CL",
    locator: "FN42hn",
    software: "Homebrew v5.6",
    antenna: None,
};

fn senders() -> [(Layout, Sender<'static>); 2] {
    [
        (
            Layout::Basic,
            Sender {
                call: "N0CL",
                freq_hz: 14_070_567,
                snr: 0,
                mode: "PSK",
                source: 1,
                locator: "",
                start: 1_200_960_084,
            },
        ),
        (
            Layout::Basic,
            Sender {
                call: "N0CALL",
                freq_hz: 14_070_987,
                snr: 0,
                mode: "PSK",
                source: 1,
                locator: "",
                start: 1_200_960_104,
            },
        ),
    ]
}

#[test]
fn complete_datagram_with_descriptors() {
    let want = hex(
        "00 0A 00 AC 47 95 32 72 00 00 00 01 00 00 00 00
         00 03 00 24 99 92 00 03 00 01 80 02 FF FF 00 00 76 8F 80 04 FF FF 00 00 76 8F 80 08 FF FF 00 00 76 8F 00 00
         00 02 00 2C 99 93 00 05 80 01 FF FF 00 00 76 8F 80 05 00 04 00 00 76 8F 80 0A FF FF 00 00 76 8F 80 0B 00 01 00 00 76 8F 00 96 00 04
         99 92 00 20 04 4E 30 43 4C 06 46 4E 34 32 68 6E 0D 48 6F 6D 65 62 72 65 77 20 76 35 2E 36 00 00
         99 93 00 2C 04 4E 30 43 4C 00 D6 B3 27 03 50 53 4B 01 47 95 32 54
                     06 4E 30 43 41 4C 4C 00 D6 B4 CB 03 50 53 4B 01 47 95 32 68
                     00 00",
    );
    let mut out = [0u8; 1400];
    let n = encode::datagram(
        &mut out,
        1_200_960_114,
        1,
        0,
        Some(&[Layout::Basic]),
        &RX,
        &senders(),
    )
    .unwrap();
    assert_eq!(&out[..n], &want[..]);
}

#[test]
fn later_datagram_without_descriptors() {
    let want = hex(
        "00 0A 00 5C 47 95 32 72 00 00 00 04 00 00 00 00
         99 92 00 20 04 4E 30 43 4C 06 46 4E 34 32 68 6E 0D 48 6F 6D 65 62 72 65 77 20 76 35 2E 36 00 00
         99 93 00 2C 04 4E 30 43 4C 00 D6 B3 27 03 50 53 4B 01 47 95 32 54
                     06 4E 30 43 41 4C 4C 00 D6 B4 CB 03 50 53 4B 01 47 95 32 68
                     00 00",
    );
    let mut out = [0u8; 1400];
    let n = encode::datagram(&mut out, 1_200_960_114, 4, 0, None, &RX, &senders()).unwrap();
    assert_eq!(&out[..n], &want[..]);
}

/// The page's other standard descriptors, with our template ids (0x9990
/// for the receiver with antenna, 0x9994 for the sender with locator; the
/// page allows any id 256..65535 and advises distinct ones).
#[test]
fn other_standard_descriptors() {
    let mut buf = [0u8; 200];
    let mut w = Writer::new(&mut buf);
    w.receiver_template(true).unwrap();
    let n = w.len();
    assert_eq!(
        &buf[..n],
        &hex("00 03 00 2C 99 90 00 04 00 01 80 02 FF FF 00 00 76 8F 80 04 FF FF 00 00 76 8F 80 08 FF FF 00 00 76 8F 80 09 FF FF 00 00 76 8F 00 00")[..]
    );
    let mut buf = [0u8; 200];
    let mut w = Writer::new(&mut buf);
    w.sender_template(Layout::Loc).unwrap();
    let n = w.len();
    assert_eq!(
        &buf[..n],
        &hex("00 02 00 34 99 94 00 06 80 01 FF FF 00 00 76 8F 80 05 00 04 00 00 76 8F 80 0A FF FF 00 00 76 8F 80 0B 00 01 00 00 76 8F 80 03 FF FF 00 00 76 8F 00 96 00 04")[..]
    );
    assert_eq!(Layout::Loc.template_len(), 0x34);
    assert_eq!(Layout::Basic.template_len(), 0x2C);
}

/// The SNR-without-IMD descriptor (ours, not on the page): the page's
/// 7-field SNR+IMD descriptor with the iMD line taken out.
#[test]
fn snr_descriptor_is_the_pages_without_imd() {
    let mut buf = [0u8; 200];
    let mut w = Writer::new(&mut buf);
    w.sender_template(Layout::Snr).unwrap();
    let n = w.len();
    assert_eq!(
        &buf[..n],
        &hex("00 02 00 34 99 95 00 06 80 01 FF FF 00 00 76 8F 80 05 00 04 00 00 76 8F 80 06 00 01 00 00 76 8F 80 0A FF FF 00 00 76 8F 80 0B 00 01 00 00 76 8F 00 96 00 04")[..]
    );
    assert_eq!(Layout::Snr.template_len(), n);
    let mut buf = [0u8; 200];
    let mut w = Writer::new(&mut buf);
    w.sender_template(Layout::SnrLoc).unwrap();
    assert_eq!(Layout::SnrLoc.template_len(), w.len());
}

/// A whole SNR datagram, byte for byte: header, the receiver template,
/// the SNR-without-IMD sender template (0x9995), the receiver record and
/// one SNR sender record. This exercises the SNR template end to end (the
/// descriptor PSKReporter's author confirmed is a template with the IMD
/// attribute left out, email 2026-12-24, CLAUDE.md).
#[test]
fn complete_snr_datagram_with_descriptors() {
    let rx = Receiver {
        call: "N0CL",
        locator: "FN42",
        software: "SBX",
        antenna: None,
    };
    let s = Sender {
        call: "K1ABC",
        freq_hz: 7_074_000,
        snr: -12,
        mode: "FT8",
        source: 1,
        locator: "",
        start: 0x6000_0000,
    };
    let want = hex(
        "00 0A 00 94 60 00 00 00 00 00 00 01 00 00 00 00
         00 03 00 24 99 92 00 03 00 01 80 02 FF FF 00 00 76 8F 80 04 FF FF 00 00 76 8F 80 08 FF FF 00 00 76 8F 00 00
         00 02 00 34 99 95 00 06 80 01 FF FF 00 00 76 8F 80 05 00 04 00 00 76 8F 80 06 00 01 00 00 76 8F 80 0A FF FF 00 00 76 8F 80 0B 00 01 00 00 76 8F 00 96 00 04
         99 92 00 14 04 4E 30 43 4C 04 46 4E 34 32 03 53 42 58 00 00
         99 95 00 18 05 4B 31 41 42 43 00 6B F0 D0 F4 03 46 54 38 01 60 00 00 00",
    );
    let mut out = [0u8; 1400];
    let n = encode::datagram(
        &mut out,
        0x6000_0000,
        1,
        0,
        Some(&[Layout::Snr]),
        &rx,
        &[(Layout::Snr, s)],
    )
    .unwrap();
    assert_eq!(&out[..n], &want[..]);
}

#[test]
fn records_with_snr_and_locator() {
    let s = Sender {
        call: "K1ABC",
        freq_hz: 7_074_000,
        snr: -12,
        mode: "FT8",
        source: 1,
        locator: "FN42",
        start: 0x6000_0000,
    };
    let mut buf = [0u8; 64];
    let mut w = Writer::new(&mut buf);
    w.sender(Layout::SnrLoc, &s).unwrap();
    let n = w.len();
    assert_eq!(
        &buf[..n],
        &hex("05 4B 31 41 42 43 00 6B F0 D0 F4 03 46 54 38 01 04 46 4E 34 32 60 00 00 00")[..]
    );
    assert_eq!(n, encode::sender_len(Layout::SnrLoc, &s));
}

#[test]
fn refuses_bad_strings_and_small_buffers() {
    let long = "x".repeat(255);
    let rx = Receiver {
        call: "N0CALL",
        locator: "FN42",
        software: &long,
        antenna: None,
    };
    let mut out = [0u8; 1400];
    assert_eq!(
        encode::datagram(&mut out, 0, 0, 0, None, &rx, &[]),
        Err(encode::Error::BadString)
    );
    let rx = Receiver {
        call: "N0CALL",
        locator: "FN42",
        software: "caf\u{e9}",
        antenna: None,
    };
    assert_eq!(
        encode::datagram(&mut out, 0, 0, 0, None, &rx, &[]),
        Err(encode::Error::BadString)
    );
    // every buffer shorter than the datagram is refused, never overrun
    let mut full = [0u8; 1400];
    let n = encode::datagram(&mut full, 1, 1, 0, Some(&[Layout::Basic]), &RX, &senders()).unwrap();
    for cap in 0..n {
        let mut small = vec![0u8; cap];
        assert_eq!(
            encode::datagram(&mut small, 1, 1, 0, Some(&[Layout::Basic]), &RX, &senders()),
            Err(encode::Error::TooSmall)
        );
    }
    // a buffer larger than MAX_DATAGRAM is used only up to it
    let mut big = vec![0u8; 4000];
    let mut w = Writer::new(&mut big);
    let s = senders()[0].1;
    let at = w.senders_start(Layout::Basic).unwrap();
    let mut k = 0;
    while w.sender(Layout::Basic, &s).is_ok() {
        k += 1;
    }
    let _ = at;
    assert!(w.len() <= encode::MAX_DATAGRAM);
    assert!(k > 50);
}
