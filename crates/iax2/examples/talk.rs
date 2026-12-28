//! Calls an IAX2 server and checks what comes back: `talk HOST:PORT USER
//! NUMBER CALLING [PASSWORD]`. For trying the library against a real peer on
//! this computer; it sends a 1 kHz tone for 3 s and expects an echo.
use iax2::call::{Call, Config, Recv, Role, State};
use std::net::UdpSocket;
use std::time::{Duration, Instant};

fn main() {
    let a: Vec<String> = std::env::args().collect();
    let s = UdpSocket::bind("127.0.0.1:0").unwrap();
    s.connect(&a[1]).unwrap();
    s.set_read_timeout(Some(Duration::from_millis(2))).unwrap();
    let t0 = Instant::now();
    let mut c = Call::new(Role::Caller, 1234, 0, Config::default());
    if let Some(p) = a.get(5) {
        c.set_password(p.as_bytes());
    }
    c.new_call_from(0, a[2].as_bytes(), a[3].as_bytes(), a[4].as_bytes())
        .unwrap();
    let (mut out, mut dg, mut m) = ([0u8; 512], [0u8; 2048], [0u8; 320]);
    let (mut sent, mut voice, mut energy, mut last) = (0u32, 0u32, 0f64, State::Idle);
    let (mut next, mut lag, mut said) = (0u32, None, false);
    loop {
        let now = t0.elapsed().as_millis() as u32;
        while let Some(n) = c.drain(now, &mut out) {
            s.send(&out[..n]).unwrap();
        }
        if c.state() != last {
            last = c.state();
            println!("{now} ms: {last:?}");
        }
        if matches!(last, State::Hungup | State::Rejected | State::Failed) || now > 9000 {
            break;
        }
        if last == State::Up {
            if !said {
                said = true;
                c.send_text(now, b"K * 63001 1 0").unwrap();
                c.lagrq(now).unwrap();
                next = now;
            }
            if sent < 150 && now >= next {
                next += 20;
                let pcm: Vec<i16> = (0..160)
                    .map(|i| {
                        let t = (sent * 160 + i) as f64 / 8000.0;
                        (8000.0 * (t * 1000.0 * std::f64::consts::TAU).sin()) as i16
                    })
                    .collect();
                let mut u = [0u8; 160];
                iax2::g711::encode(&pcm, &mut u);
                let n = c.send_voice(now, &u, &mut out).unwrap();
                s.send(&out[..n]).unwrap();
                sent += 1;
            }
            if sent == 150 && now > next + 500 {
                c.hangup(now, b"done").unwrap();
                sent += 1;
            }
        }
        if let Ok(n) = s.recv(&mut dg) {
            match c.recv(&dg[..n], now, &mut m) {
                Recv::Voice(n) => {
                    voice += 1;
                    let mut p = [0i16; 320];
                    iax2::g711::decode(&m[..n], &mut p);
                    energy += p[..n].iter().map(|&x| (x as f64).powi(2)).sum::<f64>() / n as f64;
                }
                Recv::Text(n) => println!("{now} ms: text {:?}", String::from_utf8_lossy(&m[..n])),
                Recv::Lag(l) => lag = Some(l),
                Recv::Ignored | Recv::Acked | Recv::Ping | Recv::Pong => {}
                r => println!("{now} ms: {r:?}"),
            }
        }
    }
    for _ in 0..50 {
        let now = t0.elapsed().as_millis() as u32;
        if let Ok(n) = s.recv(&mut dg) {
            c.recv(&dg[..n], now, &mut m);
        }
    }
    println!(
        "voice sent {sent}, back {voice}, rms back {:.0}, lag {lag:?}, unacked {}",
        (energy / voice.max(1) as f64).sqrt(),
        c.has_unacked()
    );
}
