#![allow(clippy::unwrap_used, clippy::expect_used, clippy::indexing_slicing)]

use civ::bcd::*;
use civ::command::{decode, Access, Command, Mode, Refused, Vfo, TABLE};
use civ::frame::*;
use civ::mem::{MemRec, RECORD_LEN};
use civ::model::RadioModel;
use civ::responder::{Radio, Responder, Station};
use civ::{CONTROLLER_ADDR as PC, IC705_ADDR as RIG};

struct Lcg(u64);
impl Lcg {
    fn next(&mut self) -> u32 {
        self.0 = self
            .0
            .wrapping_mul(6364136223846793005)
            .wrapping_add(1442695040888963407);
        (self.0 >> 33) as u32
    }
    fn byte(&mut self) -> u8 {
        self.next() as u8
    }
}

fn enc(f: &Frame) -> Vec<u8> {
    let mut b = [0u8; MAX_FRAME];
    let n = f.encode(&mut b).unwrap();
    b[..n].to_vec()
}

fn ask(st: &mut Station, m: &mut RadioModel, cmd: u8, p: &[u8]) -> Vec<u8> {
    let f = Frame::new(RIG, PC, cmd, p).unwrap();
    st.push(&enc(&f), m);
    let mut out = [0u8; 1024];
    let n = st.read(&mut out);
    out[..n].to_vec()
}

const OKF: [u8; 6] = [0xFE, 0xFE, PC, RIG, 0xFB, 0xFD];
const NGF: [u8; 6] = [0xFE, 0xFE, PC, RIG, 0xFA, 0xFD];

// ---- BCD ----

#[test]
fn bcd_known_frequencies() {
    // 14.074.000 Hz: digits 0014074000, least significant pair first.
    assert_eq!(
        freq_to_bcd(14_074_000),
        Some([0x00, 0x40, 0x07, 0x14, 0x00])
    );
    assert_eq!(
        freq_to_bcd(145_500_000),
        Some([0x00, 0x00, 0x50, 0x45, 0x01])
    );
    assert_eq!(
        freq_to_bcd(470_000_000),
        Some([0x00, 0x00, 0x00, 0x70, 0x04])
    );
    assert_eq!(freq_to_bcd(FREQ_MAX + 1), None);
    assert_eq!(
        bcd_to_freq(&[0x00, 0x40, 0x07, 0x14, 0x00]),
        Some(14_074_000)
    );
    assert_eq!(u16_to_bcd2(255), Some([0x02, 0x55]));
    assert_eq!(bcd2_to_u16(&[0x01, 0x00]), Some(100));
}

#[test]
fn bcd_rejects_bad_digits_and_lengths() {
    assert_eq!(bcd_to_freq(&[0x0A, 0, 0, 0, 0]), None);
    assert_eq!(bcd_to_freq(&[0, 0, 0, 0, 0xA0]), None);
    assert_eq!(bcd_to_freq(&[0, 0, 0, 0]), None);
    assert_eq!(bcd_to_freq(&[0, 0, 0, 0, 0, 0]), None);
    assert_eq!(bcd2_to_u16(&[0x1F, 0]), None);
    assert_eq!(u16_to_bcd2(10000), None);
}

#[test]
fn bcd_round_trip_random() {
    let mut r = Lcg(1);
    for _ in 0..100_000 {
        let hz = (u64::from(r.next()) << 2 | u64::from(r.next() & 3)) % (FREQ_MAX + 1);
        assert_eq!(bcd_to_freq(&freq_to_bcd(hz).unwrap()), Some(hz));
    }
    for v in 0..=9999u16 {
        assert_eq!(bcd2_to_u16(&u16_to_bcd2(v).unwrap()), Some(v));
    }
}

// ---- frames ----

#[test]
fn frame_encode_matches_reference_layout() {
    let f = Frame::new(RIG, PC, 0x03, &[]).unwrap();
    assert_eq!(enc(&f), vec![0xFE, 0xFE, 0xA4, 0xE0, 0x03, 0xFD]);
    assert_eq!(enc(&Frame::ok(RIG, PC)), OKF.to_vec());
    assert_eq!(enc(&Frame::ng(RIG, PC)), NGF.to_vec());
    assert!(Frame::new(RIG, PC, 0x05, &[0xFD]).is_none());
    assert!(Frame::new(RIG, PC, 0x05, &[0xFE]).is_none());
    assert!(Frame::new(RIG, PC, 0x05, &[0xFC]).is_none());
    assert!(Frame::new(RIG, PC, 0x05, &[0u8; MAX_PAYLOAD + 1]).is_none());
}

