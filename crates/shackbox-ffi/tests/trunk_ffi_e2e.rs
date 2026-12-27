//! A whole trunked call through the C functions (`sbx_dmrt_*`, `sbx_nxdnt_*`),
//! using our own encoders. Receive only: the only radio action is a tune
//! request. The two interfaces use separate statics, so the two tests do not
//! interfere. Values are made up.
#![allow(clippy::unwrap_used, clippy::indexing_slicing)]

use shackbox_modes::dmrt_if::*;
use shackbox_modes::nxdnt_if::*;

fn put_bits(b: &mut [u8], off: usize, n: usize, v: u32) {
    for i in 0..n {
        let p = off + i;
        let bit = ((v >> (n - 1 - i)) & 1) as u8;
        let mask = 1u8 << (7 - (p & 7));
        if bit != 0 {
            b[p >> 3] |= mask;
        } else {
            b[p >> 3] &= !mask;
        }
    }
}

// --- DMR ---

fn dmr_crc(b: &mut [u8; 12]) {
    // CRC-CCITT(0x1021) init 0 over 80 bits, XOR the default CSBK mask 0xA5A5.
    let mut crc: u16 = 0;
    for i in 0..80 {
        let bit = (b[i >> 3] >> (7 - (i & 7))) & 1;
        let top = (crc >> 15) & 1;
        crc <<= 1;
        if (top ^ u16::from(bit)) != 0 {
            crc ^= 0x1021;
        }
    }
    crc ^= 0xA5A5;
    b[10] = (crc >> 8) as u8;
    b[11] = (crc & 0xFF) as u8;
}

fn dmr_grant(lpcn: u16, slot2: bool, tg: u32, src: u32) -> [u8; 12] {
    let mut b = [0u8; 12];
    b[0] = 0x31; // TV_GRANT, LB/PF 0
    b[1] = 0x00;
    put_bits(&mut b, 16, 12, u32::from(lpcn));
    put_bits(&mut b, 16 + 12, 1, u32::from(slot2));
    put_bits(&mut b, 16 + 16, 24, tg);
    put_bits(&mut b, 16 + 40, 24, src);
    dmr_crc(&mut b);
    b
}

#[test]
fn dmr_call_through_c() {
    assert_eq!(core::mem::size_of::<SbxDmrtTune>(), 16);
    assert_eq!(core::mem::size_of::<SbxDmrtEvent>(), 16);
    assert_eq!(core::mem::size_of::<SbxDmrtStatus>(), 32);

    sbx_dmrt_init();
    assert_eq!(sbx_dmrt_cc_add(451_012_500), 1);
    assert_eq!(sbx_dmrt_plan_linear(451_000_000, 25_000, 1), 1);
    assert_eq!(sbx_dmrt_tg_add(100, 0, 0), 1);
    assert_eq!(sbx_dmrt_tg_add(300, 0, 1), 1); // locked out
    sbx_dmrt_start(0);

    let mut tune = SbxDmrtTune {
        freq_hz: 0,
        tg: 0,
        src: 0,
        voice: 9,
        slot: 9,
        pad: 0,
    };
    // first tune: the control channel
    assert_eq!(unsafe { sbx_dmrt_take_tune(&mut tune) }, 1);
    assert_eq!(tune.freq_hz, 451_012_500);
    assert_eq!(tune.voice, 0);

    let g = dmr_grant(3, true, 100, 777);
    unsafe { sbx_dmrt_csbk(g.as_ptr(), 20) };
    assert_eq!(unsafe { sbx_dmrt_take_tune(&mut tune) }, 1);
    assert_eq!(tune.freq_hz, 451_050_000);
    assert_eq!(tune.voice, 1);
    assert_eq!(tune.tg, 100);
    assert_eq!(tune.src, 777);
    assert_eq!(tune.slot, 2);

    sbx_dmrt_voice(30);
    let mut status = SbxDmrtStatus {
        state: 0,
        pad: 0,
        sysid: 0,
        cc_hz: 0,
        voice_hz: 0,
        tg: 0,
        csbk_ok: 0,
        csbk_bad: 0,
        grants: 0,
        calls: 0,
    };
    unsafe { sbx_dmrt_status(&mut status) };
    assert_eq!(status.state, 3); // on a call
    assert_eq!(status.calls, 1);
    assert_eq!(status.grants, 1);
    assert_eq!(status.tg, 100);

    // a locked-out grant is ignored
    let gl = dmr_grant(4, false, 300, 1);
    // back it must be on control for a grant to act; terminator + hang first
    sbx_dmrt_terminator(40);
    sbx_dmrt_poll(40 + 2000);
    assert_eq!(unsafe { sbx_dmrt_take_tune(&mut tune) }, 1); // return to control
    assert_eq!(tune.voice, 0);
    unsafe { sbx_dmrt_csbk(gl.as_ptr(), 3000) };
    assert_eq!(unsafe { sbx_dmrt_take_tune(&mut tune) }, 0); // locked out

    // null pointers are safe
    assert_eq!(unsafe { sbx_dmrt_take_tune(core::ptr::null_mut()) }, 0);
    unsafe { sbx_dmrt_csbk(core::ptr::null(), 10) };
}

