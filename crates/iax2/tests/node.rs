//! What a real node needs beyond the RFC's call set-up: call tokens, a full
//! voice frame first, echoed timestamps, text frames.
use iax2::call::{Call, Config, Recv, Role, State};
use iax2::frames::{self, frametype, iax, FullHeader};
use iax2::ie::{id, Elements, Writer};

fn sent(c: &mut Call, now: u32) -> Vec<Vec<u8>> {
    let mut v = vec![];
    let mut b = [0u8; 512];
    while let Some(n) = c.drain(now, &mut b) {
        v.push(b[..n].to_vec());
    }
    v
}

fn token_frame(dest: u16, token: &[u8]) -> Vec<u8> {
    let mut p = [0u8; 300];
    let mut w = Writer::new(&mut p);
    w.put(id::CALLTOKEN, token).unwrap();
    let n = w.len();
    let h = FullHeader {
        source_call: 0,
        dest_call: dest,
        retransmit: false,
        timestamp: 0,
        oseqno: 0,
        iseqno: 1,
        frametype: frametype::IAX,
        subclass_power: false,
        subclass: iax::CALLTOKEN,
    };
    let mut o = [0u8; 400];
    let n = frames::build_full(&mut o, &h, &p[..n]).unwrap();
    o[..n].to_vec()
}

fn up() -> (Call, Call) {
    let mut a = Call::new(Role::Caller, 7, 0, Config::default());
    let mut b = Call::new(Role::Answerer, 9, 0, Config::default());
    a.new_call_from(0, b"radio", b"2000", b"63001").unwrap();
    pump(&mut a, &mut b, 1);
    b.accept(2).unwrap();
    b.answer(2).unwrap();
    pump(&mut a, &mut b, 3);
    assert_eq!((a.state(), b.state()), (State::Up, State::Up));
    (a, b)
}

fn pump(a: &mut Call, b: &mut Call, now: u32) {
    let mut m = [0u8; 320];
    for _ in 0..8 {
        for d in sent(a, now) {
            b.recv(&d, now, &mut m);
        }
        for d in sent(b, now) {
            a.recv(&d, now, &mut m);
        }
    }
}

#[test]
fn call_token_is_answered_with_the_same_new() {
    for len in [0usize, 1, 51, 255] {
        let token: Vec<u8> = (0..len).map(|i| i as u8).collect();
        let mut m = [0u8; 320];
        let mut c = Call::new(Role::Caller, 7, 0, Config::default());
        c.new_call_from(0, b"radio", b"2000", b"63001").unwrap();
        let first = sent(&mut c, 0).remove(0);
        let (_, p) = frames::parse_full(&first).unwrap();
        assert_eq!(Elements::find(p, id::CALLTOKEN).unwrap().unwrap().data, b"");
        // another call's token is not ours
        c.recv(&token_frame(8, &token), 5, &mut m);
        assert!(sent(&mut c, 5).is_empty());
        c.recv(&token_frame(7, &token), 5, &mut m);
        let again = sent(&mut c, 5);
        assert_eq!(again.len(), 1);
        let (h, p) = frames::parse_full(&again[0]).unwrap();
        assert_eq!(
            (h.oseqno, h.iseqno, h.dest_call, h.subclass),
            (0, 0, 0, iax::NEW)
        );
        assert_eq!(
            Elements::find(p, id::CALLTOKEN).unwrap().unwrap().data,
            &token[..]
        );
        assert_eq!(
            Elements::find(p, id::CALLING_NUMBER).unwrap().unwrap().data,
            b"63001"
        );
        assert_eq!(
            Elements::find(p, id::CALLED_NUMBER).unwrap().unwrap().data,
            b"2000"
        );
        // no endless loop of tokens
        let n = (0..20)
            .map(|i| {
                c.recv(&token_frame(7, &token), 6 + i, &mut m);
                sent(&mut c, 6 + i).len()
            })
            .sum::<usize>();
        assert_eq!(n, 2);
        assert_eq!(c.remote_call(), 0);
    }
}

#[test]
fn voice_starts_with_a_full_frame_and_again_at_each_wrap() {
    let (mut a, mut b) = up();
    let mut o = [0u8; 400];
    let mut m = [0u8; 320];
    let mut full = vec![];
    for i in 0..7000u32 {
        let now = 100 + i * 20;
        let n = a.send_voice(now, &[i as u8; 160], &mut o).unwrap();
        if n == 172 {
            full.push(now >> 16);
        } else {
            assert_eq!(n, 164);
        }
        assert_eq!(b.recv(&o[..n], now, &mut m), Recv::Voice(160));
        assert_eq!(m[..160], [i as u8; 160]);
        for d in sent(&mut b, now) {
            a.recv(&d, now, &mut m);
        }
        assert!(sent(&mut a, now).is_empty());
    }
    assert_eq!(full, [0, 1, 2]);
    assert_eq!(a.state(), State::Up);
}

#[test]
fn ack_and_pong_return_the_timestamp() {
    let (mut a, mut b) = up();
    let mut m = [0u8; 320];
    a.ping(5000).unwrap();
    let ping = sent(&mut a, 5000).remove(0);
    let ts = frames::parse_full(&ping).unwrap().0.timestamp;
    assert_eq!(b.recv(&ping, 9000, &mut m), Recv::Ping);
    let back = sent(&mut b, 9000);
    assert_eq!(back.len(), 2);
    for d in back {
        assert_eq!(frames::parse_full(&d).unwrap().0.timestamp, ts);
    }
}

#[test]
fn text_goes_through_and_its_nuls_do_not() {
    let (mut a, mut b) = up();
    let mut m = [0u8; 320];
    for (t, want) in [
        (&b"K * 63001 1 0"[..], 13usize),
        (b"L\0", 1),
        (b"\0\0", 0),
        (b"", 0),
    ] {
        a.send_text(50, t).unwrap();
        let d = sent(&mut a, 50).remove(0);
        assert_eq!(d.last(), Some(&0));
        assert_eq!(b.recv(&d, 50, &mut m), Recv::Text(want));
        assert_eq!(m[..want], t[..want]);
        pump(&mut b, &mut a, 51);
    }
    let mut idle = Call::new(Role::Caller, 1, 0, Config::default());
    assert!(idle.send_text(0, b"x").is_err());
}