fn parse_all(bytes: &[u8]) -> Vec<Event> {
    let mut p = Parser::new();
    bytes.iter().filter_map(|&b| p.push(b)).collect()
}

#[test]
fn parser_round_trip_random_frames() {
    let mut r = Lcg(2);
    for _ in 0..20_000 {
        let len = (r.next() as usize) % (MAX_PAYLOAD + 1);
        let p: Vec<u8> = (0..len).map(|_| r.byte() % 0xFC).collect();
        let f = Frame::new(r.byte() % 0xFC, r.byte() % 0xFC, r.byte() % 0xFC, &p).unwrap();
        // Noise before (no FE / FC in it), then the frame.
        let mut bytes: Vec<u8> = (0..r.next() % 5).map(|_| r.byte() % 0xFC).collect();
        bytes.extend(enc(&f));
        assert_eq!(parse_all(&bytes), vec![Event::Frame(f)]);
    }
}

#[test]
fn parser_extra_preamble_jam_and_junk() {
    // Three preamble bytes are fine.
    let ev = parse_all(&[0xFE, 0xFE, 0xFE, RIG, PC, 0x03, 0xFD]);
    assert_eq!(
        ev,
        vec![Event::Frame(Frame::new(RIG, PC, 0x03, &[]).unwrap())]
    );
    // A jammer in the middle drops the frame; the next frame still parses.
    let ev = parse_all(&[
        0xFE, 0xFE, RIG, PC, 0x05, 0x00, 0xFC, 0xFC, 0xFC, 0xFE, 0xFE, RIG, PC, 0x04, 0xFD,
    ]);
    assert_eq!(
        ev,
        vec![
            Event::Collision,
            Event::Frame(Frame::new(RIG, PC, 0x04, &[]).unwrap())
        ]
    );
    // Too short.
    assert_eq!(parse_all(&[0xFE, 0xFE, RIG, PC, 0xFD]), vec![Event::Junk]);
    // Too long.
    let mut long = vec![0xFE, 0xFE, RIG, PC, 0x1A];
    long.extend(std::iter::repeat_n(0x11, MAX_PAYLOAD + 1));
    long.push(0xFD);
    assert_eq!(parse_all(&long), vec![Event::Junk]);
    // A new preamble mid-frame restarts.
    let ev = parse_all(&[0xFE, 0xFE, RIG, PC, 0xFE, 0xFE, RIG, PC, 0x03, 0xFD]);
    assert_eq!(
        ev,
        vec![
            Event::Junk,
            Event::Frame(Frame::new(RIG, PC, 0x03, &[]).unwrap())
        ]
    );
    // FD with no preamble is nothing.
    assert!(parse_all(&[0x03, 0xFD, 0xFC]).is_empty());
}

#[test]
fn echo_check() {
    let f = enc(&Frame::new(RIG, PC, 0x05, &[0, 0x40, 0x07, 0x14, 0]).unwrap());
    let mut e = EchoCheck::new();
    assert!(e.start(&f));
    let mut last = EchoResult::Pending;
    for &b in &f {
        last = e.push(b);
    }
    assert_eq!(last, EchoResult::Echoed);
    assert!(!e.active());
    // Every single changed byte is a collision at that byte.
    for i in 0..f.len() {
        let mut e = EchoCheck::new();
        e.start(&f);
        for (j, &b) in f.iter().enumerate() {
            let got = e.push(if j == i { b ^ 0x01 } else { b });
            if j < i {
                assert_eq!(got, EchoResult::Pending);
            }
            if j == i {
                assert_eq!(got, EchoResult::Collision);
                break;
            }
        }
    }
    let mut e = EchoCheck::new();
    e.start(&f);
    e.push(0xFE);
    assert_eq!(e.push(JAM), EchoResult::Collision);
}

