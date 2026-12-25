//! Tests for the MMDVM modem protocol: framing, message round-trips and
//! the modem state machine. No call signs appear; the voice/data frames are
//! opaque bytes with recognisable patterns, nothing is on the air, and
//! nothing keys a radio.

use mmdvmmodem::frame::{self, FRAME_START};
use mmdvmmodem::msg::{frame_len, MAX_VERSION_TEXT};
use mmdvmmodem::{
    Config, DmrControl, Framer, HostCmd, ModeState, Modem, ModemMsg, NakReason, Status, TxEvent,
    DMR_DATA, DSTAR_DATA, GET_STATUS, GET_VERSION, OP_ACK, SET_CONFIG, SET_MODE,
};

fn pat<const N: usize>(seed: u8) -> [u8; N] {
    let mut a = [0u8; N];
    for (i, x) in a.iter_mut().enumerate() {
        *x = seed
            .wrapping_add(i as u8)
            .wrapping_mul(7)
            .wrapping_add(0x11);
    }
    a
}

// ---------- framing ----------

#[test]
fn builds_the_header() {
    let mut out = [0u8; 16];
    let n = frame::build(GET_VERSION, &[], &mut out).unwrap();
    assert_eq!(n, 3);
    assert_eq!(&out[..3], &[FRAME_START, 0x03, GET_VERSION]);
}

#[test]
fn length_counts_the_whole_frame() {
    // ACK is frame-start, length, 0x70, acked-cmd: four bytes, length 4.
    let mut out = [0u8; 16];
    let n = ModemMsg::Ack(SET_CONFIG).write(&mut out).unwrap();
    assert_eq!(n, 4);
    assert_eq!(out[1] as usize, n);
    assert_eq!(frame_len(1), Some(4));
}

#[test]
fn framer_reassembles_and_drops_garbage() {
    let mut out = [0u8; 16];
    let n = HostCmd::GetStatus.write(&mut out).unwrap();
    let frame_bytes = &out[..n];

    let mut f = Framer::new();
    // Garbage, then the frame, then more garbage, then the frame again.
    let mut stream = Vec::new();
    stream.extend_from_slice(&[0x00, 0x11, 0x22, 0xAB]);
    stream.extend_from_slice(frame_bytes);
    stream.extend_from_slice(&[0xFF, 0x7E]);
    stream.extend_from_slice(frame_bytes);

    let mut got = Vec::new();
    f.feed(&stream, |fr| got.push(fr.to_vec()));
    assert_eq!(got.len(), 2);
    assert_eq!(got[0], frame_bytes);
    assert_eq!(got[1], frame_bytes);
}

#[test]
fn framer_handles_a_frame_split_over_many_reads() {
    let mut out = [0u8; 200];
    // A YSF frame is the widest at 123 bytes; split it a byte at a time.
    let n = HostCmd::YsfData(pat::<120>(3)).write(&mut out).unwrap();
    let frame_bytes = out[..n].to_vec();

    let mut f = Framer::new();
    let mut done: Option<Vec<u8>> = None;
    for &b in &frame_bytes {
        if f.push_byte(b).is_some() {
            done = f.frame().map(|x| x.to_vec());
        }
    }
    assert_eq!(done.as_deref(), Some(frame_bytes.as_slice()));
}

#[test]
fn framer_survives_a_cable_pulled_mid_frame() {
    let mut out = [0u8; 64];
    let n = HostCmd::DStarData(pat::<12>(9)).write(&mut out).unwrap();
    let frame_bytes = &out[..n];

    let mut f = Framer::new();
    // Feed only the first few bytes (the "cable" is pulled), then reset and
    // feed a whole fresh frame. Nothing from the stub half-frame leaks.
    let mut got = Vec::new();
    f.feed(&frame_bytes[..frame_bytes.len() - 2], |fr| {
        got.push(fr.to_vec())
    });
    assert!(got.is_empty());
    f.reset();
    f.feed(frame_bytes, |fr| got.push(fr.to_vec()));
    assert_eq!(got.len(), 1);
    assert_eq!(got[0], frame_bytes);
}

#[test]
fn a_bad_length_byte_does_not_hang_the_framer() {
    let mut f = Framer::new();
    // 0xE0 then a length of 2 (below the 3-byte header) is impossible; the
    // framer must drop it and still read the next real frame.
    assert_eq!(f.push_byte(FRAME_START), None);
    assert_eq!(f.push_byte(0x02), None); // bad length
    let mut out = [0u8; 8];
    let n = HostCmd::GetVersion.write(&mut out).unwrap();
    let mut got = None;
    for &b in &out[..n] {
        if f.push_byte(b).is_some() {
            got = f.frame().map(|x| x.to_vec());
        }
    }
    assert_eq!(got.as_deref(), Some(&out[..n]));
}

