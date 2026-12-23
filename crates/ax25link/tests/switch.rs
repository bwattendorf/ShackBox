//! A switch with several links against callers that are plain links: each
//! caller gets its own link and its own data, a caller beyond the last link is
//! refused, and a freed link is used again.
use aprs::ax25::Addr;
use ax25link::switch::Switch;
use ax25link::{Config, Event, Link, Reason, State};

fn call(s: &str) -> Addr {
    Addr::parse(s).unwrap()
}

fn caller(s: &str) -> Link {
    Link::new(call(s), Config::DEFAULT)
}

/// Move frames between the switch and every caller, and let time pass.
fn run(sw: &mut Switch<3>, callers: &mut [Link], ms: u32) {
    let mut buf = [0u8; 400];
    for _ in 0..ms / 50 {
        for _ in 0..6 {
            // Everything the callers send reaches the switch; everything the
            // switch sends reaches every caller (each ignores what is not
            // for it, as on a shared channel).
            for c in callers.iter_mut() {
                while let Some(n) = c.poll_tx(&mut buf) {
                    sw.rx_frame(&buf[..n]);
                }
            }
            while let Some(n) = sw.poll_tx(&mut buf) {
                for c in callers.iter_mut() {
                    c.rx_frame(&buf[..n]);
                }
            }
        }
        sw.tick(50);
        for c in callers.iter_mut() {
            c.tick(50);
        }
    }
}

fn server() -> Switch<3> {
    let mut sw = Switch::<3>::new();
    assert!(sw.set_call(call("W1BAW-1")));
    sw.listen(true);
    sw
}

fn read_all(l: &mut Link) -> Vec<u8> {
    let mut v = Vec::new();
    let mut b = [0u8; 64];
    loop {
        let n = l.read(&mut b);
        if n == 0 {
            return v;
        }
        v.extend_from_slice(&b[..n]);
    }
}

#[test]
fn three_callers_each_get_a_link_and_their_own_data() {
    let mut sw = server();
    let mut cs = [caller("N1AAA"), caller("N2BBB-3"), caller("N3CCC")];
    for c in cs.iter_mut() {
        assert!(c.connect(call("W1BAW-1"), &[]));
    }
    run(&mut sw, &mut cs, 3000);
    assert_eq!(sw.in_use(), 3);
    for c in &cs {
        assert_eq!(c.state(), State::Connected);
    }
    // Each caller's text arrives on a different link, and the reply to each
    // goes only to that caller.
    for (c, msg) in cs
        .iter_mut()
        .zip([&b"from one"[..], b"from two", b"from three"])
    {
        assert_eq!(c.send(msg), msg.len());
    }
    run(&mut sw, &mut cs, 3000);
    let mut got: Vec<(String, Vec<u8>)> = Vec::new();
    for i in 0..3 {
        let l = sw.link_mut(i).unwrap();
        got.push((l.peer().call_str().to_string(), read_all(l)));
    }
    for (peer, text) in &got {
        let want: &[u8] = match peer.as_str() {
            "N1AAA" => b"from one",
            "N2BBB" => b"from two",
            "N3CCC" => b"from three",
            other => panic!("unexpected peer {other}"),
        };
        assert_eq!(text, want, "link for {peer}");
    }
    for i in 0..3 {
        let l = sw.link_mut(i).unwrap();
        let reply = format!("hello {}", l.peer().call_str());
        assert_eq!(l.send(reply.as_bytes()), reply.len());
    }
    run(&mut sw, &mut cs, 4000);
    for (c, who) in cs.iter_mut().zip(["N1AAA", "N2BBB", "N3CCC"]) {
        assert_eq!(read_all(c), format!("hello {who}").into_bytes());
    }
}

#[test]
fn a_fourth_caller_is_refused_and_a_freed_link_is_used_again() {
    let mut sw = server();
    let mut cs = [
        caller("N1AAA"),
        caller("N2BBB"),
        caller("N3CCC"),
        caller("N4DDD"),
    ];
    for c in cs.iter_mut().take(3) {
        c.connect(call("W1BAW-1"), &[]);
    }
    run(&mut sw, &mut cs, 3000);
    assert_eq!(sw.in_use(), 3);
    cs[3].connect(call("W1BAW-1"), &[]);
    run(&mut sw, &mut cs, 3000);
    assert_eq!(cs[3].state(), State::Disconnected);
    assert_eq!(
        std::iter::from_fn(|| cs[3].poll_event()).last(),
        Some(Event::Disconnected(Reason::Refused))
    );
    // The first three are undisturbed.
    for c in cs.iter().take(3) {
        assert_eq!(c.state(), State::Connected);
    }
    // One leaves; the fourth can now connect.
    cs[1].disconnect();
    run(&mut sw, &mut cs, 3000);
    assert_eq!(sw.in_use(), 2);
    cs[3].connect(call("W1BAW-1"), &[]);
    run(&mut sw, &mut cs, 3000);
    assert_eq!(cs[3].state(), State::Connected);
    assert_eq!(sw.in_use(), 3);
}

#[test]
fn a_caller_that_is_already_linked_does_not_take_a_second_link() {
    let mut sw = server();
    let mut cs = [caller("N1AAA")];
    cs[0].connect(call("W1BAW-1"), &[]);
    run(&mut sw, &mut cs, 2000);
    assert_eq!(sw.in_use(), 1);
    // A repeated SABM from the same station is the same link (reset), not a
    // new one.
    let mut again = caller("N1AAA");
    again.connect(call("W1BAW-1"), &[]);
    let mut buf = [0u8; 400];
    while let Some(n) = again.poll_tx(&mut buf) {
        sw.rx_frame(&buf[..n]);
    }
    assert_eq!(sw.in_use(), 1);
}