/// Two controllers start at once on a one-wire bus (wired-AND of the
/// bytes, as an open-collector line gives): both see a collision.
#[test]
fn bus_collision_between_two_senders() {
    let a = enc(&Frame::new(RIG, 0xE0, 0x03, &[]).unwrap());
    let b = enc(&Frame::new(RIG, 0xE1, 0x03, &[]).unwrap());
    let (mut ea, mut eb) = (EchoCheck::new(), EchoCheck::new());
    ea.start(&a);
    eb.start(&b);
    let mut ra = EchoResult::Pending;
    let mut rb = EchoResult::Pending;
    for (x, y) in a.iter().zip(b.iter()) {
        let bus = x & y;
        if ra == EchoResult::Pending {
            ra = ea.push(bus);
        }
        if rb == EchoResult::Pending {
            rb = eb.push(bus);
        }
    }
    // The bus carried E0 & E1 = E0, so B saw its byte changed; A's frame
    // came back whole only because its byte won.
    assert_eq!(rb, EchoResult::Collision);
    assert_eq!(ra, EchoResult::Echoed);
}

// ---- memory records ----

#[test]
fn mem_record_layout_and_round_trip() {
    let mut m = MemRec::simple(0, 12, 146_520_000, Mode::Fm);
    m.set_name(b"CALLING\x01");
    m.offset = [0x00, 0x60, 0x00];
    m.ur = *b"CQCQCQ  ";
    let mut b = [0u8; RECORD_LEN];
    m.encode(&mut b).unwrap();
    assert_eq!(&b[0..4], &[0x00, 0x00, 0x00, 0x12]);
    assert_eq!(&b[5..10], &[0x00, 0x00, 0x52, 0x46, 0x01]);
    assert_eq!(&b[10..13], &[0x05, 0x01, 0x00]);
    assert_eq!(&b[25..28], &[0x00, 0x60, 0x00]);
    assert_eq!(&b[28..36], b"CQCQCQ  ");
    assert_eq!(&b[52..68], b"CALLING         ");
    let d = MemRec::decode(&b).unwrap();
    assert_eq!(d, m);
    // Malformed: bad length, bad BCD, unknown mode, unprintable name.
    assert!(MemRec::decode(&b[..67]).is_none());
    let mut bad = b;
    bad[6] = 0xAA;
    assert!(MemRec::decode(&bad).is_none());
    let mut bad = b;
    bad[10] = 0x09;
    assert!(MemRec::decode(&bad).is_none());
    let mut bad = b;
    bad[60] = 0x07;
    assert!(MemRec::decode(&bad).is_none());
}

// ---- responder ----

#[test]
fn read_frequency_matches_reference_example() {
    let (mut st, mut m) = (Station::new(RIG), RadioModel::new());
    let r = ask(&mut st, &mut m, 0x03, &[]);
    assert_eq!(
        r,
        vec![0xFE, 0xFE, PC, RIG, 0x03, 0x00, 0x40, 0x07, 0x14, 0x00, 0xFD]
    );
}

#[test]
fn set_and_read_frequency_and_mode() {
    let (mut st, mut m) = (Station::new(RIG), RadioModel::new());
    assert_eq!(
        ask(&mut st, &mut m, 0x05, &freq_to_bcd(7_074_000).unwrap()),
        OKF
    );
    assert_eq!(m.freq(Vfo::Selected), Some(7_074_000));
    // Outside the receive ranges: NG, unchanged.
    assert_eq!(
        ask(&mut st, &mut m, 0x05, &freq_to_bcd(300_000_000).unwrap()),
        NGF
    );
    assert_eq!(m.freq(Vfo::Selected), Some(7_074_000));
    // Bad BCD: NG.
    assert_eq!(ask(&mut st, &mut m, 0x05, &[0x0A, 0, 0, 0, 0]), NGF);
    assert_eq!(ask(&mut st, &mut m, 0x06, &[0x03, 0x02]), OKF);
    assert_eq!(
        ask(&mut st, &mut m, 0x04, &[]),
        vec![0xFE, 0xFE, PC, RIG, 0x04, 0x03, 0x02, 0xFD]
    );
    assert_eq!(ask(&mut st, &mut m, 0x06, &[0x17]), OKF);
    assert_eq!(m.mode(Vfo::Selected).unwrap().0, Mode::Dv);
    // Unknown mode, bad filter.
    assert_eq!(ask(&mut st, &mut m, 0x06, &[0x09]), NGF);
    assert_eq!(ask(&mut st, &mut m, 0x06, &[0x01, 0x04]), NGF);
}