// ---------- message round-trips ----------

fn roundtrip_host(cmd: HostCmd) {
    let mut out = [0u8; 256];
    let n = cmd.write(&mut out).unwrap();
    assert_eq!(out[0], FRAME_START);
    assert_eq!(out[1] as usize, n);
    let back = HostCmd::parse(&out[..n]).unwrap();
    assert_eq!(back, cmd);
}

fn roundtrip_modem(msg: ModemMsg) {
    let mut out = [0u8; 256];
    let n = msg.write(&mut out).unwrap();
    assert_eq!(out[0], FRAME_START);
    assert_eq!(out[1] as usize, n);
    let back = ModemMsg::parse(&out[..n]).unwrap();
    assert_eq!(back, msg);
}

#[test]
fn every_host_command_round_trips() {
    roundtrip_host(HostCmd::GetVersion);
    roundtrip_host(HostCmd::GetStatus);
    roundtrip_host(HostCmd::SetConfig(Config {
        invert: 0x05,
        mode_enable: 0x07,
        tx_delay_ms: 20,
        init_state: ModeState::Dmr,
        rx_level: 130,
        tx_level: 140,
    }));
    roundtrip_host(HostCmd::SetMode(ModeState::Ysf));
    roundtrip_host(HostCmd::CalTx(true));
    roundtrip_host(HostCmd::CalTx(false));
    roundtrip_host(HostCmd::DStarHeader(pat::<41>(1)));
    roundtrip_host(HostCmd::DStarData(pat::<12>(2)));
    roundtrip_host(HostCmd::DStarEot);
    roundtrip_host(HostCmd::DmrData {
        control: DmrControl {
            slot2: true,
            ..Default::default()
        },
        data: pat::<33>(4),
    });
    roundtrip_host(HostCmd::DmrSetEot(DmrControl {
        slot2: false,
        ..Default::default()
    }));
    roundtrip_host(HostCmd::DmrCachShortLc(pat::<9>(5)));
    roundtrip_host(HostCmd::DmrIdle(pat::<33>(6)));
    roundtrip_host(HostCmd::DmrTxStart);
    roundtrip_host(HostCmd::YsfData(pat::<120>(7)));
    roundtrip_host(HostCmd::YsfSetEot);
}

#[test]
fn every_modem_message_round_trips() {
    roundtrip_modem(ModemMsg::version(b"ShackBox MMDVM 0.1"));
    roundtrip_modem(ModemMsg::Status(Status {
        enabled_modes: 0x07,
        state: ModeState::Idle,
        flags: 0x01,
        dstar_buf: 20,
        dmr_slot1_buf: 20,
        dmr_slot2_buf: 20,
        ysf_buf: 20,
    }));
    roundtrip_modem(ModemMsg::Ack(SET_MODE));
    roundtrip_modem(ModemMsg::Nak {
        cmd: DSTAR_DATA,
        reason: NakReason::WrongMode.value(),
    });
    roundtrip_modem(ModemMsg::CalLevel {
        inverted: true,
        max: 0x1234,
        min: 0x00FF,
    });
    roundtrip_modem(ModemMsg::DStarHeader(pat::<41>(1)));
    roundtrip_modem(ModemMsg::DStarData(pat::<12>(2)));
    roundtrip_modem(ModemMsg::DStarLost);
    roundtrip_modem(ModemMsg::DStarEot);
    roundtrip_modem(ModemMsg::DmrData {
        control: DmrControl {
            slot2: true,
            data_sync: true,
            voice_sync: false,
        },
        data: pat::<33>(3),
    });
    roundtrip_modem(ModemMsg::DmrLost(DmrControl {
        slot2: true,
        ..Default::default()
    }));
    roundtrip_modem(ModemMsg::YsfData(pat::<120>(8)));
    roundtrip_modem(ModemMsg::YsfLost);
}

#[test]
fn version_text_is_bounded() {
    let long = vec![b'A'; MAX_VERSION_TEXT + 50];
    let msg = ModemMsg::version(&long);
    let mut out = [0u8; 256];
    let n = msg.write(&mut out).unwrap();
    // Truncated to the cap: proto byte + MAX_VERSION_TEXT text + 3 header.
    assert_eq!(n, 3 + 1 + MAX_VERSION_TEXT);
}