// --- NXDN ---

fn nxdn_crc(b: &mut [u8; 11]) {
    // CRC-CCITT(0x1021) init 0xFFFF over 72 bits.
    let mut crc: u16 = 0xFFFF;
    for i in 0..72 {
        let bit = (b[i >> 3] >> (7 - (i & 7))) & 1;
        let top = (crc >> 15) & 1;
        crc <<= 1;
        if (top ^ u16::from(bit)) != 0 {
            crc ^= 0x1021;
        }
    }
    b[9] = (crc >> 8) as u8;
    b[10] = (crc & 0xFF) as u8;
}

fn nxdn_grant(channel: u16, dest: u16, src: u16) -> [u8; 11] {
    let mut b = [0u8; 11];
    b[0] = 0x04; // VCALL_ASSGN
    put_bits(&mut b, 8, 8, 0x20); // group
    put_bits(&mut b, 8 + 8, 16, u32::from(src));
    put_bits(&mut b, 8 + 24, 16, u32::from(dest));
    put_bits(&mut b, 8 + 40, 16, u32::from(channel));
    nxdn_crc(&mut b);
    b
}

#[test]
fn nxdn_call_through_c() {
    assert_eq!(core::mem::size_of::<SbxNxdntTune>(), 16);
    assert_eq!(core::mem::size_of::<SbxNxdntEvent>(), 16);
    assert_eq!(core::mem::size_of::<SbxNxdntStatus>(), 32);

    sbx_nxdnt_init();
    assert_eq!(sbx_nxdnt_cc_add(152_000_000), 1);
    assert_eq!(sbx_nxdnt_plan_linear(152_100_000, 12_500, 1), 1);
    assert_eq!(sbx_nxdnt_tg_add(60000, 0, 0), 1);
    sbx_nxdnt_start(0);

    let mut tune = SbxNxdntTune {
        freq_hz: 0,
        tg: 0,
        src: 0,
        voice: 9,
        pad: 0,
        pad2: 0,
    };
    assert_eq!(unsafe { sbx_nxdnt_take_tune(&mut tune) }, 1);
    assert_eq!(tune.freq_hz, 152_000_000);

    let g = nxdn_grant(5, 60000, 1234);
    unsafe { sbx_nxdnt_rcch(g.as_ptr(), 20) };
    assert_eq!(unsafe { sbx_nxdnt_take_tune(&mut tune) }, 1);
    assert_eq!(tune.freq_hz, 152_150_000);
    assert_eq!(tune.voice, 1);
    assert_eq!(tune.tg, 60000);
    assert_eq!(tune.src, 1234);

    sbx_nxdnt_voice(30);
    let mut status = SbxNxdntStatus {
        state: 0,
        pad: 0,
        site: 0,
        cc_hz: 0,
        voice_hz: 0,
        tg: 0,
        msg_ok: 0,
        msg_bad: 0,
        grants: 0,
        calls: 0,
    };
    unsafe { sbx_nxdnt_status(&mut status) };
    assert_eq!(status.state, 3);
    assert_eq!(status.calls, 1);
    assert_eq!(status.tg, 60000);

    unsafe { sbx_nxdnt_rcch(core::ptr::null(), 10) };
    assert_eq!(unsafe { sbx_nxdnt_take_tune(core::ptr::null_mut()) }, 0);
}
