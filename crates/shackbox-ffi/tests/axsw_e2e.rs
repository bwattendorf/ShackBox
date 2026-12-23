//! The switch C interface through the real AFSK modem: our station
//! ("W1BAW-1") serves two callers at once and calls a third, every frame
//! turned into audio and back, each caller's data kept apart.
use core::ffi::{c_char, c_int};
use shackbox_modes::axsw_if::*;
use shackbox_modes::*;

mod common;
use common::{disc, step_with, Remote};

/// One 100 ms step with several remote stations on the channel.
fn step(rs: &mut [Remote]) {
    // Our frames to audio, heard by every remote (each link ignores what is
    // not for it).
    while sbx_aprs_tx_pending() != 0 {
        sbx_aprs_tx_start();
        let mut samples = Vec::new();
        let mut out = [0i16; 3];
        while unsafe { sbx_aprs_tx_sample(0, out.as_mut_ptr()) } != 0 {
            samples.extend(out.iter().map(|&f| disc(f)));
        }
        samples.extend([0i16; 600]);
        for r in rs.iter_mut() {
            let link = &mut r.link;
            r.modem
                .rx_samples(&samples, &mut |frame| link.rx_frame(frame));
        }
    }
    for r in rs.iter_mut() {
        r.transmit();
    }
    sbx_axsw_tick(100);
    for r in rs.iter_mut() {
        r.link.tick(100);
    }
}

fn read_all(i: c_int) -> Vec<u8> {
    let mut v = Vec::new();
    let mut b = [0u8; 128];
    loop {
        let n = unsafe { sbx_axsw_read(i, b.as_mut_ptr(), 128) } as usize;
        if n == 0 {
            return v;
        }
        v.extend_from_slice(&b[..n]);
    }
}

