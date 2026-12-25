//! Fuzz the MMDVM modem protocol parser and state machine: the streaming
//! framer, the host-command and modem-message parsers, and the modem driven
//! by whatever those parsers accept. No input may panic, hang, read out of
//! bounds, or leave the modem transmitting without its enable.
#![allow(clippy::unwrap_used, dead_code)]

use std::hint::black_box;

use mmdvmmodem::{Config, DmrControl, Framer, HostCmd, ModeState, Modem, ModemMsg, TxEvent};

fn seeds() -> Vec<Vec<u8>> {
    let mut v = Vec::new();
    let mut out = [0u8; 256];
    let mut push = |c: HostCmd| {
        if let Ok(n) = c.write(&mut out) {
            v.push(out[..n].to_vec());
        }
    };
    push(HostCmd::GetVersion);
    push(HostCmd::GetStatus);
    push(HostCmd::SetConfig(Config {
        invert: 0x07,
        mode_enable: 0x07,
        tx_delay_ms: 20,
        init_state: ModeState::Dmr,
        rx_level: 128,
        tx_level: 128,
    }));
    push(HostCmd::SetMode(ModeState::DStar));
    push(HostCmd::CalTx(true));
    push(HostCmd::DStarHeader([0x5A; 41]));
    push(HostCmd::DStarData([0x33; 12]));
    push(HostCmd::DStarEot);
    push(HostCmd::DmrData {
        control: DmrControl {
            slot2: true,
            ..Default::default()
        },
        data: [0x7E; 33],
    });
    push(HostCmd::DmrSetEot(DmrControl::default()));
    push(HostCmd::DmrCachShortLc([0x11; 9]));
    push(HostCmd::DmrIdle([0x22; 33]));
    push(HostCmd::DmrTxStart);
    push(HostCmd::YsfData([0x44; 120]));
    push(HostCmd::YsfSetEot);

    // Some modem-side messages too.
    let mut push_m = |m: ModemMsg| {
        if let Ok(n) = m.write(&mut out) {
            v.push(out[..n].to_vec());
        }
    };
    push_m(ModemMsg::version(b"ShackBox MMDVM 0.1"));
    push_m(ModemMsg::Ack(0x02));
    push_m(ModemMsg::Nak {
        cmd: 0x18,
        reason: 2,
    });
    push_m(ModemMsg::CalLevel {
        inverted: true,
        max: 0x1234,
        min: 0x00FF,
    });
    // A couple of concatenated frames and a lone frame start, for the framer.
    let mut two = v[0].clone();
    two.extend_from_slice(&v[1]);
    v.push(two);
    v.push(vec![0xE0]);
    v
}

#[test]
fn mmdvm_frames_and_modem() {
    let s = seeds();
    let refs: Vec<&[u8]> = s.iter().map(|x| x.as_slice()).collect();
    fuzzkit::bytes("mmdvm", 300_000, &refs, 300, |b| {
        // The streaming framer: feed arbitrary bytes, parse every frame it
        // yields both ways, and drive a modem with the host commands.
        let mut framer = Framer::new();
        let mut modem = Modem::new(0x07, b"fuzz");
        // Half the runs start with transmit enabled, half not, so the gate
        // is exercised both ways; the input's first byte picks.
        modem.set_tx_enabled(b.first().copied().unwrap_or(0) & 1 == 1);
        framer.feed(b, |frame| {
            let _ = black_box(HostCmd::parse(frame));
            let _ = black_box(ModemMsg::parse(frame));
            if let Ok(cmd) = HostCmd::parse(frame) {
                let (reply, tx) = modem.on_host(&cmd);
                let _ = black_box(&reply);
                // Invariant: while the modem's own enable is off, no command
                // ever produces a keying action (a start, a frame to send, or
                // a calibration carrier turned on) and the modem never ends up
                // transmitting. Turning things off (Stop, Calibrate(false)) is
                // always allowed.
                if !modem.tx_enabled() {
                    let keyed = matches!(
                        tx,
                        TxEvent::Start(_) | TxEvent::Frame(_) | TxEvent::Calibrate(true)
                    );
                    assert!(
                        !keyed && !modem.is_transmitting(),
                        "transmit leaked past the disabled enable"
                    );
                }
                // A reply, if any, must round-trip through the parser.
                if let Some(msg) = reply {
                    let mut out = [0u8; mmdvmmodem::MAX_FRAME];
                    if let Ok(n) = msg.write(&mut out) {
                        assert_eq!(ModemMsg::parse(&out[..n]).ok(), Some(msg));
                    }
                }
            }
        });
        // Also feed the raw bytes to the parsers directly (not only whole
        // frames), to hit short and truncated inputs.
        let _ = black_box(HostCmd::parse(b));
        let _ = black_box(ModemMsg::parse(b));
        let _ = black_box(mmdvmmodem::frame::payload(b));
        // The quiet watchdog must never panic however it is ticked.
        for _ in 0..3 {
            let _ = black_box(modem.tick());
        }
    });
}