#[test]
fn outgoing_connects_use_free_links_and_not_the_same_station_twice() {
    let mut sw = server();
    let mut cs = [caller("N9XXX")];
    cs[0].listen(true);
    let i = sw.connect(call("N9XXX"), &[]).expect("a free link");
    assert_eq!(
        sw.connect(call("N9XXX"), &[]),
        None,
        "already linked to that station"
    );
    run(&mut sw, &mut cs, 3000);
    assert_eq!(sw.link(i).unwrap().state(), State::Connected);
    assert!(sw.connect(call("N8YYY"), &[]).is_some());
    assert!(sw.connect(call("N7ZZZ"), &[]).is_some());
    assert_eq!(sw.connect(call("N6WWW"), &[]), None, "all three in use");
    // Settings only change while everything is idle.
    assert!(!sw.set_call(call("K1ABC")));
    assert!(!sw.set_config(Config::DEFAULT));
}

#[test]
fn transmit_takes_the_links_in_turn() {
    let mut sw = server();
    let mut cs = [caller("N1AAA"), caller("N2BBB"), caller("N3CCC")];
    for c in cs.iter_mut() {
        c.connect(call("W1BAW-1"), &[]);
    }
    run(&mut sw, &mut cs, 3000);
    // Plenty queued on two links, each with room for several frames: they
    // must alternate, not send one link's frames first.
    let big = [b'x'; 600];
    let who: Vec<usize> = (0..3)
        .filter(|&i| sw.link(i).unwrap().peer().call_str() != "N2BBB")
        .collect();
    for &i in &who {
        sw.link_mut(i).unwrap().send(&big);
    }
    let mut buf = [0u8; 400];
    let mut order = Vec::new();
    for _ in 0..4 {
        let n = sw.poll_tx(&mut buf).expect("a frame");
        order.push(
            aprs::ax25::Frame::decode(&buf[..n])
                .unwrap()
                .dst
                .call_str()
                .to_string(),
        );
    }
    assert_ne!(order[0], order[1], "{order:?}");
    assert_ne!(order[1], order[2], "{order:?}");
    assert_ne!(order[2], order[3], "{order:?}");
}

#[test]
fn settings_refused_while_busy_change_nothing_on_the_idle_links() {
    let mut sw = server();
    let mut cs = [caller("N1AAA"), caller("N2BBB"), caller("N3CCC")];
    for c in cs.iter_mut() {
        c.connect(call("W1BAW-1"), &[]);
    }
    run(&mut sw, &mut cs, 3000);
    // Leave only the last link busy, so a change that stops at the first
    // refusal would already have altered the idle ones before it.
    cs[0].disconnect();
    cs[1].disconnect();
    run(&mut sw, &mut cs, 3000);
    assert_eq!(sw.in_use(), 1);
    assert_eq!(sw.link(2).unwrap().state(), State::Connected);
    assert!(!sw.set_call(call("K1ABC")));
    assert!(!sw.set_config(Config {
        window: 2,
        ..Config::DEFAULT
    }));
    for i in 0..3 {
        assert_eq!(
            sw.link(i).unwrap().local().call_str(),
            "W1BAW",
            "link {i} kept our call"
        );
    }
    // Once idle, the change applies to every link.
    cs[2].disconnect();
    run(&mut sw, &mut cs, 3000);
    assert_eq!(sw.in_use(), 0);
    assert!(sw.set_call(call("K1ABC")));
    for i in 0..3 {
        assert_eq!(sw.link(i).unwrap().local().call_str(), "K1ABC");
    }
}

#[test]
fn a_switch_made_in_place_over_junk_works_as_a_new_one() {
    // The memory holds junk first, as a lent work area may.
    let mut mem: Box<core::mem::MaybeUninit<Switch<3>>> =
        Box::new(core::mem::MaybeUninit::uninit());
    unsafe {
        core::ptr::write_bytes(
            mem.as_mut_ptr().cast::<u8>(),
            0xA5,
            core::mem::size_of::<Switch<3>>(),
        )
    };
    unsafe { Switch::init_at(mem.as_mut_ptr()) };
    let made = unsafe { mem.assume_init_mut() };
    let mut new = Switch::<3>::new();
    for sw in [&mut *made, &mut new] {
        assert_eq!(sw.links(), 3);
        assert_eq!(sw.in_use(), 0);
        assert!((0..3).all(|i| sw.link(i).is_some_and(|l| l.state() == State::Disconnected)));
        assert!(!sw.has_tx());
        assert!(sw.poll_event().is_none());
    }
    // Both serve two callers alike, frame for frame.
    let mut out = Vec::new();
    for sw in [made, &mut new] {
        assert!(sw.set_call(call("W1BAW-1")));
        sw.listen(true);
        let mut callers = [caller("N0CALL"), caller("K1ABC-2")];
        for c in callers.iter_mut() {
            assert!(c.connect(call("W1BAW-1"), &[]));
        }
        run(sw, &mut callers, 2000);
        assert_eq!(sw.in_use(), 2);
        assert!(callers.iter().all(|c| c.state() == State::Connected));
        let mut ev = Vec::new();
        while let Some(e) = sw.poll_event() {
            ev.push(e);
        }
        out.push(ev);
    }
    assert_eq!(out[0], out[1]);
}
