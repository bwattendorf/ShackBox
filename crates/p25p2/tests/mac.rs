//! MAC PDU parsing: field extraction and the clear/encrypted decision.

use p25p2::mac::{self, Mac};

fn push(b: &mut Vec<u8>, v: u32, n: usize) {
    for i in (0..n).rev() {
        b.push(((v >> i) & 1) as u8);
    }
}

#[test]
fn ptt_clear_and_encrypted() {
    // clear
    let mut b = Vec::new();
    push(&mut b, u32::from(mac::op::PTT), 8);
    push(&mut b, u32::from(mac::ALGID_CLEAR), 8);
    push(&mut b, 0, 16);
    push(&mut b, 0x0000_ABCD, 24);
    push(&mut b, 0x1234, 16);
    let mut out = [Mac::Other { opcode: 0 }; 4];
    let n = mac::parse(&b, &mut out);
    assert_eq!(n, 1);
    assert_eq!(
        out[0],
        Mac::Ptt {
            algid: mac::ALGID_CLEAR,
            kid: 0,
            source: 0x0000_ABCD,
            group: 0x1234
        }
    );

    // encrypted
    let mut b = Vec::new();
    push(&mut b, u32::from(mac::op::PTT), 8);
    push(&mut b, 0xAA, 8);
    push(&mut b, 0xBEEF, 16);
    push(&mut b, 0x0001_0203, 24);
    push(&mut b, 0x5678, 16);
    let n = mac::parse(&b, &mut out);
    assert_eq!(n, 1);
    match out[0] {
        Mac::Ptt { algid, kid, .. } => {
            assert_eq!(algid, 0xAA);
            assert_ne!(algid, mac::ALGID_CLEAR, "should read as encrypted");
            assert_eq!(kid, 0xBEEF);
        }
        _ => panic!("expected PTT"),
    }
}

#[test]
fn active_embeds_group_and_network() {
    let mut b = Vec::new();
    push(&mut b, u32::from(mac::op::ACTIVE), 8);
    push(&mut b, u32::from(mac::msg::GROUP_VOICE), 8);
    push(&mut b, 0xC0, 8); // svc: emergency + protected
    push(&mut b, 0x2222, 16);
    push(&mut b, 0x0000_3333, 24);
    push(&mut b, u32::from(mac::msg::NET_STATUS), 8);
    push(&mut b, 0xABCDE, 20);
    push(&mut b, 0x111, 12);
    push(&mut b, 0x222, 12);
    let mut out = [Mac::Other { opcode: 0 }; 4];
    let n = mac::parse(&b, &mut out);
    assert_eq!(n, 2);
    match out[0] {
        Mac::GroupVoice { svc, group, source } => {
            assert_eq!(group, 0x2222);
            assert_eq!(source, 0x0000_3333);
            assert!(Mac::emergency(svc) && Mac::protected(svc));
        }
        _ => panic!("expected GroupVoice"),
    }
    assert_eq!(
        out[1],
        Mac::NetStatus {
            wacn: 0xABCDE,
            sysid: 0x111,
            color: 0x222
        }
    );
}

#[test]
fn unknown_opcode_reported() {
    let mut b = Vec::new();
    push(&mut b, 0x3F, 8); // not a known outer opcode
    let mut out = [Mac::Other { opcode: 0 }; 2];
    let n = mac::parse(&b, &mut out);
    assert_eq!(n, 1);
    assert!(matches!(out[0], Mac::Other { .. }));
}
