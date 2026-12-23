//! Host tests for the SNTP v4 packet builder and parser: a request's
//! bytes, a hand-built reply parsed field by field, the delay/offset
//! arithmetic against a worked example, kiss-of-death handling, the on-wire
//! validity checks, a short or junk packet refused, the GPS sanity check and
//! the 2036 era rollover.

use sntp::{
    build_request, check, delay, gps_skew_secs, offset, parse, plausible_against_gps, request,
    timing, Duration, Error, Kiss, Leap, Mode, Reject, Short, Timestamp, ERA1_UNIX_BASE,
    PACKET_LEN, REQUEST_FIRST_BYTE, UNIX_TO_NTP, VERSION,
};

// Exact quarter-second fractions (powers of two) so the arithmetic is exact.
const Q0: u32 = 0;
const Q25: u32 = 1_073_741_824; // 0.25 s * 2^32
const Q50: u32 = 2_147_483_648; // 0.50 s
const Q75: u32 = 3_221_225_472; // 0.75 s

/// Assemble a server reply from fields, big-endian, as the wire format.
#[allow(clippy::too_many_arguments)]
fn reply_bytes(
    b0: u8,
    stratum: u8,
    poll: i8,
    precision: i8,
    root_delay: u32,
    root_disp: u32,
    ref_id: [u8; 4],
    reference: Timestamp,
    originate: Timestamp,
    receive: Timestamp,
    transmit: Timestamp,
) -> [u8; PACKET_LEN] {
    let mut b = [0u8; PACKET_LEN];
    b[0] = b0;
    b[1] = stratum;
    b[2] = poll as u8;
    b[3] = precision as u8;
    b[4..8].copy_from_slice(&root_delay.to_be_bytes());
    b[8..12].copy_from_slice(&root_disp.to_be_bytes());
    b[12..16].copy_from_slice(&ref_id);
    b[16..24].copy_from_slice(&reference.0.to_be_bytes());
    b[24..32].copy_from_slice(&originate.0.to_be_bytes());
    b[32..40].copy_from_slice(&receive.0.to_be_bytes());
    b[40..48].copy_from_slice(&transmit.0.to_be_bytes());
    b
}

// First byte: leap (top 2 bits), version (next 3), mode (low 3).
fn b0(leap: u8, ver: u8, mode: u8) -> u8 {
    (leap << 6) | (ver << 3) | mode
}

#[test]
fn request_first_byte_is_client_v4() {
    assert_eq!(REQUEST_FIRST_BYTE, 0x23); // 0 00 100 011 = v4, client
    assert_eq!(VERSION, 4);
}

#[test]
fn build_request_lays_out_the_bytes() {
    let t1 = Timestamp::from_parts(1000, Q25);
    let pkt = request(t1);
    assert_eq!(pkt.len(), PACKET_LEN);
    assert_eq!(pkt[0], REQUEST_FIRST_BYTE);
    // Bytes 1..40 are zero in a plain request.
    assert!(pkt[1..40].iter().all(|&x| x == 0));
    // Transmit timestamp in the last eight bytes.
    assert_eq!(&pkt[40..48], &t1.0.to_be_bytes());

    // Into a caller buffer.
    let mut buf = [0xFFu8; PACKET_LEN];
    assert_eq!(build_request(&mut buf, t1), Some(PACKET_LEN));
    assert_eq!(buf, pkt);

    // A short buffer is refused, not written past.
    let mut tiny = [0u8; 10];
    assert_eq!(build_request(&mut tiny, t1), None);
}

#[test]
fn request_round_trips_through_parse() {
    let t1 = Timestamp::from_parts(0x1234_5678, 0x9ABC_DEF0);
    let r = parse(&request(t1)).unwrap();
    assert_eq!(r.mode, Mode::Client);
    assert_eq!(r.version, 4);
    assert_eq!(r.leap, Leap::NoWarning);
    assert_eq!(r.transmit, t1);
    assert_eq!(r.stratum, 0);
}