#[test]
fn wrong_lengths_are_refused_not_accepted() {
    // A D-STAR data frame must be 12 payload bytes.
    let mut out = [0u8; 32];
    let n = frame::build(DSTAR_DATA, &[0; 11], &mut out).unwrap();
    assert!(HostCmd::parse(&out[..n]).is_err());
    // An unknown type byte.
    let n = frame::build(0x55, &[0; 3], &mut out).unwrap();
    assert!(HostCmd::parse(&out[..n]).is_err());
}

// ---------- the modem state machine ----------

fn new_modem() -> Modem {
    Modem::new(0x07, b"ShackBox MMDVM test")
}

#[test]
fn version_and_status_handshake() {
    let mut m = new_modem();
    let (reply, tx) = m.on_host(&HostCmd::GetVersion);
    assert_eq!(tx, TxEvent::None);
    match reply {
        Some(ModemMsg::Version { proto, .. }) => assert_eq!(proto, mmdvmmodem::PROTOCOL_VERSION),
        other => panic!("expected version, got {other:?}"),
    }
    let (reply, _) = m.on_host(&HostCmd::GetStatus);
    assert!(matches!(reply, Some(ModemMsg::Status(_))));
}

#[test]
fn set_config_is_acked_and_sets_enabled_modes() {
    let mut m = new_modem();
    let cfg = Config {
        invert: 0,
        mode_enable: 0x02, // DMR only
        tx_delay_ms: 10,
        init_state: ModeState::Idle,
        rx_level: 128,
        tx_level: 128,
    };
    let (reply, tx) = m.on_host(&HostCmd::SetConfig(cfg));
    assert_eq!(tx, TxEvent::None);
    assert_eq!(reply, Some(ModemMsg::Ack(SET_CONFIG)));
    assert!(m.mode_enabled(ModeState::Dmr));
    assert!(!m.mode_enabled(ModeState::DStar));
    // Status reflects enabled modes and zero buffers for disabled ones.
    let s = m.status();
    assert_eq!(s.enabled_modes, 0x02);
    assert_eq!(s.dstar_buf, 0);
    assert!(s.dmr_slot1_buf > 0);
}

#[test]
fn set_mode_is_acked() {
    let mut m = new_modem();
    let (reply, _) = m.on_host(&HostCmd::SetMode(ModeState::DStar));
    assert_eq!(reply, Some(ModemMsg::Ack(SET_MODE)));
    assert_eq!(m.state(), ModeState::DStar);
}

#[test]
fn transmit_is_refused_while_the_enable_is_off() {
    let mut m = new_modem();
    // Enable DMR, but leave the modem's own transmit enable off (the default).
    m.on_host(&HostCmd::SetConfig(Config {
        invert: 0,
        mode_enable: 0x07,
        tx_delay_ms: 0,
        init_state: ModeState::Idle,
        rx_level: 128,
        tx_level: 128,
    }));
    let (reply, tx) = m.on_host(&HostCmd::DmrTxStart);
    assert_eq!(reply, None);
    assert_eq!(tx, TxEvent::Refused);
    assert!(!m.is_transmitting());
    // A data frame too.
    let (_, tx) = m.on_host(&HostCmd::DmrData {
        control: DmrControl::default(),
        data: pat::<33>(1),
    });
    assert_eq!(tx, TxEvent::Refused);
    assert!(!m.is_transmitting());
    // Calibration carrier too.
    let (_, tx) = m.on_host(&HostCmd::CalTx(true));
    assert_eq!(tx, TxEvent::Refused);
    assert!(!m.is_transmitting());
}

#[test]
fn transmit_classifies_once_enabled() {
    let mut m = new_modem();
    m.on_host(&HostCmd::SetConfig(Config {
        invert: 0,
        mode_enable: 0x07,
        tx_delay_ms: 0,
        init_state: ModeState::Idle,
        rx_level: 128,
        tx_level: 128,
    }));
    m.set_tx_enabled(true);
    let (reply, tx) = m.on_host(&HostCmd::DmrTxStart);
    assert_eq!(reply, None);
    assert_eq!(tx, TxEvent::Start(ModeState::Dmr));
    assert!(m.is_transmitting());
    let (_, tx) = m.on_host(&HostCmd::DmrData {
        control: DmrControl::default(),
        data: pat::<33>(2),
    });
    assert_eq!(tx, TxEvent::Frame(ModeState::Dmr));
    let (_, tx) = m.on_host(&HostCmd::DmrSetEot(DmrControl::default()));
    assert_eq!(tx, TxEvent::Stop(ModeState::Dmr));
    assert!(!m.is_transmitting());
}

