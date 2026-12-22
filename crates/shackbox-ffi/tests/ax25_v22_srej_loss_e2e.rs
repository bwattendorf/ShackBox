//! Selective reject recovering a lost I frame through the real AFSK modem:
//! one modem frame from the global link to the remote is dropped, the remote
//! asks for it back with SREJ, and all the data still arrives in order.
//! Tested only between our own links; never against another vendor's station.
use aprs::ax25::Frame;
use core::ffi::c_int;
use shackbox_modes::ax25_if::*;
use shackbox_modes::*;

mod common;
use common::{disc, step_with, Remote};

/// Carry the global link's frames to the remote through the modem, losing
/// the first I frame whose N(S) is `drop_ns`. Returns true if it dropped one.
fn global_to_remote(r: &mut Remote, drop_ns: Option<u8>, dropped: &mut bool) {
    while sbx_aprs_tx_pending() != 0 {
        sbx_aprs_tx_start();
        let mut samples = Vec::new();
        let mut out = [0i16; 3];
        while unsafe { sbx_aprs_tx_sample(0, out.as_mut_ptr()) } != 0 {
            samples.extend(out.iter().map(|&f| disc(f)));
        }
        samples.extend([0i16; 600]);
        let Remote { link, modem, .. } = r;
        modem.rx_samples(&samples, &mut |frame| {
            if let (Some(ns), Some(f)) = (drop_ns, Frame::decode(frame)) {
                if f.control & 1 == 0 && (f.control >> 1) & 7 == ns && !*dropped {
                    *dropped = true;
                    return; // lose exactly this frame
                }
            }
            link.rx_frame(frame);
        });
    }
}

#[test]
fn srej_recovers_one_dropped_modem_frame() {
    sbx_aprs_rx_start();
    assert_eq!(unsafe { sbx_ax25_set_call(c"W1BAW-1".as_ptr()) }, 0);
    assert_eq!(sbx_ax25_set_params(4, 16, 10, 4000, 180_000), 0);
    assert_eq!(sbx_ax25_set_xid(1), 0);
    assert_eq!(sbx_ax25_set_srej(1), 0);
    let mut r = Remote::new();
    r.link.set_config(ax25link::Config {
        xid: true,
        srej: true,
        paclen: 16,
        window: 4,
        ..ax25link::Config::DEFAULT
    });
    assert_eq!(
        unsafe { sbx_ax25_connect(c"N0CALL".as_ptr(), core::ptr::null()) },
        0
    );

    let mut dropped = false;
    // Connect and run XID (no loss yet).
    for _ in 0..200 {
        step_with(&mut r, || {});
        if sbx_ax25_uses_srej() == 1 {
            break;
        }
    }
    assert_eq!(sbx_ax25_uses_srej(), 1);

    // Send several frames, losing the N(S)=2 frame once on its way out.
    let up: Vec<u8> = (0..4 * 16u32).map(|i| b'A' + (i % 26) as u8).collect();
    let (mut sent, mut got) = (0, Vec::new());
    let mut buf = [0u8; 64];
    for _ in 0..4000 {
        sent += unsafe { sbx_ax25_send(up[sent..].as_ptr(), (up.len() - sent) as c_int) } as usize;
        global_to_remote(&mut r, Some(2), &mut dropped);
        r.transmit();
        sbx_ax25_tick(100);
        r.link.tick(100);
        let n = r.link.read(&mut buf);
        got.extend_from_slice(&buf[..n]);
        if got.len() == up.len() && sbx_ax25_idle() == 1 {
            break;
        }
    }
    assert!(dropped, "a frame was dropped");
    assert_eq!(got, up, "everything arrives in order after the SREJ");
}
