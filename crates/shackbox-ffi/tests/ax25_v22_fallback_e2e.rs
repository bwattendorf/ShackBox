//! AX.25 v2.2 fall-back through the C interface and the real AFSK modem:
//! an XID caller whose peer is plain version 2.0 gives XID up and the link
//! stays fine. Tested only between our own links.
use core::ffi::c_int;
use shackbox_modes::ax25_if::*;
use shackbox_modes::*;

mod common;
use common::{step_with, Remote};

#[test]
fn an_xid_caller_falls_back_when_the_far_end_is_version_2_0() {
    sbx_aprs_rx_start();
    assert_eq!(unsafe { sbx_ax25_set_call(c"W1BAW-1".as_ptr()) }, 0);
    assert_eq!(sbx_ax25_set_params(4, 16, 4, 2000, 180_000), 0);
    assert_eq!(sbx_ax25_set_xid(1), 0);
    assert_eq!(sbx_ax25_set_srej(1), 0);
    // A plain version 2.0 remote: it ignores the XID command.
    let mut r = Remote::new(); // Config::DEFAULT, no XID
    assert_eq!(
        unsafe { sbx_ax25_connect(c"N0CALL".as_ptr(), core::ptr::null()) },
        0
    );
    for _ in 0..400 {
        step_with(&mut r, || {});
        if sbx_ax25_state() == 2 && r.link.state() == ax25link::State::Connected {
            break;
        }
    }
    assert_eq!(sbx_ax25_state(), 2);
    // XID went unanswered: the caller gave it up and SREJ is off, link fine.
    for _ in 0..400 {
        step_with(&mut r, || {});
    }
    assert_eq!(sbx_ax25_uses_srej(), 0, "no SREJ without a 2.2 peer");
    assert_eq!(sbx_ax25_state(), 2, "link stays up");
    let up = b"plain version two point zero still works";
    let (mut sent, mut got) = (0, Vec::new());
    let mut buf = [0u8; 64];
    for _ in 0..2000 {
        sent += unsafe { sbx_ax25_send(up[sent..].as_ptr(), (up.len() - sent) as c_int) } as usize;
        step_with(&mut r, || {});
        let n = r.link.read(&mut buf);
        got.extend_from_slice(&buf[..n]);
        if got.len() == up.len() {
            break;
        }
    }
    assert_eq!(&got, up);
}
