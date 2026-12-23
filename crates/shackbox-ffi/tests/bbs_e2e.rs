//! The BBS C interface through the real modem: a caller ("N0CALL") connects
//! to the BBS ("W1BAW-1"), leaves and reads mail, and the safety rules hold.
use core::ffi::{c_int, c_void};
use shackbox_modes::ax25_if::*;
use shackbox_modes::bbs_if::*;
use shackbox_modes::*;

mod common;
use common::{step_with, Remote};

fn step(r: &mut Remote) {
    step_with(r, || sbx_bbs_poll(100));
}

/// Run `n` steps, collecting what the caller reads from the BBS.
fn run(r: &mut Remote, n: usize) -> String {
    let mut out = Vec::new();
    let mut buf = [0u8; 256];
    for _ in 0..n {
        step(r);
        let k = r.link.read(&mut buf);
        out.extend_from_slice(&buf[..k]);
    }
    String::from_utf8_lossy(&out).replace('\r', "\n")
}

// A message store in C-callback form, backed by a Vec (what the SD card
// would be).
struct Mem {
    msgs: Vec<SbxBbsMsg>,
    next: u16,
}

unsafe extern "C" fn count(ctx: *mut c_void) -> c_int {
    unsafe { &*(ctx as *mut Mem) }.msgs.len() as c_int
}
unsafe extern "C" fn load(ctx: *mut c_void, i: c_int, out: *mut SbxBbsMsg) -> c_int {
    let m = unsafe { &*(ctx as *mut Mem) };
    match m.msgs.get(i as usize) {
        Some(x) => {
            unsafe { *out = *x };
            0
        }
        None => 1,
    }
}
unsafe extern "C" fn add(ctx: *mut c_void, msg: *mut SbxBbsMsg) -> c_int {
    let m = unsafe { &mut *(ctx as *mut Mem) };
    unsafe { (*msg).number = m.next };
    m.next += 1;
    m.msgs.push(unsafe { *msg });
    0
}
unsafe extern "C" fn remove(ctx: *mut c_void, i: c_int) -> c_int {
    let m = unsafe { &mut *(ctx as *mut Mem) };
    if (i as usize) < m.msgs.len() {
        m.msgs.remove(i as usize);
        0
    } else {
        1
    }
}
unsafe extern "C" fn set_read(ctx: *mut c_void, i: c_int) -> c_int {
    let m = unsafe { &mut *(ctx as *mut Mem) };
    match m.msgs.get_mut(i as usize) {
        Some(x) => {
            x.read = 1;
            0
        }
        None => 1,
    }
}

fn cstr(a: &[core::ffi::c_char]) -> String {
    a.iter()
        .take_while(|&&c| c != 0)
        .map(|&c| c as u8 as char)
        .collect()
}

