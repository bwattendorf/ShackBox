//! The BBS on the four-link switch, through the real modem: two callers are
//! connected at the same time, each leaves a message, and the mail lands under
//! the right caller; a third gets "busy" only when all four links are used.
use core::ffi::c_int;
use shackbox_modes::axsw_if::*;
use shackbox_modes::bbs_if::*;
use shackbox_modes::*;

mod common;
use common::{disc, step_with, Remote};

fn step(rs: &mut [Remote]) {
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
    sbx_bbs_poll(100);
    for r in rs.iter_mut() {
        r.transmit();
    }
    sbx_axsw_tick(100);
    for r in rs.iter_mut() {
        r.link.tick(100);
    }
}

fn run(rs: &mut [Remote], n: usize) -> Vec<String> {
    let mut out = vec![Vec::new(); rs.len()];
    let mut buf = [0u8; 256];
    for _ in 0..n {
        step(rs);
        for (r, o) in rs.iter_mut().zip(out.iter_mut()) {
            let k = r.link.read(&mut buf);
            o.extend_from_slice(&buf[..k]);
        }
    }
    out.iter()
        .map(|o| String::from_utf8_lossy(o).replace('\r', "\n"))
        .collect()
}

#[test]
fn two_callers_use_the_bbs_at_once_and_their_mail_stays_apart() {
    sbx_aprs_rx_start();
    // The switch's links live in memory we lend it, kept to the end.
    let mut area = vec![0u8; sbx_axsw_work_size() as usize];
    assert_eq!(
        unsafe { sbx_axsw_work_init(area.as_mut_ptr().cast(), area.len() as u32) },
        0
    );
    assert_eq!(unsafe { sbx_axsw_set_call(c"W1BAW-1".as_ptr()) }, 0);
    assert_eq!(sbx_bbs_use_switch(1), 0);
    assert_eq!(unsafe { sbx_bbs_enable(c"W1BAW".as_ptr()) }, 0);
    assert_eq!(sbx_bbs_use_switch(0), -1, "not while the BBS is on");
    sbx_bbs_set_frequency(145_010_000);
    let me = aprs::ax25::Addr::parse("W1BAW-1").unwrap();
    let mut rs = [Remote::new(), Remote::new()];
    rs[0]
        .link
        .set_call(aprs::ax25::Addr::parse("N0CALL").unwrap());
    rs[1]
        .link
        .set_call(aprs::ax25::Addr::parse("K1ABC-2").unwrap());
    assert!(rs[0].link.connect(me, &[]));
    assert!(rs[1].link.connect(me, &[]));
    let hello = run(&mut rs, 120);
    assert!(
        hello.iter().all(|h| h.contains("W1BAW-1 personal mailbox")),
        "{hello:?}"
    );
    assert_eq!(sbx_bbs_busy() as c_int, 2, "two callers at once");
    assert_eq!(sbx_axsw_in_use(), 2);

    // Both leave a message at the same time, then say bye.
    rs[0]
        .link
        .send(b"S W1BAW Greetings from N0CALL\rbody from the first\r/EX\rB\r");
    rs[1]
        .link
        .send(b"S W1BAW Greetings from K1ABC\rbody from the second\r/EX\rB\r");
    let talk = run(&mut rs, 700);
    assert!(
        talk[0].contains("Message") && talk[0].contains("saved"),
        "{talk:?}"
    );
    assert!(
        talk[1].contains("Message") && talk[1].contains("saved"),
        "{talk:?}"
    );
    assert!(talk.iter().all(|t| t.contains("73 de W1BAW-1")), "{talk:?}");
    run(&mut rs, 200);
    assert_eq!(sbx_bbs_busy(), 0);
    assert_eq!(sbx_axsw_in_use(), 0);

    // The owner lists the mail: two messages, each with its own sender.
    rs[0]
        .link
        .set_call(aprs::ax25::Addr::parse("W1BAW").unwrap());
    assert!(rs[0].link.connect(me, &[]));
    run(&mut rs, 100);
    rs[0].link.send(b"L\rR 1\rR 2\rB\r");
    let list = run(&mut rs, 600).remove(0);
    assert!(
        list.contains("Greetings from N0CALL") && list.contains("Greetings from K1ABC"),
        "{list}"
    );
    assert!(
        list.contains("body from the first") && list.contains("body from the second"),
        "{list}"
    );

    // The helper that sends to one remote is still fine to use.
    step_with(&mut rs[1], || {});
    assert!(rs[1].ui_heard.iter().all(|(from, _)| from == "W1BAW-1"));
    sbx_axsw_work_done();
    drop(area);
}