#[test]
fn transmit_in_a_disabled_mode_is_naked() {
    let mut m = new_modem();
    // Only D-STAR enabled; ask to transmit DMR.
    m.on_host(&HostCmd::SetConfig(Config {
        invert: 0,
        mode_enable: 0x01,
        tx_delay_ms: 0,
        init_state: ModeState::Idle,
        rx_level: 128,
        tx_level: 128,
    }));
    m.set_tx_enabled(true);
    let (reply, tx) = m.on_host(&HostCmd::DmrData {
        control: DmrControl::default(),
        data: pat::<33>(1),
    });
    assert_eq!(tx, TxEvent::Refused);
    assert!(matches!(
        reply,
        Some(ModemMsg::Nak { cmd: DMR_DATA, reason }) if reason == NakReason::WrongMode.value()
    ));
}

#[test]
fn quiet_watchdog_ends_a_transmission() {
    let mut m = new_modem();
    m.on_host(&HostCmd::SetConfig(Config {
        invert: 0,
        mode_enable: 0x07,
        tx_delay_ms: 0,
        init_state: ModeState::Idle,
        rx_level: 128,
        tx_level: 128,
    }));
    m.set_tx_enabled(true);
    m.set_quiet_limit(3);
    m.on_host(&HostCmd::DmrTxStart);
    assert!(m.is_transmitting());
    assert_eq!(m.tick(), TxEvent::None); // 1
    assert_eq!(m.tick(), TxEvent::None); // 2
    assert_eq!(m.tick(), TxEvent::Stop(ModeState::Dmr)); // 3: quiet
    assert!(!m.is_transmitting());
    // Further ticks do nothing.
    assert_eq!(m.tick(), TxEvent::None);
}

#[test]
fn turning_the_enable_off_drops_transmit() {
    let mut m = new_modem();
    m.on_host(&HostCmd::SetConfig(Config {
        invert: 0,
        mode_enable: 0x07,
        tx_delay_ms: 0,
        init_state: ModeState::Idle,
        rx_level: 128,
        tx_level: 128,
    }));
    m.set_tx_enabled(true);
    m.on_host(&HostCmd::DmrTxStart);
    assert!(m.is_transmitting());
    m.set_tx_enabled(false);
    assert!(!m.is_transmitting());
}

#[test]
fn receive_frames_only_when_the_mode_is_enabled() {
    let mut m = new_modem();
    // Nothing enabled yet: a received DMR burst is not forwarded.
    assert_eq!(m.rx_dmr(DmrControl::default(), &pat::<33>(1)), None);
    // Enable DMR.
    m.on_host(&HostCmd::SetConfig(Config {
        invert: 0,
        mode_enable: 0x02,
        tx_delay_ms: 0,
        init_state: ModeState::Idle,
        rx_level: 128,
        tx_level: 128,
    }));
    let got = m.rx_dmr(
        DmrControl {
            slot2: true,
            voice_sync: true,
            ..Default::default()
        },
        &pat::<33>(1),
    );
    match got {
        Some(ModemMsg::DmrData { control, data }) => {
            assert!(control.slot2 && control.voice_sync);
            assert_eq!(data, pat::<33>(1));
        }
        other => panic!("expected a DMR data message, got {other:?}"),
    }
    // D-STAR still disabled.
    assert_eq!(m.rx_dstar_data(&pat::<12>(2)), None);
}

#[test]
fn receiving_never_sets_transmit() {
    let mut m = new_modem();
    m.on_host(&HostCmd::SetConfig(Config {
        invert: 0,
        mode_enable: 0x07,
        tx_delay_ms: 0,
        init_state: ModeState::Idle,
        rx_level: 128,
        tx_level: 128,
    }));
    let _ = m.rx_ysf(&pat::<120>(1));
    let _ = m.rx_dstar_header(&pat::<41>(1));
    assert!(!m.is_transmitting());
    assert_eq!(m.status().flags & 0x01, 0);
}

#[test]
fn an_unknown_frame_type_is_dropped() {
    let mut out = [0u8; 16];
    let n = frame::build(0xAA, &[1, 2, 3], &mut out).unwrap();
    assert!(HostCmd::parse(&out[..n]).is_err());
    assert!(ModemMsg::parse(&out[..n]).is_err());
    // GET_STATUS reply round-trips through the modem→host parser.
    let n = HostCmd::GetStatus.write(&mut out).unwrap();
    assert_eq!(frame::frame_type(&out[..n]), Some(GET_STATUS));
    assert_eq!(out[2], OP_ACK ^ (OP_ACK ^ GET_STATUS)); // == GET_STATUS
}