#[test]
fn the_bbs_takes_mail_through_the_modem_and_keeps_its_rules() {
    sbx_aprs_rx_start();
    // Not enabled before the link has a callsign.
    assert_eq!(unsafe { sbx_bbs_enable(c"W1BAW".as_ptr()) }, -1);
    assert_eq!(unsafe { sbx_ax25_set_call(c"W1BAW-1".as_ptr()) }, 0);
    assert_eq!(unsafe { sbx_bbs_enable(c"W1BAW".as_ptr()) }, 0);

    // Messages go to the C-side store.
    let mut mem = Mem {
        msgs: Vec::new(),
        next: 1,
    };
    let ops = SbxBbsStoreOps {
        ctx: &mut mem as *mut Mem as *mut c_void,
        count: Some(count),
        load: Some(load),
        add: Some(add),
        remove: Some(remove),
        set_read: Some(set_read),
    };
    assert_eq!(unsafe { sbx_bbs_set_store(&ops) }, 0);

    let mut r = Remote::new();

    // 1. Frequency unknown: refused, whatever the band plan says.
    assert_eq!(sbx_bbs_allowed(), 0);
    r.link
        .connect(aprs::ax25::Addr::parse("W1BAW-1").unwrap(), &[]);
    run(&mut r, 50);
    assert_eq!(r.link.state(), ax25link::State::Disconnected);
    assert_eq!(sbx_bbs_busy(), 0);

    // 2. HF is off by default; 2 m is on.
    sbx_bbs_set_frequency(14_100_000);
    assert_eq!(sbx_bbs_allowed(), 0);
    r.link
        .connect(aprs::ax25::Addr::parse("W1BAW-1").unwrap(), &[]);
    run(&mut r, 50);
    assert_eq!(r.link.state(), ax25link::State::Disconnected);
    sbx_bbs_set_frequency(145_010_000);
    assert_eq!(sbx_bbs_allowed(), 1);

    // 3. A caller connects, leaves a message, lists, and says bye.
    assert!(r
        .link
        .connect(aprs::ax25::Addr::parse("W1BAW-1").unwrap(), &[]));
    let hello = run(&mut r, 60);
    assert_eq!(r.link.state(), ax25link::State::Connected);
    assert!(hello.contains("W1BAW-1 personal mailbox"), "{hello}");
    assert_eq!(sbx_bbs_busy(), 1);
    r.link
        .send(b"S W1BAW Hi from the road\rtesting 1 2 3\r/EX\rB\r");
    let talk = run(&mut r, 400);
    assert!(talk.contains("Message 1 saved"), "{talk}");
    assert!(talk.contains("73 de W1BAW-1"), "{talk}");
    // BBS hung up after bye.
    run(&mut r, 100);
    assert_eq!(r.link.state(), ax25link::State::Disconnected);
    assert_eq!(sbx_bbs_busy(), 0);
    // The message is in the C store, as C text.
    assert_eq!(mem.msgs.len(), 1);
    assert_eq!(cstr(&mem.msgs[0].from), "N0CALL");
    assert_eq!(cstr(&mem.msgs[0].to), "W1BAW");
    assert_eq!(cstr(&mem.msgs[0].subject), "Hi from the road");
    assert_eq!(cstr(&mem.msgs[0].body), "testing 1 2 3\r");

    // 4. The caller is not the owner and cannot read it back as "to W1BAW".
    r.link
        .connect(aprs::ax25::Addr::parse("W1BAW-1").unwrap(), &[]);
    run(&mut r, 60);
    r.link.send(b"L\rR 1\rB\r");
    let t = run(&mut r, 400);
    assert!(
        t.contains("N0CALL>W1BAW Hi from the road"),
        "they sent it, so they see it: {t}"
    );
    run(&mut r, 100);

    // 5. Moving out of the band drops a caller in mid-session.
    r.link
        .connect(aprs::ax25::Addr::parse("W1BAW-1").unwrap(), &[]);
    run(&mut r, 60);
    assert_eq!(r.link.state(), ax25link::State::Connected);
    sbx_bbs_set_frequency(7_100_000);
    run(&mut r, 150);
    assert_eq!(r.link.state(), ax25link::State::Disconnected);
    assert_eq!(sbx_bbs_busy(), 0);

    // 6. The operator can add a range, and clearing it locks everything.
    sbx_bbs_allow_clear();
    assert_eq!(sbx_bbs_allowed(), 0);
    sbx_bbs_set_frequency(145_010_000);
    assert_eq!(sbx_bbs_allowed(), 0, "cleared means nothing is allowed");
    assert_eq!(sbx_bbs_allow_add(144_000_000, 148_000_000), 0);
    assert_eq!(sbx_bbs_allow_add(5, 1), -1);
    assert_eq!(sbx_bbs_allowed(), 1);

    // 6b. HF is a separate, deliberate step, and only the 97.221(b) segments.
    sbx_bbs_allow_clear();
    assert_eq!(sbx_bbs_allow_hf_automatic(), 0);
    for (f, ok) in [
        (14_097_000, 1),
        (3_590_000, 1),
        (28_150_000, 1),
        (14_100_000, 0),
        (14_230_000, 0),
        (145_010_000, 0),
    ] {
        sbx_bbs_set_frequency(f);
        assert_eq!(sbx_bbs_allowed(), ok, "{f}");
    }
    // A second call would overflow the list: refused, nothing half-added.
    assert_eq!(sbx_bbs_allow_hf_automatic(), -1);
    sbx_bbs_set_frequency(14_097_000);
    assert_eq!(sbx_bbs_allowed(), 1);
    sbx_bbs_allow_clear();
    assert_eq!(sbx_bbs_allow_add(144_100_000, 148_000_000), 0);
    sbx_bbs_set_frequency(145_010_000);

    // 7. An ID went out at the end of each contact: a UI frame from our call.
    let ids = r
        .ui_heard
        .iter()
        .filter(|(from, info)| from == "W1BAW" && info.starts_with(b"BBS W1BAW-1"))
        .count();
    assert!(
        ids >= 3,
        "an ID after each of the three contacts, heard {ids}"
    );

    // 8. Disabling closes the door.
    sbx_bbs_disable();
    r.link
        .connect(aprs::ax25::Addr::parse("W1BAW-1").unwrap(), &[]);
    run(&mut r, 50);
    assert_eq!(r.link.state(), ax25link::State::Disconnected);
}