#[test]
fn id_vfo_data_mode_power_and_meter() {
    let (mut st, mut m) = (Station::new(RIG), RadioModel::new());
    assert_eq!(
        ask(&mut st, &mut m, 0x19, &[0x00]),
        vec![0xFE, 0xFE, PC, RIG, 0x19, 0x00, RIG, 0xFD]
    );
    // Unselected VFO.
    let r = ask(&mut st, &mut m, 0x25, &[0x01]);
    assert_eq!(r[4..11], [0x25, 0x01, 0x00, 0x40, 0x07, 0x07, 0x00]);
    let mut p = vec![0x01];
    p.extend(freq_to_bcd(10_136_000).unwrap());
    assert_eq!(ask(&mut st, &mut m, 0x25, &p), OKF);
    assert_eq!(m.freq(Vfo::Unselected), Some(10_136_000));
    assert_eq!(m.freq(Vfo::Selected), Some(14_074_000));
    assert_eq!(
        ask(&mut st, &mut m, 0x26, &[0x00]),
        vec![0xFE, 0xFE, PC, RIG, 0x26, 0x00, 0x01, 0x01, 0x01, 0xFD]
    );
    assert_eq!(ask(&mut st, &mut m, 0x26, &[0x01, 0x03, 0x00, 0x03]), OKF);
    assert_eq!(m.mode(Vfo::Unselected), Some((Mode::Cw, false, 3)));
    // Data mode on CW is refused by the radio.
    assert_eq!(ask(&mut st, &mut m, 0x26, &[0x01, 0x03, 0x01, 0x03]), NGF);
    // 1A 06.
    assert_eq!(
        ask(&mut st, &mut m, 0x1A, &[0x06]),
        vec![0xFE, 0xFE, PC, RIG, 0x1A, 0x06, 0x01, 0x01, 0xFD]
    );
    assert_eq!(ask(&mut st, &mut m, 0x1A, &[0x06, 0x00, 0x00]), OKF);
    assert!(!m.mode(Vfo::Selected).unwrap().1);
    assert_eq!(
        ask(&mut st, &mut m, 0x1A, &[0x06]),
        vec![0xFE, 0xFE, PC, RIG, 0x1A, 0x06, 0x00, 0x00, 0xFD]
    );
    assert_eq!(ask(&mut st, &mut m, 0x1A, &[0x06, 0x00, 0x02]), NGF);
    // S-meter.
    assert_eq!(
        ask(&mut st, &mut m, 0x15, &[0x02]),
        vec![0xFE, 0xFE, PC, RIG, 0x15, 0x02, 0x01, 0x20, 0xFD]
    );
}

#[test]
fn rf_power_writes_are_clamped_to_the_cap() {
    let (mut st, mut m) = (Station::new(RIG), RadioModel::new());
    let cap = m.protected.power_cap;
    for level in [0u16, 1, 2, 3, 50, 128, 254, 255] {
        assert_eq!(
            ask(
                &mut st,
                &mut m,
                0x14,
                &[
                    0x0A,
                    (u16_to_bcd2(level).unwrap())[0],
                    (u16_to_bcd2(level).unwrap())[1]
                ]
            ),
            OKF
        );
        assert_eq!(m.rf_power, level.min(cap), "level {level}");
        assert!(m.rf_power <= cap);
        assert_eq!(m.protected.power_cap, cap);
        let r = ask(&mut st, &mut m, 0x14, &[0x0A]);
        assert_eq!(bcd2_to_u16(&r[6..8]), Some(level.min(cap)));
    }
    // Over 0255 is malformed.
    assert_eq!(ask(&mut st, &mut m, 0x14, &[0x0A, 0x02, 0x56]), NGF);
}

