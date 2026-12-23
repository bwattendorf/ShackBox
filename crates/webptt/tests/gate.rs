use webptt::sha256::{hmac, sha256};
use webptt::{command_mac, key_from_password, login_response, Gate, Op, Refused, MAX_TRIES};

fn hex(b: &[u8]) -> String {
    b.iter().map(|x| format!("{x:02x}")).collect()
}

// Published test vectors: FIPS 180-4 examples and RFC 4231.
#[test]
fn sha256_and_hmac_vectors() {
    assert_eq!(
        hex(&sha256(b"abc")),
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
    );
    assert_eq!(
        hex(&sha256(b"")),
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"
    );
    assert_eq!(
        hex(&sha256(
            b"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"
        )),
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"
    );
    assert_eq!(
        hex(&hmac(&[0x0b; 20], &[b"Hi There"])),
        "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"
    );
    assert_eq!(
        hex(&hmac(b"Jefe", &[b"what do ya ", b"want for nothing?"])),
        "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"
    );
    // A million 'a's (FIPS 180-4 long message).
    let mut s = webptt::sha256::Sha256::new();
    for _ in 0..1000 {
        s.update(&[b'a'; 1000]);
    }
    assert_eq!(
        hex(&s.finish()),
        "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"
    );
}

const SALT: [u8; 16] = *b"0123456789abcdef";

fn gate() -> (Gate, [u8; 32]) {
    let key = key_from_password(&SALT, b"correct horse");
    (Gate::new(Some(key), 1000, 60_000, 30_000), key)
}

fn login(g: &mut Gate, key: &[u8; 32], now: u32) -> [u8; 16] {
    let ch = g.challenge(now, [now as u8; 16]).unwrap();
    g.login(now, &login_response(key, &ch)).unwrap();
    ch
}

#[test]
fn login_ptt_and_heartbeat() {
    let (mut g, key) = gate();
    assert!(!g.ptt(0));
    let ch = login(&mut g, &key, 100);
    g.command(
        200,
        1,
        Op::PttOn.code(),
        &command_mac(&key, &ch, 1, Op::PttOn),
    )
    .unwrap();
    assert!(g.ptt(300));
    // Keep-alives hold it.
    for (k, t) in (2..20).zip((900..).step_by(800)) {
        g.command(
            t,
            k,
            Op::KeepAlive.code(),
            &command_mac(&key, &ch, k, Op::KeepAlive),
        )
        .unwrap();
        assert!(g.ptt(t + 700), "at {t}");
    }
    // The page goes quiet: PTT drops after the heartbeat time and stays
    // down even when commands come back, until a new PTT on.
    let t = 900 + 18 * 800;
    assert!(!g.ptt(t + 1000));
    g.command(
        t + 1100,
        30,
        Op::KeepAlive.code(),
        &command_mac(&key, &ch, 30, Op::KeepAlive),
    )
    .unwrap();
    assert!(!g.ptt(t + 1200));
    g.command(
        t + 1300,
        31,
        Op::PttOn.code(),
        &command_mac(&key, &ch, 31, Op::PttOn),
    )
    .unwrap();
    assert!(g.ptt(t + 1400));
    g.command(
        t + 1500,
        32,
        Op::PttOff.code(),
        &command_mac(&key, &ch, 32, Op::PttOff),
    )
    .unwrap();
    assert!(!g.ptt(t + 1600));
}

#[test]
fn key_down_limit() {
    let (mut g, key) = gate();
    let ch = login(&mut g, &key, 0);
    g.command(
        10,
        1,
        Op::PttOn.code(),
        &command_mac(&key, &ch, 1, Op::PttOn),
    )
    .unwrap();
    // Keep-alives every 500 ms, PTT on all along: it drops at 60 s.
    let mut k = 2;
    let mut t = 10;
    while t < 70_000 {
        t += 500;
        g.command(
            t,
            k,
            Op::KeepAlive.code(),
            &command_mac(&key, &ch, k, Op::KeepAlive),
        )
        .unwrap();
        k += 1;
        assert_eq!(g.ptt(t), t < 60_010, "at {t}");
    }
}

