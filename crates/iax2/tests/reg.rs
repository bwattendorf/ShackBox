//! The registration exchange (RFC 5456 section 6.9): REGREQ -> REGAUTH ->
//! REGREQ (MD5) -> REGACK, over a clean link and a lossy one, plus a
//! wrong-password rejection.

use iax2::reg::{Config, Recv, Registrant, Registrar, State};

struct Link {
    to_srv: Vec<Vec<u8>>,
    to_cli: Vec<Vec<u8>>,
    loss_pct: u32,
    rng: u64,
    dropped: u32,
}

impl Link {
    fn new(loss_pct: u32) -> Self {
        Link {
            to_srv: Vec::new(),
            to_cli: Vec::new(),
            loss_pct,
            rng: 0x9e37_79b9_7f4a_7c15,
            dropped: 0,
        }
    }
    fn drop_it(&mut self) -> bool {
        let mut x = self.rng;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        self.rng = x;
        if self.loss_pct != 0 && (x % 100) < self.loss_pct as u64 {
            self.dropped += 1;
            true
        } else {
            false
        }
    }
}

fn cfg() -> Config {
    Config {
        retransmit_ms: 40,
        max_retries: 30,
        refresh_s: 120,
    }
}

fn run(loss_pct: u32, password: &str) -> (State, State, Option<u16>, u32) {
    let mut cli = Registrant::new(1, 0, cfg());
    cli.set_credentials(b"W1BAW", password.as_bytes());
    let mut srv = Registrar::new(2, 0, cfg(), b"secret");
    let mut link = Link::new(loss_pct);

    cli.start(0).unwrap();

    let mut scratch = [0u8; 512];
    let mut refresh = None;
    let mut done = false;

    for t in 0..2000u32 {
        let now = t;
        // Deliver to server.
        let batch: Vec<Vec<u8>> = core::mem::take(&mut link.to_srv);
        for dg in batch {
            if let Recv::Registered(r) = srv.recv(&dg, now, b"349594") {
                if refresh.is_none() {
                    refresh = Some(r);
                }
            }
        }
        // Deliver to client.
        let batch: Vec<Vec<u8>> = core::mem::take(&mut link.to_cli);
        for dg in batch {
            match cli.recv(&dg, now) {
                Recv::Registered(r) => {
                    refresh = Some(r);
                    done = true;
                }
                Recv::Rejected => done = true,
                _ => {}
            }
        }
        // Drain both.
        while let Some(n) = cli.drain(now, &mut scratch) {
            if !link.drop_it() {
                link.to_srv.push(scratch[..n].to_vec());
            }
        }
        while let Some(n) = srv.drain(now, &mut scratch) {
            if !link.drop_it() {
                link.to_cli.push(scratch[..n].to_vec());
            }
        }
        if done && !cli.has_unacked() && !srv.has_unacked() {
            break;
        }
    }
    (cli.state(), srv.state(), refresh, link.dropped)
}

#[test]
fn clean_registration_succeeds() {
    let (cli, srv, refresh, _dropped) = run(0, "secret");
    assert_eq!(cli, State::Registered);
    assert_eq!(srv, State::Registered);
    assert_eq!(refresh, Some(120));
}

#[test]
fn lossy_registration_still_succeeds() {
    let (cli, srv, refresh, dropped) = run(50, "secret");
    assert_eq!(
        cli,
        State::Registered,
        "registrant should register despite loss"
    );
    assert_eq!(
        srv,
        State::Registered,
        "registrar should accept despite loss"
    );
    assert_eq!(refresh, Some(120));
    assert!(dropped > 0, "the link dropped nothing; not a loss test");
}

#[test]
fn wrong_password_is_rejected() {
    let (cli, srv, _refresh, _dropped) = run(0, "wrong");
    assert_eq!(cli, State::Rejected);
    assert_eq!(srv, State::Rejected);
}