#[test]
fn parse_reads_every_field() {
    let reference = Timestamp::from_parts(3_900_000_000, Q25);
    let originate = Timestamp::from_parts(3_900_000_100, Q50);
    let receive = Timestamp::from_parts(3_900_000_101, Q75);
    let transmit = Timestamp::from_parts(3_900_000_101, Q75 + 1);
    let bytes = reply_bytes(
        b0(0, 4, Mode::Server as u8),
        2,
        6,
        -20,
        0x0001_0000, // root delay 1.0 s
        0x0000_8000, // root dispersion 0.5 s
        [10, 0, 0, 1],
        reference,
        originate,
        receive,
        transmit,
    );
    let r = parse(&bytes).unwrap();
    assert_eq!(r.leap, Leap::NoWarning);
    assert_eq!(r.version, 4);
    assert_eq!(r.mode, Mode::Server);
    assert_eq!(r.stratum, 2);
    assert_eq!(r.poll, 6);
    assert_eq!(r.precision, -20);
    assert_eq!(r.root_delay, Short(0x0001_0000));
    assert_eq!(r.root_delay.as_micros(), 1_000_000);
    assert_eq!(r.root_dispersion.as_micros(), 500_000);
    assert_eq!(r.ref_id, [10, 0, 0, 1]);
    assert_eq!(r.reference, reference);
    assert_eq!(r.originate, originate);
    assert_eq!(r.receive, receive);
    assert_eq!(r.transmit, transmit);
    assert!(!r.is_kod());
    assert_eq!(r.kiss(), None);
}

#[test]
fn leap_and_mode_bits() {
    for (bits, leap) in [
        (0u8, Leap::NoWarning),
        (1, Leap::AddSecond),
        (2, Leap::SubSecond),
        (3, Leap::Unsynchronised),
    ] {
        assert_eq!(Leap::from_bits(bits), leap);
        assert_eq!(leap.bits(), bits);
    }
    assert_eq!(Mode::from_bits(0), Mode::Reserved);
    assert_eq!(Mode::from_bits(3), Mode::Client);
    assert_eq!(Mode::from_bits(4), Mode::Server);
    assert_eq!(Mode::from_bits(5), Mode::Broadcast);
    assert_eq!(Mode::from_bits(7), Mode::Private);
}

// Worked example (RFC 4330 section 5 / RFC 5905 section 8), computed by hand:
//   T1 = 100.00 s  (client send)
//   T2 = 150.25 s  (server receive)
//   T3 = 150.50 s  (server transmit)
//   T4 = 100.75 s  (client receive)
//   delay  = (T4 - T1) - (T3 - T2) = 0.75 - 0.25 = 0.50 s
//   offset = ((T2 - T1) + (T3 - T4)) / 2 = (50.25 + 49.75) / 2 = 50.00 s
#[test]
fn delay_and_offset_worked_example() {
    let t1 = Timestamp::from_parts(100, Q0);
    let t2 = Timestamp::from_parts(150, Q25);
    let t3 = Timestamp::from_parts(150, Q50);
    let t4 = Timestamp::from_parts(100, Q75);

    let d = delay(t1, t2, t3, t4);
    let o = offset(t1, t2, t3, t4);
    assert_eq!(d, Duration(Q50 as i64)); // 0.5 s in 2^-32 units
    assert_eq!(d.as_millis(), 500);
    assert_eq!(d.as_micros(), 500_000);
    assert_eq!(d.as_seconds(), 0);

    assert_eq!(o.as_seconds(), 50);
    assert_eq!(o.as_millis(), 50_000);
    assert_eq!(o.as_micros(), 50_000_000);

    assert_eq!(timing(t1, t2, t3, t4), (d, o));
}

#[test]
fn offset_is_signed_when_client_is_ahead() {
    // Mirror of the worked example: client ahead of the server by 50 s.
    let t1 = Timestamp::from_parts(150, Q0);
    let t2 = Timestamp::from_parts(100, Q25);
    let t3 = Timestamp::from_parts(100, Q50);
    let t4 = Timestamp::from_parts(150, Q75);
    let o = offset(t1, t2, t3, t4);
    assert_eq!(o.as_seconds(), -50);
    // Delay is the same regardless of which clock is ahead.
    assert_eq!(delay(t1, t2, t3, t4).as_millis(), 500);
}

#[test]
fn delay_survives_an_era_boundary_between_timestamps() {
    // T1 just before the era-0 wrap, T4 just after (seconds field wrapped
    // through zero). Wrapping subtraction still gives the true 0.5 s delay.
    let t1 = Timestamp::from_parts(u32::MAX, Q0); // 1 s before wrap
    let t2 = Timestamp::from_parts(0, Q25); // 0.25 s after wrap (+1.25 s)
    let t3 = Timestamp::from_parts(0, Q50);
    let t4 = Timestamp::from_parts(0, Q75); // +1.75 s after T1
                                            // (T4-T1)=1.75, (T3-T2)=0.25, delay=1.50
    assert_eq!(delay(t1, t2, t3, t4).as_millis(), 1500);
    // offset = ((1.25)+(-0.25))/2 = 0.50
    assert_eq!(offset(t1, t2, t3, t4).as_millis(), 500);
}