#[test]
fn memory_write_read_clear() {
    let (mut st, mut m) = (Station::new(RIG), RadioModel::new());
    // Blank read.
    assert_eq!(
        ask(&mut st, &mut m, 0x1A, &[0x00, 0x00, 0x00, 0x00, 0x05]),
        vec![0xFE, 0xFE, PC, RIG, 0x1A, 0x00, 0x00, 0x00, 0x00, 0x05, 0xFF, 0xFD]
    );
    let mut rec = MemRec::simple(1, 99, 446_000_000, Mode::Fm);
    rec.set_name(b"SIMPLEX");
    let mut body = [0u8; RECORD_LEN];
    rec.encode(&mut body).unwrap();
    let mut p = vec![0x00];
    p.extend_from_slice(&body);
    assert_eq!(ask(&mut st, &mut m, 0x1A, &p), OKF);
    let r = ask(&mut st, &mut m, 0x1A, &[0x00, 0x00, 0x01, 0x00, 0x99]);
    assert_eq!(r.len(), 5 + 1 + RECORD_LEN + 1);
    assert_eq!(&r[6..6 + RECORD_LEN], &body[..]);
    assert_eq!(MemRec::decode(&r[6..6 + RECORD_LEN]), Some(rec));
    // Clear.
    assert_eq!(
        ask(&mut st, &mut m, 0x1A, &[0x00, 0x00, 0x01, 0x00, 0x99, 0xFF]),
        OKF
    );
    assert_eq!(
        ask(&mut st, &mut m, 0x1A, &[0x00, 0x00, 0x01, 0x00, 0x99])[10],
        0xFF
    );
    // No such group.
    assert_eq!(
        ask(&mut st, &mut m, 0x1A, &[0x00, 0x00, 0x50, 0x00, 0x01]),
        NGF
    );
    // A record whose frequency the radio cannot receive.
    let bad = MemRec::simple(0, 1, 250_000_000, Mode::Fm);
    bad.encode(&mut body).unwrap();
    let mut p = vec![0x00];
    p.extend_from_slice(&body);
    assert_eq!(ask(&mut st, &mut m, 0x1A, &p), NGF);
    assert!(m.mem[0][1].is_none());
}

#[test]
fn ptt_reads_but_never_sets() {
    let (mut st, mut m) = (Station::new(RIG), RadioModel::new());
    assert_eq!(
        ask(&mut st, &mut m, 0x1C, &[0x00]),
        vec![0xFE, 0xFE, PC, RIG, 0x1C, 0x00, 0x00, 0xFD]
    );
    assert_eq!(ask(&mut st, &mut m, 0x1C, &[0x00, 0x01]), NGF);
    assert!(!m.transmitting);
    m.transmitting = true;
    assert_eq!(
        ask(&mut st, &mut m, 0x1C, &[0x00]),
        vec![0xFE, 0xFE, PC, RIG, 0x1C, 0x00, 0x01, 0xFD]
    );
    assert_eq!(ask(&mut st, &mut m, 0x1C, &[0x00, 0x00]), NGF);
    assert!(
        m.transmitting,
        "a CI-V 'RX' must not unkey either: the radio owns PTT"
    );
    assert_eq!(st.responder.counts.refused, 2);
}

#[test]
fn refused_commands() {
    let cases: &[(u8, &[u8], Refused)] = &[
        (0x1C, &[0x00, 0x01], Refused::Ptt),
        (0x1C, &[0x01, 0x02], Refused::Tuner),
        (0x1C, &[0x01, 0x01], Refused::Tuner),
        (0x17, b"CQ CQ", Refused::CwSend),
        (0x28, &[0x00, 0x01], Refused::VoiceSend),
        (0x16, &[0x46, 0x01], Refused::Vox),
        (0x24, &[0x00, 0x01], Refused::TxPowerSetting),
        (
            0x1E,
            &[0x03, 0x01, 0, 0, 0, 0x14, 0, 0x2D, 0, 0, 0, 0x15, 0],
            Refused::BandEdges,
        ),
        (0x1E, &[0x03, 0x01], Refused::BandEdges),
        (0x1A, &[0x05, 0x03, 0x65, 0x01], Refused::SettingWrite),
        (0x22, &[0x00, 0x41], Refused::DvSend),
    ];
    for (cmd, p, why) in cases {
        let f = Frame::new(RIG, PC, *cmd, p).unwrap();
        assert_eq!(decode(&f), Command::Refused(*why), "{cmd:02X} {p:02X?}");
        let (mut st, mut m) = (Station::new(RIG), RadioModel::new());
        let before = m.clone();
        assert_eq!(ask(&mut st, &mut m, *cmd, p), NGF);
        assert_eq!(m.protected, before.protected);
        assert!(!m.transmitting);
    }
}