#[test]
fn forged_replayed_and_wrong_commands() {
    let (mut g, key) = gate();
    let ch = login(&mut g, &key, 0);
    let on = command_mac(&key, &ch, 5, Op::PttOn);
    // Another op with this MAC, another counter, or a flipped bit: refused.
    assert_eq!(
        g.command(1, 5, Op::KeepAlive.code(), &on),
        Err(Refused::Wrong)
    );
    assert_eq!(g.command(1, 6, Op::PttOn.code(), &on), Err(Refused::Wrong));
    let mut bad = on;
    bad[3] ^= 1;
    assert_eq!(g.command(1, 5, Op::PttOn.code(), &bad), Err(Refused::Wrong));
    assert!(!g.ptt(2));
    g.command(3, 5, Op::PttOn.code(), &on).unwrap();
    assert!(g.ptt(4));
    // The same command again (a replay) and an older one: refused.
    assert_eq!(
        g.command(5, 5, Op::PttOn.code(), &on),
        Err(Refused::OldCounter)
    );
    let old = command_mac(&key, &ch, 4, Op::PttOff);
    assert_eq!(
        g.command(5, 4, Op::PttOff.code(), &old),
        Err(Refused::OldCounter)
    );
    assert!(g.ptt(6));
    assert_eq!(g.command(7, 9, 7, &[0; 16]), Err(Refused::BadOp));
    // A key made from another password cannot command this gate.
    let other = key_from_password(&SALT, b"wrong horse");
    assert_eq!(
        g.command(
            8,
            10,
            Op::PttOff.code(),
            &command_mac(&other, &ch, 10, Op::PttOff)
        ),
        Err(Refused::Wrong)
    );
    // Log out: PTT drops; commands need a new login.
    g.command(
        9,
        11,
        Op::Logout.code(),
        &command_mac(&key, &ch, 11, Op::Logout),
    )
    .unwrap();
    assert!(!g.ptt(10));
    assert_eq!(
        g.command(
            11,
            12,
            Op::PttOn.code(),
            &command_mac(&key, &ch, 12, Op::PttOn)
        ),
        Err(Refused::NotLoggedIn)
    );
}

#[test]
fn a_new_challenge_ends_the_old_session() {
    let (mut g, key) = gate();
    let ch = login(&mut g, &key, 0);
    g.command(
        1,
        1,
        Op::PttOn.code(),
        &command_mac(&key, &ch, 1, Op::PttOn),
    )
    .unwrap();
    assert!(g.ptt(2));
    // Someone (or the same page reloaded) asks for a challenge.
    let ch2 = g.challenge(3, [9; 16]).unwrap();
    assert!(!g.ptt(4));
    assert_eq!(
        g.command(
            5,
            2,
            Op::PttOn.code(),
            &command_mac(&key, &ch, 2, Op::PttOn)
        ),
        Err(Refused::NotLoggedIn)
    );
    // A response for the old challenge does not log in.
    assert_eq!(g.login(6, &login_response(&key, &ch)), Err(Refused::Wrong));
    assert_eq!(
        g.login(6, &login_response(&key, &ch2)),
        Err(Refused::NoChallenge),
        "the wrong try used it up"
    );
}

#[test]
fn lockout_after_wrong_logins_and_no_password() {
    let (mut g, key) = gate();
    for k in 0..MAX_TRIES {
        g.challenge(k, [k as u8; 16]).unwrap();
        assert_eq!(g.login(k, &[0; 32]), Err(Refused::Wrong));
    }
    assert_eq!(g.challenge(100, [1; 16]), Err(Refused::LockedOut));
    assert_eq!(g.challenge(29_000, [1; 16]), Err(Refused::LockedOut));
    // After the wait it works again.
    login(&mut g, &key, 31_000);
    assert!(g.logged_in());
    // No password set: nothing at all.
    let mut none = Gate::new(None, 1000, 60_000, 30_000);
    assert_eq!(none.challenge(0, [1; 16]), Err(Refused::NoPassword));
    assert!(!none.ptt(1));
    // Changing the password logs everyone out.
    g.set_key(Some(key_from_password(&SALT, b"new")));
    assert!(!g.logged_in());
}

#[test]
fn clock_wraps() {
    // The millisecond clock wraps every 49.7 days.
    let (mut g, key) = gate();
    let t0 = u32::MAX - 300;
    let ch = login(&mut g, &key, t0);
    g.command(
        t0 + 10,
        1,
        Op::PttOn.code(),
        &command_mac(&key, &ch, 1, Op::PttOn),
    )
    .unwrap();
    assert!(g.ptt(t0.wrapping_add(600)));
    assert!(!g.ptt(t0.wrapping_add(1200)));
}

/// The values the browser-side script (web/webptt.js) must give; its
/// node test checks the same strings.
#[test]
fn shared_vectors_with_the_page_script() {
    let key = key_from_password(&SALT, b"correct horse");
    assert_eq!(
        hex(&key),
        include_str!("../../../web/test/webptt.vectors")
            .lines()
            .next()
            .unwrap()
    );
    let ch = *b"CHALLENGE-16BYTE";
    let lines: Vec<&str> = include_str!("../../../web/test/webptt.vectors")
        .lines()
        .collect();
    assert_eq!(hex(&login_response(&key, &ch)), lines[1]);
    assert_eq!(hex(&command_mac(&key, &ch, 7, Op::PttOn)), lines[2]);
}

#[test]
fn session_only_while_logged_in() {
    let (mut g, key) = gate();
    assert_eq!(g.session(), None);
    let ch = login(&mut g, &key, 10);
    assert_eq!(g.session(), Some((key, ch)));
    // A new challenge ends it, so the old session's streams stop verifying.
    g.challenge(20, [9; 16]).unwrap();
    assert_eq!(g.session(), None);
    let ch = login(&mut g, &key, 30);
    assert_eq!(g.session(), Some((key, ch)));
    g.set_key(None);
    assert_eq!(g.session(), None);
}