#[test]
fn kiss_of_death_codes() {
    assert_eq!(Kiss::from_ref_id(*b"DENY"), Kiss::Deny);
    assert_eq!(Kiss::from_ref_id(*b"RSTR"), Kiss::Restrict);
    assert_eq!(Kiss::from_ref_id(*b"RATE"), Kiss::Rate);
    assert_eq!(Kiss::from_ref_id(*b"XXXX"), Kiss::Other(*b"XXXX"));
    assert!(Kiss::Deny.must_stop());
    assert!(Kiss::Restrict.must_stop());
    assert!(!Kiss::Rate.must_stop());
    assert!(!Kiss::Other(*b"ACST").must_stop());
    assert_eq!(Kiss::Deny.code(), *b"DENY");
    assert_eq!(Kiss::Other(*b"ACST").code(), *b"ACST");

    // A stratum-0 reply carries the code in the reference identifier.
    let bytes = reply_bytes(
        b0(0, 4, Mode::Server as u8),
        0,
        0,
        0,
        0,
        0,
        *b"RATE",
        Timestamp::ZERO,
        Timestamp::from_parts(10, 0),
        Timestamp::ZERO,
        Timestamp::ZERO,
    );
    let r = parse(&bytes).unwrap();
    assert!(r.is_kod());
    assert_eq!(r.kiss(), Some(Kiss::Rate));
}

#[test]
fn check_accepts_a_good_reply_and_names_each_fault() {
    let sent = Timestamp::from_parts(3_900_000_000, Q25);
    let good = |edit: &mut dyn FnMut(&mut [u8; PACKET_LEN])| {
        let mut b = reply_bytes(
            b0(0, 4, Mode::Server as u8),
            2,
            6,
            -20,
            0,
            0,
            [10, 0, 0, 1],
            Timestamp::from_parts(3_899_999_000, 0),
            sent, // originate echoes our send
            Timestamp::from_parts(3_900_000_001, Q25),
            Timestamp::from_parts(3_900_000_001, Q50),
        );
        edit(&mut b);
        b
    };

    // Valid.
    let ok = parse(&good(&mut |_| {})).unwrap();
    assert_eq!(check(&ok, sent), Ok(()));

    // Wrong mode.
    let m = parse(&good(&mut |b| b[0] = b0(0, 4, Mode::Client as u8))).unwrap();
    assert_eq!(check(&m, sent), Err(Reject::BadMode));

    // Unsupported version.
    let v = parse(&good(&mut |b| b[0] = b0(0, 2, Mode::Server as u8))).unwrap();
    assert_eq!(check(&v, sent), Err(Reject::BadVersion));

    // Originate does not echo our transmit time -> bogus.
    let bogus = parse(&good(&mut |b| {
        b[24..32].copy_from_slice(&0u64.to_be_bytes())
    }))
    .unwrap();
    assert_eq!(check(&bogus, sent), Err(Reject::Bogus));

    // Zero transmit timestamp.
    let z = parse(&good(&mut |b| {
        b[40..48].copy_from_slice(&0u64.to_be_bytes())
    }))
    .unwrap();
    assert_eq!(check(&z, sent), Err(Reject::ZeroTransmit));

    // Stratum 0 -> kiss of death with its code.
    let kod = parse(&good(&mut |b| {
        b[1] = 0;
        b[12..16].copy_from_slice(b"DENY");
    }))
    .unwrap();
    assert_eq!(check(&kod, sent), Err(Reject::KissOfDeath(Kiss::Deny)));

    // Stratum 16 -> unsynchronised.
    let u16s = parse(&good(&mut |b| b[1] = 16)).unwrap();
    assert_eq!(check(&u16s, sent), Err(Reject::Unsynchronised));

    // Reserved stratum.
    let res = parse(&good(&mut |b| b[1] = 100)).unwrap();
    assert_eq!(check(&res, sent), Err(Reject::ReservedStratum));

    // Leap says the clock is not synchronised.
    let leap = parse(&good(&mut |b| b[0] = b0(3, 4, Mode::Server as u8))).unwrap();
    assert_eq!(check(&leap, sent), Err(Reject::Unsynchronised));
}