#[test]
fn two_callers_and_one_call_out_at_once_each_with_its_own_data() {
    sbx_aprs_rx_start();
    // The switch's links live in memory we lend it, kept to the end.
    let mut area = vec![0u8; sbx_axsw_work_size() as usize];
    assert_eq!(
        unsafe { sbx_axsw_work_init(area.as_mut_ptr().cast(), area.len() as u32) },
        0
    );
    assert_eq!(unsafe { sbx_axsw_set_call(c"W1BAW-1".as_ptr()) }, 0);
    assert_eq!(unsafe { sbx_axsw_set_call(c"not a call".as_ptr()) }, -1);
    assert_eq!(sbx_axsw_links(), 4);
    sbx_axsw_listen(1);
    let (a, b, c) = (
        aprs::ax25::Addr::parse("N0CALL").unwrap(),
        aprs::ax25::Addr::parse("N0CALL-2").unwrap(),
        aprs::ax25::Addr::parse("N0CALL-3").unwrap(),
    );
    let me = aprs::ax25::Addr::parse("W1BAW-1").unwrap();
    let mut rs = [Remote::new(), Remote::new(), Remote::new()];
    rs[0].link.set_call(a);
    rs[1].link.set_call(b);
    rs[2].link.set_call(c);
    assert!(rs[0].link.connect(me, &[]));
    assert!(rs[1].link.connect(me, &[]));
    for _ in 0..200 {
        step(&mut rs);
    }
    assert_eq!(sbx_axsw_in_use(), 2);
    let mut ev = [(0, 0); 2];
    for e in ev.iter_mut() {
        let mut link: c_int = -1;
        let code = unsafe { sbx_axsw_poll_event(&mut link) };
        *e = (code, link);
    }
    assert!(ev.iter().all(|e| e.0 == 2), "{ev:?}");
    assert_ne!(ev[0].1, ev[1].1);
    assert_eq!(unsafe { sbx_axsw_poll_event(core::ptr::null_mut()) }, 0);

    // Which link is which caller.
    let who = |i: c_int| {
        let mut n = [0 as c_char; 16];
        let l = unsafe { sbx_axsw_peer(i, n.as_mut_ptr(), 16) } as usize;
        n[..l].iter().map(|&c| c as u8 as char).collect::<String>()
    };
    let la = (0..4).find(|&i| who(i) == "N0CALL").unwrap();
    let lb = (0..4).find(|&i| who(i) == "N0CALL-2").unwrap();

    // We call the third station too.
    assert!(rs[2].link.state() == ax25link::State::Disconnected);
    rs[2].link.listen(true);
    let lc = unsafe { sbx_axsw_connect(c"N0CALL-3".as_ptr(), core::ptr::null()) };
    assert!(lc >= 0 && lc != la && lc != lb, "{lc}");
    assert_eq!(
        unsafe { sbx_axsw_connect(c"N0CALL-3".as_ptr(), core::ptr::null()) },
        -1,
        "already linked"
    );
    for _ in 0..200 {
        step(&mut rs);
    }
    assert_eq!(sbx_axsw_in_use(), 3);
    assert_eq!(sbx_axsw_state(lc), 2);
    assert_eq!(sbx_axsw_state(9), -1);

    // Data both ways on all three, kept apart.
    let (mut ga, mut gb, mut gc) = (Vec::new(), Vec::new(), Vec::new());
    let (mut ra, mut rb, mut rc) = (Vec::new(), Vec::new(), Vec::new());
    assert_eq!(rs[0].link.send(b"hello from A"), 12);
    assert_eq!(rs[1].link.send(b"hello from B"), 12);
    assert_eq!(rs[2].link.send(b"hello from C"), 12);
    assert_eq!(unsafe { sbx_axsw_send(la, b"to A".as_ptr(), 4) }, 4);
    assert_eq!(unsafe { sbx_axsw_send(lb, b"to B".as_ptr(), 4) }, 4);
    assert_eq!(unsafe { sbx_axsw_send(lc, b"to C".as_ptr(), 4) }, 4);
    let mut buf = [0u8; 64];
    for _ in 0..600 {
        step(&mut rs);
        ga.extend(read_all(la));
        gb.extend(read_all(lb));
        gc.extend(read_all(lc));
        for (r, v) in rs.iter_mut().zip([&mut ra, &mut rb, &mut rc]) {
            let n = r.link.read(&mut buf);
            v.extend_from_slice(&buf[..n]);
        }
        if [&ga, &gb, &gc, &ra, &rb, &rc].iter().all(|v| !v.is_empty())
            && (0..4).all(|i| sbx_axsw_state(i) != 2 || sbx_axsw_idle(i) == 1)
        {
            break;
        }
    }
    assert_eq!(
        (ga.as_slice(), gb.as_slice(), gc.as_slice()),
        (
            &b"hello from A"[..],
            &b"hello from B"[..],
            &b"hello from C"[..]
        )
    );
    assert_eq!(
        (ra.as_slice(), rb.as_slice(), rc.as_slice()),
        (&b"to A"[..], &b"to B"[..], &b"to C"[..])
    );

    // One link closes; the others stay.
    sbx_axsw_disconnect(lb);
    for _ in 0..200 {
        step(&mut rs);
    }
    assert_eq!(sbx_axsw_state(lb), 0);
    assert_eq!(sbx_axsw_state(la), 2);
    assert_eq!(sbx_axsw_in_use(), 2);

    // Bad numbers and null pointers are harmless.
    unsafe {
        assert_eq!(sbx_axsw_send(-1, b"x".as_ptr(), 1), 0);
        assert_eq!(sbx_axsw_send(la, core::ptr::null(), 1), 0);
        assert_eq!(sbx_axsw_read(7, buf.as_mut_ptr(), 64), 0);
        assert_eq!(sbx_axsw_peer(la, core::ptr::null_mut(), 16), 0);
    }
    sbx_axsw_disconnect(99);
    // A held channel holds the frames.
    sbx_axsw_set_channel_busy(1);
    unsafe { sbx_axsw_send(la, b"held".as_ptr(), 4) };
    assert_eq!(sbx_axsw_has_tx(), 0);
    assert_eq!(
        sbx_aprs_tx_pending(),
        0,
        "the modem does not take it while the channel is busy"
    );
    sbx_axsw_set_channel_busy(0);
    assert_eq!(sbx_axsw_has_tx(), 1);
    assert_eq!(sbx_aprs_tx_pending(), 1);
    // The held frame goes out (to the first station only, as this helper
    // has one remote) and nobody sent a UI beacon.
    step_with(&mut rs[0], || {});
    assert_eq!(sbx_axsw_has_tx(), 0);
    assert!(rs.iter().all(|r| r.ui_heard.is_empty()));
    sbx_axsw_work_done();
    drop(area);
}
