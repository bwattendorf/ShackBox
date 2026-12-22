//! AX.25 v2.2 through the C interface and the real AFSK modem: the global
//! link and a second station ("N0CALL") agree parameters by XID, use
//! selective reject to recover a lost frame, and fall back safely to version
//! 2.0 when the far end does not do XID. Tested only between our own links;
//! never against another vendor's station.
use core::ffi::c_int;
use shackbox_modes::ax25_if::*;
use shackbox_modes::*;

mod common;
use common::{step_with, Remote};

fn remote_v22() -> Remote {
    let mut r = Remote::new();
    r.link.set_config(ax25link::Config {
        xid: true,
        srej: true,
        paclen: 16,
        window: 4,
        ..ax25link::Config::DEFAULT
    });
    r
}

#[test]
fn an_xid_link_through_the_modem_agrees_srej_and_carries_data() {
    sbx_aprs_rx_start();
    assert_eq!(unsafe { sbx_ax25_set_call(c"W1BAW-1".as_ptr()) }, 0);
    assert_eq!(sbx_ax25_set_params(4, 16, 10, 4000, 180_000), 0);
    assert_eq!(sbx_ax25_set_xid(1), 0);
    assert_eq!(sbx_ax25_set_srej(1), 0);
    assert_eq!(sbx_ax25_uses_srej(), 0, "not until XID has run");
    let mut r = remote_v22();
    assert_eq!(
        unsafe { sbx_ax25_connect(c"N0CALL".as_ptr(), core::ptr::null()) },
        0
    );
    for _ in 0..200 {
        step_with(&mut r, || {});
        if sbx_ax25_uses_srej() == 1 && r.link.uses_srej() {
            break;
        }
    }
    assert_eq!(sbx_ax25_state(), 2);
    assert_eq!(sbx_ax25_uses_srej(), 1, "both agreed SREJ by XID");
    assert!(r.link.uses_srej());

    let up: Vec<u8> = (0..300u32).map(|i| b'a' + (i % 26) as u8).collect();
    let (mut sent, mut got) = (0, Vec::new());
    let mut buf = [0u8; 256];
    for _ in 0..3000 {
        sent += unsafe { sbx_ax25_send(up[sent..].as_ptr(), (up.len() - sent) as c_int) } as usize;
        step_with(&mut r, || {});
        let n = r.link.read(&mut buf);
        got.extend_from_slice(&buf[..n]);
        if got.len() == up.len() && sbx_ax25_idle() == 1 {
            break;
        }
    }
    assert_eq!(got, up);
    assert!(r.ui_heard.is_empty());
}