#[test]
fn short_and_junk_packets_are_refused() {
    assert_eq!(parse(&[0u8; PACKET_LEN - 1]), Err(Error::Short));
    assert_eq!(parse(&[]), Err(Error::Short));
    assert_eq!(parse(&[0u8; 10]), Err(Error::Short));
    // Exactly 48 bytes of zero parse (it is a stratum-0, mode-0, v0 packet);
    // check then refuses it, never panics.
    let r = parse(&[0u8; PACKET_LEN]).unwrap();
    assert!(r.is_kod());
    assert!(check(&r, Timestamp::ZERO).is_err());
    // Extra trailing bytes (an authenticator) are ignored, not an error.
    let mut long = [0u8; 64];
    long[..PACKET_LEN].copy_from_slice(&request(Timestamp::from_parts(5, 5)));
    assert_eq!(parse(&long).unwrap().transmit, Timestamp::from_parts(5, 5));
}

#[test]
fn fraction_helpers() {
    assert_eq!(Timestamp::from_parts(0, Q50).fraction_millis(), 500);
    assert_eq!(Timestamp::from_parts(0, Q25).fraction_millis(), 250);
    assert_eq!(Timestamp::from_parts(0, 0).fraction_millis(), 0);
    assert_eq!(Short(0x0001_0000).as_micros(), 1_000_000);
}

#[test]
fn unix_conversion_era0() {
    // A 2025 time, well inside era 0 (top bit of the seconds field set).
    let unix = 1_766_000_000i64;
    let ts = Timestamp::from_unix(unix, 0);
    assert_eq!(ts.seconds(), (unix + UNIX_TO_NTP as i64) as u32);
    assert!(
        ts.seconds() & 0x8000_0000 != 0,
        "2025 is era 0, top bit set"
    );
    assert_eq!(ts.to_unix_secs(), unix);
    assert_eq!(ts.to_unix_secs_era(), unix);
}

#[test]
fn era_rollover_2036() {
    // Seconds field 0 with the top bit clear is era 1: the start of era 1,
    // 2036-02-07 06:28:16 UTC.
    let era1_start = Timestamp::from_parts(0, 0);
    assert_eq!(era1_start.to_unix_secs_era(), ERA1_UNIX_BASE);
    // from_unix at that Unix time folds back to a seconds field of 0.
    assert_eq!(Timestamp::from_unix(ERA1_UNIX_BASE, 0).seconds(), 0);

    // The era convention splits at the top bit of the seconds field.
    let last_era0 = Timestamp::from_parts(0x8000_0000, 0); // bit set -> era 0 (1968)
    assert_eq!(
        last_era0.to_unix_secs_era(),
        0x8000_0000i64 - UNIX_TO_NTP as i64
    );
    assert!(
        last_era0.to_unix_secs_era() < 0,
        "maps to 1968, before the Unix epoch"
    );

    let into_era1 = Timestamp::from_parts(0x7FFF_FFFF, 0); // bit clear -> era 1 (~2104)
    assert_eq!(
        into_era1.to_unix_secs_era(),
        0x7FFF_FFFFi64 + ERA1_UNIX_BASE
    );

    // The plain era-0 reading differs for an era-1 timestamp (it would read
    // a 2036+ time as a 1900-era one); the era-aware reading corrects it.
    assert_ne!(era1_start.to_unix_secs(), era1_start.to_unix_secs_era());
    assert_eq!(era1_start.to_unix_secs(), -(UNIX_TO_NTP as i64));
}

#[test]
fn gps_sanity_check() {
    let gps = 1_766_000_000i64;
    let close = reply_bytes(
        b0(0, 4, Mode::Server as u8),
        1,
        6,
        -20,
        0,
        0,
        *b"GPS\0",
        Timestamp::ZERO,
        Timestamp::ZERO,
        Timestamp::from_unix(gps + 1, 0),
        Timestamp::from_unix(gps + 2, 0), // server 2 s ahead of GPS
    );
    let r = parse(&close).unwrap();
    assert_eq!(gps_skew_secs(&r, gps), 2);
    assert!(plausible_against_gps(&r, gps, 5));
    assert!(!plausible_against_gps(&r, gps, 1));

    // A server a day off fails even though the packet is otherwise fine.
    let wild = reply_bytes(
        b0(0, 4, Mode::Server as u8),
        1,
        6,
        -20,
        0,
        0,
        *b"GPS\0",
        Timestamp::ZERO,
        Timestamp::ZERO,
        Timestamp::from_unix(gps, 0),
        Timestamp::from_unix(gps + 86_400, 0),
    );
    let w = parse(&wild).unwrap();
    assert_eq!(gps_skew_secs(&w, gps), 86_400);
    assert!(!plausible_against_gps(&w, gps, 60));
    // Tolerance is treated as a magnitude; a negative skew also compares.
    assert!(plausible_against_gps(&w, gps + 86_400, -60));
}