/// Every possible setting write (1A 05, all 10000 BCD codes, several
/// values) is refused and changes nothing.
#[test]
fn every_setting_write_is_refused() {
    let (mut st, mut m) = (Station::new(RIG), RadioModel::new());
    let before = m.clone();
    for code in 0..=9999u16 {
        let c = u16_to_bcd2(code).unwrap();
        for v in [&[0x00u8][..], &[0x01], &[0x02, 0x55], &[0x99, 0x99, 0x99]] {
            let mut p = vec![0x05, c[0], c[1]];
            p.extend_from_slice(v);
            assert_eq!(ask(&mut st, &mut m, 0x1A, &p), NGF);
        }
    }
    assert_eq!(m.protected, before.protected);
    assert_eq!(m.rf_power, before.rf_power);
    assert_eq!(st.responder.counts.refused, 40_000);
}

/// Every command byte with every first sub byte and a data byte: the
/// protected settings never change and the radio never transmits.
#[test]
fn no_frame_changes_the_protected_settings_exhaustive_two_bytes() {
    let (mut st, mut m) = (Station::new(RIG), RadioModel::new());
    let before = m.protected;
    for cmd in 0u8..0xFA {
        for sub in 0u8..0xFC {
            for data in [
                None,
                Some(0x00u8),
                Some(0x01),
                Some(0x02),
                Some(0x55),
                Some(0xFF),
            ] {
                let mut p = vec![sub];
                p.extend(data);
                ask(&mut st, &mut m, cmd, &p);
                assert_eq!(m.protected, before);
                assert!(!m.transmitting);
                assert!(m.rf_power <= before.power_cap);
            }
        }
    }
}

#[test]
fn no_frame_changes_the_protected_settings_random() {
    let (mut st, mut m) = (Station::new(RIG), RadioModel::new());
    let before = m.protected;
    let mut r = Lcg(7);
    let common = [
        0x03u8, 0x04, 0x05, 0x06, 0x14, 0x15, 0x16, 0x17, 0x19, 0x1A, 0x1C, 0x1E, 0x22, 0x24, 0x25,
        0x26, 0x28,
    ];
    for i in 0..300_000 {
        let cmd = if i % 2 == 0 {
            common[(r.next() as usize) % common.len()]
        } else {
            r.byte() % 0xFA
        };
        let len = (r.next() as usize) % (MAX_PAYLOAD + 1);
        let p: Vec<u8> = (0..len).map(|_| r.byte() % 0xFC).collect();
        ask(&mut st, &mut m, cmd, &p);
        assert_eq!(m.protected, before);
        assert!(!m.transmitting);
        assert!(m.rf_power <= before.power_cap);
    }
    // Raw random bytes too (framing included).
    let raw: Vec<u8> = (0..2_000_000).map(|_| r.byte()).collect();
    st.push(&raw, &mut m);
    assert_eq!(m.protected, before);
    assert!(!m.transmitting);
}

#[test]
fn frames_not_for_us_and_our_echo_are_ignored() {
    let (mut st, mut m) = (Station::new(RIG), RadioModel::new());
    for f in [
        Frame::new(0x94, PC, 0x03, &[]).unwrap(), // another radio
        Frame::new(RIG, RIG, 0x03, &[]).unwrap(), // our own echo
        Frame::new(BROADCAST, 0x94, 0x00, &freq_to_bcd(7_000_000).unwrap()).unwrap(), // transceive
        Frame::new(RIG, BROADCAST, 0x05, &freq_to_bcd(7_000_000).unwrap()).unwrap(),
    ] {
        st.push(&enc(&f), &mut m);
    }
    assert_eq!(st.pending(), 0);
    assert_eq!(m.freq(Vfo::Selected), Some(14_074_000));
    assert_eq!(st.responder.counts.ignored, 4);
    assert_eq!(st.responder.counts.frames, 0);
}

#[test]
fn unknown_commands_get_ng() {
    let (mut st, mut m) = (Station::new(RIG), RadioModel::new());
    for (cmd, p) in [
        (0x07u8, &[0xD0u8][..]),
        (0x18, &[0x00]),
        (0x02, &[]),
        (0x1A, &[0x05, 0x03, 0x65]),
        (0x00, &[0, 0, 0, 0, 0]),
    ] {
        assert_eq!(ask(&mut st, &mut m, cmd, p), NGF, "{cmd:02X}");
    }
    assert_eq!(st.responder.counts.unsupported, 5);
}

