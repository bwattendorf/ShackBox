//! The AX.25 C interface through the real AFSK modem: the global link
//! ("W1BAW-1", as the ShackBox firmware would call it) talks to a second link in the test
//! ("N0CALL"), with every frame turned into audio and back.
use core::ffi::c_int;
use shackbox_modes::ax25_if::*;
use shackbox_modes::*;

mod common;
use common::{step_with, Remote};

fn step(r: &mut Remote) {
    step_with(r, || {});
}

#[test]
fn connect_exchange_data_and_disconnect_through_the_modem() {
    sbx_aprs_rx_start();
    assert_eq!(unsafe { sbx_ax25_set_call(c"W1BAW-1".as_ptr()) }, 0);
    let mut r = Remote::new();

    assert_eq!(
        unsafe { sbx_ax25_connect(c"N0CALL".as_ptr(), core::ptr::null()) },
        0
    );
    for _ in 0..100 {
        step(&mut r);
    }
    assert_eq!(sbx_ax25_state(), 2);
    assert_eq!(sbx_ax25_poll_event(), 1);
    assert_eq!(r.link.state(), ax25link::State::Connected);

    // A message up and a reply down, both through the modem.
    let up: Vec<u8> = (0..600u32).map(|i| b'a' + (i % 26) as u8).collect();
    let mut sent = 0;
    let (mut got_up, mut got_down) = (Vec::new(), Vec::new());
    let reply = b"73 de N0CALL, got it";
    let mut replied = false;
    let mut buf = [0u8; 256];
    for _ in 0..3000 {
        sent += unsafe { sbx_ax25_send(up[sent..].as_ptr(), (up.len() - sent) as c_int) } as usize;
        step(&mut r);
        let n = r.link.read(&mut buf);
        got_up.extend_from_slice(&buf[..n]);
        if got_up.len() == up.len() && !replied {
            replied = r.link.send(reply) == reply.len();
        }
        let n = unsafe { sbx_ax25_read(buf.as_mut_ptr(), buf.len() as c_int) } as usize;
        got_down.extend_from_slice(&buf[..n]);
        if got_down.len() == reply.len() && sbx_ax25_idle() == 1 {
            break;
        }
    }
    assert_eq!(got_up, up);
    assert_eq!(got_down, reply);

    let mut name = [0 as core::ffi::c_char; 16];
    let n = unsafe { sbx_ax25_peer(name.as_mut_ptr(), 16) };
    assert_eq!(n, 6);

    sbx_ax25_disconnect();
    for _ in 0..100 {
        step(&mut r);
    }
    assert_eq!(sbx_ax25_state(), 0);
    assert_eq!(sbx_ax25_poll_event(), 11);

    // With the channel busy a waiting frame is held; when it clears it goes.
    sbx_ax25_set_channel_busy(1);
    assert_eq!(
        unsafe { sbx_ax25_connect(c"N0CALL".as_ptr(), core::ptr::null()) },
        0
    );
    assert_eq!(sbx_ax25_has_tx(), 0);
    assert_eq!(sbx_aprs_tx_pending(), 0);
    sbx_ax25_set_channel_busy(0);
    assert_eq!(sbx_ax25_has_tx(), 1);
    assert_eq!(sbx_aprs_tx_pending(), 1);
}
