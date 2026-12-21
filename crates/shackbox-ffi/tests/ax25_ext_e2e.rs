//! Modulo 128 through the C interface and the real modem: both ends ask for
//! it, the link comes up extended, and data goes both ways.
use core::ffi::c_int;
use shackbox_modes::ax25_if::*;
use shackbox_modes::*;

mod common;
use common::{step_with, Remote};

#[test]
fn an_extended_link_through_the_modem_carries_data_and_reports_modulo_128() {
    sbx_aprs_rx_start();
    assert_eq!(unsafe { sbx_ax25_set_call(c"W1BAW-1".as_ptr()) }, 0);
    assert_eq!(sbx_ax25_set_params(7, 16, 10, 4000, 180_000), 0);
    assert_eq!(sbx_ax25_set_extended(1), 0);
    assert_eq!(sbx_ax25_extended(), 0, "not until a link is up");
    let mut r = Remote::new();
    r.link.set_config(ax25link::Config {
        extended: true,
        paclen: 16,
        window: 7,
        ..ax25link::Config::DEFAULT
    });
    assert_eq!(
        unsafe { sbx_ax25_connect(c"N0CALL".as_ptr(), core::ptr::null()) },
        0
    );
    for _ in 0..100 {
        step_with(&mut r, || {});
    }
    assert_eq!(sbx_ax25_state(), 2);
    assert_eq!(sbx_ax25_extended(), 1);
    assert!(r.link.is_extended());

    let up: Vec<u8> = (0..400u32).map(|i| b'a' + (i % 26) as u8).collect();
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
    // Settings are refused while connected.
    assert_eq!(sbx_ax25_set_extended(0), -1);
}