#[test]
fn streaming_in_any_chunks_gives_the_same_replies() {
    let mut r = Lcg(9);
    let reqs: Vec<Frame> = vec![
        Frame::new(RIG, PC, 0x03, &[]).unwrap(),
        Frame::new(RIG, PC, 0x04, &[]).unwrap(),
        Frame::new(RIG, PC, 0x05, &freq_to_bcd(50_313_000).unwrap()).unwrap(),
        Frame::new(RIG, PC, 0x1C, &[0x00]).unwrap(),
        Frame::new(RIG, PC, 0x1C, &[0x00, 0x01]).unwrap(),
        Frame::new(RIG, PC, 0x03, &[]).unwrap(),
    ];
    let bytes: Vec<u8> = reqs.iter().flat_map(enc).collect();
    let (mut st, mut m) = (Station::new(RIG), RadioModel::new());
    st.push(&bytes, &mut m);
    let mut want = vec![0u8; 1024];
    let n = st.read(&mut want);
    want.truncate(n);
    for _ in 0..200 {
        let (mut st, mut m) = (Station::new(RIG), RadioModel::new());
        let mut i = 0;
        let mut got = Vec::new();
        while i < bytes.len() {
            let k = 1 + (r.next() as usize) % 7;
            let j = (i + k).min(bytes.len());
            st.push(&bytes[i..j], &mut m);
            let mut o = [0u8; 3];
            let n = st.read(&mut o);
            got.extend_from_slice(&o[..n]);
            i = j;
        }
        let mut o = [0u8; 1024];
        let n = st.read(&mut o);
        got.extend_from_slice(&o[..n]);
        assert_eq!(got, want);
    }
}

#[test]
fn full_output_queue_drops_whole_frames() {
    let (mut st, mut m) = (Station::new(RIG), RadioModel::new());
    let req = enc(&Frame::new(RIG, PC, 0x03, &[]).unwrap());
    for _ in 0..100 {
        st.push(&req, &mut m);
    }
    // 11-byte replies in a 512-byte queue: 46 fit.
    assert_eq!(st.pending(), 46 * 11);
    assert_eq!(st.dropped, 54);
    let mut out = vec![0u8; 600];
    let n = st.read(&mut out);
    let evs = parse_all(&out[..n]);
    assert_eq!(evs.len(), 46);
    assert!(evs
        .iter()
        .all(|e| matches!(e, Event::Frame(f) if f.cmd == 0x03)));
}

#[test]
fn transceive_frames() {
    let r = Responder::new(RIG);
    assert_eq!(
        enc(&r.transceive_freq(7_074_000).unwrap()),
        vec![0xFE, 0xFE, 0x00, RIG, 0x00, 0x00, 0x40, 0x07, 0x07, 0x00, 0xFD]
    );
    assert_eq!(
        enc(&r.transceive_mode(Mode::Usb, 1).unwrap()),
        vec![0xFE, 0xFE, 0x00, RIG, 0x01, 0x01, 0x01, 0xFD]
    );
}

/// Each table row decodes as its access says for a sample request.
#[test]
fn table_rows_decode_as_listed() {
    for e in TABLE {
        let mut p = e.sub.to_vec();
        let sample: Vec<u8> = match (e.cmd, e.sub, e.access) {
            (_, _, Access::Refused) => vec![0x01, 0x01, 0x01, 0x01],
            (0x03 | 0x04, _, _) => vec![],
            (0x05, _, _) => freq_to_bcd(7_000_000).unwrap().to_vec(),
            (0x06, _, _) => vec![0x01],
            (0x14 | 0x15, _, _) | (0x19, _, _) | (0x1C, _, _) => vec![],
            (0x1A, [0x00], _) => vec![0x00, 0x00, 0x00, 0x01],
            (0x1A, [0x06], _) => vec![],
            (0x25 | 0x26, _, _) => vec![0x00],
            (0x07, _, _) => vec![0xB0],
            (0x0F, _, _) => vec![],
            _ => panic!("no sample for {:02X}", e.cmd),
        };
        p.extend(sample);
        let c = decode(&Frame::new(RIG, PC, e.cmd, &p).unwrap());
        match e.access {
            Access::Refused => assert!(matches!(c, Command::Refused(_)), "{:02X} {:?}", e.cmd, c),
            _ => assert!(
                !matches!(c, Command::Refused(_) | Command::Unsupported),
                "{:02X} {:?}",
                e.cmd,
                c
            ),
        }
    }
}

#[test]
fn station_is_small() {
    let n = core::mem::size_of::<Station>();
    println!("Station: {n} bytes");
    assert!(n < 1024, "{n}");
}

#[test]
fn vfo_select_exchange_and_split() {
    let (mut st, mut m) = (Station::new(RIG), RadioModel::new());
    // A is 14.074, B 7.074; select B.
    assert_eq!(ask(&mut st, &mut m, 0x07, &[0x01]), OKF);
    assert_eq!(m.freq(Vfo::Selected), Some(7_074_000));
    assert_eq!(m.freq(Vfo::Unselected), Some(14_074_000));
    // 03 now reads B.
    let r = ask(&mut st, &mut m, 0x03, &[]);
    assert_eq!(bcd_to_freq(&r[5..10]), Some(7_074_000));
    // Exchange, then A = B.
    assert_eq!(ask(&mut st, &mut m, 0x07, &[0xB0]), OKF);
    assert_eq!(m.freq(Vfo::Selected), Some(14_074_000));
    assert_eq!(ask(&mut st, &mut m, 0x07, &[0xA0]), OKF);
    assert_eq!(m.freq(Vfo::Unselected), Some(14_074_000));
    assert_eq!(ask(&mut st, &mut m, 0x07, &[0x00]), OKF);
    assert_eq!(m.active, 0);
    // Split read, set, read.
    assert_eq!(
        ask(&mut st, &mut m, 0x0F, &[]),
        vec![0xFE, 0xFE, PC, RIG, 0x0F, 0x00, 0xFD]
    );
    assert_eq!(ask(&mut st, &mut m, 0x0F, &[0x01]), OKF);
    assert!(m.split);
    assert_eq!(
        ask(&mut st, &mut m, 0x0F, &[]),
        vec![0xFE, 0xFE, PC, RIG, 0x0F, 0x01, 0xFD]
    );
    // Duplex codes are not handled.
    assert_eq!(ask(&mut st, &mut m, 0x0F, &[0x11]), NGF);
    // A radio without VFO or split support answers NG (trait defaults).
    struct Bare(RadioModel);
    impl Radio for Bare {
        fn freq(&self, v: Vfo) -> Option<u64> {
            self.0.freq(v)
        }
        fn set_freq(&mut self, v: Vfo, hz: u64) -> bool {
            self.0.set_freq(v, hz)
        }
        fn mode(&self, v: Vfo) -> Option<(Mode, bool, u8)> {
            self.0.mode(v)
        }
        fn set_mode(&mut self, v: Vfo, m: Mode, d: Option<bool>, f: Option<u8>) -> bool {
            self.0.set_mode(v, m, d, f)
        }
        fn transmitting(&self) -> Option<bool> {
            self.0.transmitting()
        }
        fn rf_power(&self) -> Option<u16> {
            self.0.rf_power()
        }
        fn set_rf_power(&mut self, l: u16) -> bool {
            self.0.set_rf_power(l)
        }
        fn s_meter(&self) -> Option<u16> {
            self.0.s_meter()
        }
        fn mem_read(&self, g: u16, c: u16) -> civ::responder::MemRead {
            self.0.mem_read(g, c)
        }
        fn mem_write(&mut self, r: &MemRec) -> bool {
            self.0.mem_write(r)
        }
        fn mem_clear(&mut self, g: u16, c: u16) -> bool {
            self.0.mem_clear(g, c)
        }
    }
    let mut b = Bare(RadioModel::new());
    let mut st = Station::new(RIG);
    for (cmd, p) in [(0x07u8, &[0x01u8][..]), (0x0F, &[]), (0x0F, &[0x01])] {
        st.push(&enc(&Frame::new(RIG, PC, cmd, p).unwrap()), &mut b);
        let mut out = [0u8; 64];
        let n = st.read(&mut out);
        assert_eq!(&out[..n], &NGF[..]);
    }
    // Split and VFO changes never touch the protected settings.
    assert_eq!(m.protected, RadioModel::new().protected);
}
